"""The shape of inland water: how high the surface of a river is along its course, how wide a river is that is mapped
only as a line, and how deep rivers, lakes and reservoirs are.

Output: norm/water.tif on the DEM's grid, four float32 bands (-9999: no inland water near):
  1 level   orthometric height of the water surface (m), continued a few cells over the banks
  2 drop    how far the bed lies under the DEM (m), 0 on land: the tiler lowers the terrain by it. The DEM itself keeps the
            water surface the survey saw: levels, bridges and everything on the banks are measured from it
  3, 4 flow direction the water flows in (east, north; 0 0 on standing water), length 1 to 2: 1 + the share of white water

Levels of rivers. The cells of a river's area get their distance along the water from its lowest end. Cells of about the
same distance that touch each other are one cross-section; the sections form a graph (two arms around an island are two
chains). Each section takes a low quantile of the DEM in it, and the levels are the closest ones (least absolute
error, so bridges and trees left in the DEM do not matter) that never rise downstream. They are then smoothed, except across
weirs and dams, where the water really falls.

Depths. Nobody publishes surveys of most Spanish rivers and reservoirs, so depth is estimated unless
raw/bathymetry/inland/*.tif has one (orthometric height of the bed, any CRS):
* rivers: mean depth from the width (`river_depth`), deepest in the middle, with pools and shallows along the course
* reservoirs: the dam gives the depth at its face (water level minus the valley floor behind the dam); the drowned valley
  rises from there to nothing at the end of each arm, with sloping sides
* lakes and ponds: from the size and the slope of the land around them
"""
from __future__ import annotations

import numpy as np
import rasterio
import shapely
import shapely.ops
from rasterio.features import rasterize
from rasterio.warp import Resampling, reproject

NODATA = -9999.0
FILE = "water.tif"
RIVER_KINDS = {"river", "canal", "stream", "rapids", "riverbank", "fish_pass", "oxbow_river"}
STEP_M = 1.5             # a fall of at least this between neighbouring sections, or a mapped weir, is not smoothed away
SMOOTH_M = 250.0         # levels between two falls are smoothed over about this length
MAX_RIVER_DEPTH = 12.0
STEEP = (0.004, 0.03)    # slope of the surface where white water begins, and where all of it is white


def river_depth(width):
    """Mean depth (m) of a river from its width (m): w = 16.0 Q^0.43 and d = 0.18 Q^0.47 (Q discharge, m3/s; equations 3 and 5 of
    hess.copernicus.org/articles/18/4883/2014) without Q."""
    return np.clip(0.18 * (np.asarray(width, dtype=float) / 16.0) ** (0.47 / 0.43), 0.4, MAX_RIVER_DEPTH)


def is_river(tags: dict, geom, courses) -> bool:
    """Is this water area a piece of a river (or canal), so its surface slopes? The tags say so, else a river's line through it."""
    if tags.get("waterway") in RIVER_KINDS or tags.get("water") in RIVER_KINDS:
        return True
    if tags.get("water") or tags.get("landuse") or tags.get("natural") not in (None, "", "water"):
        return False
    inside = sum(line.intersection(geom).length for line in courses if line.intersects(geom))
    return inside > 6 * np.sqrt(geom.area)       # long and thin along the line; a lake a river runs through is not


# ---- a water area as a graph of cross-sections --------------------------------------------------------------------------
class Sections:
    """The cross-sections of a water area (boolean `mask`, one connected piece), by distance along the water from the cells `start`.
    Cells of `falls` (weirs) are far away from their neighbours, so the pool behind a slanting weir and the river beside it below
    the weir are never one section."""

    FALL = 100.0     # m, added to every link of a cell on a weir

    def __init__(self, mask, res: float, start, width: float | None = None, falls=None):
        from scipy import sparse
        from scipy.sparse.csgraph import connected_components, dijkstra
        self.mask, self.res = mask, res
        self.rows, self.cols = np.nonzero(mask)
        n = len(self.rows)
        self.index = np.full(mask.shape, -1, dtype=np.int64)
        self.index[self.rows, self.cols] = np.arange(n)
        a, b, w = [], [], []
        for dr, dc in ((0, 1), (1, 0), (1, 1), (1, -1)):
            r, c = self.rows + dr, self.cols + dc
            ok = (r < mask.shape[0]) & (c >= 0) & (c < mask.shape[1])
            i = np.nonzero(ok)[0]
            j = self.index[r[ok], c[ok]]
            a.append(i[j >= 0]); b.append(j[j >= 0]); w.append(np.full(int((j >= 0).sum()), res * np.hypot(dr, dc)))
        a, b, w = np.concatenate(a), np.concatenate(b), np.concatenate(w)
        if falls is not None:
            on = falls[self.rows, self.cols]
            w = w + self.FALL * (on[a] | on[b])
        self.links = sparse.csr_matrix((w, (a, b)), shape=(n, n))
        self._far = lambda cells: dijkstra(self.links, directed=False, indices=cells, min_only=True)
        self.s = self._far(np.atleast_1d(start(self)))
        self.step = width or max(10.0, 2 * res)
        band = np.floor(self.s / self.step).astype(np.int64)
        same = band[a] == band[b]
        self.count, self.node = connected_components(
            sparse.csr_matrix((np.ones(int(same.sum())), (a[same], b[same])), shape=(n, n)), directed=False)
        self.band = np.zeros(self.count, dtype=np.int64)
        self.band[self.node] = band
        # pairs (section downstream, section upstream) that touch
        u, v = self.node[a[~same]], self.node[b[~same]]
        up = self.band[v] > self.band[u]
        pairs = np.unique(np.column_stack([np.where(up, u, v), np.where(up, v, u)]), axis=0) if len(u) else np.zeros((0, 2), int)
        self.down, self.up = pairs[:, 0], pairs[:, 1]
        self.size = np.bincount(self.node, minlength=self.count)

    def quantile(self, values, q: float):
        """A quantile of the cells' values in every section (NaN cells do not count)."""
        order = np.lexsort((values, self.node))      # NaN sorts last
        good = np.bincount(self.node[np.isfinite(values)], minlength=self.count)
        first = np.concatenate([[0], np.cumsum(self.size)[:-1]])
        at = first + np.minimum((q * good).astype(np.int64), np.maximum(good - 1, 0))
        return np.where(good > 0, values[order][at], np.nan)

    def spread(self, node_values, cut=None):
        """Values of the sections -> values of the cells, linear along the water; constant towards a neighbour over a `cut` link."""
        x = np.asarray(node_values, dtype=float)
        near = {}
        for here, there, key in ((self.up, self.down, "down"), (self.down, self.up, "up")):
            ok = np.ones(len(here), bool) if cut is None else ~cut
            num = np.bincount(here[ok], x[there[ok]], self.count)
            den = np.bincount(here[ok], minlength=self.count)
            near[key] = np.where(den > 0, num / np.maximum(den, 1), x)
        f = self.s / self.step - self.band[self.node] - 0.5       # -0.5 .. 0.5 across the section
        xn, d, u = x[self.node], near["down"][self.node], near["up"][self.node]
        return np.where(f < 0, xn + (xn - d) * f, xn + (u - xn) * f)

    def relaxed(self, values, half_width: float):
        """The cells' values, evened out like a potential between banks nothing flows through: its slope follows the banks (the
        distance along the water, counted over square cells, runs slantwise)."""
        from scipy import sparse
        w = self.links.copy()
        w.data = 1.0 / w.data
        w = w + w.T
        total = np.maximum(np.asarray(w.sum(axis=1)).ravel(), 1e-12)
        move = sparse.diags(1.0 / total) @ w
        v = np.asarray(values, dtype=float)
        for _ in range(int(np.clip(2 * half_width ** 2, 20, 400))):
            v = 0.3 * v + 0.7 * (move @ v)
        return v

    def grid(self, cell_values, fill=np.nan):
        out = np.full(self.mask.shape, fill, dtype=float)
        out[self.rows, self.cols] = cell_values
        return out


def falling_levels(z, weight, down, up):
    """The levels closest to `z` (weighted absolute error) with level[down] <= level[up] on every link."""
    from scipy import sparse
    from scipy.optimize import linprog
    n = len(z)
    known = np.isfinite(z)
    if not known.any():
        return np.full(n, np.nan)
    if not len(down):
        return np.where(known, z, np.nanmedian(z))
    # x = level - base >= 0; |x - z| = p + q with x - p + q = z
    base = np.nanmin(z) - 1.0
    k = np.nonzero(known)[0]
    m = len(k)
    eye = sparse.identity(m, format="csr")
    pick = sparse.csr_matrix((np.ones(m), (np.arange(m), k)), shape=(m, n))
    links = sparse.csr_matrix((np.concatenate([np.ones(len(down)), -np.ones(len(up))]),
                               (np.tile(np.arange(len(down)), 2), np.concatenate([down, up]))), shape=(len(down), n))
    r = linprog(np.concatenate([np.zeros(n), weight[k], weight[k]]),
                A_ub=sparse.hstack([links, sparse.csr_matrix((len(down), 2 * m))]).tocsr(), b_ub=np.zeros(len(down)),
                A_eq=sparse.hstack([pick, -eye, eye]).tocsr(), b_eq=z[k] - base,
                bounds=[(0, float(np.nanmax(z) - base))] * n + [(0, None)] * (2 * m), method="highs")
    if r.x is None:
        raise RuntimeError(f"river levels: {r.message}")
    return r.x[:n] + base


def smooth_levels(level, down, up, cut, step: float, length: float = SMOOTH_M):
    """Smooths the sections' levels along the water over about `length` metres, but not across the links in `cut`."""
    from scipy import sparse
    from scipy.sparse.linalg import spsolve
    n = len(level)
    a, b = down[~cut], up[~cut]
    if not len(a):
        return level
    k = (length / step / 2.5) ** 2
    lap = sparse.csr_matrix((np.concatenate([np.full(2 * len(a), -k), np.full(2 * len(a), k)]),
                             (np.concatenate([a, b, a, b]), np.concatenate([b, a, a, b]))), shape=(n, n))
    return spsolve((sparse.identity(n) + lap).tocsc(), level)


def _pieces(mask):
    from scipy import ndimage
    lab, n = ndimage.label(mask, structure=np.ones((3, 3)))
    for i, sl in enumerate(ndimage.find_objects(lab)):
        yield sl, lab[sl] == i + 1


def river_surface(mask, dem, falls, res: float):
    """The surface of a river area: (level, flow east, flow north, half width, distance along), grids with NaN outside `mask`.
    `falls`: cells on weirs and dams."""
    from scipy import ndimage
    out = [np.full(mask.shape, np.nan) for _ in range(5)]
    for sl, piece in _pieces(mask):
        z = np.where(np.isfinite(dem[sl]), dem[sl], np.nan)
        if not np.isfinite(z[piece]).any():
            continue

        def lowest_end(sec):
            a = int(np.argmax(sec._far([0])))
            da = sec._far([a])
            b = int(np.argmax(da))
            db = sec._far([b])
            v, reach = z[piece], max(60.0, 4 * res)
            low = lambda d: np.nanpercentile(v[d <= reach], 25) if np.isfinite(v[d <= reach]).any() else np.inf
            return a if low(da) <= low(db) else b
        sec = Sections(piece, res, lowest_end, falls=falls[sl])
        cells = z[piece]
        raw = sec.quantile(cells, 0.3)
        level = falling_levels(raw, np.sqrt(np.minimum(sec.size, 50)), sec.down, sec.up)
        # where the water falls: mapped weirs, and big steps in the levels
        fall_node = np.zeros(sec.count, bool)
        near = ndimage.binary_dilation(falls[sl], iterations=1)[piece]
        fall_node[sec.node[near]] = True
        rise = level[sec.up] - level[sec.down]
        cut = (rise >= STEP_M) | (fall_node[sec.down] & (rise > 0.25))
        level = smooth_levels(level, sec.down, sec.up, cut, sec.step)
        for _ in range(3):       # (smoothing an arm that ends blind can lift it a little)
            np.minimum.at(level, sec.down, level[sec.up])
        # the surface, softened a little across the sections
        surface = sec.grid(sec.spread(level, cut))
        surface = _blur(surface, piece & ~ndimage.binary_dilation(falls[sl], iterations=3), 1.5, surface)
        reach = ndimage.distance_transform_edt(np.pad(piece, 1))[1:-1, 1:-1] * res
        along = sec.grid(sec.s)
        gy, gx = _gradient(sec.grid(sec.relaxed(sec.s, float(np.percentile(reach[piece], 95)) / res)), piece)
        ln = np.hypot(gx, gy)
        ln[ln < 1e-6] = np.inf
        # flow goes to smaller distances; rows run south. White water where the surface is steep
        sy, sx = _gradient(surface, piece)
        steep = np.hypot(sx, sy) / res
        white = np.clip((steep - STEEP[0]) / (STEEP[1] - STEEP[0]), 0, 1)
        # the foam goes on for some metres below the fall, whatever the size of the cells
        disc = np.hypot(*np.mgrid[-int(8 / res) - 1:int(8 / res) + 2, -int(8 / res) - 1:int(8 / res) + 2]) * res <= 8.0
        filled = _extend(surface, piece)
        middle = (ndimage.maximum_filter(filled, footprint=disc) + ndimage.minimum_filter(filled, footprint=disc)) / 2
        apron = ndimage.maximum_filter(np.where(piece, white, 0), footprint=disc) * (filled <= middle)
        white = np.maximum(white, 0.8 * ndimage.gaussian_filter(apron, 3.0 / res))
        half = np.zeros(sec.count)
        np.maximum.at(half, sec.node, reach[piece])
        half = _blur(sec.grid(half[sec.node]), piece, 20.0 / res)
        length = 1.0 + white
        for o, v in zip(out, (surface, -gx / ln * length, gy / ln * length, half, along)):
            o[sl] = np.where(piece, v, o[sl])
    return out


def _blur(v, mask, sigma: float, outside=None):
    """Gaussian blur of `v` inside `mask` that takes nothing from outside it."""
    from scipy import ndimage
    ok = mask & np.isfinite(v)
    w = ndimage.gaussian_filter(ok.astype(float), sigma)
    s = ndimage.gaussian_filter(np.where(ok, v, 0.0), sigma)
    return np.where(ok & (w > 1e-9), s / np.maximum(w, 1e-9), np.nan if outside is None else outside)


def _gradient(v, mask):
    """d/drow, d/dcol per cell inside `mask` (values outside are taken from the nearest cell inside)."""
    return np.gradient(_extend(v, mask)) if min(v.shape) > 1 else (np.zeros(v.shape), np.zeros(v.shape))


def _extend(v, mask):
    from scipy import ndimage
    if not mask.any():
        return np.zeros(v.shape)
    idx = ndimage.distance_transform_edt(~(mask & np.isfinite(v)), return_distances=False, return_indices=True)
    return v[tuple(idx)]


def river_bed(mask, half, along, res: float, seed: int = 0):
    """Depth (m) under the surface of a river: a rounded channel, deeper and shallower along the course."""
    from scipy import ndimage
    bank = np.maximum(ndimage.distance_transform_edt(np.pad(mask, 1))[1:-1, 1:-1] - 0.5, 0) * res
    h = np.maximum(half, res * 0.5)
    t = np.clip(bank / h, 0, 1)
    deepest = 1.5 * river_depth(2 * h)
    phase = along / np.maximum(6 * 2 * h, 60)          # a pool about every six widths
    pools = 1 + 0.35 * np.sin(2 * np.pi * phase + seed) + 0.12 * np.sin(2 * np.pi * phase * 2.7 + 1.3 * seed)
    return np.where(mask, np.maximum(deepest * pools * (1 - (1 - t) ** 2), 0.25), 0.0)


def reservoir_bed(mask, dam, height: float, res: float):
    """Depth (m) of a reservoir: `height` at the cells `dam`, falling to 0 at the end of every arm of the drowned valley."""
    from scipy import ndimage
    depth = np.zeros(mask.shape)
    for sl, piece in _pieces(mask):
        at_dam = dam[sl] & piece
        if not at_dam.any():
            depth[sl] = np.where(piece, lake_bed(piece, None, res), depth[sl])
            continue
        index = np.cumsum(piece.ravel()).reshape(piece.shape) - 1
        sec = Sections(piece, res, lambda s: index[at_dam], width=max(40.0, 4 * res))
        order = np.argsort(-sec.band)
        ups = [[] for _ in range(sec.count)]
        for d, u in zip(sec.down, sec.up):
            ups[d].append(u)
        rest = np.zeros(sec.count)      # length of water above each section
        for i in order:
            rest[i] = max((rest[u] + 1 for u in ups[i]), default=0.0)
        floor = np.zeros(sec.count)
        for i in np.argsort(sec.band):
            if sec.band[i] == 0:
                floor[i] = height
            for u in ups[i]:
                floor[u] = max(floor[u], floor[i] * rest[u] / (rest[u] + 1))
        bank = np.maximum(ndimage.distance_transform_edt(np.pad(piece, 1))[1:-1, 1:-1] - 0.5, 0) * res
        half = np.zeros(sec.count)
        np.maximum.at(half, sec.node, bank[piece])
        soft = max(1.0, 60.0 / res)
        deep = _blur(sec.grid(floor[sec.node]), piece, soft)
        t = np.clip(bank / np.maximum(_blur(sec.grid(half[sec.node]), piece, soft), res), 0, 1)
        d = np.minimum(deep * t ** 0.85, 1.2 * bank)              # sides no steeper than 50 degrees
        depth[sl] = np.where(piece, np.nan_to_num(_blur(d, piece, 1.0)) * np.minimum(1, bank / (3 * res)) + d * (1 - np.minimum(1, bank / (3 * res))), depth[sl])
    return depth


def _whole_reservoir(geom, wet, dam, height: float, transform, shape, window, most: float = 40000.0):
    """reservoir_bed of `wet`, as a part of the whole reservoir: its arms go on outside the workspace (`shape`, of which `wet` is
    `window`), so they are not shallow at the workspace's edge."""
    res = transform.a
    x0, y0, x1, y1 = geom.bounds
    h, w = wet.shape
    edge = (window[0].start == 0, window[0].stop == shape[0], window[1].start == 0, window[1].stop == shape[1])
    beyond = (y1 - transform.f, transform.f - h * res - y0, transform.c - x0, x1 - transform.c - w * res)
    more = [int(np.ceil(min(max(d, 0), most) / res)) + 1 if e else 0 for d, e in zip(beyond, edge)]
    if not any(m > 1 for m in more):
        return reservoir_bed(wet, dam, height, res)
    pad = ((more[0], more[1]), (more[2], more[3]))
    tr = transform @ rasterio.Affine.translation(-more[2], -more[0])
    whole = rasterize([geom], out_shape=(h + more[0] + more[1], w + more[2] + more[3]), transform=tr) > 0
    here = (slice(more[0], more[0] + h), slice(more[2], more[2] + w))
    whole[here] = wet
    return reservoir_bed(whole, np.pad(dam, pad), height, res)[here]


def lake_bed(mask, slope, res: float):
    """Depth (m) of a lake or pond without a dam: a bowl whose sides go on with a part of the slope of the land around it."""
    from scipy import ndimage
    bank = np.maximum(ndimage.distance_transform_edt(np.pad(mask, 1))[1:-1, 1:-1] - 0.5, 0) * res
    half = max(float(bank.max()), res * 0.5)
    s = np.clip(0.06 if slope is None or not np.isfinite(slope) else slope, 0.03, 0.6)
    deepest = np.clip(0.5 * s * half, min(1.0, 0.25 * half + 0.4), 80.0)
    t = np.clip(bank / half, 0, 1)
    return np.where(mask, np.maximum(deepest * (1 - (1 - t) ** 1.7), 0.2), 0.0)


# ---- width of rivers that are only a line --------------------------------------------------------------------------------
def measured_river(line, water, transform, *, reach: float = 250.0, min_width: float = 14.0, gap: float = 400.0):
    """The area of a river along `line` in a raster of water seen from above (`water`: boolean, `transform`), or None where it is
    narrower than `min_width` (the raster cannot tell). Only water that touches the line's surroundings belongs to it.
    Stretches up to `gap` metres that hide between two measured ones (bridges, shade, trees) get the smaller width of the two."""
    from scipy import ndimage
    from rasterio.features import shapes
    res = transform.a
    x0, y0, x1, y1 = line.buffer(reach).bounds
    c0, r0 = ~transform @ (x0, y1)
    c1, r1 = ~transform @ (x1, y0)
    r0, r1 = max(0, int(r0)), min(water.shape[0], int(r1) + 1)
    c0, c1 = max(0, int(c0)), min(water.shape[1], int(c1) + 1)
    if r1 <= r0 or c1 <= c0:
        return None
    tr = transform @ rasterio.Affine.translation(c0, r0)
    sub = water[r0:r1, c0:c1] & (rasterize([line.buffer(reach)], out_shape=(r1 - r0, c1 - c0), transform=tr) > 0)
    near = rasterize([line.buffer(1.5 * res)], out_shape=sub.shape, transform=tr, all_touched=True) > 0
    lab, n = ndimage.label(sub, structure=np.ones((3, 3)))
    if n == 0:
        return None
    hit = np.unique(lab[near & sub])
    keep = np.isin(lab, hit[hit > 0])
    if not keep.any():
        return None
    parts = [shapely.geometry.shape(g) for g, v in shapes(keep.astype(np.uint8), mask=keep, transform=tr, connectivity=8) if v == 1]
    area = shapely.union_all(parts)
    # rounder than pixels, and without necks one pixel wide
    area = area.buffer(min_width / 2 - 1e-3 - res / 4).buffer(-(min_width - res / 4)).buffer(min_width / 2)
    area = shapely.simplify(area, res / 6)
    parts = [p for p in shapely.get_parts(area) if p.geom_type == "Polygon" and p.area >= 6 * min_width ** 2 
             and line.intersection(p.buffer(2 * res)).length >= 6 * min_width]
    if not parts:
        return None
    found = shapely.union_all(parts)
    on = [p.intersection(line).length for p in parts]
    wide = [p.area / d if d > 0 else 0.0 for p, d in zip(parts, on)]
    for hole in shapely.get_parts(line.difference(found)):
        ends = [[k for k, p in enumerate(parts) if p.distance(shapely.Point(hole.coords[e])) < 1e-6] for e in (0, -1)]
        if hole.length > gap or not all(ends):
            continue
        w = max(min_width, min(max(wide[k] for k in e) for e in ends))
        a, b = (max(0.0, line.project(shapely.Point(hole.coords[0])) - w / 2),
                min(line.length, line.project(shapely.Point(hole.coords[-1])) + w / 2))
        found = found.union(shapely.ops.substring(line, a, b).buffer(w / 2, cap_style="flat"))
    parts = [p for p in shapely.get_parts(found) if p.geom_type == "Polygon"]
    return shapely.MultiPolygon(parts)


# ---- all of it -------------------------------------------------------------------------------------------------------------
def _survey(folder, transform, shape, crs):
    """Heights of the bed from surveys the person has (raw/bathymetry/inland/*.tif), NaN where there is none."""
    out = np.full(shape, np.nan, dtype="float32")
    files = sorted(folder.glob("*.tif")) if folder.exists() else []
    for f in files:
        with rasterio.open(f) as s:
            tmp = np.full(shape, np.nan, dtype="float32")
            reproject(rasterio.band(s, 1), tmp, dst_transform=transform, dst_crs=crs, src_nodata=s.nodata, dst_nodata=np.nan,
                      resampling=Resampling.bilinear)
        m = np.isfinite(tmp)
        out[m] = tmp[m]
    return out, len(files)


def build(bodies: list[dict], dams: list, weirs: list, dem, transform, crs, survey_dir, log):
    """Shapes every body ({geom, river: bool, draw, mapped_level, dam_crest}) and returns (bands, report). Adds to each body:
    level (rivers: mean), depth_max, depth_source ("", survey, dam, width, shore).
    `dams` and `weirs`: their lines or areas; `dem`: orthometric heights, NaN without data."""
    from scipy import ndimage
    res = transform.a
    shape = dem.shape
    level, drop = np.full(shape, np.nan), np.zeros(shape)
    fe, fn = np.zeros(shape), np.zeros(shape)
    survey, n_survey = _survey(survey_dir, transform, shape, crs)
    burn = lambda gs, touch=True: (rasterize(list(gs), out_shape=shape, transform=transform, all_touched=touch) > 0) if len(gs) else np.zeros(shape, bool)
    falls = burn([*dams, *weirs])
    dam_cells = [(g, g.buffer(max(3 * res, 25))) for g in dams]
    sources: dict[str, int] = {}
    for k, b in enumerate(sorted((b for b in bodies if b["draw"]), key=lambda b: not b["river"])):
        b.update(level=float("nan"), depth_max=float("nan"), depth_source="")
        x0, y0, x1, y1 = b["geom"].buffer(150 if b["geom"].area > 5000 else 4 * res).bounds
        c0, r0 = ~transform @ (x0, y1)
        c1, r1 = ~transform @ (x1, y0)
        sl = (slice(max(0, int(r0)), min(shape[0], int(r1) + 1)), slice(max(0, int(c0)), min(shape[1], int(c1) + 1)))
        if sl[0].start >= sl[0].stop or sl[1].start >= sl[1].stop:
            continue
        tr = transform @ rasterio.Affine.translation(sl[1].start, sl[0].start)
        z = dem[sl]
        inside = rasterize([b["geom"]], out_shape=z.shape, transform=tr) > 0
        mask = inside & np.isfinite(z)
        if b["river"]:                               # narrow stretches must hold together
            mask |= (rasterize([b["geom"]], out_shape=z.shape, transform=tr, all_touched=True) > 0) & np.isfinite(z)
        if not mask.any():
            continue
        if b["river"]:
            lv, e, n, half, along = river_surface(mask, z, falls[sl], res)
            mask &= np.isfinite(lv)
            if not mask.any():
                continue
            # an island or a gravel bar the map left out stays: a patch of land well inside the river, clearly out of the water
            high = ndimage.binary_opening(mask & (z > lv + 1.2)) & (ndimage.distance_transform_edt(mask) * res > 12)
            lab, cnt = ndimage.label(high)
            if cnt:
                big = np.bincount(lab.ravel()) * res * res >= 400
                big[0] = False
                for i in np.flatnonzero(big):        # dead level: the model filled a hole in the water with a level from elsewhere
                    v = np.unique(np.round(z[lab == i], 2), return_counts=True)[1]
                    big[i] = v.max() < 0.4 * v.sum()
                high = big[lab]
            wet = mask & ~high & (inside | (z < lv + 1.0))
            depth = river_bed(wet, half, along, res, seed=k)
            seen, source = lv, "width"
            b["level"] = float(np.mean(lv[mask]))
        else:
            seen = float(np.median(z[mask]))         # what the survey flight saw; the tiler's rule for a mapped level comes on top
            lv = np.full(z.shape, seen)
            e = n = np.zeros(z.shape)
            wet = mask & (np.abs(z - seen) < 0.6)     # lower ground lay dry on that day: it is measured, and stays
            wet = ndimage.binary_closing(np.pad(wet, 3), iterations=2)[3:-3, 3:-3] & mask & (z < seen + 1.0)
            b["level"] = seen
            depth, source = None, "shore"
            touching = [(g, near) for g, near in dam_cells if near.intersects(b["geom"])]
            if touching and b["geom"].area > 10000:
                best = 0.0
                for g, near in touching:             # the valley floor behind the dam
                    ring = rasterize([g.buffer(200)], out_shape=z.shape, transform=tr) > 0
                    dry = ring & ~ndimage.binary_dilation(inside, iterations=3) & np.isfinite(z)
                    if dry.any() and seen - np.percentile(z[dry], 1) > best:
                        best = seen - float(np.percentile(z[dry], 1))
                        at = rasterize([near], out_shape=z.shape, transform=tr, all_touched=True) > 0
                if best > 2 and (at & wet).any():
                    depth, source = _whole_reservoir(b["geom"], wet, at & wet, best, tr, shape, sl), "dam"
            if depth is None:
                ring = ndimage.binary_dilation(inside, iterations=max(1, int(100 / res))) & ~ndimage.binary_dilation(inside, iterations=1) & np.isfinite(z)
                gy, gx = np.gradient(np.where(np.isfinite(z), z, seen)) if min(z.shape) > 1 else (np.zeros(z.shape),) * 2
                depth = lake_bed(wet, float(np.median(np.hypot(gx, gy)[ring]) / res) if ring.any() else None, res)
        bed = np.where(wet, lv - depth, z)
        s = survey[sl]
        got = mask & np.isfinite(s) & (s < lv)
        if got.any():
            bed[got] = s[got]
            if got.sum() > 0.5 * wet.sum():
                source = "survey"
        here = np.where(wet | got, np.maximum(z - bed, 0), 0)
        drop[sl] = np.maximum(drop[sl], here)
        new = mask & ~np.isfinite(level[sl]) if not b["river"] else mask
        level[sl] = np.where(new, lv, level[sl])
        fe[sl] = np.where(new, e, fe[sl])
        fn[sl] = np.where(new, n, fn[sl])
        b["depth_max"] = float(np.max((lv - bed)[wet])) if wet.any() else 0.0
        b["depth_source"] = source
        sources[source] = sources.get(source, 0) + 1
    # over the banks, so the tiler can read a level on the outline itself
    have = np.isfinite(level)
    bands = np.full((4, *shape), NODATA, dtype="float32")
    if have.any():
        dist, idx = ndimage.distance_transform_edt(~have, return_indices=True)
        near = dist * res <= max(40.0, 4 * res)
        idx = tuple(idx)
        for i, v in enumerate((level[idx], drop, fe[idx], fn[idx])):
            bands[i] = np.where(near, v, NODATA)
    bands[1] = drop
    deep = drop > 0
    report = {"rivers": sum(1 for b in bodies if b["draw"] and b["river"]), "depth_sources": sources, "survey_files": n_survey,
              "bed_km2": round(float(deep.sum()) * res * res / 1e6, 3), "deepest_m": round(float(drop.max()), 1) if deep.any() else 0.0}
    log(f"  water surfaces: {report['rivers']} river areas that run downhill; beds {report['bed_km2']} km2, deepest {report['deepest_m']} m, "
        f"depth from {sources}")
    return bands, report
