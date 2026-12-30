"""Farmland: what every field looks like -> crop_fields, crop_trees and crop_rows in the database, for `tiler crops`.

The provider says which crop grows where (its land-cover map, or OSM: osm_fields). How it is planted is read off the
orthophoto (planting.py), so the plants of the tileset stand on the ones of the photo that lies on the terrain:

  crop_trees   olive, almond, fruit and citrus trees and bush vines, one point each: crown radius, height
  crop_rows    vines on wires and tree hedges, one line per row: height, width
  crop_fields  every field: crop, spacing and direction, and for arable land its state (green, ripe, bare) and rows

A field where the photo shows no plants gets none: it has been pulled out, or the crop is too young to be seen. The other
way round, arable land of the map that has trees or vines in regular rows has been planted since: it becomes a grove.
"""
from __future__ import annotations

import json
import math
import os
import zlib
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass

import numpy as np
import rasterio
import shapely
from rasterio.features import rasterize
from rasterio.transform import Affine
from rasterio.windows import from_bounds
from scipy import ndimage
from scipy.spatial import cKDTree

from . import planting
from .osm import write_layer
from .rasters import load_layer

RES = 0.5
WOODY = ("olive", "vineyard", "citrus", "fruit", "mixed")
# crown radius that is looked for (m)
CROWN = {"olive": (0.7, 4.5), "vineyard": (0.38, 4.0), "citrus": (0.7, 3.4), "fruit": (0.7, 3.8), "mixed": (0.7, 4.5)}
HEDGE_M = 5.2          # tree rows closer than this are hedges (olives and almonds for harvesters), wider ones single trees
VINE_R = 1.15          # in a vineyard: a larger crown than this is a tree, not a bush vine
MIN_BLOCK = 20         # windows of 8 x 8 m: smaller patches of rows are walls, sheds and shadows
SPECIES = {"green": ("maize", "sunflower", "alfalfa"), "ripe": ("wheat", "barley", "stubble"), "bare": ("ploughed",)}


@dataclass
class Field:
    geom: object
    crop: str           # olive, vineyard, citrus, fruit, mixed, arable
    ref: str
    species: str = ""   # of arable land, where somebody declared it


def osm_fields(ws) -> list[Field]:
    """Fields mapped in OpenStreetMap (osm_land of the build step osm)."""
    g, f = load_layer(ws.db_path, "osm_land")
    out = []
    for i in range(len(g)):
        tags = json.loads(f["tags"][i] or "{}") if "tags" in f else {}
        crop = osm_crop(tags or dict([f["tag"][i].split("=", 1)]) if "=" in str(f["tag"][i]) else tags)
        if crop:
            out.append(Field(g[i], crop, f"osm:{f['osm_id'][i]}"))
    return out


def osm_crop(tags: dict) -> str | None:
    use = tags.get("landuse")
    kind = f"{tags.get('trees', '')} {tags.get('crop', '')} {tags.get('produce', '')} {tags.get('species', '')}".lower()
    if use == "vineyard":
        return "vineyard"
    if use == "olive_grove" or (use == "orchard" and "oliv" in kind):
        return "olive"
    if use == "orchard":
        return "citrus" if any(w in kind for w in ("orange", "lemon", "mandarin", "citrus", "tangerine")) else "fruit"
    if use == "farmland":
        return "olive" if "oliv" in kind else "vineyard" if "grape" in kind else "arable"
    return None


def tree_height(crop: str, r):
    """Height of a pruned tree of crown radius r (m)."""
    r = np.asarray(r, float)
    if crop == "olive":
        return np.clip(1.5 + 1.15 * r, 1.8, 6.0)
    if crop == "citrus":
        return np.clip(0.9 + 1.25 * r, 1.4, 4.6)
    return np.clip(1.3 + 1.25 * r, 1.7, 6.0)


def field_state(rgb: np.ndarray) -> str:
    """green, ripe or bare: from the mean colour of the photo."""
    r, g, b = (float(v) for v in rgb)
    s = max(r + g + b, 1)
    if g > r and (2 * g - r - b) / s > 0.045:
        return "green"
    # straw is bright and yellow: little blue, but green close to red. Earth is darker, or redder
    if (r + g + b > 300 and (g - b) / s > 0.045 and r - g < 28) or (r + g + b > 400 and (g - b) / s > 0.030):
        return "ripe"
    return "bare"


def species_of(state: str, ref: str, bright: float = 0, declared: str = "") -> str:
    """The photo tells a green field from a ripe one, not wheat from barley: one of the likely crops, always the same.
    bright: r + g + b; cut straw is brighter than standing cereals. declared: the crop somebody named for the field, used
    where the photo allows it (it can be of another year: no maize on bare ground, no green sunflowers on a ripe field)."""
    if state == "ripe" and bright > 440:
        return "stubble"
    if declared in SPECIES[state] or (state == "green" and declared in ("wheat", "barley")):
        return declared
    s = SPECIES[state][:2] if state == "ripe" else SPECIES[state]
    return s[zlib.crc32(ref.encode()) % len(s)]


def main_direction(geom) -> float:
    """Angle (degrees, from east, 0 .. 180) of a field's longest side: arable rows run along it."""
    p = max(getattr(geom, "geoms", [geom]), key=lambda a: a.area)
    xy = np.asarray(shapely.get_coordinates(p.exterior.simplify(3)))
    d = np.diff(xy, axis=0)
    l = np.hypot(d[:, 0], d[:, 1])
    a = np.degrees(np.arctan2(d[:, 1], d[:, 0])) % 180
    # sides that run the same way count together
    score = [(l * (np.abs((a - q + 90) % 180 - 90) < 6)).sum() for q in a]
    return float(a[int(np.argmax(score))]) if len(a) else 0.0


class Obstacles:
    """Where nothing is planted: streets and tracks, buildings, water."""

    def __init__(self, ws):
        db = ws.db_path
        geoms = []
        g, f = load_layer(db, "road_segments")
        if not len(g):
            g, f = load_layer(db, "osm_roads")
        if len(g):
            geoms += list(shapely.buffer(g, np.asarray(f["width"], float) / 2 + 0.6, cap_style="flat"))
        for layer, m in (("road_junctions", 0.6), ("osm_buildings", 0.8)):
            g, _ = load_layer(db, layer)
            geoms += list(shapely.buffer(g, m)) if len(g) else []
        g, f = load_layer(db, "water_bodies")
        geoms += list(g)
        g, f = load_layer(db, "water_courses")
        if len(g):
            geoms += list(shapely.buffer(g, np.asarray(f["width"], float) / 2))
        self.geoms = np.array(geoms, dtype=object)
        self.tree = shapely.STRtree(self.geoms) if geoms else None

    def cut(self, geom):
        """The geometry without them."""
        idx = self.tree.query(geom, predicate="intersects") if self.tree is not None else ()
        return shapely.difference(geom, shapely.union_all(shapely.make_valid(self.geoms[idx]))) if len(idx) else geom

    def mask(self, bounds, transform, shape) -> np.ndarray:
        if self.tree is None:
            return np.zeros(shape, bool)
        idx = self.tree.query(shapely.box(*bounds), predicate="intersects")
        if not len(idx):
            return np.zeros(shape, bool)
        return rasterize(((self.geoms[i], 1) for i in idx), out_shape=shape, transform=transform, dtype="uint8").astype(bool)


def planted_since(xy, r, clear, area: float) -> str | None:
    """Are the dark spots of an arable field (metres, radii) a plantation? Planted trees fill it with even distances."""
    if len(xy) < 30:
        return None
    k = r >= 0.55 * np.percentile(r, 70)                      # without the tufts in between
    xy, r, clear = xy[k], r[k], clear[k]
    if len(xy) < 30:
        return None
    d = cKDTree(xy).query(xy, k=2)[0][:, 1]
    m = float(np.median(d))
    q = np.percentile(d, [25, 75])
    if len(xy) * m * m < 0.5 * area or (q[1] - q[0]) / m > 0.30 or np.median(clear) < 0.5 or m < 1.8 * np.median(r):
        return None
    return "olive" if np.median(r) > VINE_R else "vineyard"


def read_block(rgb, field_id, crops, free, res=RES):
    """Everything planted in one piece of the photo. field_id: (h, w) index + 1 of the field; crops: crop per field; free:
    no obstacle. -> trees (column, row, radius, clear, field), rows [(line, width m, field, spacing)], {arable field: what it
    is planted with now}"""
    dark = planting.darkness(rgb, res)
    # the crowns at the edge of a field count to it
    trees, rows, now = [], [], {}
    kinds = np.array(["", *crops], dtype=object)
    kind = kinds[field_id]
    woody = (kind != "") & free
    if not woody.any():
        return trees, rows, now
    W = planting.row_windows(dark, woody, res)
    in_rows = np.zeros(dark.shape, bool)
    if W.share.size:
        is_row = (W.share > planting.ROW_SHARE) & (W.across < planting.LATTICE)
        f = np.hypot(W.k[..., 0], W.k[..., 1])
        # wide rows are rows of single trees, except of vines
        cj, ci = np.meshgrid(np.round(W.y).astype(int), np.round(W.x).astype(int), indexing="ij")
        vine = kind[cj, ci] == "vineyard"
        is_row &= (f > 1 / np.where(vine, 4.6, HEDGE_M))
        is_row &= vine | (W.share > np.where(kind[cj, ci] == "arable", 0.55, 0.42))
        lab, n = planting.blocks(W, is_row)
        st = planting.STRIDE_M / res
        jj = np.clip(np.round((np.arange(dark.shape[0]) - W.y[0]) / st).astype(int), 0, len(W.y) - 1)
        ii = np.clip(np.round((np.arange(dark.shape[1]) - W.x[0]) / st).astype(int), 0, len(W.x) - 1)
        big = [i for i in range(1, n + 1) if (lab == i).sum() >= MIN_BLOCK]
        where = lab[jj][:, ii]
        for i in big:
            m = (where == i) & woody
            if m.sum() * res * res < 800:
                continue
            tilled = kind[m] == "arable"
            if tilled.mean() > 0.5 and np.percentile(dark[m], 90) < 0.16:
                continue                                    # furrows or swaths: no plants stand out that dark
            ks = W.k[lab == i]
            ks = ks * np.where(ks @ ks[0] < 0, -1, 1)[:, None]
            k = planting.fit_wave(dark, m, np.median(ks, axis=0), res)
            spacing = 1 / float(np.hypot(*k))
            thr = planting.otsu(dark[m], 0.08, 0.3)
            width = float(np.clip((dark[m] > thr).mean() * spacing, 0.45, 0.7 * spacing))
            for line in planting.trace_rows(dark, m, k, res):
                c = line[len(line) // 2]
                rows.append((line, width, int(field_id[int(c[1]), int(c[0])]) - 1, spacing))
            in_rows |= m
            if tilled.any():
                n_all = np.bincount(field_id[kind == "arable"], minlength=len(kinds))
                n_row = np.bincount(field_id[m & (kind == "arable")], minlength=len(kinds))
                for j in np.nonzero(n_row > 0.4 * np.maximum(n_all, 1))[0]:
                    now[int(j) - 1] = "olive" if spacing > 3.6 else "vineyard"
    for crop in WOODY:
        m = (kind == crop) & free & ~in_rows
        if not m.any():
            continue
        # one threshold per piece of land, not for the whole tile: soils differ
        lab, n = ndimage.label(m)
        for i, sl in enumerate(ndimage.find_objects(lab), 1):
            pad = int(CROWN[crop][1] / res) + 4
            sl = tuple(slice(max(0, s.start - pad), s.stop + pad) for s in sl)
            part = lab[sl] == i
            if part.sum() * res * res < 60:
                continue
            p, r, v = planting.find_trees(dark[sl], part, CROWN[crop], res)
            for (x, y), rr, vv in zip(p, r, v):
                x, y = x + sl[1].start, y + sl[0].start
                fid = field_id[min(max(int(round(y)), 0), dark.shape[0] - 1), min(max(int(round(x)), 0), dark.shape[1] - 1)] - 1
                if fid >= 0:
                    trees.append((x, y, rr, vv, int(fid)))
    for j, sl in enumerate(ndimage.find_objects(field_id), 1):
        if sl is None or kinds[j] != "arable":
            continue
        sl = tuple(slice(max(0, a.start - 8), a.stop + 8) for a in sl)
        part = (field_id[sl] == j) & free[sl] & ~in_rows[sl]
        area = part.sum() * res * res
        if area < 600:
            continue
        p, r, v = planting.find_trees(dark[sl], part, CROWN["vineyard"], res)
        crop = planted_since(np.asarray(p) * res, r, v, area)
        if crop:
            now[int(j) - 1] = crop
            trees += [(a + sl[1].start, b + sl[0].start, c, d, int(j) - 1) for (a, b), c, d in zip(p, r, v)]
    blue = lambda x, y: int(rgb[2, int(y), int(x)]) - int(rgb[0, int(y), int(x)]) > 25                  # a pool
    h, w = dark.shape
    trees = [t for t in trees if not blue(min(max(t[0], 0), w - 1), min(max(t[1], 0), h - 1))]
    return trees, [r for r in rows if crops[r[2]] != "arable" or r[2] in now], now


def weeds(xy, r, field) -> np.ndarray:
    """Which of the trees are shrubs, prunings and tufts between the trees: far smaller than the grove and close to a tree."""
    out = np.zeros(len(xy), bool)
    order = np.argsort(field, kind="stable")
    edge = np.nonzero(np.diff(field[order], prepend=-1, append=-2))[0]
    for a, b in zip(edge[:-1], edge[1:]):
        i = order[a:b]
        big = i[r[i] >= 0.55 * np.percentile(r[i], 70)]
        small = np.setdiff1d(i, big)
        if len(big) < 8 or not len(small):
            continue
        t = cKDTree(xy[big])
        gap = np.median(t.query(xy[big], k=2)[0][:, 1])
        out[small] = t.query(xy[small])[0] < 0.75 * gap
    return out


def fallow(xy, r, field, crops) -> np.ndarray:
    """Which spots are weeds on a vineyard that has been given up: vines stand at even distances from each other."""
    out = np.zeros(len(xy), bool)
    order = np.argsort(field, kind="stable")
    edge = np.nonzero(np.diff(field[order], prepend=-1, append=-2))[0]
    for a, b in zip(edge[:-1], edge[1:]):
        i = order[a:b]
        i = i[r[i] <= VINE_R]
        if crops[field[order[a]]] != "vineyard" or len(i) < 12:
            continue
        # around every spot, not over the field: one half may be planted, the other not
        t = cKDTree(xy[i])
        d = t.query(xy[i], k=2)[0][:, 1]
        near = d[t.query(xy[i], k=12)[1]]
        m = np.median(near, axis=1)
        q = np.percentile(near, [20, 80], axis=1)
        out[i] = ((q[1] - q[0]) / np.maximum(m, 0.1) > 0.42) | (m > 4.5)
    return out


def spacing_of(xy: np.ndarray) -> float:
    if len(xy) < 5:
        return math.nan
    d = cKDTree(xy).query(xy, k=2)[0][:, 1]
    return float(np.median(d))


def run(ws, log, fields: list[Field], jobs: int | None = None) -> dict:
    ortho = ws.norm("ortho.tif")
    fields = [f for f in fields if f.geom is not None and not shapely.is_empty(f.geom)]
    for f in fields:
        if not shapely.is_valid(f.geom):
            f.geom = shapely.buffer(f.geom, 0)
    if not fields or not ortho.exists():
        log("  no farmland (or no orthophoto): nothing to read")
        fields = []
    geoms = np.array([f.geom for f in fields], dtype=object)
    index = shapely.STRtree(geoms) if len(geoms) else None
    crops = [f.crop for f in fields]
    obstacles = Obstacles(ws) if len(geoms) else None
    T, R = [], []                                       # trees: x, y, radius, clear, field; rows: line, width, field, spacing
    colour, colour_n = np.zeros((len(fields), 3)), np.zeros(len(fields))
    ground, ground_n = np.zeros((len(fields), 3)), np.zeros(len(fields))
    margin = 40.0
    canopy = ws.norm("forest.tif")
    now = {}

    def photos():
        with rasterio.open(ortho) as src:
            for ch in ws.chunks:
                x0, y0, x1, y1 = ch.bounds()
                # (with a margin, so that rows and crowns at the edge look the same from both sides)
                b = (max(x0 - margin, src.bounds.left), max(y0 - margin, src.bounds.bottom),
                     min(x1 + margin, src.bounds.right), min(y1 + margin, src.bounds.top))
                idx = np.sort(index.query(shapely.box(*b), predicate="intersects"))
                if not len(idx):
                    continue
                shape = (int(round((b[3] - b[1]) / RES)), int(round((b[2] - b[0]) / RES)))
                rgb = src.read((1, 2, 3), window=from_bounds(*b, src.transform), out_shape=(3, *shape), boundless=False)
                tr = Affine(RES, 0, b[0], 0, -RES, b[3])
                fid = rasterize(((geoms[i], int(i) + 1) for i in idx), out_shape=shape, transform=tr, fill=0, dtype="int32")
                free = ~obstacles.mask(b, tr, shape) & (rgb.max(0) > 0)
                inner = np.zeros(shape, bool)
                inner[int(round((b[3] - y1) / RES)):int(round((b[3] - y0) / RES)),
                      int(round((x0 - b[0]) / RES)):int(round((x1 - b[0]) / RES))] = True
                m = (fid > 0) & free & inner
                for c in range(3):
                    colour[:, c] += np.bincount(fid[m] - 1, rgb[c][m], len(fields))
                colour_n[:] += np.bincount(fid[m] - 1, minlength=len(fields))
                # the ground between the plants: what is not darker than the field as a whole
                bright = rgb.sum(0, dtype=np.int32)
                mean = colour.sum(1) / np.maximum(colour_n, 1)
                m &= bright > 0.97 * mean[np.maximum(fid, 1) - 1]
                for c in range(3):
                    ground[:, c] += np.bincount(fid[m] - 1, rgb[c][m], len(fields))
                ground_n[:] += np.bincount(fid[m] - 1, minlength=len(fields))
                yield ch, b, (rgb, fid, crops, free, RES)

    def take(ch, b, found):
        trees, rows, changed = found
        now.update(changed)
        x0, y0, x1, y1 = ch.bounds()
        if trees:
            t = np.array(trees)
            xy = planting.to_map(t[:, :2], b[0], b[3], RES)
            k = (xy[:, 0] >= x0) & (xy[:, 0] < x1) & (xy[:, 1] >= y0) & (xy[:, 1] < y1)
            T.append(np.concatenate([xy, t[:, 2:]], 1)[k])
        box = shapely.box(x0, y0, x1, y1)
        for line, width, f, spacing in rows:
            l = shapely.LineString(planting.to_map(line, b[0], b[3], RES)).simplify(0.12)
            l = l if box.covers(l) else l.intersection(box)
            for part in getattr(l, "geoms", [l]):
                if part.geom_type == "LineString" and part.length > 1.5 and f >= 0:
                    R.append((part, width, f, spacing))
        log(f"  {ch.id}: {len(trees)} trees, {len(rows)} rows")

    if fields:
        jobs = jobs or min(8, max(1, (os.cpu_count() or 2) - 1))
        with ProcessPoolExecutor(jobs) as pool:
            waiting = deque()
            for ch, b, args in photos():                  # (few at a time: a photo of a chunk is large)
                waiting.append((ch, b, pool.submit(read_block, *args)))
                if len(waiting) > jobs:
                    c, d, f = waiting.popleft()
                    take(c, d, f.result())
            for c, d, f in waiting:
                take(c, d, f.result())
        for i, c in now.items():
            crops[i] = fields[i].crop = c
        if now:
            log(f"  {len(now)} arable fields of the map are groves or vineyards in the photo")
    T = np.concatenate(T) if T else np.zeros((0, 5))
    if len(T):
        # an olive at the edge of a wheat field stays, a dark spot in the wheat goes
        T = T[(np.array(crops, dtype=object)[T[:, 4].astype(int)] != "arable") | (T[:, 2] > VINE_R)]
    T = T[~weeds(T[:, :2], T[:, 2], T[:, 4].astype(int))]
    if len(T) and canopy.exists():
        with rasterio.open(canopy) as c:
            tall = np.array([v[0] for v in c.sample(T[:, :2], indexes=1)], float)
        # dark spots in woods along a stream are no vines
        T = T[~((tall > 4) & (tall < 60) & (T[:, 2] <= VINE_R) & (np.array(crops, dtype=object)[T[:, 4].astype(int)] == "vineyard"))]
        T = T[~fallow(T[:, :2], T[:, 2], T[:, 4].astype(int), crops)]
    tf = T[:, 4].astype(int)
    tcrop = np.array(crops + [""], dtype=object)[tf] if len(T) else np.zeros(0, object)
    # what stands in a vineyard: bush vines, and olive trees along its edges
    small = T[:, 2] <= VINE_R
    tcrop = np.where(((tcrop == "vineyard") | (tcrop == "arable")) & ~small, "olive", tcrop)
    tcrop = np.where(tcrop == "mixed", np.where(T[:, 2] > 0.9, "olive", "fruit"), tcrop)
    height = np.zeros(len(T))
    for c in ("olive", "citrus", "fruit"):
        m = tcrop == c
        height[m] = tree_height(c, T[m, 2])
    vines = tcrop == "vineyard"
    height[vines] = np.clip(0.75 + 0.55 * T[vines, 2], 0.8, 1.4)
    if len(T) and canopy.exists():
        # the canopy map says how tall this grove is, the crowns how the trees in it differ
        with rasterio.open(canopy) as c:
            h = np.array([v[0] for v in c.sample(T[:, :2], indexes=1)], float)
        ok = (h >= 2) & (h <= 9) & ~vines
        for f in np.unique(tf[ok]):
            m = ok & (tf == f)
            if m.sum() >= 12:
                height[(tf == f) & ~vines] *= np.clip(np.median(h[m]) / np.median(height[m]), 0.8, 1.25)
    db = ws.db_path
    write_layer(db, "crop_trees", list(shapely.to_wkb(shapely.points(T[:, :2]))) if len(T) else [],
                {"crop": tcrop.astype(object), "radius": T[:, 2].round(2), "height": height.round(2), "field": tf.astype(np.int32)},
                "Point", ws.crs)
    rfield = np.array([r[2] for r in R], dtype=np.int32)
    rcrop = np.array(["olive" if crops[f] == "mixed" else crops[f] for f in rfield], dtype=object)
    rheight = {"vineyard": 1.75, "olive": 2.7, "citrus": 2.8, "fruit": 3.0}
    write_layer(db, "crop_rows", [shapely.to_wkb(r[0]) for r in R],
                {"crop": rcrop, "width": np.array([round(r[1], 2) for r in R], float),
                 "height": np.array([rheight[c] for c in rcrop], float), "spacing": np.array([round(r[3], 2) for r in R], float),
                 "field": rfield}, "LineString", ws.crs)
    cols = {k: [] for k in ("ref", "crop", "planting", "state", "species", "row_angle", "spacing", "plants", "area_m2", "red", "green", "blue")}
    nt = np.bincount(tf, minlength=len(fields)) if len(T) else np.zeros(len(fields), int)
    nr = np.bincount(rfield, minlength=len(fields)) if len(R) else np.zeros(len(fields), int)
    order = np.argsort(tf, kind="stable")
    start = np.searchsorted(tf[order], np.arange(len(fields) + 1))
    first = {}
    for r in R:
        if r[2] not in first or r[0].length > first[r[2]][0].length:
            first[r[2]] = r
    for i, f in enumerate(fields):
        state = species = ""
        angle = spacing = math.nan
        how = "none"
        mean = colour[i] / max(colour_n[i], 1)
        geoms[i] = obstacles.cut(f.geom)                      # sown by area: not on the tracks through it
        if f.crop == "arable":
            state = field_state(mean) if colour_n[i] else "bare"
            species, how, angle = species_of(state, f.ref, mean.sum(), f.species), "sown", main_direction(f.geom)
        elif nr[i]:
            how, mean = "rows", ground[i] / max(ground_n[i], 1)
            c = np.array(first[i][0].coords)
            d = c[-1] - c[0]
            angle, spacing = math.degrees(math.atan2(d[1], d[0])) % 180, first[i][3]
        elif nt[i]:
            mean = ground[i] / max(ground_n[i], 1)
            how, spacing = "trees", spacing_of(T[order[start[i]:start[i + 1]], :2])
        for k, v in (("ref", f.ref), ("crop", f.crop), ("planting", how), ("state", state), ("species", species),
                     ("row_angle", angle), ("spacing", spacing), ("plants", int(nt[i] + nr[i])), ("area_m2", f.geom.area),
                     ("red", mean[0]), ("green", mean[1]), ("blue", mean[2])):
            cols[k].append(v)
    text = ("ref", "crop", "planting", "state", "species")
    polygons = [shapely.MultiPolygon([p for p in getattr(g, "geoms", [g]) if p.geom_type == "Polygon"]) for g in geoms]
    write_layer(db, "crop_fields", [shapely.to_wkb(g) for g in polygons],
                {k: np.array(v, dtype=object if k in text else np.int32 if k == "plants" else float) for k, v in cols.items()},
                "MultiPolygon", ws.crs)
    count = lambda a: {str(k): int(n) for k, n in zip(*np.unique(a.astype(str), return_counts=True))} if len(a) else {}
    area = {}
    for f in fields:
        area[f.crop] = area.get(f.crop, 0) + f.geom.area / 1e4
    report = {"fields": len(fields), "area_ha": {k: round(v, 1) for k, v in area.items()}, "trees": count(tcrop),
              "rows": count(rcrop), "row_km": round(sum(r[0].length for r in R) / 1000, 1),
              "arable": count(np.array([s for s in cols["species"] if s], dtype=object)),
              "outputs": [f"{ws.rel(db)}#{l}" for l in ("crop_fields", "crop_trees", "crop_rows")]}
    log(f"  trees {report['trees']}, rows {report['rows']} ({report['row_km']} km), arable {report['arable']}")
    return report
