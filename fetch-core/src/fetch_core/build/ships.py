"""Ships: at their quays, at anchor and in marinas, for the tiler's layer `ships` (called by the build step industry).

They are looked for in the aerial photo: what lies on the water, differs from the water around it and has the shape of a ship. So they lie
where ships really lay, with their size and direction; what kind of ship follows from size, colour and what is on the quay. Only where the
photo shows no ship at all (or there is none) the berths of the map are filled with made-up ones (estimated = 1).

  ships   points (the middle of a ship): design, length and beam in metres, heading of the bow, side the quay lies on (1 starboard,
          -1 port, 0 none) and its distance `gap`, tiers of containers on deck, sea (1: on the sea, 0: on inland water)"""
from __future__ import annotations

import math
from dataclasses import dataclass, replace

import numpy as np
import rasterio
import shapely
from rasterio.features import rasterize
from scipy import ndimage as nd

from .industry import chance, frame, heading_of, rect, straight, unit

LAYERS = ("ships",)
BIG, SMALL = 25.0, 5.0                      # shortest ships of the two searches, m
CORE, MARGIN = 3000.0, 450.0                # the photo is searched in squares, m
# length / beam of real ships: lowest and highest
SLIM = {"container": (6.2, 8.2), "tanker": (5.4, 7.0), "gas": (5.8, 7.0), "bulk": (5.8, 7.2), "cargo": (5.8, 7.6), "ferry": (5.6, 7.6), "cruise": (7.0, 8.6),
        "car_carrier": (5.8, 6.8), "fast_ferry": (3.2, 5.6), "tug": (2.6, 3.4), "trawler": (3.0, 4.2), "yacht": (2.8, 3.8), "motorboat": (2.7, 3.6), "open_boat": (2.4, 3.2), "pontoon": (4.0, 80.0)}


@dataclass
class Seen:
    """something on the water that has the shape of a ship"""
    x: float
    y: float
    length: float
    beam: float
    heading: float          # its narrower end points there
    colour: np.ndarray      # mean red, green, blue
    texture: float          # spread of the brightness
    white: float            # share that is white
    small: bool = False
    row: bool = False       # not a ship: boats on both sides of a pontoon


# --- the photo ---------------------------------------------------------------------------------------------------------------------
def background(im, mask, cell: int, least=1500):
    """The colour of the water around each pixel, without the ships: the lower third of each channel in squares three cells wide"""
    h, w = mask.shape
    gh, gw = -(-h // cell), -(-w // cell)
    out = np.full((3, gh, gw), np.nan, np.float32)
    for i in range(gh):
        for j in range(gw):
            s = np.s_[max(0, (i - 1) * cell):(i + 2) * cell, max(0, (j - 1) * cell):(j + 2) * cell]
            m = mask[s]
            if m.sum() > least:
                out[:, i, j] = np.percentile(im[(slice(None), *s)][:, m], 35, axis=1)
    return np.repeat(np.repeat(out, cell, axis=1), cell, axis=2)[:, :h, :w]


def _core(q, across, bins, share):
    """The range of q that holds the body of a patch: without wakes, ropes and shadows, where it is much thinner than elsewhere"""
    k = np.floor((q - q.min()) / bins).astype(int)
    n = np.bincount(k)
    ok = np.nonzero(n >= share * np.median(n[n > 0]))[0]
    return q.min() + ok[0] * bins, q.min() + (ok[-1] + 1) * bins


def _shape(m, tr, s):
    """(middle, length, width, heading of the narrow end, share filled) of a patch of pixels"""
    yy, xx = np.nonzero(m)
    x = tr.c + (xx + s[1].start + .5) * tr.a
    y = tr.f + (yy + s[0].start + .5) * tr.e
    c, length, width, head = frame(shapely.MultiPoint(np.c_[x, y]))
    if length <= 0 or width <= 0:
        return None
    u = unit(head)
    v = np.array([u[1], -u[0]])
    a, b = (x - c[0]) * u[0] + (y - c[1]) * u[1], (x - c[0]) * v[0] + (y - c[1]) * v[1]
    if length > 40:
        a0, a1 = _core(a, b, 2.0, 0.4)
        b0, b1 = _core(b, a, 1.0, 0.4)
    else:
        a0, a1, b0, b1 = a.min() - tr.a / 2, a.max() + tr.a / 2, b.min() - tr.a / 2, b.max() + tr.a / 2
    c, length, width = c + u * (a0 + a1) / 2 + v * (b0 + b1) / 2, a1 - a0, b1 - b0
    inside = (a > a0) & (a < a1) & (b > b0) & (b < b1)
    a, b = a - (a0 + a1) / 2, b - (b0 + b1) / 2
    end = lambda k: np.ptp(b[k & inside]) if (k & inside).any() else 0.0
    if end(a > 0.40 * length) > end(a < -0.40 * length):
        head = (head + 180) % 360
    return c, float(length), float(width), head, inside.sum() * tr.a ** 2 / (length * width)


def _comb(grey, tr, c, head, length, width) -> float:
    """How regularly light and dark follow each other along both sides of a rectangle: boats along a pontoon do, the side of a ship does not"""
    u = unit(head)
    v = np.array([u[1], -u[0]])
    t = np.arange(-0.47, 0.47, 0.5 / length) * length
    out = []
    for side in (-1, 1):
        rows = []
        for w in np.linspace(0.28, 0.42, 5):
            p = c + np.outer(t, u) + v * side * w * width
            j = np.clip(((p[:, 0] - tr.c) / tr.a).astype(int), 0, grey.shape[1] - 1)
            i = np.clip(((p[:, 1] - tr.f) / tr.e).astype(int), 0, grey.shape[0] - 1)
            rows.append(grey[i, j])
        r = np.mean(rows, axis=0)
        r = r - nd.uniform_filter1d(r, 21)
        out.append(r.std())
    return float(min(out))


def _search(im, tr, water, small: bool) -> list[Seen]:
    px = tr.a
    bright = im.sum(0)
    valid = nd.binary_erosion(bright > 0, iterations=3, border_value=1)
    mask = rasterize([(water, 1)], bright.shape, transform=tr).astype(bool) & valid if not water.is_empty else np.zeros(bright.shape, bool)
    if mask.sum() * px * px < 2000:
        return []
    back = background(im, mask, int(64 / (1 if small else px)), 400 if small else 1500)
    diff = np.nan_to_num(np.abs(im - back).max(axis=0))
    if small:
        hit = (nd.uniform_filter(diff, 2) > 70) & mask
        hit = nd.binary_opening(hit)
    else:
        hit = (nd.uniform_filter(diff, 3) > 45) & mask
        hit = nd.binary_closing(nd.binary_opening(hit, iterations=2), iterations=3)
    out = []
    dry = valid & ~mask
    lab, _ = nd.label(hit)
    if not small:       # what hangs together with a quay (pontoons do) once more without the edge of the water
        whole, k = nd.label(hit)
        away, _ = nd.label(nd.binary_opening(hit & nd.binary_erosion(mask, iterations=16, border_value=1), iterations=2))
        lab = np.concatenate([whole, np.where(away > 0, away + k, 0)])
        tall = len(whole)
    for i, s in enumerate(nd.find_objects(lab), 1):
        if s is None:
            continue
        m = lab[s] == i
        again = not small and s[0].start >= tall
        if again:
            s = (slice(s[0].start - tall, s[0].stop - tall), s[1])
        area = m.sum() * px * px
        if not (8 <= area <= 400 if small else 120 <= area <= 30000):
            continue
        r = _shape(m, tr, s)
        if r is None:
            continue
        c, length, width, head, full = r
        pixels = im[:, s[0], s[1]][:, m]
        colour, grey = pixels.mean(1), pixels.mean(0)
        seen = lambda c, l, w, h: out.append(Seen(float(c[0]), float(c[1]), l, w, h, colour, float(grey.std()), float((pixels.min(0) > 165).mean()), small, *extra))
        extra = ()
        if small:
            if full < 0.5 or colour.min() < 95:
                continue
            u = unit(head)
            if 1.7 <= length / width <= 5.5 and SMALL <= length <= BIG:
                seen(c, length, width, head)
            elif 5.0 <= width <= 14.0 and length > 1.2 * width and full > 0.55:          # boats beside each other, seen as one
                # light and dark follow each other along the row; a strip of sand or a bare jetty is as bright all along
                rows, cols = np.nonzero(m)
                along = np.column_stack([(s[1].start + cols) * tr.a + tr.c - c[0], (s[0].start + rows) * tr.e + tr.f - c[1]]) @ u
                bins = np.round((along - along.min()) / 0.5).astype(int)
                line = (np.bincount(bins, grey) / np.maximum(np.bincount(bins), 1))[1:-1]
                if (line - nd.uniform_filter1d(line, 9)).std() < (14 if width < 6.5 and length > 25 else 7):
                    continue
                n = max(2, round(length / (0.30 * width + 0.9)))
                for k in range(n):
                    p = c + u * ((k + 0.5) / n - 0.5) * length
                    seen(p, width, min(0.30 * width + 0.4, length / n - 0.3), (head + 90) % 360)
            continue
        if length < BIG or length < 2.2 * width or full < 0.4:
            continue
        sharp, strong, comb = float((diff[s][m] > 45).mean()), float(np.median(diff[s][m])), _comb(bright / 3, tr, c, head, length, width)
        extra = (comb >= 27 and length < 170 and 13 <= width <= 34 and (pixels.min(0) > 165).mean() > 0.28,)
        if extra[0]:
            seen(c, length, width, head)
            continue
        if again or length > 11 * width or full < 0.55 or sharp < 0.7 or strong < 75 and (grey.std() < 22 or sharp < 0.8):      # (light on waves, shallows)
            continue
        if width < 9 and length > 60:
            continue
        # land that the map does not know, and the edge of a quay that it draws elsewhere: along the land, and coloured like it
        g = tuple(slice(max(0, k.start - 8), k.stop + 8) for k in s)
        ring = nd.binary_dilation(lab[:tall][g] == i, iterations=6) & ~(lab[:tall][g] == i)
        land = ring & dry[g]
        if land.sum() > 0.5 * ring.sum():
            continue
        if land.sum() * px > 0.5 * length and width < 12 and np.abs(im[:, g[0], g[1]][:, land].mean(1) - colour).max() < 30:
            continue
        seen(c, length, width, head)
    return out


def look(ws, water, shore) -> list[Seen] | None:
    """The ships in the orthophoto; None without one. shore: land and piers, small boats are looked for near them"""
    path = ws.norm("ortho.tif")
    if not path.exists() or water.is_empty:
        return None
    out = []
    with rasterio.open(path) as ds:
        b, res = ds.bounds, ds.res[0]
        for x0 in np.arange(b.left, b.right, CORE):
            for y0 in np.arange(b.bottom, b.top, CORE):
                box = shapely.box(max(b.left, x0 - MARGIN), max(b.bottom, y0 - MARGIN), min(b.right, x0 + CORE + MARGIN), min(b.top, y0 + CORE + MARGIN))
                wet = water.intersection(box)
                if wet.area < 2000:
                    continue
                for px, small in ((max(1.0, res), False), (max(0.5, res), True)):
                    near = wet.intersection(shore.intersection(box).buffer(90)) if small else wet
                    if near.is_empty or px > (0.7 if small else 2.0):
                        continue
                    x1, y1, x2, y2 = box.bounds
                    w = rasterio.windows.from_bounds(x1, y1, x2, y2, ds.transform).round_offsets().round_lengths()
                    shape = (3, max(1, round(w.height * res / px)), max(1, round(w.width * res / px)))
                    im = ds.read([1, 2, 3], window=w, out_shape=shape, resampling=rasterio.enums.Resampling.average).astype(np.float32)
                    t = ds.window_transform(w)
                    tr = rasterio.Affine(w.width * res / shape[2], 0, t.c, 0, -w.height * res / shape[1], t.f)
                    out += [s for s in _search(im, tr, near, small) if x0 <= s.x < x0 + CORE and y0 <= s.y < y0 + CORE]
    return out


# --- what they are, and where exactly they lie ---------------------------------------------------------------------------------------
@dataclass
class Harbour:
    """What the kind of a ship follows from: polygons, each may be empty"""
    containers: object = shapely.Polygon()
    oil: object = shapely.Polygon()           # refineries, tank farms, berths for liquids
    jetties: object = shapely.Polygon()       # the piers of those
    ferries: object = shapely.Polygon()       # ferry terminals
    cars: object = shapely.Polygon()
    boats: object = shapely.Polygon()         # marinas, fishing ports


def kind_of(s: Seen, h: Harbour, anchored: bool = False) -> str:
    at, r = rect(s.x, s.y, s.heading, s.length, s.beam), chance("ship", round(s.x), round(s.y))
    near = lambda g, d: not g.is_empty and at.distance(g) < d
    red, green, blue = s.colour
    if s.small or s.length < BIG:
        return "open_boat" if s.length < 6.5 else "yacht" if r < 0.55 and s.length > 7.5 else "motorboat"
    pale = s.colour.min() > 150 and s.white > 0.45
    if near(h.containers, 45) and s.length >= 100:
        return "container"
    if s.length >= 50 and near(h.jetties, 60) and not near(h.ferries, 260):
        return "gas" if r < 0.15 and 90 <= s.length <= 230 else "tanker"
    if pale and s.length >= 225 and not anchored:
        return "cruise"
    if near(h.cars, 60) and s.length >= 120 and pale:
        return "car_carrier"
    if s.length >= 60 and near(h.ferries, 260) or pale and 60 <= s.length and not anchored:
        return "fast_ferry" if s.length < 115 and s.length / s.beam < 5.2 else "ferry"
    if s.length < 50:
        return "tug" if s.length < 40 and s.length / s.beam < 3.6 and r < 0.8 else "motorboat" if pale and s.length < 30 else "trawler" if s.length < 42 else "cargo"
    if near(h.boats, 40) and s.length >= 60 and not near(h.oil, 60):          # a large yacht: white, with decks above each other
        return "fast_ferry" if s.length < 115 else "ferry"
    if near(h.oil, 260) or red - green > 22 and s.length > 90 or green - red > 10:
        return "gas" if r < 0.15 and 90 <= s.length <= 230 else "tanker"
    if s.texture > 52 and s.length >= 120:
        return "container"
    return "bulk" if s.length >= 150 else "cargo"


def moor(ships: list[dict], water, solid) -> list[dict]:
    """Ships with real proportions, none of them on land, on a pier or in another ship. Big ones first; what finds no room goes."""
    shapely.prepare(water)
    out, taken = [], []
    for s in sorted(ships, key=lambda s: -s["length"]):
        low, high = SLIM[s["design"]]
        s["beam"] = min(max(s["beam"], s["length"] / high), s["length"] / low)
        small = s["length"] < BIG
        near = [t for t in taken if t.distance(shapely.Point(s["x"], s["y"])) < s["length"]]
        solid_near = solid.intersection(shapely.Point(s["x"], s["y"]).buffer(s["length"] * 0.6 + 30))
        in_the_way = shapely.union_all([solid_near, *near])
        gap = 0.5 if small else 1.2
        v = np.array([unit(s["heading"])[1], -unit(s["heading"])[0]])
        u = unit(s["heading"])
        for d, e, size in ((d, e, k) for k in ((1.0, 0.8, 0.6) if s['design'] == 'pontoon' else (1.0, 0.93) if not small else (1.0, 0.85, 0.72)) for d, e in SHIFTS):
            k = 1.0 if small else min(6.0, max(1.5, s["beam"] * 0.25))
            p = np.array([s["x"], s["y"]]) + v * d * k + u * e * k * (1.0 if small else 2.0)
            hull = rect(*p, s["heading"], s["length"] * size + 2 * gap, s["beam"] * size + 2 * gap)
            if water.contains(hull) and not in_the_way.intersects(hull):
                break
        else:
            continue
        s = {**s, "x": float(p[0]), "y": float(p[1]), "length": s["length"] * size, "beam": s["beam"] * size}
        # which side the quay lies on
        beside = {}
        for side in (1, -1):
            band = rect(*(p + v * side * (s["beam"] / 2 + 7)), s["heading"], 0.5 * s["length"], 14)
            dry = shapely.union_all([band.intersection(solid_near), band.difference(water)])
            if dry.area > 0.06 * band.area:
                line = shapely.LineString([p - u * 0.25 * s["length"], p + u * 0.25 * s["length"]])
                beside[side] = max(0.3, line.distance(dry) - s["beam"] / 2)
        side = min(beside, key=beside.get) if beside else 0
        s.update(side=side, gap=round(beside[side], 2) if side else 0.0)
        out.append(s)
        taken.append(rect(*p, s["heading"], s["length"], s["beam"]))
    return out


SHIFTS = sorted(((d, e) for d in (0, .25, -.25, .5, -.5, 1, -1, 1.5, -1.5, 2, -2) for e in (0, .5, -.5, 1, -1, 2, -2)), key=lambda q: abs(q[0]) + abs(q[1]))


def _tiers(name) -> int:
    return 2 + int(5 * chance("tiers", name))


def superstructure(s: dict) -> list:
    """What stands above the boxes of a container ship: the bridge and the funnel, as the tiler draws them (ship_models.cpp)"""
    u, c = unit(s["heading"]), np.array([s["x"], s["y"]])
    n = s["length"]
    house = -n / 2 + (0.64 if n > 290 else 0.055 if n < 180 else 0.22) * n
    ends = [(house, house + 14), (-n / 4 - 1, -n / 4 + 11)] if n > 290 else [(house - 8, house + 14)]
    if s["design"] != "container":
        return []
    return [rect(*(c + u * (a + b) / 2), s["heading"], b - a, s["beam"] + 2) for a, b in ends]


# --- without a photo -----------------------------------------------------------------------------------------------------------------
LENGTHS = {"container": (180, 330), "tanker": (110, 245), "ferry": (120, 185), "car_carrier": (150, 200), "bulk": (120, 220), "cargo": (75, 135), "trawler": (18, 30), "tug": (24, 32)}


def busy(ws, piers: list) -> list:
    """Of the piers of the map those with boats along them in the photo: the sides are white and dark by turns"""
    path = ws.norm("ortho.tif")
    if not path.exists():
        return []
    out = []
    with rasterio.open(path) as ds:
        for line, width in piers:
            if width > 8 or not 12 <= line.length <= 250:
                continue
            t = np.arange(1.0, line.length - 1, 0.5)
            p = np.array([line.interpolate(d).coords[0] for d in t])
            u = np.gradient(p, axis=0)
            v = np.column_stack([u[:, 1], -u[:, 0]]) / np.hypot(*u.T)[:, None]
            share = []
            for side in (-1, 1):
                a = np.array([[q.min() for q in ds.sample(p + v * side * w)] for w in np.arange(3.0, 7.5, 1.0)], float)
                row = a.mean(0)
                share.append(0.2 < (a > 160).mean() < 0.9 and (row - nd.uniform_filter1d(row, 15)).std() > 14)
            if any(share):
                out.append((line, width))
    return out


def fill(quays: list, piers: list, marinas: list, water, h: Harbour) -> list[dict]:
    """Made-up ships for the berths of the map. quays: (start, unit vector along, unit vector to the water, length) as industry.berths()
    gives them; piers: (line, width); marinas: polygons"""
    out = []
    in_marina = shapely.union_all(marinas) if marinas else shapely.Polygon()

    def berth(a, u, n, length, name, small_craft):
        mid = shapely.Point(a + u * length / 2)
        near = lambda g, d: not g.is_empty and mid.distance(g) < d
        kinds = ["container"] if near(h.containers, 80) else ["tanker"] if near(h.oil, 200) else ["ferry"] if near(h.ferries, 150) else ["car_carrier"] if near(h.cars, 80) \
            else ["cargo", "bulk", "cargo", "tug"] if not small_craft else ["trawler", "tug", "trawler"]
        at, k = 15.0, 0
        while at < length - 15:
            key = (name, k)
            kind = kinds[int(len(kinds) * chance("kind", *key)) % len(kinds)]
            low, high = LENGTHS[kind]
            size = low + (high - low) * chance("length", *key)
            size = min(size, length - at - 10)
            k += 1
            if size < low * 0.85:
                if kinds[-1] in ("tug", "trawler") and length - at > 40:
                    kind, size = kinds[-1], LENGTHS[kinds[-1]][0] * 1.1
                else:
                    break
            if chance("empty", *key) < 0.62:
                beam = size / (sum(SLIM[kind]) / 2)
                p = a + u * (at + size / 2) + n * (beam / 2 + 2.0)
                out.append({"design": kind, "x": p[0], "y": p[1], "length": size, "beam": beam, "heading": heading_of(*(u if chance("bow", *key) < 0.5 else -u)), "estimated": 1})
            at += size + max(12.0, 0.12 * size)

    for i, (a, u, n, length) in enumerate(quays):
        berth(a, u, n, length, f"quay{round(a[0])},{round(a[1])}", length < 60)
    for line, width in piers:
        for a, b in straight(shapely.get_coordinates(line), 12.0):
            length = float(np.hypot(*(b - a)))
            u = (b - a) / length
            for n in (np.array([u[1], -u[0]]), np.array([-u[1], u[0]])):
                side = a + n * width / 2
                if in_marina.is_empty or not in_marina.buffer(20).intersects(shapely.LineString([a, b])):
                    if length > 90 and water.contains(shapely.LineString([side + u * 10 + n * 20, side + u * (length - 10) + n * 20])):
                        berth(side, u, n, length, f"pier{round(a[0])},{round(a[1])},{round(n[0], 1)}", False)
                    continue
                boat = 8 + 5 * chance("pontoon", round(a[0]), round(a[1]), round(n[0], 1))
                step = boat * 0.30 + 1.3
                for k in range(int((length - 2) / step)):
                    key = (round(a[0]), round(a[1]), round(n[0], 1), k)
                    if chance("berth", *key) > 0.8:
                        continue
                    size = boat * (0.75 + 0.25 * chance("boat", *key))
                    p = side + u * (1.5 + (k + 0.5) * step) + n * (size / 2 + 1.0)
                    out.append({"design": "yacht" if chance("sail", *key) < 0.6 else "motorboat", "x": p[0], "y": p[1], "length": size, "beam": size * 0.30,
                                "heading": heading_of(*(n if chance("bow", *key) < 0.8 else -n)), "estimated": 1})
    return out


def pontoon(s: Seen) -> list[dict]:
    """A pontoon and the boats on both sides of it, for a row of them seen in the photo"""
    u, p = unit(s.heading), np.array([s.x, s.y])
    v = np.array([u[1], -u[0]])
    name = f"row{round(s.x)},{round(s.y)}"
    boat = min(max((s.beam - 2.6) / 2 - 0.6, 5.0), 16.0)
    out = [{"design": "pontoon", "x": s.x, "y": s.y, "length": s.length, "beam": 2.4, "heading": s.heading, "estimated": 0}]
    step = 0.30 * boat + 1.2
    for side in (1, -1):
        for k in range(int((s.length - 1) / step)):
            key = (name, side, k)
            if chance("berth", *key) > 0.86:
                continue
            size = boat * (0.76 + 0.24 * chance("boat", *key))
            q = p + u * ((k + 0.5) * step + 0.5 - s.length / 2) + v * side * (1.2 + 0.7 + size / 2)
            r = chance("sail", *key)
            out.append({"design": "open_boat" if size < 6.5 else "yacht" if r < 0.6 and size > 7.5 else "motorboat", "x": q[0], "y": q[1], "length": size,
                        "beam": size * 0.30, "heading": heading_of(*(v * side * (1 if chance("bow", *key) < 0.75 else -1))), "estimated": 0})
    return out


def oil_jetties(solid, oil):
    """The piers that start at a refinery or a tank farm, out to their heads"""
    if oil.is_empty or solid.is_empty:
        return shapely.Polygon()
    return shapely.union_all([g for g in shapely.get_parts(solid.buffer(15)) if g.distance(oil) < 60]).intersection(oil.buffer(2500))


PASSAGE = 20.0                              # narrowest water a ship passes, m
TIDAL = 12.0                                # highest water that seagoing ships reach on a river, m above the sea


def reach(water, sea, ports=(), level=lambda p: 0.0):
    """The water ships can come to: the sea, what a passage of 20 m joins to it, and, where the sea lies outside the area, the water at a
    port on a low river (Seville). Not reservoirs, lakes and ponds. ports: polygons; level: height of the water at a point"""
    parts = [g for g in shapely.get_parts(water.buffer(-PASSAGE / 2)) if g.area > 0]
    ports = shapely.union_all(list(ports)) if len(ports) else shapely.Polygon()
    shapely.prepare(sea), shapely.prepare(ports)
    near = lambda g, d: not g.is_empty and part.distance(g) < PASSAGE / 2 + d
    out = [sea]
    for part in parts:
        if near(sea, 1.0) or near(ports, 40.0) and level(part.representative_point()) < TIDAL:
            out.append(part)
    return shapely.union_all(out).buffer(PASSAGE / 2 + 2.0).intersection(water)


def make(seen: list[Seen] | None, water, solid, sea, harbour: Harbour, quays=(), piers=(), marinas=(), boats=(), open_water=None) -> list[dict]:
    """water: where ships float (without piers); solid: piers, breakwaters, bridges; boats: the piers of `busy`; open_water: where
    ships can come to (`reach`), all of the water without it. On other water there are only small boats, at piers and in marinas."""
    open_water = water if open_water is None else open_water
    shapely.prepare(open_water)
    comes = lambda x, y: open_water.intersects(shapely.Point(x, y))
    if seen:
        # (sunlight on the waves of a reservoir and rocks on its shore look like ships too)
        landing = shapely.union_all([harbour.boats, *[g.buffer(w / 2) for g, w in piers]])
        seen = [s for s in seen if comes(s.x, s.y) or (s.small or s.row) and not landing.is_empty and landing.distance(shapely.Point(s.x, s.y)) < 45]
        small = [s for s in seen if s.small]
        rows = []
        for s in sorted((s for s in seen if s.row), key=lambda s: -s.length * s.beam):      # (found twice: with the quay it hangs on and without)
            if all(rect(s.x, s.y, s.heading, s.length, s.beam).intersection(g).area < 0.2 * g.area for _, g in rows):
                rows.append((s, rect(s.x, s.y, s.heading, s.length + 2, s.beam + 2)))
        taken = shapely.union_all([g for _, g in rows]) if rows else shapely.Polygon()
        big = [s for s in seen if not s.small and not s.row and not taken.intersects(shapely.Point(s.x, s.y))]
        hulls = shapely.union_all([rect(s.x, s.y, s.heading, s.length + 4, s.beam + 4) for s in big]) if big else shapely.Polygon()
        hulls = hulls.union(taken)
        # surf and rocks are white too: boats lie at something, and not under the cranes of a container quay
        at = shapely.union_all([solid, taken, harbour.boats])
        no_boats = harbour.containers.buffer(60)
        shapely.prepare(hulls), shapely.prepare(at), shapely.prepare(no_boats)
        small = [s for s in small if at.distance(p := shapely.Point(s.x, s.y)) < 45 and not no_boats.intersects(p) and not hulls.intersects(p)]
        # one white patch by itself is a wave or a buoy: boats lie together
        pts = np.array([(s.x, s.y) for s in small]).reshape(-1, 2)
        company = [int((np.hypot(*(pts - p).T) < 45).sum()) for p in pts]
        small = [s for s, n in zip(small, company) if n >= 4]
        harbour = replace(harbour, jetties=oil_jetties(solid, harbour.oil))
        floats = water.difference(solid)
        shapely.prepare(floats)
        anchored = lambda s: floats.contains(rect(s.x, s.y, s.heading, s.length + 60, s.beam + 60))
        # two jetties full of boats and the water between them look like one ship, but a much too wide one
        big = [s for s in big if s.length < 60 or s.length > 2.6 * s.beam]
        ships = [{"design": kind_of(s, harbour, anchored(s)), "x": s.x, "y": s.y, "length": min(s.length, 400.0), "beam": s.beam, "heading": s.heading, "estimated": 0} for s in big + small]
        ships += [b for s, _ in rows for b in pontoon(s)]
        if boats:
            beside = shapely.union_all([g.buffer(14) for g, _ in boats])
            ships = [s for s in ships if s["length"] >= BIG or not beside.contains(shapely.Point(s["x"], s["y"]))]
            ships += [s for s in fill([], list(boats), [beside], water, harbour) if not taken.intersects(shapely.Point(s["x"], s["y"]))]
    else:
        ships = fill(list(quays), list(piers), list(marinas), water, harbour)
    ships = moor([s for s in ships if s["length"] < BIG or s["design"] == "pontoon" or comes(s["x"], s["y"])], water, solid)
    shapely.prepare(sea)
    for s in ships:
        s["grp"] = f"ship_{s['x']:.0f},{s['y']:.0f}"
        s["sea"] = int(sea.intersects(shapely.Point(s["x"], s["y"])))
        s["tiers"] = _tiers(s["grp"]) if s["design"] == "container" else 0
    return ships
