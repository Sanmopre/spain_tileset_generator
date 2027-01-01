"""Looks for false objects in a finished tileset: what floats, lies under the ground, overlaps, stands in water, or is higher or lower
than what was measured. It reads the query layer (contract/query.md), so it sees what a client draws, whatever layer it comes from; what
things should be comes from the workspace: the elevation model, the lidar, the database.

  python tools/check_objects.py --ws ws/x --out out/x [--print 20]

It writes <out>/report/objects.geojson (one point for every finding, and the counts) and <out>/report/objects.md, the same to read. Nothing
is changed and nothing fails: the list says where to look first. tools/pipeline.py runs it as its last step, and the atlas shows it.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import struct
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import pyogrio
import pyproj
import rasterio
import shapely
from rasterio.features import rasterize
from rasterio.transform import Affine
from scipy import ndimage
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components

KINDS = {
    "floats": "Hangs in the air", "buried": "Under the ground", "in_water": "Building in water", "ship_on_land": "Ship on dry land",
    "overlaps": "Two buildings in one place", "on_road": "Building on a street", "tree_in_building": "Tree in a building",
    "too_high": "Higher than measured", "too_low": "Lower than measured", "missing": "Measured, but not there", "not_measured": "Not there when it was measured",
}
CELL = 1.0              # metres of the grids of a tile
GAP = 0.6               # a thing that ends this far over the ground, and touches nothing that stands on it, floats
CRUMB = 0.5             # smaller than this is no thing
TOUCH = 0.35            # things this near to each other hold on to each other
SUNK = 0.5
IN_WATER, ON_ROAD, OVERLAP = 0.5, 0.35, 0.25      # shares of a building
LEAST = 15.0            # m2 of an overlap that counts
OFF, OFF_SHARE = 4.0, 0.3        # metres, and share of the height, between a building and its measured height
MISSING_HEIGHT, MISSING_AREA = 6.0, 120.0
EDGE = 40.0             # metres at the edge of the area where buildings are left out because their middle is outside
GROUND, WATER, BUILDING, OBJECT = 0, 1, 2, 3
NO_NAME = 65535


def read_tile(path: Path) -> dict:
    """A tile of the query layer: triangles in metres east, north, up of its frame."""
    raw = path.read_bytes()
    if raw[:4] != b"IRQ1":
        raise ValueError(f"{path}: no tile of a query layer")
    d = zlib.decompress(raw[8:])
    version, nv, nt, nn, nf, nm, names, side, wide, _ = struct.unpack_from("<10I", d, 0)
    if version != 1:
        raise ValueError(f"{path}: version {version} of the query layer is not known here")
    at = 40

    def block(dtype, count):
        nonlocal at
        at = (at + 7) // 8 * 8
        a = np.frombuffer(d, dtype, count, at)
        at += a.nbytes
        return a
    origin, box = block("<f8", 3), block("<f4", 6)
    v = block("<u2", 3 * nv).reshape(-1, 3)
    idx = block("<u4" if wide == 4 else "<u2", 3 * nt).reshape(-1, 3).astype(np.int64)
    surface, obj = block("u1", nt), block("<u2", nt)
    block("u1", 16 * nn)
    plants = block([("x", "<f4"), ("y", "<f4"), ("foot", "<f4"), ("low", "<f4"), ("top", "<f4"), ("r", "<f4"), ("trunk", "<f4"), ("shape", "<u4")], nf)
    block("u1", 16 * nm)
    block("u1", side * side)
    at = (at + 7) // 8 * 8
    text = d[at:].split(b"\0")[:names]
    return {"origin": origin, "v": box[:3] + v * box[3:].astype(float), "idx": idx, "surface": surface, "object": obj, "plants": plants, "names": [t.decode("utf-8") for t in text]}


class Frame:
    """From the metres of a tile to the metres of the workspace: the same plane, moved and turned a little."""
    def __init__(self, origin, crs):
        lon, lat, self.h = origin
        geod, to = pyproj.Geod(ellps="WGS84"), pyproj.Transformer.from_crs(4326, crs, always_xy=True)
        east, north = geod.fwd(lon, lat, 90, 100)[:2], geod.fwd(lon, lat, 0, 100)[:2]
        x, y = to.transform([lon, east[0], north[0]], [lat, east[1], north[1]])
        self.o = np.array([x[0], y[0]])
        self.m = np.array([[x[1] - x[0], x[2] - x[0]], [y[1] - y[0], y[2] - y[0]]]) / 100

    def world(self, p):
        r2 = (p[:, 0] ** 2 + p[:, 1] ** 2) / (2 * 6371000.0)      # the plane of the tile leaves the round earth
        return np.column_stack([p[:, :2] @ self.m.T + self.o, p[:, 2] + self.h + r2])


class Ground:
    """A raster of the workspace, read where it is asked for."""
    def __init__(self, path: Path):
        with rasterio.open(path) as ds:
            self.t, self.a, self.no = ds.transform, ds.read(1), ds.nodata

    def at(self, x, y):
        c, r = (np.asarray(x) - self.t.c) / self.t.a - .5, (np.asarray(y) - self.t.f) / self.t.e - .5
        h, w = self.a.shape
        c0, r0 = np.clip(np.floor(c).astype(int), 0, w - 2), np.clip(np.floor(r).astype(int), 0, h - 2)
        fc, fr = np.clip(c - c0, 0, 1), np.clip(r - r0, 0, 1)
        q = [self.a[r0 + i, c0 + j].astype(float) for i in (0, 1) for j in (0, 1)]
        out = (q[0] * (1 - fc) + q[1] * fc) * (1 - fr) + (q[2] * (1 - fc) + q[3] * fc) * fr
        bad = (c < -1) | (r < -1) | (c > w) | (r > h)
        for z in q:
            bad |= z == self.no
        return np.where(bad, np.nan, out)


def pieces(p, idx, extra) -> tuple[np.ndarray, int]:
    """which connected piece every triangle belongs to: those that share a corner, of the same object"""
    key = np.column_stack([np.round(p / 0.04).astype(np.int64)[idx.ravel()], np.repeat(extra, 3)])
    _, node = np.unique(key, axis=0, return_inverse=True)
    node = node.reshape(-1, 3)
    n = int(node.max()) + 1
    links = coo_matrix((np.ones(2 * len(node), np.int8), (np.concatenate([node[:, 0], node[:, 0]]), np.concatenate([node[:, 1], node[:, 2]]))), shape=(n, n))
    _, label = connected_components(links, directed=False)
    _, label = np.unique(label[node[:, 0]], return_inverse=True)
    return label, int(label.max()) + 1


def drawn(tri, value, order, shape, t, fill):
    """a grid with the value of the last triangle, in this order, over every cell"""
    polys = shapely.polygons(tri[order][:, [0, 1, 2, 0], :2])
    ok = shapely.area(polys) > 0.02
    if not ok.any():
        return np.full(shape, fill, "float64")
    return rasterize(zip(polys[ok], value[order][ok]), out_shape=shape, transform=t, fill=fill, dtype="float64")


def measured_grid(lidar, cloud, grids, box, shape):
    """height over the ground of what is built, as measured, on the grid of a tile; NaN where nothing was measured"""
    if cloud is not None and cloud.touches(box):
        x, y, z, c = cloud.read(box)
        if len(x):
            i = lidar.grid_index(x, y, box[0], box[3], CELL, shape[1], shape[0])
            g, b = np.isin(c, lidar.GROUND), np.isin(c, lidar.BUILDING)
            ground = lidar.fill(lidar.grid_mean(i[g], z[g], shape), 60)
            top = lidar.grid_max(i[b], z[b], shape)
            seen = np.zeros(shape[0] * shape[1], bool)
            seen[i] = True
            return np.where(np.isfinite(top), top - ground, np.where(seen.reshape(shape), 0.0, np.nan))
    if grids.files["buildings"] and grids.touches(box):
        v = grids.read("buildings", box, CELL)
        return np.where(np.isfinite(v), np.maximum(v, 0), np.nan)
    return np.full(shape, np.nan)


def rows(db, layers, name, columns, box=None):
    if name not in layers:
        return np.empty(0, object), {}
    fields = [c for c in columns if c in pyogrio.read_info(db, layer=name)["fields"]]
    meta, _, wkb, data = pyogrio.raw.read(db, layer=name, columns=fields, bbox=box)
    return shapely.from_wkb(wkb), {f: data[i] for i, f in enumerate(meta["fields"])}


def whole(v, digits=1):
    return None if v is None or not math.isfinite(v) else round(float(v), digits)


class Check:
    def __init__(self, ws: Path, out: Path):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "fetch-core" / "src"))
        from fetch_core.build import lidar
        from fetch_core.workspace import Workspace
        self.lidar, self.out = lidar, out
        self.ws = Workspace(ws)
        self.index = json.loads((out / "query" / "index.json").read_text(encoding="utf-8"))
        self.cls = np.array([s["class"] for s in self.index["surfaces"]] + [255], int)
        self.paved = np.array([s["class"] == GROUND and s["material"] != "terrain" for s in self.index["surfaces"]] + [False])
        self.ground = Ground(ws / "norm" / "dem_ellipsoidal.tif")
        self.grids = lidar.Grids(self.ws)
        files = lidar.sources(self.ws)
        self.cloud = lidar.Cloud(files) if files else None
        self.db = self.ws.db_path
        self.layers = {r[0] for r in pyogrio.list_layers(self.db)} if self.db.exists() else set()
        self.back = pyproj.Transformer.from_crs(self.ws.crs, 4326, always_xy=True)
        self.found, self.parts, self.covered, self.seen = [], [], [], {"buildings": 0, "objects": 0, "trees": 0, "buildings_measured": 0}
        geoms, c = rows(self.db, self.layers, "osm_buildings", ["osm_id", "cadastre_ref", "name", "building", "cadastre_year", "part_of"])
        self.known = {}
        for i in range(len(geoms)):
            what = {k: c[k][i] for k in c if c[k][i] not in (None, "") and c[k][i] == c[k][i]}
            for k in ("osm_id", "cadastre_ref"):
                if what.get(k):
                    self.known.setdefault(str(what[k]), what)

    def add(self, kind, x, y, text, weight, **more):
        lon, lat = self.back.transform(x, y)
        self.found.append({"kind": kind, "text": text, "weight": round(float(weight), 2), "lon": round(lon, 6), "lat": round(lat, 6), **{k: v for k, v in more.items() if v not in (None, "")}})

    def label(self, ref) -> dict:
        b = self.known.get(ref, {})
        return {"ref": ref, "name": b.get("name"), "building": b.get("building")}

    def tile(self, row):
        """the findings inside one tile, and the pieces that may float (those need their neighbours)"""
        x, y = row[0], row[1]
        q = read_tile(self.out / "query" / str(self.index["level"]) / str(x) / f"{y}.bin")
        frame = Frame(q["origin"], self.ws.crs)
        p = frame.world(q["v"]) if len(q["v"]) else np.empty((0, 3))
        kind = self.cls[q["surface"]] if len(q["surface"]) else np.empty(0, int)
        plants = q["plants"]
        foot = frame.world(np.column_stack([plants["x"], plants["y"], plants["foot"]]).astype(float)) if len(plants) else np.empty((0, 3))
        solid = np.isin(kind, (BUILDING, OBJECT))
        every = np.concatenate([p[:, :2], foot[:, :2]]) if len(p) or len(foot) else np.empty((0, 2))
        if not len(every) or not solid.any():
            return [], [], (0, 0, len(foot), 0)
        # the grid of the tile
        lo, hi = np.floor(every.min(0)), np.ceil(every.max(0))
        shape = (int((hi[1] - lo[1]) / CELL) + 1, int((hi[0] - lo[0]) / CELL) + 1)
        box = (lo[0], lo[1], lo[0] + shape[1] * CELL, lo[1] + shape[0] * CELL)
        t = Affine(CELL, 0, box[0], 0, -CELL, box[3])
        gx, gy = np.meshgrid(box[0] + (np.arange(shape[1]) + .5) * CELL, box[3] - (np.arange(shape[0]) + .5) * CELL)
        ground = self.ground.at(gx, gy)
        found = []
        add = lambda *a, **k: found.append((a, k))

        # ---- pieces: how far over the ground each begins and ends
        both = solid | ((kind == GROUND) & self.paved[q["surface"]])           # the road on a bridge holds its railings
        idx, its = q["idx"][both], kind[both]
        obj = np.where(its == BUILDING, q["object"][both].astype(np.int64), 100000 + its)
        label, n = pieces(p, idx, obj)
        c = p[idx.ravel()]
        over = c[:, 2] - self.ground.at(c[:, 0], c[:, 1])
        own = np.repeat(label, 3)
        parts = []
        low, top = np.full(n, np.inf), np.full(n, -np.inf)
        np.fmin.at(low, own, over)
        np.fmax.at(top, own, over)
        b0, b1 = np.full((n, 3), np.inf), np.full((n, 3), -np.inf)
        np.minimum.at(b0, own, c)
        np.maximum.at(b1, own, c)
        first = np.zeros(n, int)
        first[label[::-1]] = np.arange(len(label))[::-1]
        for i in range(n):
            ref = q["names"][obj[first[i]]] if obj[first[i]] < len(q["names"]) else ""
            parts.append((b0[i], b1[i], low[i], top[i], ref, int(its[first[i]]), self.index["surfaces"][int(q["surface"][both][first[i]])]["material"]))

        # ---- buildings on the grid
        counts = [0, int(len(np.unique(label[its == OBJECT]))), len(foot), 0]
        idx, obj = q["idx"][solid], q["object"][solid].astype(np.int64)
        houses, measured = (kind[solid] == BUILDING) & (obj != NO_NAME), None
        if houses.any():
            tri, who = p[idx[houses]], obj[houses]
            highest = tri[:, :, 2].max(1)
            up = np.argsort(highest, kind="stable")
            roof = drawn(tri, highest, up, shape, t, np.nan)
            by = np.argsort(who, kind="stable")
            last, one = drawn(tri, who.astype(float), by, shape, t, -1), drawn(tri, who.astype(float), by[::-1], shape, t, -1)
            topmost = drawn(tri, who.astype(float), up, shape, t, -1).astype(int)
            refs = np.unique(who)
            counts[0] = len(refs)
            part = ndimage.find_objects(topmost + 1)            # the piece of the grid where each building is seen
            seen_at = [(int(r), part[r]) for r in refs if r < len(part) and part[r] is not None]
            n_last, n_one, n_both = (np.bincount(g[g >= 0].astype(int), minlength=int(refs[-1]) + 1) for g in (last, one, np.where(last == one, last, -1)))
            area = {int(r): float(n_last[r] + n_one[r] - n_both[r]) for r in refs}
            centre = dict(zip(refs.tolist(), np.column_stack([np.bincount(np.searchsorted(refs, who), tri[:, :, k].mean(1)) for k in (0, 1)]) / np.bincount(np.searchsorted(refs, who))[:, None]))
            names = {int(r): q["names"][r] for r in refs}

            twice = last != one
            for (a, b), k in zip(*np.unique(np.column_stack([last[twice], one[twice]]).astype(int), axis=0, return_counts=True)) if twice.any() else ():
                small = min(area[int(a)], area[int(b)])
                group = [self.known.get(names[int(v)], {}).get(k) or names[int(v)] for k in ("cadastre_ref", "part_of") for v in (a, b)]
                if k >= LEAST and k > OVERLAP * small and group[0] != group[1] and group[2] != group[3]:
                    who_ = self.label(names[int(a)])
                    add("overlaps", *centre[int(a if area[int(a)] <= area[int(b)] else b)], f"{names[int(a)]} and {names[int(b)]} share {k} m²", k, **who_, other=names[int(b)], area_m2=int(k))

            # water that lies over the ground there
            wet = kind == WATER
            if wet.any():
                wt = p[q["idx"][wet]]
                level = drawn(wt, wt[:, :, 2].mean(1), np.arange(len(wt)), shape, t, np.nan)
                water = np.isfinite(level) & (level > ground - 0.3)
                for r, s in seen_at:
                    at = topmost[s] == r
                    if at.sum() >= 8 and (share := water[s][at].mean()) > IN_WATER:
                        add("in_water", *centre[int(r)], f"{share:.0%} of it stands in water", at.sum() * share, **self.label(names[int(r)]), area_m2=int(at.sum()))

            road = self.roads(box, shape, t)
            if road is not None:
                for r, s in seen_at:
                    at = topmost[s] == r
                    k = int((road[s] & at).sum())
                    if k >= LEAST and k > ON_ROAD * at.sum() and self.known.get(names[int(r)], {}).get("building") not in ("roof", "carport", "bridge", "train_station"):
                        add("on_road", *centre[int(r)], f"{k} of its {int(at.sum())} m² lie on a street", k, **self.label(names[int(r)]), area_m2=int(at.sum()))

            inside = np.zeros(len(foot), bool)
            if len(foot):
                i, j = ((foot[:, 0] - box[0]) / CELL).astype(int), ((box[3] - foot[:, 1]) / CELL).astype(int)
                solid_ = ndimage.binary_erosion(topmost >= 0, iterations=1)
                inside = solid_[np.clip(j, 0, shape[0] - 1), np.clip(i, 0, shape[1] - 1)] & (plants["trunk"] > 0)
                for k in np.nonzero(inside)[0]:
                    r = topmost[min(j[k], shape[0] - 1), min(i[k], shape[1] - 1)]
                    if foot[k, 2] < roof[min(j[k], shape[0] - 1), min(i[k], shape[1] - 1)] - 1.5:     # (on a roof garden it may stand)
                        add("tree_in_building", *foot[k, :2], f"a tree of {plants['top'][k] - plants['foot'][k]:.0f} m grows through it", 1, **(self.label(names[int(r)]) if r >= 0 else {}))

            # against the measured heights
            real = measured_grid(self.lidar, self.cloud, self.grids, box, shape)
            if np.isfinite(real).any():
                edge = ndimage.binary_erosion(topmost >= 0, iterations=1)
                good = edge & np.isfinite(real) & np.isfinite(ground)
                for r, s in seen_at:
                    at = (topmost[s] == r) & good[s]
                    if at.sum() < 12:
                        continue
                    counts[3] += 1
                    ours, seen = float(np.median(roof[s][at] - ground[s][at])), float(np.percentile(real[s][at], 60))
                    if abs(ours - seen) <= max(OFF, OFF_SHARE * max(ours, seen)):
                        continue
                    new = float(self.known.get(names[int(r)], {}).get("cadastre_year") or 0) >= 2010
                    kind_ = "not_measured" if seen < 2 else "too_high" if ours > seen else "too_low"
                    text = f"{ours:.0f} m high, measured {seen:.0f} m" if seen >= 2 else f"{ours:.0f} m high; nothing stood there when the area was measured" + (", and it is newer" if new else "")
                    if kind_ == "not_measured" and (at.sum() < 30 or self.known.get(names[int(r)], {}).get("building") in ("roof", "carport")):
                        continue
                    add(kind_, *centre[int(r)], text, abs(ours - seen) * math.sqrt(at.sum()), **self.label(names[int(r)]), height_m=whole(ours), measured_m=whole(seen), area_m2=int(at.sum()))
                high = np.where(np.nan_to_num(real) > MISSING_HEIGHT, np.minimum(np.nan_to_num(real), 255), 0).astype(np.uint8)
                if len(foot):                   # some surveys count thick crowns as roofs
                    crowns = shapely.points(foot[:, :2]).tolist()
                    high[rasterize([(g.buffer(max(float(r), 2.0) + 2, quad_segs=2), 1) for g, r in zip(crowns, plants["r"])], out_shape=shape, transform=t, dtype="uint8") > 0] = 0
                measured = zlib.compress(high.tobytes(), 1)
        things = drawn(p[q["idx"][solid]], np.ones(int(solid.sum())), np.arange(int(solid.sum())), shape, t, 0) > 0
        self.covered.append((box, shape, np.packbits(things), measured))
        return found, parts, tuple(counts)

    def roads(self, box, shape, t):
        geoms, c = rows(self.db, self.layers, "road_segments", ["width", "tunnel", "bridge"], box)
        on = [g.buffer(max(float(w or 0) / 2 - 0.5, 1.0), cap_style="flat") for g, w, u, b in zip(geoms, c.get("width", ()), c.get("tunnel", ()), c.get("bridge", ())) if not u and not b]
        return rasterize([(g, 1) for g in on if not g.is_empty], out_shape=shape, transform=t, dtype="uint8").astype(bool) if on else None

    def missing(self):
        """What was measured and nothing stands there. A building is in the tile of its middle and reaches over the next one, so this looks at all of them together."""
        boxes = shapely.STRtree([shapely.box(*c[0]) for c in self.covered])
        area = shapely.union_all([shapely.geometry.shape(f["geometry"]) for f in json.loads(self.ws.p("aoi.geojson").read_text(encoding="utf-8"))["features"]])
        shapely.prepare(area := shapely.transform(area, lambda a: np.column_stack(self.back.transform(a[:, 0], a[:, 1], direction="INVERSE"))).buffer(-EDGE))

        def part(box, shape, other, other_shape):
            """the pieces of two grids that cover the same ground"""
            dx, dy = round((other[0] - box[0]) / CELL), round((box[3] - other[3]) / CELL)
            r0, r1, c0, c1 = max(dy, 0), min(dy + other_shape[0], shape[0]), max(dx, 0), min(dx + other_shape[1], shape[1])
            return np.s_[r0:r1, c0:c1], np.s_[r0 - dy:r1 - dy, c0 - dx:c1 - dx]
        for n, (box, shape, _, measured) in enumerate(self.covered):
            if not measured:
                continue
            high = np.frombuffer(zlib.decompress(measured), np.uint8).reshape(shape)
            things, done = np.zeros(shape, bool), np.zeros(shape, bool)
            for k in boxes.query(shapely.box(*box)):
                other, other_shape, bits, its = self.covered[k]
                here, there = part(box, shape, other, other_shape)
                things[here] |= np.unpackbits(bits, count=other_shape[0] * other_shape[1]).reshape(other_shape)[there].astype(bool)
                if k < n and its:
                    done[here] = True
            bare = (high > 0) & ~done & ~ndimage.binary_dilation(things, iterations=3)
            blobs, _ = ndimage.label(ndimage.binary_opening(bare, iterations=3))
            for i, s in enumerate(ndimage.find_objects(blobs), 1):
                at = blobs[s] == i
                if at.sum() >= MISSING_AREA:
                    d = ndimage.distance_transform_edt(np.pad(at, 1))[1:-1, 1:-1]          # where it is widest: its middle may lie in a yard
                    y, x = np.unravel_index(d.argmax(), d.shape)
                    x, y = box[0] + (s[1].start + x + .5) * CELL, box[3] - (s[0].start + y + .5) * CELL
                    if not area.contains(shapely.Point(x, y)):
                        continue
                    top = float(np.median(high[s][at]))
                    self.add("missing", x, y, f"something of {top:.0f} m and {int(at.sum())} m² was measured here", at.sum(),
                             measured_m=whole(top), area_m2=int(at.sum()))

    def floating(self):
        """pieces that no chain of others that touch each other ties to the ground"""
        if not self.parts:
            return
        b0, b1 = np.array([p[0] for p in self.parts]), np.array([p[1] for p in self.parts])
        low, top = np.array([p[2] for p in self.parts]), np.array([p[3] for p in self.parts])
        flat = shapely.box(b0[:, 0] - TOUCH / 2, b0[:, 1] - TOUCH / 2, b1[:, 0] + TOUCH / 2, b1[:, 1] + TOUCH / 2)
        free = np.nonzero((low > GAP) & np.isfinite(low))[0]         # only those need somebody to hold them
        if len(free):
            a, b = shapely.STRtree(flat).query(flat[free], predicate="intersects")
            a = free[a]
            ok = (a != b) & (b0[a, 2] <= b1[b, 2] + TOUCH) & (b1[a, 2] >= b0[b, 2] - TOUCH)
            n = len(flat)
            _, group = connected_components(coo_matrix((np.ones(int(ok.sum()), np.int8), (a[ok], b[ok])), shape=(n, n)), directed=False)
            least = np.full(n, np.inf)
            np.minimum.at(least, group, np.where(np.isfinite(low), low, -np.inf))
            air = {}
            for i in free:
                if least[group[i]] > GAP:
                    air.setdefault(group[i], []).append(i)
            for members in air.values():
                members = [i for i in members if self.parts[i][5] != GROUND]
                if not members:
                    continue
                if (b1[members].max(0) - b0[members].min(0)).max() < CRUMB:       # what simplifying left of a lamp or a wire
                    continue
                i = max(members, key=lambda k: np.prod(b1[k] - b0[k] + 0.1))
                size = b1[members].max(0) - b0[members].min(0)
                self.add("floats", *((b0[i] + b1[i]) / 2)[:2], f"a thing of {self.parts[i][6].replace('_', ' ')}, {size[0]:.1f} x {size[1]:.1f} x {size[2]:.1f} m begins {low[members].min():.1f} m over the ground", low[members].min() * math.sqrt(1 + np.prod(size[:2])),
                         **(self.label(self.parts[i][4]) if self.parts[i][4] else {}), height_m=whole(low[members].min()))
        # a building is under the ground when all of its pieces are
        under = {}
        for p in self.parts:
            if p[5] == BUILDING and p[4]:
                was = under.get(p[4])
                under[p[4]] = (max(p[3], was[0]) if was else p[3], (p[0] + p[1]) / 2)
        for ref, (t, c) in under.items():
            if t < -SUNK:
                self.add("buried", *c[:2], f"its top is {-t:.1f} m under the ground", -t, **self.label(ref))

    def ships(self):
        """ships that the map of water knows nothing of"""
        geoms, c = rows(self.db, self.layers, "ships", ["kind", "length"])
        if not len(geoms):
            return
        tree = []
        for name in ("water_bodies", "osm_land", "sea"):
            g, k = rows(self.db, self.layers, name, ["grp", "tag"])
            tree += [x for i, x in enumerate(g) if x is not None and (name != "osm_land" or k.get("grp", [""] * len(g))[i] == "water")]
        land = Ground(self.ws.p("norm", "dem_orthometric.tif"))
        water = shapely.STRtree(tree) if tree else None
        for i, g in enumerate(geoms):
            x, y = g.centroid.x, g.centroid.y
            if float(land.at([x], [y])[0]) < 0.3:       # the sea
                continue
            wet = shapely.union_all([tree[k] for k in water.query(g, predicate="intersects")]).intersection(g).area / g.area if water is not None and g.area else 0
            if wet < 0.5:
                self.add("ship_on_land", x, y, f"a ship of {float(c['length'][i]) if 'length' in c else math.sqrt(g.area):.0f} m, {wet:.0%} of it over water", g.area, ref=f"ship {i}")

    def run(self, threads: int) -> dict:
        tiles = self.index["tiles"]
        with ThreadPoolExecutor(threads if self.cloud is None else 1) as pool:
            for found, parts, n in pool.map(self.tile, tiles):
                for a, k in found:
                    self.add(*a, **k)
                self.parts += parts
                for key, v in zip(self.seen, n):
                    self.seen[key] += v
        self.missing()
        self.floating()
        self.ships()
        self.found.sort(key=lambda f: (list(KINDS).index(f["kind"]), -f["weight"]))
        return {"type": "FeatureCollection", "about": "False objects of this tileset (tools/check_objects.py)", "looked_at": self.seen,
                "counts": {k: n for k in KINDS if (n := sum(f["kind"] == k for f in self.found))},
                "features": [{"type": "Feature", "geometry": {"type": "Point", "coordinates": [f["lon"], f["lat"]]}, "properties": {k: v for k, v in f.items() if k not in ("lon", "lat")}} for f in self.found]}


def readable(doc: dict, name: str, most=25) -> str:
    s = doc["looked_at"]
    out = [f"# False objects in {name}", "", f"Looked at {s['buildings']} buildings ({s['buildings_measured']} of them measured by lidar), {s['objects']} other objects and {s['trees']} trees.", ""]
    if not doc["counts"]:
        return "\n".join([*out, "Nothing found.", ""])
    out += ["| | |", "|---|---|", *(f"| {KINDS[k]} | {n} |" for k, n in doc["counts"].items()), ""]
    for k, n in doc["counts"].items():
        out += [f"## {KINDS[k]}", "", "| Where | What | |", "|---|---|---|"]
        for f in [f for f in doc["features"] if f["properties"]["kind"] == k][:most]:
            lon, lat = f["geometry"]["coordinates"]
            p = f["properties"]
            title = " ".join(str(v).replace("|", "/") for v in (p.get("name"), p.get("building") if p.get("building") != "yes" else None, p.get("ref")) if v)
            out.append(f"| [{lat:.5f}, {lon:.5f}](https://www.openstreetmap.org/?mlat={lat:.5f}&mlon={lon:.5f}#map=19/{lat:.5f}/{lon:.5f}) | {title} | {p['text']} |")
        out += ([f"\n{n - most} more in objects.geojson."] if n > most else []) + [""]
    return "\n".join(out)


def main(argv=None) -> int:
    a = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    a.add_argument("--ws", required=True, type=Path)
    a.add_argument("--out", required=True, type=Path, help="the tileset")
    a.add_argument("--threads", type=int, default=min(4, os.cpu_count() or 1))
    o = a.parse_args(argv)
    if not (o.out / "query" / "index.json").exists():
        print("no query layer in the tileset: nothing to look at")
        return 0
    start = time.time()
    doc = Check(o.ws, o.out).run(o.threads)
    folder = o.out / "report"
    folder.mkdir(exist_ok=True)
    (folder / "objects.geojson").write_text(json.dumps(doc, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    (folder / "objects.md").write_text(readable(doc, o.out.name), encoding="utf-8")
    said = ", ".join(f"{KINDS[k].lower()} {n}" for k, n in doc["counts"].items()) or "nothing false"
    print(f"objects: {doc['looked_at']['buildings']} buildings and {doc['looked_at']['objects']} other things looked at; {said}; {time.time() - start:.1f}s")
    print(f"objects: {folder / 'objects.md'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
