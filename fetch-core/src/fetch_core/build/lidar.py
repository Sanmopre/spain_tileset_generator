"""Airborne lidar -> what the map does not measure: ground, building heights and roofs, trees, bridge decks.

Reads classified point clouds (LAS / LAZ, ASPRS classes 2 ground, 3-5 vegetation, 6 building, 17 bridge deck) in the CRS of the
workspace, with heights above sea level, from <ws>/raw/lidar, from the folder FETCH_LIDAR_DIR, or from the provider's own folder
(lidar_dir). Without files the steps do nothing, so everything stays as the map has it.

Step "lidar" (after the buildings, before anything that stands on the ground):
  norm/dem_*.tif     the ground at 1 m where there are points, the old model elsewhere and under a soft edge (norm/dem_*_map.tif keep it)
  osm_buildings      height, roof_height, roof_shape, and levels where the mapped ones do not fit; the values of the map stay in map_*
  osm_trees          one point per crown, with height and crown_diameter; mapped trees lend their species (osm_trees_map keeps them)
  norm/lidar_cover.tif   1 where the points saw the ground or what stands on it (8 m cells): there the tree list is complete
Step "lidar_bridges" (after the streets): the decks of the curated road bridges (lift0, lift1 of road_segments).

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
from rasterio.features import rasterize
from rasterio.fill import fillnodata
from rasterio.transform import Affine
from rasterio.warp import Resampling, reproject

from ..provider import current
from .osm import write_layer
from .rasters import workspace_grid, write_array_cog

NODATA = -9999.0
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
MAX_OFFSET = 1.5           # metres between the two grounds (median) that are still the same height system
FLOOR, GROUND_FLOOR = 3.0, 3.7
MIN_ROOF_CELLS, MIN_ROOF_SHARE = 12, 0.35
TREE_MIN, TREE_MAX = 3.0, 45.0
MATCH = 4.0                # metres between a mapped trunk and the middle of its crown


# ---------------------------------------------------------------------------------------------------------------- files
def folders(ws) -> list[Path]:
    p = current()
    env = os.environ.get("FETCH_LIDAR_DIR")
    return [ws.p("raw", "lidar")] + ([Path(env)] if env else [Path(p.lidar_dir)] if p and p.lidar_dir else [])


def sources(ws) -> list[tuple[Path, tuple]]:
    """(file, (x0, y0, x1, y1)) of the clouds that touch the workspace"""
    import laspy
    _, _, _, (x0, y0, x1, y1) = workspace_grid(ws, 5.0)
    out, seen = [], set()
    for d in folders(ws):
        for f in sorted(p for p in d.rglob("*") if p.suffix.lower() in (".laz", ".las")) if d.is_dir() else ():
            with laspy.open(f) as r:
                a, b = r.header.mins, r.header.maxs
            if f.name.lower() not in seen and a[0] < x1 and b[0] > x0 and a[1] < y1 and b[1] > y0:
                seen.add(f.name.lower())
                out.append((f, (a[0], a[1], b[0], b[1])))
    return out


class Cloud:
    """the points of some files, by box. The last few files stay in memory; very dense ones are thinned to MAX_DENSITY"""

    def __init__(self, files):
        self.files, self.kept = files, {}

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
        return any(b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1] for _, b in self.files)

    def read(self, box):
        """x, y, z, class"""
        x0, y0, x1, y1 = box
        parts = [(np.empty(0),) * 3 + (np.empty(0, np.uint8),)]
        for f, b in self.files:
            if b[0] < x1 and b[2] > x0 and b[1] < y1 and b[3] > y0:
                p = self._load(f, b)
                k = (p[0] >= x0) & (p[0] < x1) & (p[1] >= y0) & (p[1] < y1)
                parts.append(tuple(q[k] for q in p))
        return tuple(np.concatenate(q) for q in zip(*parts))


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


def merge_trees(found, mapped, covered):
    """found: [(x, y, height, crown)], mapped: [(x, y, row)], covered(x, y) -> bool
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
        else:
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


# ------------------------------------------------------------------------------------------------------------------- step
def run(ws, log) -> dict:
    files = sources(ws)
    if not files:
        log(f"  no point clouds in {', '.join(map(str, folders(ws)))}: skipped")
        return {"skipped": "no point clouds"}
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
    cell = DEM_CELL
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
    found, offsets, moved = [], [], []
    stats = {"points": 0, "buildings_measured": 0, "buildings_without_roof_points": 0, "roof_points_taken_from_other_classes": 0}

    cloud = Cloud(files)
    blocks = [(X + i * BLOCK, Y + j * BLOCK) for X, Y, X2, Y2 in (c.bounds() for c in ws.chunks) for j in range(round((Y2 - Y) / BLOCK)) for i in range(round((X2 - X) / BLOCK))]
    for x0, y0 in blocks:
        x1, y1 = x0 + BLOCK, y0 + BLOCK
        if not cloud.touches((x0, y0, x1, y1)):
            continue
        box = (x0 - MARGIN, y0 - MARGIN, x1 + MARGIN, y1 + MARGIN)
        x, y, z, c = cloud.read(box)
        if not len(x):
            continue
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
        d = (gz - was)[seen & np.isfinite(was)]
        if d.size:
            offsets.append((float(np.median(d)), d.size))
            if abs(np.median(d)) > MAX_OFFSET:
                raise RuntimeError(f"block {x0:.0f}, {y0:.0f}: the points lie {np.median(d):.1f} m from the elevation model. They must have heights above "
                                   "sea level in the workspace's vertical datum (a geoid offset is about 50 m in Spain)")
        whole = fill(gz, int(60 / cell))                     # under buildings and crowns: from the ground round them
        whole = np.where(np.isfinite(whole), whole, was)
        from scipy import ndimage as nd
        # a single low or high cell (a car, a cellar) goes, steps and banks stay
        med = nd.median_filter(whole, 3)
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
            round_ = hit(gb.buffer(5)) & ~hit(gb.buffer(.7))
            gr = real[sub][round_ & np.isfinite(real[sub])]
            if gr.size < 12:                                # walled in by its neighbours
                gr = fine[sub][inside]
            street, _ = street_level(gr)
            middle = float(np.nanmean(fine[sub][inside]))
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
        v = np.isin(c, VEGETATION)
        chm = grid_max(i[v], above[v], shape)
        chm[built | ~(chm >= 1.5)] = np.nan
        rr_, cc_, hh, dd = crowns(chm)
        for a_, b_, hx, dx in zip(rr_, cc_, hh, dd):
            px, py = X0 + (b_ + .5) * CELL, Y1 - (a_ + .5) * CELL
            if x0 <= px < x1 and y0 <= py < y1:
                found.append((float(px), float(py), round(float(hx), 1), round(float(dx), 1)))
        log(f"  E{x0:.0f} N{y0:.0f}: {len(x) / 1e6:.1f} M points, {stats['buildings_measured']} buildings, {len(found)} trees so far")

    if not stats["points"]:
        return {"skipped": "no points in the area"}

    # ---- write
    ground = np.where(np.isfinite(ground), ground, NODATA).astype("float32")
    ell = np.where((ground != NODATA) & np.isfinite(lift), ground + lift, NODATA).astype("float32")
    for k, a in (("orthometric", ground), ("ellipsoidal", ell)):
        write_array_cog(a, ws.norm(f"dem_{k}.tif"), tr, crs, nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")
        with rasterio.open(ws.norm(f"dem_{k}.tif"), "r+", IGNORE_COG_LAYOUT_BREAK="YES") as ds:
            ds.update_tags(GROUND="lidar")
    from scipy import ndimage as nd
    cover = nd.binary_closing(np.pad(cover, 3), iterations=2)[3:-3, 3:-3].astype("uint8")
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
    trees = merge_trees(found, mapped, seen_at)
    tell = lambda k, t, empty: mcols[k][t[2]] if t[2] is not None and k in mcols else empty
    write_layer(db, "osm_trees", [shapely.to_wkb(shapely.Point(t[0], t[1])) for t in trees], {
        "osm_id": np.array([tell("osm_id", t, "") or f"lidar{j}" for j, t in enumerate(trees)], dtype=object),
        "leaf_type": np.array([tell("leaf_type", t, "") for t in trees], dtype=object),
        "species": np.array([tell("species", t, "") for t in trees], dtype=object),
        "height": np.array([t[3] if np.isfinite(t[3]) else tell("height", t, np.nan) for t in trees], dtype=float),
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
              "covered_km2": round(float(cover.sum()) * COVER_CELL ** 2 / 1e6, 3)}
    p = current()
    credit = (p.lidar_credit if p else "") or ""
    if credit and credit not in ws.manifest.setdefault("attribution", []):
        ws.manifest["attribution"].append(credit)
    log(f"  {report['buildings_measured']} of {n} buildings measured; trees {kinds}; ground moved {report['ground_change_m']}")
    return report


def run_bridges(ws, log) -> dict:
    """the height of the decks of the curated road bridges, from the points on them (class 17)"""
    files = sources(ws)
    db = ws.db_path
    if not files or "road_segments" not in {l[0] for l in pyogrio.list_layers(db)}:
        log("  no point clouds or no curated streets: skipped")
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
        x, y, z, c = cloud.read(L.buffer(half + 2).bounds)
        k = np.isin(c, BRIDGE)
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
    return out
