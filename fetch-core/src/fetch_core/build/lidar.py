"""Airborne lidar -> what the map does not measure: ground, building heights and roofs, trees, bridge decks.

Reads classified point clouds (LAS / LAZ, ASPRS classes 2 ground, 3-5 vegetation, 6 building, 17 bridge deck) in the CRS of the
workspace, with heights above sea level, from <ws>/raw/lidar, from the folder FETCH_LIDAR_DIR, or from the provider's own folder
(lidar_dir). The fine grids that the IGN makes of the third survey (MDT50cm and MDS50cm, 0.5 m) may lie there instead. Where there are no clouds it reads grids that were made from one: raw/lidar_grids/ground_*.tif (metres above sea level),
buildings_*.tif and plants_*.tif (metres above that ground). They are too coarse for the shape of a roof: that stays as the map has it.
Without either the steps do nothing.

Step "lidar" (after the buildings, before anything that stands on the ground):
  norm/dem_*.tif     the ground at 1 m where there are points, the old model elsewhere and under a soft edge (norm/dem_*_map.tif keep it)
  osm_buildings      height, roof_height, roof_shape, and levels where the mapped ones do not fit; the values of the map stay in map_*
  osm_trees          one point per crown, with height and crown_diameter; mapped trees lend their species (osm_trees_map keeps them)
  norm/lidar_cover.tif   1 where the points saw the ground or what stands on it (8 m cells): there the tree list is complete
Step "lidar_streets" (after the streets): the decks of the curated road bridges (lift0, lift1 of road_segments), and trunks off the road:
the middle of a crown often hangs over it.

Everything is done on grids, one block at a time, so the size of the area only costs time.
"""
from __future__ import annotations

import math
import os
import shutil
from pathlib import Path

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
import shapely.ops
from rasterio.features import rasterize
from rasterio.fill import fillnodata
from rasterio.transform import Affine
from rasterio.warp import Resampling, reproject
from rasterio.windows import from_bounds

from ..provider import current
from .osm import write_layer
from .rasters import workspace_grid, write_array_cog
from .sea import load_sea

NODATA = -9999.0
HEIGHT_FILES = (".tif", ".tiff", ".asc")
GROUND, VEGETATION, BUILDING, BRIDGE = (2, 8), (3, 4, 5), (6,), (17,)
NOISE = (7, 18)
MAX_DENSITY = 24           # points per m2 that are used of a denser cloud
BLOCK = 500.0              # metres: how much is worked on at a time
CELL = 0.5                 # metres: roofs and crowns
DEM_CELL = 1.0             # ground; coarser in areas over MAX_DEM_CELLS
MAX_DEM_CELLS = 400e6
COVER_CELL = 8.0
MARGIN = 40.0              # round a block, so that crowns and buildings on its edge are whole
EDGE = 12.0                # width of the soft edge between the measured ground and the old model
MAX_OFFSET = 1.5           # metres between the two grounds (median of all blocks) that are still the same height system
MAX_DUG = 20.0             # the same in one block: a quarry or a gravel pit goes on digging between two flights
FLOOR, GROUND_FLOOR = 3.0, 3.7
TRUSTED_AREA = 200.0       # m2 of a roof that a grid of 2 to 3 m sees better than a mapped height that says much less
MIN_ROOF_CELLS, MIN_ROOF_SHARE = 12, 0.35
END, BRIDGE_REACH = 3.0, 14.0  # metres: how far from the ends of a mapped bridge, and to its sides, the ground under it is taken from the old model
TREE_MIN, TREE_MAX = 3.0, 45.0
MAX_GRID_CROWN = 14.0
MATCH = 4.0                # metres between a mapped trunk and the middle of its crown


# ---------------------------------------------------------------------------------------------------------------- files
def folders(ws) -> list[Path]:
    p = current()
    env = os.environ.get("FETCH_LIDAR_DIR")
    return [ws.p("raw", "lidar")] + ([Path(env)] if env else [Path(p.lidar_dir)] if p and p.lidar_dir else [])


def sources(ws) -> list[tuple[Path, tuple]]:
    """(file, (x0, y0, x1, y1)) of the clouds that touch the workspace"""
    _, _, _, (x0, y0, x1, y1) = workspace_grid(ws, 5.0)
    out, seen = [], set()
    for d in folders(ws):
        for f in sorted(p for p in d.rglob("*") if p.suffix.lower() in (".laz", ".las", *HEIGHT_FILES)) if d.is_dir() else ():
            if f.suffix.lower() in HEIGHT_FILES:
                if not grid_kind(f):
                    continue
                with rasterio.open(f) as ds:
                    if ds.crs and ds.crs.is_projected and ws.crs != f"EPSG:{ds.crs.to_epsg()}" and ds.crs != rasterio.crs.CRS.from_user_input(ws.crs):
                        raise SystemExit(f"{f}: in {ds.crs}, the workspace is in {ws.crs}: take the file of the other zone")
                    a, b = ds.bounds[:2], ds.bounds[2:]
            else:
                import laspy
                with laspy.open(f) as r:
                    a, b = r.header.mins, r.header.maxs
            if f.name.lower() not in seen and a[0] < x1 and b[0] > x0 and a[1] < y1 and b[1] > y0:
                seen.add(f.name.lower())
                out.append((f, (a[0], a[1], b[0], b[1])))
    return out


def grid_kind(f) -> str:
    """what a grid of heights shows, from its name as the IGN gives them (MDT50cm..., MDS50cm...): ground, surface, or nothing known"""
    name = f.name.lower()
    return "ground" if "mdt" in name or "dtm" in name else "surface" if "mds" in name or "dsm" in name else ""


class Cloud:
    """the points of some files, by box. The last few files stay in memory; very dense ones are thinned to MAX_DENSITY. Fine grids of the ground and of
    the surface (0.5 m) count as points too: what of the surface lies inside one of the `outlines` is a roof, what else stands above the ground is a plant"""

    def __init__(self, files, outlines=()):
        self.files = [q for q in files if q[0].suffix.lower() not in HEIGHT_FILES]
        self.grids = {k: [q for q in files if q[0].suffix.lower() in HEIGHT_FILES and grid_kind(q[0]) == k] for k in ("ground", "surface")}
        self.outlines, self.kept = shapely.STRtree(outlines), {}

    def _grid(self, kind, box, cell):
        w, h = int(round((box[2] - box[0]) / cell)), int(round((box[3] - box[1]) / cell))
        out = np.full((h, w), np.nan, "float32")
        for f, b in self.grids[kind]:
            if b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1]:
                with rasterio.open(f) as ds:
                    a = ds.read(1, window=from_bounds(*box, ds.transform), out_shape=(h, w), boundless=True, masked=True, resampling=Resampling.bilinear if ds.res[0] > cell else Resampling.nearest)
                a = np.where(np.ma.getmaskarray(a) | (a.data < -500) | (a.data > 9000), np.nan, a.data).astype("float32")
                out = np.where(np.isfinite(a), a, out)
        return out

    def _from_grids(self, box):
        x0, y0, x1, y1 = box
        parts = []
        ground = self._grid("ground", box, CELL) if self.grids["ground"] else None
        if ground is None or not np.isfinite(ground).any():
            return parts
        h, w = ground.shape
        x, y = np.meshgrid(x0 + (np.arange(w) + .5) * CELL, y1 - (np.arange(h) + .5) * CELL)
        k = np.isfinite(ground)
        k[1::2], k[:, 1::2] = False, False
        parts.append((x[k], y[k], ground[k], np.full(int(k.sum()), 2, np.uint8)))
        if self.grids["surface"]:
            top = self._grid("surface", box, CELL)
            near = self.outlines.geometries[self.outlines.query(shapely.box(*box))]
            roofs = rasterize([(g, 1) for g in near], out_shape=top.shape, transform=Affine(CELL, 0, x0, 0, -CELL, y1), dtype="uint8").astype(bool) if len(near) else np.zeros(top.shape, bool)
            k = top - ground > 2.0                         # (false where one of them has no value)
            parts.append((x[k], y[k], top[k], np.where(roofs[k], 6, 5).astype(np.uint8)))
        return parts

    def _load(self, f, b):
        import laspy
        if f in self.kept:
            self.kept[f] = self.kept.pop(f)
            return self.kept[f]
        parts = []
        with laspy.open(f) as r:
            step = max(1, int(r.header.point_count / max((b[2] - b[0]) * (b[3] - b[1]), 1.0) / MAX_DENSITY))
            for p in r.chunk_iterator(4_000_000):
                c = np.asarray(p.classification).astype(np.uint8)
                k = ~np.isin(c, NOISE) & (np.asarray(p.withheld) == 0)
                k[np.arange(len(k)) % step > 0] = False
                parts.append((np.asarray(p.x)[k], np.asarray(p.y)[k], np.asarray(p.z)[k].astype("float32"), c[k]))
        while len(self.kept) >= 4:
            self.kept.pop(next(iter(self.kept)))
        self.kept[f] = tuple(np.concatenate(q) for q in zip(*parts)) if parts else (np.empty(0),) * 3 + (np.empty(0, np.uint8),)
        return self.kept[f]

    def touches(self, box):
        return any(b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1] for _, b in self.files + self.grids["ground"])

    def read(self, box):
        """x, y, z, class"""
        x0, y0, x1, y1 = box
        parts = [(np.empty(0),) * 3 + (np.empty(0, np.uint8),), *(self._from_grids(box) if self.grids["ground"] else ())]
        for f, b in self.files:
            if b[0] < x1 and b[2] > x0 and b[1] < y1 and b[3] > y0:
                p = self._load(f, b)
                k = (p[0] >= x0) & (p[0] < x1) & (p[1] >= y0) & (p[1] < y1)
                parts.append(tuple(q[k] for q in p))
        return tuple(np.concatenate(q) for q in zip(*parts))


class Grids:
    """ground, buildings and plants as grids of 2 to 3 m, one file per chunk of the workspace"""
    LAYERS = ("ground", "buildings", "plants")

    def __init__(self, ws):
        self.files = {k: [] for k in self.LAYERS}
        for k in self.LAYERS:
            for f in sorted(ws.p("raw", "lidar_grids").glob(f"{k}_*.tif")):
                with rasterio.open(f) as ds:
                    self.files[k].append((f, tuple(ds.bounds)))

    def touches(self, box):
        return all(any(b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1] for _, b in self.files[k]) for k in self.LAYERS)

    def read(self, layer, box, cell, how=Resampling.nearest):
        w, h = int(round((box[2] - box[0]) / cell)), int(round((box[3] - box[1]) / cell))
        out = np.full((h, w), np.nan, "float32")
        for f, b in self.files[layer]:
            if b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1]:
                with rasterio.open(f) as ds:
                    part = np.full((h, w), np.nan, "float32")
                    reproject(rasterio.band(ds, 1), part, dst_transform=Affine(cell, 0, box[0], 0, -cell, box[3]), dst_crs=ds.crs, src_nodata=np.nan, dst_nodata=np.nan, resampling=how)
                    out = np.where(np.isfinite(part), part, out)
        return out


def off_bridges(ground, was, lines, transform):
    """some grids of the ground run over the bridges: there, what is a step above the old model goes back to it. Only between the ends
    of a bridge: beside them the finer grid is right, and the street has to meet it"""
    from scipy import ndimage as nd
    whole = shapely.line_merge(shapely.union_all(lines)) if lines else None
    spans = [shapely.ops.substring(q, END, q.length - END) for q in shapely.get_parts(whole) if q.length > 3 * END] if lines else []
    if not spans:
        return ground
    on = rasterize([(q.buffer(BRIDGE_REACH, cap_style="flat"), 1) for q in spans], out_shape=ground.shape, transform=transform, dtype="uint8").astype(bool)
    return np.where(on & nd.binary_dilation(ground - was > 1.5), was, ground)


def height_of(above, inside, core):
    """the height of one building from a grid of heights above the ground: the level that 70 % of it stays under, so that neither a
    lift house nor the light wells count. -> height, share of the footprint that is built; None: too little"""
    k = core if core.sum() >= MIN_ROOF_CELLS else inside
    v = above[k & (above > 2)]
    share = v.size / max(k.sum(), 1)
    return None if v.size < MIN_ROOF_CELLS or share < .5 else (float(np.percentile(v, 70)), round(float(share), 3))


def lone_trees(plants, built, woods):
    """the plants of a grid without what is not a tree of its own: edges of buildings, single cells, the inside of woods"""
    from scipy import ndimage as nd
    v = np.where(np.isfinite(plants) & ~built & ~woods, plants, 0)
    lab, n = nd.label(v > 2)
    size = np.bincount(lab.ravel(), minlength=n + 1) * CELL * CELL
    v[(size < 9)[lab]] = 0
    return np.where(v > 1.5, v, np.nan).astype("float32")


# ---------------------------------------------------------------------------------------------------------------- grids
def grid_index(x, y, x0, y1, cell, w, h):
    return np.clip(((y1 - y) / cell).astype(int), 0, h - 1) * w + np.clip(((x - x0) / cell).astype(int), 0, w - 1)


def grid_max(i, z, shape):
    out = np.full(shape[0] * shape[1], -np.inf)
    np.maximum.at(out, i, z)
    out[~np.isfinite(out)] = np.nan
    return out.reshape(shape).astype("float32")


def grid_mean(i, z, shape):
    n = np.bincount(i, minlength=shape[0] * shape[1])
    s = np.bincount(i, weights=z, minlength=shape[0] * shape[1])
    with np.errstate(invalid="ignore", divide="ignore"):
        return (s / n).reshape(shape).astype("float32")


def fill(a, reach):
    """holes up to `reach` cells from a value, by the values around them"""
    m = np.isfinite(a)
    if m.all() or not m.any():
        return a
    f = fillnodata(np.where(m, a, NODATA).astype("float32"), mask=m.astype("uint8"), max_search_distance=reach, smoothing_iterations=0)
    f[f == NODATA] = np.nan
    return f


def local_planes(z, size=5):
    """a plane through the cells around every cell -> slope east, slope north, rms distance to it; NaN where too few have a value"""
    from scipy.ndimage import uniform_filter
    m = np.isfinite(z)
    v = np.where(m, z, 0.0).astype(float)
    base = v[m].mean() if m.any() else 0.0
    v = np.where(m, v - base, 0.0)
    r, c = np.mgrid[0:z.shape[0], 0:z.shape[1]] * CELL
    x, y = c, -r
    f = lambda a: uniform_filter(np.where(m, a, 0.0).astype(float), size, mode="constant") * size * size
    n = f(np.ones_like(v))
    with np.errstate(invalid="ignore", divide="ignore"):
        mx, my, mz = f(x) / n, f(y) / n, f(v) / n
        xx, yy, xy = f(x * x) / n - mx * mx, f(y * y) / n - my * my, f(x * y) / n - mx * my
        xz, yz, zz = f(x * v) / n - mx * mz, f(y * v) / n - my * mz, f(v * v) / n - mz * mz
        det = xx * yy - xy * xy
        a, b = (xz * yy - yz * xy) / det, (yz * xx - xz * xy) / det
        rms = np.sqrt(np.maximum(zz - a * xz - b * yz, 0))
    bad = ~m | (n < 0.45 * size * size) | (det < 1e-3)
    a[bad] = b[bad] = rms[bad] = np.nan
    return a, b, rms


# ------------------------------------------------------------------------------------------------------------- buildings
def main_axis(g) -> float:
    """direction of the longest side of the smallest rectangle round the outline"""
    r = shapely.get_coordinates(shapely.minimum_rotated_rectangle(g))
    d = max((r[i + 1] - r[i] for i in range(len(r) - 1)), key=lambda v: float(v @ v))
    return math.atan2(d[1], d[0])


def roof_of(z, inside, rim, axis, planes=None) -> dict | None:
    """What the roof of one footprint is. z: height of the roof points per cell (NaN: none), inside: cells of the footprint, rim:
    those of them within 1.5 m of its outline, all heights absolute.
    -> top, eave, shape (flat, skillion, gabled, hipped), pitch in degrees, share of the footprint with points; None: too few"""
    m = inside & np.isfinite(z)
    share = m.sum() / max(inside.sum(), 1)
    if m.sum() < MIN_ROOF_CELLS or share < MIN_ROOF_SHARE:
        return None
    v = np.where(m, z, np.nan)
    a, b, rms = planes if planes else local_planes(v)
    tilt = np.degrees(np.arctan(np.hypot(a, b)))
    plane = m & np.isfinite(tilt) & (rms < 0.22)
    out = {"share": round(float(share), 3), "shape": "flat", "pitch": 0.0}
    k = plane & (tilt > 9) & (tilt < 62)
    if plane.sum() >= MIN_ROOF_CELLS and k.sum() >= 0.5 * plane.sum():
        # which way the slopes look, in quarters from the long side of the outline: 0 and 2 across it, 1 and 3 along it
        look = np.arctan2(-b[k], -a[k]) - axis - math.pi / 2
        q = np.bincount(np.round(look / (math.pi / 2)).astype(int) % 4, minlength=4) / k.sum()
        one, pair = q.max(), max(q[0] + q[2], q[1] + q[3])
        out["shape"] = "skillion" if one > .8 else "gabled" if pair > .84 else "hipped"
        out["pitch"] = round(float(np.median(tilt[k])), 1)
        top = float(np.nanpercentile(v, 97))
        low = v[rim & m]
        eave = float(np.percentile(low, 20)) if low.size >= 4 else float(np.nanpercentile(v, 8))
        if top - eave >= 0.7:
            return {**out, "top": top, "eave": eave}
        out.update(shape="flat", pitch=0.0)
    # flat: the level that covers most of it, so that a lift house or a parapet does not count
    f = v[plane] if plane.sum() >= MIN_ROOF_CELLS else v[m]
    h, e = np.histogram(f, bins=np.arange(f.min() - .25, f.max() + .75, .5))
    i = int(np.argmax(h))
    near = f[(f >= e[i] - .5) & (f <= e[i + 1] + .5)]
    top = float(np.median(near))
    return {**out, "top": top, "eave": top}


def street_level(ring) -> tuple[float, float]:
    """the level a building stands on, from the ground round it: the low side, or the high one on a slope (doors stay above ground)"""
    lo, hi = np.percentile(ring, (5, 95))
    return (float(lo), float(hi - lo)) if hi - lo < .4 else (float(hi - .3), float(hi - lo))


def levels_for(wall, mapped):
    """floors: the mapped number if the measured wall gives each a believable height"""
    if mapped and np.isfinite(mapped) and mapped > 0 and 2.45 <= (wall - .5) / mapped <= 4.7:
        return float(mapped)
    return float(max(1, 1 + round((wall - GROUND_FLOOR) / FLOOR)))


# ----------------------------------------------------------------------------------------------------------------- trees
def crowns(chm):
    """tree tops of a canopy height grid -> rows, cols, heights, crown diameters (metres)"""
    from scipy import ndimage as nd
    raw = np.where(np.isfinite(chm), chm, 0.0)
    s = nd.gaussian_filter(nd.grey_closing(raw, size=3), 0.9)
    # a top is the highest cell within a radius that grows with its height: a tall crown is a wide one
    tops = np.zeros(s.shape, bool)
    for lo, hi, r in ((TREE_MIN, 6, 1.3), (6, 10, 1.9), (10, 15, 2.5), (15, 22, 3.1), (22, 99, 3.8)):
        n = int(math.ceil(r / CELL))
        yy, xx = np.mgrid[-n:n + 1, -n:n + 1]
        tops |= (s >= lo) & (s < hi) & (s == nd.maximum_filter(s, footprint=np.hypot(xx, yy) * CELL <= r))
    lab, n = nd.label(tops, structure=np.ones((3, 3)))
    if not n:
        return (np.empty(0),) * 4
    at = np.array(nd.center_of_mass(tops, lab, range(1, n + 1)))
    seeds = np.zeros(s.shape, np.int32)
    ij = np.round(at).astype(int)
    seeds[ij[:, 0], ij[:, 1]] = np.arange(1, n + 1)
    # every cell of the canopy belongs to the nearest top, if it is high enough to be of that crown
    _, near = nd.distance_transform_edt(seeds == 0, return_indices=True)
    own = seeds[near[0], near[1]]
    height = np.zeros(n + 1)
    np.maximum.at(height, own.ravel(), np.where((s > 0), raw, 0).ravel())
    height[1:] = np.array([raw[max(r - 2, 0):r + 3, max(c - 2, 0):c + 3].max() for r, c in ij])
    area = np.bincount(own[(raw > np.maximum(2.0, .35 * height[own]))], minlength=n + 1)[1:] * CELL * CELL
    d = 2 * np.sqrt(area / math.pi)
    h = height[1:]
    keep = (h >= TREE_MIN) & (h <= TREE_MAX) & (area >= 2.0)
    return at[keep, 0], at[keep, 1], h[keep], np.clip(d, 1.2, 1.1 * h)[keep]


COUNTED = 3.5   # m round a tree that a city has counted, where every crown is its own


def ashore(trees: list, sea: list) -> list:
    """Without what was measured over the sea: masts, waves and birds are no trees."""
    if not sea or not trees:
        return trees
    at = shapely.points([(t[0], t[1]) for t in trees])
    wet = np.zeros(len(trees), bool)
    wet[shapely.STRtree(at).query(sea, predicate="contains")[1]] = True
    return [t for t, w in zip(trees, wet) if not w or t[2] is not None]


def merge_trees(found, mapped, covered, counted=()):
    """found: [(x, y, height, crown)], mapped: [(x, y, row)], covered(x, y) -> bool, counted: the rows that a city has counted one by one (what
    the points see between them is one of their crowns, not one more tree)
    -> [(x, y, row or None, height, crown, source)]: a mapped tree gives its place and species to the crown above it, one crown each;
    where the points saw no crown a mapped tree stays as it was (it may be young)"""
    out, used = [], set()
    if found and mapped:
        tree = shapely.STRtree(shapely.points([(m[0], m[1]) for m in mapped]))
    pairs = []
    for i, (x, y, h, d) in enumerate(found if mapped else ()):
        for j in tree.query(shapely.Point(x, y), predicate="dwithin", distance=max(MATCH, d / 2)):
            pairs.append((math.dist((x, y), mapped[j][:2]), i, int(j)))
    mate = {}
    for _, i, j in sorted(pairs):
        if i not in mate and j not in used:
            mate[i] = j
            used.add(j)
    for i, (x, y, h, d) in enumerate(found):
        if i in mate:
            m = mapped[mate[i]]
            out.append((m[0], m[1], m[2], h, d, "map+lidar"))
        elif not any(mapped[j][2] in counted for j in (tree.query(shapely.Point(x, y), predicate="dwithin", distance=max(COUNTED, d / 2)) if mapped else ())):
            out.append((x, y, None, h, d, "lidar"))
    for j, m in enumerate(mapped):
        if j not in used:
            out.append((m[0], m[1], m[2], np.nan, np.nan, "map, no crown seen" if covered(m[0], m[1]) else "map"))
    return out


# ----------------------------------------------------------------------------------------------------------------- layers
def _table(db, layer):
    meta, _, wkb, data = R.read(db, layer=layer)
    return shapely.from_wkb(wkb), {f: data[i] for i, f in enumerate(meta["fields"])}


BUILDING_COLUMNS = ("height", "levels", "roof_height", "roof_shape")


def original_buildings(cols):
    """the columns as the map had them: an earlier run of the step kept them in map_*"""
    cols = dict(cols)
    if "height_source" in cols:
        for k in BUILDING_COLUMNS:
            if f"map_{k}" in cols:
                cols[k] = cols.pop(f"map_{k}")
        for k in ("height_source", "roof_z", "street_z", "roof_pitch", "lidar_share"):
            cols.pop(k, None)
    return cols


def _against(height, levels, done):
    """how far the measured heights are from what the tiler makes of the mapped floors (3 m each and 1 m)"""
    if levels is None:
        return None
    lv = np.asarray(levels, float)
    k = done & np.isfinite(lv) & (lv > 0)
    d = (height - (3 * lv + 1))[k]
    return {"buildings": int(k.sum()), "median": round(float(np.median(d)), 2), "off_by_more_than_3_m": round(float((np.abs(d) > 3).mean()), 2)} if k.any() else None


# ------------------------------------------------------------------------------------------------------------------- step
def run(ws, log) -> dict:
    files, grids = sources(ws), Grids(ws)
    if not files and not grids.files["ground"]:
        log(f"  no height grids, and no point clouds in {', '.join(map(str, folders(ws)))}: skipped")
        return {"skipped": "no measurements"}
    if files:
        log(f"  {len(files)} point clouds: {', '.join(f.name for f, _ in files[:6])}{' ...' if len(files) > 6 else ''}")
    db = ws.db_path
    crs = ws.crs
    names = {l[0] for l in pyogrio.list_layers(db)}

    # ---- the ground model: the old one, resampled
    old = {k: ws.norm(f"dem_{k}_map.tif") for k in ("orthometric", "ellipsoidal")}
    for k, p in old.items():
        now = ws.norm(f"dem_{k}.tif")
        with rasterio.open(now) as ds:
            ours = ds.tags().get("GROUND") == "lidar"
        if not ours or not p.exists():
            shutil.copyfile(now, p)
    cell = DEM_CELL if files else 2.0
    tr, w, h, bounds = workspace_grid(ws, cell)
    while w * h > MAX_DEM_CELLS and cell < 5:
        cell = {1.0: 2.0, 2.0: 5.0}[cell]
        tr, w, h, bounds = workspace_grid(ws, cell)
    dem = {}
    for k, p in old.items():
        a = np.full((h, w), np.nan, "float32")
        with rasterio.open(p) as src:
            reproject(rasterio.band(src, 1), a, dst_transform=tr, dst_crs=crs, src_crs=crs, src_nodata=src.nodata, dst_nodata=np.nan, resampling=Resampling.bilinear)
        dem[k] = a
    lift = dem["ellipsoidal"] - dem["orthometric"]
    base = dem["orthometric"]
    ground = base.copy()

    bg, bc = _table(db, "osm_buildings")
    bc = original_buildings(bc)
    centre = shapely.centroid(bg)
    cx, cy = shapely.get_x(centre), shapely.get_y(centre)
    n = len(bg)
    new = {k: np.array(bc[k], copy=True) for k in BUILDING_COLUMNS if k in bc}
    for k in ("height", "levels", "roof_height"):
        new[k] = np.array(new.get(k, np.full(n, np.nan)), dtype=float)
    new["roof_shape"] = np.array(new.get("roof_shape", np.full(n, "", object)), dtype=object)
    for k in ("roof_z", "street_z", "roof_pitch", "lidar_share"):
        new[k] = np.full(n, np.nan)
    new["height_source"] = np.array(["map" if np.isfinite(float(v if v is not None else np.nan)) else "" for v in new["height"]], dtype=object)
    btree = shapely.STRtree(bg)

    ctr, cw, chh, _ = workspace_grid(ws, COVER_CELL)
    cover = np.zeros((chh, cw), "uint8")
    wooded = np.zeros((chh, cw), "uint8")
    found, offsets, moved = [], [], []
    stats = {"points": 0, "buildings_measured": 0, "buildings_without_roof_points": 0, "roof_points_taken_from_other_classes": 0,
             "blocks_from_points": 0, "blocks_from_grids": 0, "buildings_newer_than_the_grids": 0, "mapped_heights_kept": 0, "mapped_heights_far_too_low": 0}
    since = getattr(current(), "lidar_grid_year", 0) or 0
    year = np.array([float(v) if v not in (None, "") else np.nan for v in bc["cadastre_year"]], float) if "cadastre_year" in bc else np.full(n, np.nan)
    crossings = []
    for layer in ("osm_roads", "osm_rail", "osm_railways"):
        if layer in names and "bridge" in pyogrio.read_info(db, layer=layer)["fields"]:
            rg, rc = _table(db, layer)
            crossings += [q for q, v in zip(rg, rc["bridge"]) if v and v == v and str(v).lower() not in ("no", "0", "false")]
    ctree = shapely.STRtree(crossings) if crossings else None

    cloud = Cloud(files, bg)
    blocks = [(X + i * BLOCK, Y + j * BLOCK) for X, Y, X2, Y2 in (c.bounds() for c in ws.chunks) for j in range(round((Y2 - Y) / BLOCK)) for i in range(round((X2 - X) / BLOCK))]
    for x0, y0 in blocks:
        x1, y1 = x0 + BLOCK, y0 + BLOCK
        box = (x0 - MARGIN, y0 - MARGIN, x1 + MARGIN, y1 + MARGIN)
        coarse = not cloud.touches((x0, y0, x1, y1))
        if coarse:
            if not grids.touches((x0, y0, x1, y1)):
                continue
            # the ground as one point per cell of the elevation model, the rest as grids of its own
            gg = grids.read("ground", box, cell, Resampling.bilinear)
            gt = Affine(cell, 0, box[0], 0, -cell, box[3])
            old_here = np.full(gg.shape, np.nan, "float32")
            reproject(base, old_here, src_transform=tr, src_crs=crs, dst_transform=gt, dst_crs=crs, src_nodata=np.nan, dst_nodata=np.nan, resampling=Resampling.nearest)
            over = [crossings[q] for q in ctree.query(shapely.box(*box))] if ctree else []
            gg = off_bridges(gg, old_here, over, gt)
            q = np.isfinite(gg)
            rows_, cols_ = np.nonzero(q)
            x, y, z, c = box[0] + (cols_ + .5) * cell, box[3] - (rows_ + .5) * cell, gg[q].astype(float), np.full(len(rows_), 2, np.uint8)
            tall, plants = grids.read("buildings", box, CELL), grids.read("plants", box, CELL, Resampling.bilinear)
        else:
            x, y, z, c = cloud.read(box)
        if not len(x):
            continue
        stats["blocks_from_grids" if coarse else "blocks_from_points"] += 1
        stats["points"] += int(((x >= x0) & (x < x1) & (y >= y0) & (y < y1)).sum())
        X0, Y1 = box[0], box[3]
        nr = nc = int(round((box[2] - box[0]) / CELL))
        shape = (nr, nc)
        here = Affine(CELL, 0, X0, 0, -CELL, Y1)
        i = grid_index(x, y, X0, Y1, CELL, nc, nr)

        # ---- ground, on cells of the elevation model
        g = np.isin(c, GROUND)
        k = int(round((box[2] - box[0]) / cell)); gshape = (k, k)
        gi = grid_index(x[g], y[g], X0, Y1, cell, k, k)
        gz = grid_mean(gi, z[g], gshape)
        seen = np.isfinite(gz)
        c0, r0 = int(round((X0 - tr.c) / cell)), int(round((tr.f - Y1) / cell))
        rs, cs = slice(max(r0, 0), min(r0 + k, h)), slice(max(c0, 0), min(c0 + k, w))
        part = (slice(rs.start - r0, rs.stop - r0), slice(cs.start - c0, cs.stop - c0))
        was = np.full(gshape, np.nan, "float32")
        was[part] = base[rs, cs]
        d = (gz - was)[seen & (was > -0.5)]                 # (land: the model has the floor of the sea, the points its surface)
        if d.size:
            offsets.append((float(np.median(d)), d.size))
            if abs(np.median(d)) > MAX_DUG:
                raise RuntimeError(f"block {x0:.0f}, {y0:.0f}: the points lie {np.median(d):.1f} m from the elevation model. They must have heights above "
                                   "sea level in the workspace's vertical datum (a geoid offset is about 50 m in Spain)")
        whole = fill(gz, int(60 / cell))                     # under buildings and crowns: from the ground round them
        whole = np.where(np.isfinite(whole), whole, was)
        whole = np.where((was < -0.5) & (whole > was + 0.5) & (np.abs(whole) < 1.5), was, whole)     # the floor of the sea stays, the points saw its surface
        from scipy import ndimage as nd
        # a single low or high cell (a car, a cellar) goes, steps and banks stay
        med = nd.median_filter(whole, 3)
        if not coarse:
            whole = np.where(np.abs(whole - med) > .35, med, whole)
        # how far from the edge of what was measured: 0 outside
        any_ = np.zeros(gshape, bool); any_.ravel()[grid_index(x, y, X0, Y1, cell, k, k)] = True
        area = nd.binary_closing(np.pad(any_, 8), iterations=5)[8:-8, 8:-8]
        soft = np.clip(nd.distance_transform_edt(np.pad(area, 1, mode="edge"))[1:-1, 1:-1] * cell / EDGE, 0, 1)
        soft = soft * soft * (3 - 2 * soft)
        mix = np.where(np.isfinite(was), was + (whole - was) * soft, whole)
        # only the block itself is written: its neighbours have the same points in their margins
        m = int(round(MARGIN / cell))
        inner = (slice(m, k - m), slice(m, k - m))
        rr, cc = r0 + m, c0 + m
        ground[rr:rr + k - 2 * m, cc:cc + k - 2 * m] = np.where(np.isfinite(mix[inner]), mix[inner], NODATA)
        moved.append((mix - was)[inner][area[inner] & np.isfinite(was[inner])])
        fine = np.kron(mix, np.ones((int(round(cell / CELL)),) * 2, "float32"))[:nr, :nc]
        real = np.kron(np.where(seen, gz, np.nan), np.ones((int(round(cell / CELL)),) * 2, "float32"))[:nr, :nc]

        # ---- what the points saw (8 m cells)
        j0 = ((x - ctr.c) / COVER_CELL).astype(int); j1 = ((ctr.f - y) / COVER_CELL).astype(int)
        ok = (j0 >= 0) & (j0 < cw) & (j1 >= 0) & (j1 < chh)
        cover[j1[ok], j0[ok]] = 1

        # ---- roofs
        isb = np.isin(c, BUILDING)
        roof = grid_max(i[isb], z[isb], shape)
        above = z - fine.ravel()[i]
        rest = ~g & ~isb & ~np.isin(c, BRIDGE) & (above > 2.2)
        other = grid_max(i[rest], z[rest], shape)
        built = np.zeros(shape, bool)
        for b in btree.query(shapely.box(*box), predicate="intersects"):
            gb = bg[b]
            a0, a1, a2, a3 = gb.bounds
            q0, q1 = max(int((Y1 - a3 - 8) / CELL), 0), min(int((Y1 - a1 + 8) / CELL) + 1, nr)
            p0, p1 = max(int((a0 - 8 - X0) / CELL), 0), min(int((a2 + 8 - X0) / CELL) + 1, nc)
            if q1 - q0 < 2 or p1 - p0 < 2:
                continue
            sub = (slice(q0, q1), slice(p0, p1))
            t = here @ Affine.translation(p0, q0)
            hit = lambda geom: rasterize([(geom, 1)], out_shape=(q1 - q0, p1 - p0), transform=t, dtype="uint8").astype(bool) if not geom.is_empty else np.zeros((q1 - q0, p1 - p0), bool)
            built[sub] |= hit(gb.buffer(.8))
            if not (x0 <= cx[b] < x1 and y0 <= cy[b] < y1):
                continue
            inside = hit(gb.buffer(-.4))
            if inside.sum() < MIN_ROOF_CELLS:
                inside = hit(gb)
            round_ = hit(gb.buffer(5)) & ~hit(gb.buffer(.7))
            gr = real[sub][round_ & np.isfinite(real[sub])]
            if gr.size < 12:                                # walled in by its neighbours
                gr = fine[sub][inside]
            street, _ = street_level(gr)
            on = fine[sub][inside]
            if not np.isfinite(on).any() or not np.isfinite(street):    # beyond the elevation model
                stats["buildings_without_roof_points"] += 1
                continue
            middle = float(np.nanmean(on))
            if coarse:
                if since and year[b] >= since:
                    stats["buildings_newer_than_the_grids"] += 1
                    continue
                r = height_of(np.nan_to_num(tall[sub]), inside, hit(gb.buffer(-1.3)))
                said = new["height"][b]
                if np.isfinite(said) and said > 0:          # somebody measured it, and drew its parts finer than the grid
                    if not (r and gb.area >= TRUSTED_AREA and r[1] >= 0.6 and r[0] - said > max(4.0, 0.2 * r[0])):
                        stats["mapped_heights_kept"] += 1
                        continue
                    stats["mapped_heights_far_too_low"] += 1
                if not r:
                    stats["buildings_without_roof_points"] += 1
                    continue
                new["height"][b], new["lidar_share"][b] = round(r[0], 2), r[1]
                new["roof_z"][b], new["street_z"][b] = round(middle + r[0], 2), round(street, 2)
                new["levels"][b] = levels_for(max(middle + r[0] - street, 2) - 1, new["levels"][b])
                new["height_source"][b] = "lidar"
                stats["buildings_measured"] += 1
                continue
            rim = inside & ~hit(gb.buffer(-1.9))
            v = roof[sub]
            if (inside & np.isfinite(v)).sum() < MIN_ROOF_SHARE * inside.sum() and (inside & np.isfinite(other[sub])).sum() > MIN_ROOF_SHARE * inside.sum():
                v = np.fmax(v, other[sub])                  # clouds without a building class
                stats["roof_points_taken_from_other_classes"] += 1
            r = roof_of(v, inside, rim, main_axis(gb))
            new["lidar_share"][b] = r["share"] if r else round(float((inside & np.isfinite(v)).sum() / max(inside.sum(), 1)), 3)
            if not r:
                stats["buildings_without_roof_points"] += 1
                continue
            total = r["top"] - middle
            wall = r["eave"] - street
            if not 1.8 < r["top"] - street < 400 or total < 1.8:
                stats["buildings_without_roof_points"] += 1
                continue
            new["height"][b] = round(total, 2)
            new["roof_height"][b] = round(r["top"] - r["eave"], 2)
            new["roof_shape"][b] = r["shape"]
            new["roof_pitch"][b] = r["pitch"]
            new["roof_z"][b], new["street_z"][b] = round(r["top"], 2), round(street, 2)
            lv = new["levels"][b]
            new["levels"][b] = levels_for(wall, lv)
            new["height_source"][b] = "lidar"
            stats["buildings_measured"] += 1

        # ---- crowns, not on roofs
        if coarse:
            thick = np.nan_to_num(plants) > 2
            woods = thick & (nd.uniform_filter(thick.astype("float32"), int(60 / CELL), mode="nearest") > .7)
            chm = lone_trees(plants, nd.binary_dilation(built, iterations=2), woods)
            # the trees of a wood stay with the canopy map (build step forest), which has them denser than one per crown seen from here
            wy, wx = np.nonzero(woods[::8, ::8])
            wx, wy = ((X0 + (wx * 8 + .5) * CELL - ctr.c) / COVER_CELL).astype(int), ((ctr.f - Y1 + (wy * 8 + .5) * CELL) / COVER_CELL).astype(int)
            ok = (wx >= 0) & (wx < cw) & (wy >= 0) & (wy < chh)
            wooded[wy[ok], wx[ok]] = 1
        else:
            v = np.isin(c, VEGETATION)
            chm = grid_max(i[v], above[v], shape)
            chm[built | ~(chm >= 1.5)] = np.nan
        rr_, cc_, hh, dd = crowns(chm)
        for a_, b_, hx, dx in zip(rr_, cc_, hh, dd):
            px, py = X0 + (b_ + .5) * CELL, Y1 - (a_ + .5) * CELL
            if coarse:                                      # crowns that touch are one patch on a grid
                dx = min(dx, MAX_GRID_CROWN, .9 * hx)
            if x0 <= px < x1 and y0 <= py < y1:
                found.append((float(px), float(py), round(float(hx), 1), round(float(dx), 1)))
        log(f"  E{x0:.0f} N{y0:.0f}: {len(x) / 1e6:.1f} M points, {stats['buildings_measured']} buildings, {len(found)} trees so far")

    if not stats["points"]:
        return {"skipped": "no points in the area"}

    if offsets and abs(off := float(np.average([o for o, _ in offsets], weights=[k for _, k in offsets]))) > MAX_OFFSET:
        raise RuntimeError(f"the points lie {off:.1f} m from the elevation model on average. They must have heights above sea level in the workspace's vertical datum "
                           "(a geoid offset is about 50 m in Spain)")
    # ---- write
    ground = np.where(np.isfinite(ground), ground, NODATA).astype("float32")
    ell = np.where((ground != NODATA) & np.isfinite(lift), ground + lift, NODATA).astype("float32")
    for k, a in (("orthometric", ground), ("ellipsoidal", ell)):
        write_array_cog(a, ws.norm(f"dem_{k}.tif"), tr, crs, nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")
        with rasterio.open(ws.norm(f"dem_{k}.tif"), "r+", IGNORE_COG_LAYOUT_BREAK="YES") as ds:
            ds.update_tags(GROUND="lidar")
    from scipy import ndimage as nd
    cover = nd.binary_closing(np.pad(cover, 3), iterations=2)[3:-3, 3:-3].astype("uint8")
    cover[wooded > 0] = 0
    write_array_cog(cover, ws.norm("lidar_cover.tif"), ctr, crs, compress="DEFLATE", overview_resampling="nearest")

    cols = {k: v for k, v in bc.items() if k not in new}
    cols.update({f"map_{k}": bc[k] for k in BUILDING_COLUMNS if k in bc})
    cols.update(new)
    R.write(db, geometry=shapely.to_wkb(bg), field_data=list(cols.values()), fields=list(cols), layer="osm_buildings", driver="GPKG",
            geometry_type="MultiPolygon", crs=crs, promote_to_multi=True)

    mapped, mcols = [], {}
    src = "osm_trees_map" if "osm_trees_map" in names else "osm_trees"
    if src == "osm_trees_map" and "osm_trees" in names and "source" not in pyogrio.read_info(db, layer="osm_trees")["fields"]:
        src = "osm_trees"                                   # the osm step has read the map again
    if src in names:
        tg, mcols = _table(db, src)
        mapped = [(p.x, p.y, j) for j, p in enumerate(tg)]
        if src == "osm_trees":
            write_layer(db, "osm_trees_map", [shapely.to_wkb(p) for p in tg], mcols, "Point", crs)
    seen_at = lambda px, py: bool(cover[min(max(int((ctr.f - py) / COVER_CELL), 0), chh - 1), min(max(int((px - ctr.c) / COVER_CELL), 0), cw - 1)])
    counted = {j for j, c in enumerate(mcols.get("counted", ())) if c == 1}
    trees = ashore(merge_trees(found, mapped, seen_at, counted), load_sea(ws))
    tell = lambda k, t, empty: mcols[k][t[2]] if t[2] is not None and k in mcols else empty
    write_layer(db, "osm_trees", [shapely.to_wkb(shapely.Point(t[0], t[1])) for t in trees], {
        "osm_id": np.array([tell("osm_id", t, "") or f"lidar{j}" for j, t in enumerate(trees)], dtype=object),
        "leaf_type": np.array([tell("leaf_type", t, "") for t in trees], dtype=object),
        "species": np.array([tell("species", t, "") for t in trees], dtype=object),
        "height": np.array([tell("height", t, np.nan) if t[2] in counted and np.isfinite(tell("height", t, np.nan)) else t[3] if np.isfinite(t[3]) else tell("height", t, np.nan)
                            for t in trees], dtype=float),
        "counted": np.array([float(t[2] in counted) for t in trees]),
        "crown_diameter": np.array([t[4] for t in trees], dtype=float),
        "source": np.array([t[5] for t in trees], dtype=object)}, "Point", crs)

    kinds = {k: sum(t[5] == k for t in trees) for k in sorted({t[5] for t in trees})}
    m = np.concatenate(moved) if moved else np.zeros(1)
    done = new["height_source"] == "lidar"
    hm = np.asarray(bc["height"], float) if "height" in bc else np.full(n, np.nan)
    both = done & np.isfinite(hm)
    report = {**stats, "files": [f.name for f, _ in files], "buildings": n, "trees": kinds, "dem_res_m": cell,
              "roof_shapes": {s: int((new["roof_shape"][done] == s).sum()) for s in sorted(set(new["roof_shape"][done]))},
              "offset_to_old_ground_m": round(float(np.average([o for o, _ in offsets], weights=[k for _, k in offsets])), 2) if offsets else None,
              "ground_change_m": {"median": round(float(np.median(np.abs(m))), 2), "p95": round(float(np.percentile(np.abs(m), 95)), 2), "max": round(float(np.abs(m).max()), 2)},
              "height_change_m": {"buildings": int(both.sum()), "median": round(float(np.median(np.abs(new["height"] - hm)[both])), 2),
                                  "p90": round(float(np.percentile(np.abs(new["height"] - hm)[both], 90)), 2)} if both.any() else None,
              "against_mapped_floors_m": _against(new["height"], bc.get("levels"), done),
              "covered_km2": round(float(cover.sum()) * COVER_CELL ** 2 / 1e6, 3)}
    p = current()
    credit = (p.lidar_credit if p else "") or ""
    if credit and credit not in ws.manifest.setdefault("attribution", []):
        ws.manifest["attribution"].append(credit)
    log(f"  {report['buildings_measured']} of {n} buildings measured; trees {kinds}; ground moved {report['ground_change_m']}")
    return report


def off_the_road(points, road, solid, gap=0.6):
    """trunks that stand on a roadway go to its nearest edge, unless a building or another trunk is there
    -> the points, None for a tree that found no room; how many moved"""
    shapely.prepare(road)
    out, moved = list(points), 0
    on = np.nonzero(shapely.contains_xy(road, shapely.get_x(points), shapely.get_y(points)))[0]
    if not len(on):
        return out, 0
    taken = shapely.STRtree(points)
    stays = np.ones(len(points), bool)
    stays[on] = False
    walls = shapely.STRtree(solid)
    fresh = []
    edges = shapely.STRtree(shapely.get_parts(shapely.segmentize(shapely.boundary(road), 50)))
    for i in on:
        p = points[i]
        e = edges.geometries[edges.nearest(p)]
        q = e.interpolate(e.project(p))
        far = p.distance(q)
        q = shapely.Point(q.x + (q.x - p.x) / max(far, .01) * gap, q.y + (q.y - p.y) / max(far, .01) * gap)
        near = taken.query(q, predicate="dwithin", distance=1.5)
        if far > 6 or shapely.contains_xy(road, q.x, q.y) or len(walls.query(q, predicate="dwithin", distance=.3)) or stays[near].any() or any(q.distance(f) < 1.5 for f in fresh):
            out[i] = None
            continue
        out[i] = q
        fresh.append(q)
        moved += 1
    return out, moved


def _trees_beside(ws, g, cols, log):
    db = ws.db_path
    names = {l[0] for l in pyogrio.list_layers(db)}
    if "osm_trees" not in names or not len(g):
        return {}
    tg, tc = _table(db, "osm_trees")
    if "crown_diameter" not in tc or not len(tg):
        return {}
    flat = np.array([not (b and b == b) and not (t and t == t) for b, t in zip(cols["bridge"], cols.get("tunnel", [None] * len(g)))], bool)
    road = shapely.union_all(shapely.buffer(g[flat], np.asarray(cols["width"], float)[flat] / 2))
    solid = _table(db, "osm_buildings")[0] if "osm_buildings" in names else np.empty(0, object)
    new, moved = off_the_road(tg, road, solid)
    keep = np.array([p is not None for p in new], bool)
    if moved or not keep.all():
        write_layer(db, "osm_trees", [shapely.to_wkb(p) for p in new if p is not None], {k: v[keep] for k, v in tc.items()}, "Point", ws.crs)
    log(f"  {moved} trunks moved from the roadway to its edge, {int((~keep).sum())} trees without room left out")
    return {"trunks_moved_off_the_road": moved, "trees_without_room": int((~keep).sum())}


def run_streets(ws, log) -> dict:
    """the height of the decks of the curated road bridges, from the points on them (class 17), or from grids of the ground where those
    run over the bridge; and no trunk on a roadway"""
    files, grids = sources(ws), Grids(ws)
    db = ws.db_path
    if not (files or grids.files["ground"]) or "road_segments" not in {l[0] for l in pyogrio.list_layers(db)}:
        log("  no measurements or no curated streets: skipped")
        return {"skipped": "nothing to do"}
    g, cols = _table(db, "road_segments")
    from .roadnet import ground_of
    ground = ground_of(ws)
    cloud = Cloud(files)
    idx = [i for i in range(len(g)) if cols["bridge"][i] and cols["bridge"][i] == cols["bridge"][i]]
    out = {"bridges": len(idx), "measured": 0, "changes_m": []}
    lift0, lift1 = np.array(cols["lift0"], float), np.array(cols["lift1"], float)
    for i in idx:
        L = g[i]
        half = float(cols["width"][i]) / 2
        near = L.buffer(half, cap_style="flat")
        box = L.buffer(half + 2).bounds
        if cloud.touches(box):
            x, y, z, c = cloud.read(box)
            k = np.isin(c, BRIDGE)
        else:
            box = (math.floor(box[0]), math.floor(box[1]), math.ceil(box[2]), math.ceil(box[3]))
            top = grids.read("ground", box, 1.0, Resampling.bilinear)
            r_, c_ = np.nonzero(np.isfinite(top))
            x, y, z = box[0] + c_ + .5, box[3] - r_ - .5, top[r_, c_].astype(float)
            k = z - ground(np.c_[x, y]) > 1.5
        k[k] = shapely.contains_xy(near, x[k], y[k])
        if k.sum() < 25:
            continue
        s = shapely.line_locate_point(L, shapely.points(x[k], y[k]))
        # a straight deck through the points: twice, the second time without cars and lamps
        a = np.polyfit(s, z[k], 1)
        res = z[k] - np.polyval(a, s)
        ok = np.abs(res - np.median(res)) < .35
        if ok.sum() >= 20 and np.ptp(s[ok]) > .5 * L.length:
            a = np.polyfit(s[ok], z[k][ok], 1)
        elif np.ptp(s) < .5 * L.length:
            continue
        ends = np.polyval(a, [0, L.length])
        q = shapely.get_coordinates(L)
        gz = ground(q[[0, -1]])
        # (the tiler lays the road 0.3 m above this: so does the ground it meets at both ends)
        new = ends - gz
        out["changes_m"].append([round(float(new[0] - lift0[i]), 2), round(float(new[1] - lift1[i]), 2)])
        lift0[i], lift1[i] = new
        out["measured"] += 1
    if out["measured"]:
        cols["lift0"], cols["lift1"] = lift0, lift1
        write_layer(db, "road_segments", [shapely.to_wkb(p) for p in g], cols, "LineString", ws.crs)
    log(f"  {out['measured']} of {out['bridges']} bridges measured")
    out.update(_trees_beside(ws, g, cols, log))
    return out
