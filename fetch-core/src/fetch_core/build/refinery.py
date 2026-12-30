"""Process units of refineries and chemical works, for the tiler's layer `industry` (called by the build step industry).

The map draws the outline of a refinery and its tanks, but not the units between them. Where they stand shows in the aerial photo: towers,
furnaces and pipe racks are the only ground in a refinery that is dark and restless without being green. There the units are laid out the
way refineries are: a pipe rack through the middle of each row, plots of 12 x 15 m on both sides of it. What stands on a plot is made up
(estimated = 1). Away from the units: cooling water cells, a tall chimney, and the flares on the emptiest spots."""
from __future__ import annotations

import math

import numpy as np
import shapely
from rasterio.features import rasterize, shapes
from scipy import ndimage as nd

from .industry import chance, frame, heading_of, rect, unit

PLACE, DEPTH = 12.0, 15.0        # a plot along and away from the rack (kPlaceX, kPlaceY of the tiler)
RACK = 10.0                      # width of the rack in the middle of a row
OFF = RACK / 2 + DEPTH / 2       # from the middle of the rack to that of a plot
ROW = 2 * (RACK / 2 + DEPTH) + 5.0
CELL = 4.0                       # grid of the photo analysis, m

# (design, how often, height from .. to, radius from .. to)
UNITS = (("column", 5, 30, 52, 1.2, 2.6), ("columns", 4, 22, 40, 1.6, 2.6), ("drums", 5, 8, 12, 1.6, 2.4), ("exchangers", 6, 4, 4, 1, 1),
         ("structure", 5, 15, 25, 1.5, 2.0), ("furnace", 3, 34, 48, 2, 2), ("round_heater", 2, 28, 40, 2, 2), ("reactors", 2, 24, 32, 1.8, 2.4),
         ("compressor", 2, 9, 11, 2, 2))


def restless(ws, area) -> tuple | None:
    """(share of dark, not green pixels around each cell, transform) of the photo over `area`; None without a photo"""
    import rasterio
    path = ws.norm("ortho.tif")
    if not path.exists():
        return None
    with rasterio.open(path) as ds:
        b = shapely.box(*ds.bounds).intersection(shapely.box(*area.bounds).buffer(40))
        if b.is_empty:
            return None
        w = rasterio.windows.from_bounds(*b.bounds, ds.transform).round_offsets().round_lengths()
        size = (max(1, round(w.height * ds.res[0])), max(1, round(w.width * ds.res[0])))
        im = ds.read([1, 2, 3], window=w, out_shape=(3, *size), resampling=rasterio.enums.Resampling.average).astype(np.float32)
        t = ds.window_transform(w)
        tr = rasterio.Affine(w.width * ds.res[0] / size[1], 0, t.c, 0, -w.height * ds.res[0] / size[0], t.f)
    grey = im.mean(0)
    green = 2 * im[1] - im[0] - im[2]                   # shade among steel is grey or brown, that among bushes green
    share = lambda m: nd.uniform_filter(m.astype(np.float32), 31)
    shade = (grey > 0) & (grey < 118)
    edges = nd.binary_dilation(nd.gaussian_gradient_magnitude(grey, 1.0) > 9, iterations=2)      # not ponds, heaps, shadows of halls
    units = share(shade & (green < -4) & edges)
    # a dark wood has no light spots between
    return np.where((share(shade & (green > 1)) > 0.5 * units) | (share(grey > 138) < 0.16), 0, units), tr


def process_areas(ws, works, keep_out) -> list:
    """The ground of the units: polygons within `works` without `keep_out` (tanks, roads, halls, water)"""
    land = works.difference(keep_out)
    seen = restless(ws, works)
    if seen is None:            # no photo: the freest ground, up to an eighth of the works
        parts = sorted((p.buffer(-14).buffer(12) for p in shapely.get_parts(land.buffer(-1)) if p.area > 6000), key=lambda p: -p.area)
        out, room = [], works.area / 8
        for p in parts:
            if p.is_empty or room <= 0:
                break
            c, l, w, h = frame(p)
            p = p.intersection(rect(*c, h, min(l, 260), min(w, 180)))
            out.append(p)
            room -= p.area
        return out
    share, tr = seen
    inside = rasterize([(works, 1)], share.shape, transform=tr).astype(bool)
    wrong = rasterize([(keep_out.intersection(works), 1)], share.shape, transform=tr).astype(bool) if keep_out.intersects(works) else np.zeros(share.shape, bool)
    mask = nd.binary_opening((share > 0.12) & inside, iterations=7)
    lab, n = nd.label(mask)
    # (the shadow of a tank lies on the tank and its dyke)
    for i, s in enumerate(nd.find_objects(lab), 1):
        m = lab[s] == i
        if (m & ~wrong[s]).sum() < 1200 or (m & wrong[s]).sum() > 0.6 * m.sum():
            mask[s][m] = False
    mask = nd.binary_closing(nd.binary_dilation(mask, iterations=10), iterations=14) & inside
    return [shapely.make_valid(shapely.geometry.shape(g).simplify(2.0)) for g, v in shapes(mask.astype(np.uint8), mask, transform=tr) if v]


def in_units(houses: list, ws, works) -> list:
    """Buildings of the map that stand among the units or are units, seen from above"""
    seen = restless(ws, works)
    if seen is None:
        return []
    share, tr = seen
    out = []
    for g in houses:
        if not g.area < 20000 or not works.contains(shapely.centroid(g)):
            continue
        m = rasterize([(g, 1)], share.shape, transform=tr).astype(bool)
        if m.any() and share[m].mean() > (0.17 if g.area > 1000 else 0.12):
            out.append(g)
    return out


def direction(area, roads: list) -> float:
    """The direction of the streets around, which the units follow; without streets that of the outline"""
    near = area.buffer(60)
    bins = np.zeros(90)
    for g in roads:
        if g.intersects(near):
            for part in shapely.get_parts(g.intersection(near)):
                p = shapely.get_coordinates(part)
                for a, b in zip(p[:-1], p[1:]):
                    d = b - a
                    bins[int(heading_of(*d)) % 90] += np.hypot(*d)
    if bins.sum() < 150:
        return frame(area)[3]
    smooth = nd.uniform_filter1d(bins, 3, mode="wrap")
    return float(np.argmax(smooth)) + 0.5


def _grid(area, free, u, v):
    """The rows with the most plots: (origin along u, origin along v, {(row, i): (rack, upper plot, lower plot)})"""
    c = shapely.get_coordinates(area)
    s, t = c @ u, c @ v
    best = None
    for dt in np.arange(0, ROW, ROW / 8):
        for ds in (0.0, PLACE / 2):
            S, T = s.min() - PLACE + ds, t.min() - ROW + dt
            j, i = np.meshgrid(np.arange(int((t.max() - T) / ROW) + 2), np.arange(int((s.max() - S) / PLACE) + 1), indexing="ij")
            j, i = j.ravel(), i.ravel()
            mid = np.outer(S + (i + 0.5) * PLACE, u) + np.outer(T + j * ROW, v)
            box = lambda m, h: shapely.polygons(np.stack([m - u * PLACE / 2 - v * h, m + u * PLACE / 2 - v * h, m + u * PLACE / 2 + v * h, m - u * PLACE / 2 + v * h], axis=1))
            ok = lambda b: shapely.contains(free, b) & (shapely.area(shapely.intersection(area, b)) > 0.6 * shapely.area(b))
            rack, up, down = ok(box(mid, RACK / 2)), ok(box(mid + v * OFF, DEPTH / 2)), ok(box(mid - v * OFF, DEPTH / 2))
            use = rack & (up | down)
            n = int((use & up).sum() + (use & down).sum())
            if best is None or n > best[0]:
                best = (n, S, T, {(int(a), int(b)): (bool(p), bool(q)) for a, b, p, q, k in zip(j, i, up, down, use) if k})
    return best[1:]


def units(plan, area, free, heading, name) -> list:
    """Fills one area with rows of units; returns the ground they take"""
    shapely.prepare(free)
    u, best = None, None
    for h in (heading, heading + 90):
        a = unit(h)
        g = _grid(area, free, a, np.array([a[1], -a[0]]))
        n = sum(p + q for p, q in g[2].values())
        if best is None or n > best[0] * 1.15:
            best, u = (n, g), a
    v = np.array([u[1], -u[0]])
    S, T, cells = best[1]
    runs = []
    for j, i in sorted(cells):
        if runs and runs[-1][0] == j and runs[-1][1][-1] == i - 1:
            runs[-1][1].append(i)
        else:
            runs.append((j, [i]))
    runs = [(j, r) for j, r in runs if len(r) >= 3]
    at = lambda j, i: u * (S + (i + 0.5) * PLACE) + v * (T + j * ROW)
    ground, taken = [], set()
    # racks from row to row
    for j, r in runs:
        for k, q in runs:
            both = [i for i in r if i in q and k == j + 1 and cells[j, i][0] and cells[k, i][1]]
            for i in both[1:2] + (both[-2:-1] if len(both) > 14 else []):
                a, b = at(j, i) + v * RACK / 2, at(k, i) - v * RACK / 2
                if free.contains(shapely.LineString([a, b]).buffer(5.0, cap_style="flat")):
                    plan.lines.append(([a, b], {"kind": "rack", "width": 8.0, "height": 10.6, "grp": f"{name}_{j}", "estimated": 1}))
                    ground.append(shapely.LineString([a, b]).buffer(5.0, cap_style="flat"))
                    taken |= {(j, i, 0), (k, i, 1)}
    bag = [d for d in UNITS for _ in range(d[1])]
    for j, r in runs:
        grp = f"{name}_{j}_{r[0]}"
        ends = [at(j, r[0]) - u * PLACE / 2, at(j, r[-1]) + u * PLACE / 2]
        plan.lines.append((ends, {"kind": "rack", "content": "coolers", "width": RACK, "height": 10.6, "grp": grp, "estimated": 1}))
        ground.append(shapely.LineString(ends).buffer(RACK / 2, cap_style="flat"))
        for side, way in ((0, 1), (1, -1)):
            last = ""
            i = 0
            while i < len(r):
                here = lambda k: k < len(r) and cells[j, r[k]][side] and (j, r[k], side) not in taken
                if not here(i):
                    i += 1
                    continue
                head = heading_of(*(-way * v))
                if not any(o['design'] == 'cat_cracker' and o['grp'].startswith(name.rsplit('_', 2)[0]) for o in plan.objects) and len(cells) > 12 and i > 2 and here(i + 1):
                    m = (at(j, r[i]) + at(j, r[i + 1])) / 2 + way * v * OFF
                    plan.add("process", "cat_cracker", *m, heading=head, height=54.0, radius=4.6, grp=grp, estimated=1)
                    ground.append(rect(*m, heading_of(*u), 2 * PLACE, DEPTH))
                    i += 2
                    continue
                m = at(j, r[i]) + way * v * OFF
                key = (name, j, r[i], side)
                pick = [d for d in bag if d[0] != last or d[0] in ("exchangers", "drums")]
                d = pick[int(len(pick) * chance("unit", *key)) % len(pick)]
                last = d[0]
                f = chance("size", *key)
                plan.add("process", d[0], *m, heading=head, height=round(d[2] + (d[3] - d[2]) * f, 1), radius=round(d[4] + (d[5] - d[4]) * f, 2), grp=grp, estimated=1)
                ground.append(rect(*m, heading_of(*u), PLACE, DEPTH))
                i += 1
    return ground


def spots(land, size, step=12.0) -> np.ndarray:
    """Points of a grid on which something of that radius has room in `land`"""
    room = land.buffer(-size)
    if room.is_empty:
        return np.zeros((0, 2))
    x0, y0, x1, y1 = room.bounds
    step = max(step, math.sqrt((x1 - x0) * (y1 - y0) / 40000))
    x, y = np.meshgrid(np.arange(x0, x1 + step, step), np.arange(y0, y1 + step, step))
    shapely.prepare(room)
    ok = shapely.contains_xy(room, x, y)
    return np.c_[x[ok], y[ok]]


def utilities(plan, works, land, ground: list, name, tall: list, flares: list, heading, oil: bool) -> list:
    """Cooling cells, a chimney and flares on what is still free near the units"""
    out = []
    base = shapely.union_all(ground)
    middle = shapely.centroid(base)
    big = len(ground) > 25

    def nearest(p):
        return p[np.argsort(np.hypot(p[:, 0] - middle.x, p[:, 1] - middle.y))]
    for n in range(2 if big else 1):
        cells = 5 if big else 3
        free = land.difference(shapely.union_all([base.buffer(8), *out]))
        for p in nearest(spots(free, 7.5))[:400]:
            h = next((h for h in (heading, heading + 90) if free.contains(rect(*p, h, cells * 10 + 6, 16))), None)
            if h is not None:
                plan.add("cooling", "cooling_cells", *p, heading=h % 360, length=cells * 10.0, height=11.2, grp=f"{name}_water{n}", estimated=1)
                out.append(rect(*p, h, cells * 10 + 6, 18))
                break
    if big and not any(t.distance(base) < 250 for t in tall):
        free = land.difference(shapely.union_all([base.buffer(5), *out]))
        for p in nearest(spots(free, 8.0))[:1]:
            plan.add("chimney", "chimney", *p, height=90.0 + 25 * chance(name, "chimney"), radius=4.2, heading=0.0, grp=f"{name}_chimney", estimated=1)
            out.append(shapely.Point(p).buffer(8))
    if oil and not flares and len(ground) > 12:
        # far from everything, yet not out in the fields
        rest = shapely.union_all([base, *out, works.difference(land)])
        p = spots(land.intersection(base.buffer(450)), 14.0)
        if len(p):
            d = np.minimum(shapely.distance(shapely.points(p), base), 160)
            e = np.minimum(shapely.distance(shapely.points(p), rest), 60)
            best = p[np.argmax(d + 1.5 * e)]
            u = unit(heading)
            for k in range(2 if big else 1):
                q = best + u * 32 * k
                if k == 0 or land.contains(shapely.Point(q).buffer(12)):
                    plan.add("flare", "flare", *q, height=round(82 + 26 * chance(name, "flare", k)), heading=heading % 360, grp=f"{name}_flare{k}", estimated=1)
                    out.append(shapely.Point(q).buffer(12))
    return out


def place(plan, ws, works: list, keep_out, roads: list, tall=(), log=lambda *_: None) -> int:
    """works: (polygon, osm_id, refinery or not); keep_out: what stands or runs there; tall: chimneys of the map"""
    before = len(plan.objects)
    done = []
    for g, oid, oil in works:
        name = f"works_{oid}"
        g = shapely.difference(g, shapely.union_all(done)) if done else g
        done.append(g)
        if g.is_empty or g.area < 20000:
            continue
        here = keep_out.intersection(g.buffer(30))
        ground, land = [], g.buffer(-3).difference(here)
        areas = process_areas(ws, g, here)
        for k, a in enumerate(sorted(areas, key=lambda a: -a.area)):
            free = a.buffer(6).intersection(land)
            if ground:
                free = free.difference(shapely.union_all(ground).buffer(4))
            for n, block in enumerate(shapely.get_parts(free.buffer(-7).buffer(7).intersection(free))):       # between two streets
                if block.geom_type == "Polygon" and block.area > 900:
                    ground += units(plan, block, block, direction(block, roads), f"{name}_{k}_{n}")
        if not ground:
            continue
        paved = shapely.union_all(ground).buffer(9).buffer(-6).intersection(land)
        way = direction(g, roads)
        flares = [o for o in plan.objects if o["kind"] == "flare" and g.buffer(200).contains(shapely.Point(o["x"], o["y"]))]
        more = utilities(plan, g, land, ground, name, list(tall), flares, way, oil)
        for p in shapely.get_parts(paved):
            if p.geom_type == "Polygon":
                plan.areas.append((p, {"kind": "yard", "drop": "trees,furniture", "grp": name, "estimated": 1, "heading": way}))
        for p in more:
            plan.areas.append((p, {"kind": "yard", "drop": "trees,furniture", "grp": name, "estimated": 1, "heading": way}))
        log(f"  units of works {oid}: {len(areas)} areas, {len(plan.objects) - before} objects so far")
    return len(plan.objects) - before
