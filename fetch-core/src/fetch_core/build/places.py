"""Places with things of their own: cemeteries, beaches, salt pans, landfills, windmills, ski lifts and cable cars.

Reads   osm_rural_* (kinds cemetery, beach, salt_pond, landfill, windmill, lift, lift_pylon, lift_station), osm_buildings, landmarks, norm/sea.gpkg,
        the streets and tracks, trees, water, walls, and what the steps before it have put down.
Writes  place_things    points with a model (tools/models/places.py), the heading of its front (degrees, counter-clockwise from east) and a size
        place_lines     cemetery walls and litter fences; lifts: a line over its supports, with the height of the rope and the kind of each support
        place_areas     grounds, with the layers that leave out what they have there (`drop`)
        place_trees     cypresses of the cemeteries (tiler trees plants them like those of the map)

The places are data: outlines, pylons, stations, round mills, the long narrow buildings of a cemetery (its walls of niches). What fills them, the rows of
tombs, the parasols, the machines on a landfill, is estimated, the same way in every run. Nothing overlaps: everything keeps off buildings, ways, water,
trees and whatever was put down before it.
"""
from __future__ import annotations

import json
import math
import re

import numpy as np
import pyogrio
import rasterio
import rasterio.features
import shapely
from pyproj import Transformer

from .countryside import Ground, footprint, seeded, steepness
from .grounds import _photo
from .plots import Near, lane_areas, lines, pick, polygons, street_areas, table
from .roadnet import _rows, drop, ground_of
from .sea import load_sea

LAYERS = ("place_things", "place_lines", "place_areas", "place_trees")
# model: length along its front axis and width, m (tools/models/places.py)
SIZE = {"niche_wall": (2.5, 3.2), "niche_wall_2": (2.5, 3.2), "niche_wall_3": (2.5, 3.2), "tomb_marble": (2.3, 1.04), "tomb_dark": (2.3, 1.04),
        "tomb_stone": (2.3, 1.04), "tomb_angel": (2.3, 1.04), "pantheon": (4.2, 3.6), "cemetery_cross": (3.4, 3.4), "cemetery_gate": (1.6, 5.3),
        "beach_parasol_straw": (2.6, 2.6), "beach_umbrella_blue": (2.7, 2.5), "beach_umbrella_red": (2.7, 2.5), "beach_umbrella_green": (2.7, 2.5),
        "beach_umbrella_orange": (2.7, 2.5), "chiringuito": (8.4, 9.4), "lifeguard_tower": (2.7, 2.7), "beach_shower": (2.3, 2.3), "boardwalk": (3.0, 1.8),
        "pedal_boat": (3.7, 1.6), "landfill_compactor": (6.4, 3.8), "landfill_gas_well": (2.7, 1.3), "waste_bales": (2.5, 5.1), "dump_truck": (8.0, 4.4),
        "salt_sluice": (0.4, 1.4), "windmill": (7.0, 7.0), "lift_station": (10.8, 10.8), "gondola_station": (19.6, 13.6)}
NICHES = ("niche_wall", "niche_wall_2", "niche_wall_3")
TOMBS = [("tomb_marble", 0, 5), ("tomb_dark", 0, 3), ("tomb_stone", 0, 3), ("tomb_angel", 0, 1)]
MOST_TOMBS = 20000               # in one cemetery
MILL = re.compile(r"\b(molinos? de viento|moinho|mol[íi] de vent)\b", re.I)


class Places(Ground):
    """the free ground, and the lists that the step fills"""

    def __init__(self, solid: Near):
        super().__init__(solid)
        self.things, self.lines, self.areas, self.trees = [], [], [], []

    def add(self, model, x, y, heading, group, source="estimated", ref="", size=1.0, grow=0.15, inside=None, force=False, mapped=False) -> bool:
        """mapped: it stands for something of the map, and only keeps off what was put down; force: whatever is there"""
        f = footprint(x, y, heading, *(s * size for s in SIZE[model]), grow)
        taken = any(o.intersects(f) for c in self.cells(f) for o in self.put.get(c, ())) if mapped else not force and not self.free(f)
        if taken or not force and inside is not None and not inside.covers(f):
            return False
        self.take(f)
        self.things.append({"geom": shapely.Point(x, y), "model": model, "heading": round(heading % 360, 2), "size": round(size, 3), "group": group, "source": source,
                            "ref": ref, "length": SIZE[model][0] * size, "width": SIZE[model][1] * size})
        return True

    def round(self, model, x, y, r, group, ref, turn=0.0) -> bool:
        b = shapely.Point(x, y).buffer(r + 0.4)
        if not self.free(b):
            return False
        self.take(b)
        self.things.append({"geom": shapely.Point(x, y), "model": model, "heading": round(turn, 1), "size": round(r, 2), "group": group, "source": "estimated", "ref": ref,
                            "length": 2 * r, "width": 2 * r})
        return True


def main_axis(g) -> float:
    """direction (radians) of the longer side of the smallest rectangle round a shape"""
    c = shapely.get_coordinates(shapely.minimum_rotated_rectangle(g))
    d = max((c[1] - c[0], c[2] - c[1]), key=lambda v: np.hypot(*v))
    return math.atan2(d[1], d[0]) % math.pi


def narrow(g) -> float:
    """mean width of a strip, however it is bent"""
    return 2 * g.area / g.length * (1 + 2 * g.area / g.length ** 2 * 2) if g.length else 0.0


def is_strip(g) -> bool:
    """a wall of niches in a cemetery, or two back to back"""
    w = narrow(g)
    return w < 9.5 and g.length > 15 and g.length > 6.5 * w


# --- cemeteries -----------------------------------------------------------------------------------------------------------------------
def niches_in(strip, ref, put: Places, inside=None) -> int:
    """Modules along the long sides of a narrow building, their fronts outwards: back to back where there is room for two."""
    n, model = 0, NICHES[int(seeded(ref, "niches").integers(3))]
    deep = 1.25 + max(0.0, narrow(strip) / 2 - 2.5)                   # (the backs touch, whatever the roof on the map hung over)
    xy = shapely.get_coordinates(shapely.orient_polygons(strip).exterior.simplify(0.4))
    edges = sorted(((math.dist(a, b), i) for i, (a, b) in enumerate(zip(xy[:-1], xy[1:]))), reverse=True)
    for length, i in edges:
        k = int(length // 3.2)
        if k < 1 or length < 4.5:
            continue
        d = (xy[i + 1] - xy[i]) / length
        out = np.array([d[1], -d[0]])                                 # (counter-clockwise ring: the outside is on the right)
        for j in range(k):
            c = xy[i] + d * (length / 2 + (j - (k - 1) / 2) * 3.2) - out * deep
            n += put.add(model, *c, math.degrees(math.atan2(out[1], out[0])), "cemetery", "osm", ref, grow=-0.04, inside=inside, mapped=True)
    return n


def cemetery(g, ref, houses: Near, ways: Near, walls: Near, put: Places, canopy=lambda x, y: 0.0) -> dict:
    done = {"niches": 0, "tombs": 0}
    for p in polygons(g):
        if p.area < 120:
            continue
        rng = seeded(ref, round(p.area))
        # ---- its walls of niches are on the map as long narrow buildings
        strips = [h for i in houses.ids(p) for h in polygons(houses.g[i]) if h.intersection(p).area > 0.6 * h.area and is_strip(h)]
        for h in strips:
            put.areas.append({"geom": shapely.MultiPolygon([h.buffer(0.4)]), "kind": "niches", "drop": "buildings", "ref": ref})
        for h in strips:
            done["niches"] += niches_in(h, ref, put)
        # ---- the wall round it, open where a way goes through
        whole = lambda d: max(polygons(shapely.Polygon(p.exterior).buffer(-d, join_style="mitre")), key=lambda q: q.area)
        ring = shapely.LineString(whole(0.25).exterior.coords) if p.buffer(-3).area > 0 else None
        gate = None
        if ring is not None:
            cuts = []
            for q in lines(ring.intersection(ways.union(ring, 0.1))) if len(ways.ids(ring, 0.1)) else []:
                cuts.append((q.length, q.interpolate(0.5, normalized=True)))
            if not cuts:                                              # no way is mapped: towards the nearest one
                i = ways.ids(ring, 60)
                at = shapely.shortest_line(ring, shapely.union_all(ways.g[i])).coords[0] if len(i) else ring.coords[0]
                cuts.append((4.0, shapely.Point(at)))
            cuts.sort(key=lambda c: abs(c[0] - 4.5))
            gone = []
            for k, (w, at) in enumerate(cuts):
                s = ring.project(at)
                a, b = ring.interpolate(max(s - 1, 0)), ring.interpolate(min(s + 1, ring.length))
                along = math.degrees(math.atan2(b.y - a.y, b.x - a.x))
                if k == 0 and w < 9:
                    face = along - 90 if shapely.is_ccw(ring) else along + 90  # (to the street)
                    gate = at.x, at.y, face
                    put.add("cemetery_gate", at.x, at.y, face, "cemetery", ref=ref, force=True)
                    gone.append(at.buffer(2.45))
                else:
                    gone.append(at.buffer(w / 2 + 0.6))
            # (where the map has a wall along the edge that one is enough; one that only meets it leaves no gap)
            there = [l.buffer(0.1) for l in lines(ring.intersection(walls.union(ring, 2.5).buffer(2.5))) if l.length > 7]
            rest = ring.difference(shapely.union_all([*gone, *there, houses.union(ring, 0.5)]))
            for l in lines(rest):
                if l.length > 1.5:
                    put.lines.append({"geom": l, "kind": "cemetery_wall", "height": 2.4, "ref": ref})
                    put.take(l.buffer(0.3))
        inner = p.buffer(-1.2)
        if inner.is_empty:
            continue
        turn = main_axis(max(strips, key=lambda h: h.length)) if strips else main_axis(p)
        deg = math.degrees(turn)
        # ---- without any on the map: niches along a part of the wall
        if not strips and p.area > 900 and ring is not None:
            edge = shapely.orient_polygons(whole(0.5).simplify(0.5))
            xy = shapely.get_coordinates(edge.exterior)
            for a, b in sorted(zip(xy[:-1], xy[1:]), key=lambda e: -math.dist(*e))[:3]:
                length = math.dist(a, b)
                d = (b - a) / length
                into, model = np.array([-d[1], d[0]]), NICHES[int(rng.integers(3))]
                for j in range(int(length // 3.2) - 1):
                    c = a + d * (1.6 + 3.2 * (j + .5)) + into * 1.55
                    done["niches"] += put.add(model, *c, math.degrees(math.atan2(into[1], into[0])), "cemetery", ref=ref, grow=-0.04, inside=p)
        # ---- the cross where the paths meet, cypresses along the two main paths
        c = p.centroid if p.contains(p.centroid) else p.representative_point()
        u, v = np.array([math.cos(turn), math.sin(turn)]), np.array([-math.sin(turn), math.cos(turn)])
        o = np.array([c.x, c.y])
        aisles = []
        if p.area > 600:
            for r in range(0, 14, 2):                                 # (the nearest free spot)
                if any(put.add("cemetery_cross", *(o + np.array([math.cos(t), math.sin(t)]) * r), deg + 90, "cemetery", ref=ref, grow=0.6, inside=inner) for t in range(0, 6)):
                    break
            x0, y0, x1, y1 = p.bounds
            reach = math.hypot(x1 - x0, y1 - y0) / 2
            for d, n in ((u, v), (v, u)):
                aisles.append(shapely.LineString([o - d * reach, o + d * reach]).buffer(1.9))
                for s in np.arange(-reach, reach, 7.0):
                    for side in (-1, 1):
                        q = o + d * (s + 3.5) + n * side * 2.9
                        b = shapely.Point(q).buffer(0.55)
                        if inner.covers(b) and put.free(b) and rng.random() < 0.9:
                            put.take(b)
                            put.trees.append({"geom": shapely.Point(q), "species": "Cupressus sempervirens", "height": round(rng.uniform(7, 13), 1), "ref": ref})
        main = shapely.union_all(aisles) if aisles else shapely.Polygon()
        # ---- family vaults along the main paths
        for _ in range(int(min(p.area / 700, 40))):
            d, n = ((u, v), (v, u))[int(rng.integers(2))]
            side = 1 if rng.random() < .5 else -1
            q = o + d * rng.uniform(-1, 1) * math.sqrt(p.area) / 2 + n * side * 6.2
            put.add("pantheon", *q, math.degrees(math.atan2(-n[1] * side, -n[0] * side)), "cemetery", ref=ref, grow=0.5, inside=inner)
        # ---- blocks of tombs: two rows head to head, a path, and a way across after every twelve
        flat = shapely.affinity.rotate(shapely.affinity.translate(inner, -o[0], -o[1]), -deg, origin=(0, 0))
        x0, y0, x1, y1 = flat.bounds
        spots = []
        for j in range(int(y0 // 6.5), int(y1 // 6.5) + 1):
            for i in range(int(x0 // 18.5), int(x1 // 18.5) + 1):
                fill = rng.uniform(.6, 1.0)
                for k in range(12):
                    for row in (0, 1):
                        spots.append((i * 18.5 + 1.2 + k * 1.38, j * 6.5 + (1.9 if row == 0 else 4.35), row, fill))
        xy = o + np.array([[s[0] for s in spots], [s[1] for s in spots]]).T @ np.array([u, v]) if spots else np.empty((0, 2))
        ok = shapely.contains_xy(inner, xy) & ~shapely.contains_xy(main, xy) if len(xy) else []
        most = np.flatnonzero(ok)
        if len(most) > MOST_TOMBS:                                    # (a city's cemetery: whole blocks are left out)
            most = most[: MOST_TOMBS]
        for i in most:
            _, _, row, fill = spots[i]
            if rng.random() < fill and canopy(*xy[i]) < 3.5:          # (its big trees stay)
                done["tombs"] += put.add(pick(TOMBS, rng.random())[0], *xy[i], deg + (-90 if row == 0 else 90) + rng.normal(0, .6), "cemetery", ref=ref, grow=0.02, inside=inner)
        put.areas.append({"geom": shapely.MultiPolygon([p]), "kind": "cemetery", "drop": "", "ref": ref})
    return done


# --- beaches --------------------------------------------------------------------------------------------------------------------------
UMBRELLAS = [("beach_umbrella_blue", 0, 4), ("beach_umbrella_red", 0, 3), ("beach_umbrella_green", 0, 2), ("beach_umbrella_orange", 0, 3)]


DRY = 0.7        # m over the sea, where it has no tides


def dry_above(lon: float, lat: float) -> float:
    """From what height (m over the mean sea) a beach stays dry at the highest spring tide: nothing stands below that."""
    if lon < -12 and lat < 31:
        return 1.7                                                    # the Canary Islands
    if lat > 42.8 and lon < -1:
        return 2.6                                                    # the Bay of Biscay
    if lon < -5.6:
        return 2.3 if lat > 38 else 2.1                               # Galicia and Portugal; the Gulf of Cadiz
    return DRY                                                        # the Mediterranean


def beach(g, ref, sea: Near, houses: Near, put: Places, height_at=None, dry: float = DRY) -> dict:
    """Along the water: blocks of straw parasols with their beds, umbrellas that people brought, at the back of it bars, showers and wooden walks.
    A beach with no town behind it gets a few umbrellas only."""
    done = {"parasols": 0, "umbrellas": 0, "bars": 0}
    shore = sea.union(g, 30)
    if shore.is_empty:
        return done
    for p in polygons(g):
        if p.area < 1500:
            continue
        inner, rng = p.buffer(-1.0), seeded(ref, round(p.area), "beach")
        for edge in lines(shapely.intersection(shapely.boundary(shore), p.buffer(30))):
            edge = edge.simplify(1.0)
            if edge.length < 40:
                continue
            # stations along the water, each with the direction inland and how deep the sand is there
            def at(s, d):
                a, b = edge.interpolate(max(s - 12, 0)), edge.interpolate(min(s + 12, edge.length))
                t = np.array([b.x - a.x, b.y - a.y]) / max(math.dist((a.x, a.y), (b.x, b.y)), 1e-6)
                q, n = edge.interpolate(s), np.array([-t[1], t[0]])
                if shore.distance(shapely.Point(q.x + n[0] * 8, q.y + n[1] * 8)) < shore.distance(shapely.Point(q.x - n[0] * 8, q.y - n[1] * 8)):
                    n = -n
                if height_at is not None:                             # (from where the sand is dry)
                    out = np.array([q.x, q.y]) + n * np.arange(0, 48, 3.0)[:, None]
                    d += 3.0 * int(np.argmax(np.append(height_at(out) >= dry, True)))
                return np.array([q.x, q.y]) + n * d, math.degrees(math.atan2(-n[1], -n[0]))          # (the front looks at the sea)

            def far(x, y):                                            # (the coast of the map lies a few metres off here and there: not where the ground is as low as the water)
                if height_at is not None and height_at(np.array([[x, y]]))[0] < dry:
                    return 0.0
                return shore.distance(shapely.Point(x, y))

            def depth(s):
                d = 0.0
                while d < 160 and (d < 20 or p.contains(shapely.Point(at(s, d)[0]))):
                    d += 4
                return d
            town = lambda s: len(houses.ids(shapely.Point(at(s, 30)[0]), 130)) > 5
            s = float(rng.uniform(10, 60))
            next_bar = s + rng.uniform(40, 120)
            while s < edge.length - 10:
                deep = depth(s)
                if not town(s) or deep < 22:
                    if deep >= 12 and rng.random() < 0.25:
                        q, h = at(s, rng.uniform(5, min(deep - 4, 16)))
                        if far(*q) > 4:
                            done["umbrellas"] += put.add(pick(UMBRELLAS, rng.random())[0], *q, h + rng.normal(0, 25), "beach", ref=ref, grow=.4, inside=inner)
                    s += rng.uniform(12, 30)
                    continue
                if s >= next_bar:                                     # ---- a bar at the back, its walk to the water, a shower, the lifeguard
                    back = min(deep - 7, 75)
                    if back > 24:
                        for _ in range(4):
                            q, h = at(s, back)
                            if far(*q) > 4 and put.add("chiringuito", *q, h, "beach", ref=ref, grow=1.0, inside=inner):
                                done["bars"] += 1
                                break
                            back -= 3
                    put_walk(at, s + 9, deep, ref, put, p)
                    q, h = at(s + 12, max(min(deep - 6, 60), 14))
                    put.add("beach_shower", *q, h, "beach", ref=ref, inside=inner)
                    q, h = at(s + 15, 13)
                    if far(*q) > 6:
                        put.add("lifeguard_tower", *q, h, "beach", ref=ref, grow=.6, inside=inner)
                    if rng.random() < .6:
                        for k in range(int(rng.integers(4, 9))):
                            q, h = at(s + 19 + k * 2.1, 7.5)
                            if far(*q) > 4:
                                put.add("pedal_boat", *q, h + rng.normal(0, 3), "beach", ref=ref, inside=inner)
                    next_bar = s + rng.uniform(190, 290)
                wide, rows = int(rng.integers(8, 15)), int(min((deep - 14) // 3.9, rng.integers(3, 6)))
                block = rng.random() < 0.62 and rows >= 2
                x0 = 17 if block else 0
                if block:
                    for r in range(rows):
                        for k in range(wide):
                            q, h = at(s + k * 3.9, 11.5 + r * 3.9)
                            if far(*q) > 9:
                                done["parasols"] += put.add("beach_parasol_straw", *q, h, "beach", ref=ref, inside=inner)
                # people's own umbrellas: in front of the blocks few, between them many
                span, count = (wide * 3.9, wide // 3) if block else (rng.uniform(35, 70), 0)
                count = count or int(span * min(deep - 6, 26) / 32)
                for _ in range(count):
                    q, h = at(s + rng.uniform(0, span), 5 + (4 if x0 else min(deep - 10, 24)) * rng.random() ** 1.3)
                    if far(*q) > 4:
                        done["umbrellas"] += put.add(pick(UMBRELLAS, rng.random())[0], *q, h + rng.normal(0, 30), "beach", ref=ref, grow=.45, inside=inner)
                s += span + rng.uniform(5, 14)
    return done


def put_walk(at, s, deep, ref, put, p):
    """planks from the back of the beach to where the sand gets wet"""
    d = 10.0
    while d < min(deep - 1, 110):
        q, h = at(s, d)
        put.add("boardwalk", *q, h, "beach", ref=ref, grow=-0.05, inside=p)
        d += 3.0


# --- salt pans ------------------------------------------------------------------------------------------------------------------------
def salt_pans(ponds, lanes: Near, put: Places, colour=lambda g: None, patchy=lambda g: 0.0) -> int:
    """Ponds of a saltworks in the colours that the photo shows: the stronger the brine the redder, and where the salt falls out nearly white. Heaps of it
    stand beside the tracks, sluices in the banks."""
    geoms = [(q, r) for g, r in ponds for q in polygons(g) if q.area > 60]
    if not geoms:
        return 0
    near = Near([q for q, _ in geoms])
    for i, (q, ref) in enumerate(geoms):
        rng = seeded(ref, round(q.area), "salt")
        beside = [j for j in near.ids(q, 12) if j != i]
        rgb = colour(q)
        rgb = (150, 92, 84) if rgb is None else tuple(float(v) for v in rgb)
        dry = sum(rgb) / 3 > 158 or (sum(rgb) / 3 > 125 and patchy(q) > 45)     # (bare salt, or pale and in patches)
        put.areas.append({"geom": shapely.MultiPolygon([q]), "kind": "salt_pan" if dry else "brine", "drop": "water", "ref": ref, "red": rgb[0], "green": rgb[1], "blue": rgb[2]})
        for j in beside[:3]:
            if j > i:                                                 # the sluice in the bank between two ponds
                l = shapely.shortest_line(q, near.g[j])
                if 0.8 < l.length < 12:
                    m, a = l.interpolate(.5, normalized=True), math.degrees(math.atan2(l.coords[1][1] - l.coords[0][1], l.coords[1][0] - l.coords[0][0]))
                    put.add("salt_sluice", m.x, m.y, a, "salt", ref=ref)
        if dry and rng.random() < .5:
            xy = shapely.get_coordinates(q.exterior.segmentize(6.0))
            for x, y in xy[rng.permutation(len(xy))[:4]]:
                put.round("heap_salt", x, y, rng.uniform(1.0, 1.9), "salt", ref)
    # the store: a row of great heaps on the bare ground next to the small ponds
    small = [q for q, _ in geoms if q.area < 15000] or [q for q, _ in geoms]
    works = shapely.union_all([q.buffer(35) for q in small]).difference(shapely.union_all([q.buffer(1.5) for q, _ in geoms]))
    for w in polygons(works):
        rng, ref, n = seeded(round(w.area), "store"), geoms[0][1], 0
        x0, y0, x1, y1 = w.bounds
        room = w.buffer(-9)
        if room.is_empty:
            continue
        want = int(np.clip(w.area / 20000, 1, 7))
        for _ in range(400):
            q = shapely.Point(rng.uniform(x0, x1), rng.uniform(y0, y1))
            if n < want and room.contains(q) and len(lanes.ids(q, 40)):
                n += put.round("heap_salt", q.x, q.y, rng.uniform(5.5, 9.0), "salt", ref)
    return len(geoms)


# --- landfills ------------------------------------------------------------------------------------------------------------------------
def landfill(g, ref, put: Places, slope_at, colour=lambda g: None, litter=lambda x, y: 0.0) -> int:
    """Where waste is tipped now (where the photo shows litter, else flat and bare): open waste with the compactor on it, lorries beside it, a net against the wind; gas wells on the finished part."""
    n = 0
    for p in polygons(g):
        inner, rng = p.buffer(-12), seeded(ref, round(p.area), "waste")
        if p.area < 4000 or inner.is_empty:
            continue
        x0, y0, x1, y1 = inner.bounds
        radius = float(np.clip(math.sqrt(p.area) / 9, 9, 34))
        gap = max(radius, math.sqrt(inner.area / 700))
        spots = [(x + gap * .3 * rng.uniform(-1, 1), y + gap * .3 * rng.uniform(-1, 1)) for x in np.arange(x0 + gap / 2, x1, gap) for y in np.arange(y0 + gap / 2, y1, gap)]
        spots = [q for q in spots if inner.contains(shapely.Point(q))]
        spots.sort(key=lambda q: slope_at(*q, 20.0) + 0.1 * rng.random())

        def green(q):
            c = colour(shapely.Point(q).buffer(radius * .7))
            return 0.0 if c is None else max(float(c[1]) - float(c[0]), 0.0)
        best = lambda q: 3 * slope_at(*q, 20.0) + green(q) / 25 - max(litter(*q), 0.0) / 10
        spots = sorted(spots[:400], key=best) + spots[400:]
        for x, y in spots[:120]:
            face = shapely.Point(x, y).buffer(radius)
            if not inner.covers(face) or not put.free(face):
                continue
            put.things.append({"geom": shapely.Point(x, y), "model": "waste_tip", "heading": round(rng.uniform(0, 360), 1), "size": round(radius, 1), "group": "landfill",
                               "source": "estimated", "ref": ref, "length": 2 * radius, "width": 2 * radius})
            put.add("landfill_compactor", x + radius * .3, y, rng.uniform(0, 360), "landfill", ref=ref)
            put.take(face)
            wind = rng.uniform(0, 2 * math.pi)
            arc = shapely.LineString([(x + math.cos(wind + t) * (radius + 9), y + math.sin(wind + t) * (radius + 9)) for t in np.linspace(-.9, .9, 15)])
            if inner.covers(arc) and put.free(arc.buffer(.5)):
                put.lines.append({"geom": arc, "kind": "litter_net", "height": 5.0, "ref": ref})
                put.take(arc.buffer(.5))
            for _ in range(40):
                a = rng.uniform(0, 2 * math.pi)
                if put.add("dump_truck", x + math.cos(a) * (radius + 6), y + math.sin(a) * (radius + 6), math.degrees(a) + rng.choice([0, 90, 180]), "landfill", ref=ref, grow=.6, inside=p):
                    break
            n += 1
            break
        for _ in range(60):
            q = spots[int(rng.integers(len(spots)))] if spots else None
            if q and slope_at(*q, 8.0) < .15 and put.add("waste_bales", *q, (h := rng.uniform(0, 180)), "landfill", ref=ref, inside=inner):
                for k in range(1, int(rng.integers(3, 7))):
                    put.add("waste_bales", q[0] + math.cos(math.radians(h)) * 2.7 * k, q[1] + math.sin(math.radians(h)) * 2.7 * k, h, "landfill", ref=ref, grow=.02, inside=inner)
                break
        for x in np.arange(x0 + rng.uniform(5, 30), x1, 48.0):
            for y in np.arange(y0 + rng.uniform(5, 30), y1, 48.0):
                put.add("landfill_gas_well", x + rng.normal(0, 5), y + rng.normal(0, 5), rng.uniform(0, 360), "landfill", ref=ref, inside=inner)
    return n


# --- windmills ------------------------------------------------------------------------------------------------------------------------
def windmills(mapped, houses, height_at) -> list[tuple]:
    """(outline, id, source) of the old mills: those that the map calls so, and the round towers of a mill's size that stand in a row on a hill (not every
    source of the map says what such a building is)."""
    out, round_ones = [], []
    tagged = Near([g for g, _ in mapped])
    for g, kind, name, ref in houses:
        for p in polygons(g)[:1]:
            tower = len(p.exterior.coords) > 7 and 4 * math.pi * p.area / p.length ** 2 > 0.9 and 18 < p.area < 80
            if len(tagged.ids(p)) or (tower and MILL.search(name or "")):
                out.append((p, ref, "osm"))
            elif tower and kind in ("yes", "tower", "") :
                round_ones.append((p, ref))
    for g, ref in mapped:
        if g.geom_type == "Point" and not any(g.distance(p) < 6 for p, *_ in out):
            out.append((g.buffer(3.5), ref, "osm"))
    if not round_ones:
        return out
    c = np.array([(p.centroid.x, p.centroid.y) for p, _ in round_ones])
    gap = np.hypot(c[:, None, 0] - c[None, :, 0], c[:, None, 1] - c[None, :, 1])
    a = np.linspace(0, 2 * math.pi, 16, endpoint=False)
    for i, (p, ref) in enumerate(round_ones):
        ring = height_at(c[i] + 160 * np.column_stack([np.cos(a), np.sin(a)]))
        if (gap[i] < 400).sum() >= 3 and float(height_at(c[i:i + 1])[0] - ring.mean()) > 6:
            out.append((p, ref, "estimated"))
    return out


# --- lifts ---------------------------------------------------------------------------------------------------------------------------
# kind: height of the rope on a mast, over the ground between masts at least, sag per metre of span, metres between carriers, model of a station
ROPE = {"chair_lift": (10.5, 7.0, .018, 22, "lift_station"), "gondola": (13.0, 8.0, .018, 75, "gondola_station"), "cable_car": (32.0, 14.0, .03, 0, "gondola_station"),
        "drag_lift": (7.5, 4.4, .012, 15, "")}


def rope_heights(xy, ground, fixed, kind):
    """Heights of the rope over the ground at the supports, so that what hangs on it clears the ground. fixed: {support: height}"""
    base, clear, sag, *_ = ROPE[kind]
    h = np.array([fixed.get(i, base) for i in range(len(xy))], float)
    z = ground(xy)
    for _ in range(40):
        worst = 0.0
        for i in range(len(xy) - 1):
            span = float(np.hypot(*(xy[i + 1] - xy[i])))
            t = np.linspace(.05, .95, 19)
            rope = (z[i] + h[i]) * (1 - t) + (z[i + 1] + h[i + 1]) * t - 4 * sag * span * t * (1 - t)
            need = np.full(len(t), clear)
            for j, d in ((0, t * span), (len(xy) - 1, (1 - t) * span)):   # (it comes down to a station)
                if j in (i, i + 1) and j in fixed:
                    need = np.where(d < .25 * span, 0, np.minimum(need, 3.6 + d * .15))
            short = need - (rope - ground(xy[i] + np.outer(t, xy[i + 1] - xy[i])))
            k = int(short.argmax())
            if short[k] > .05:
                worst = max(worst, short[k])
                for j, share in ((i, 1 - t[k]), (i + 1, t[k])):
                    if j not in fixed:
                        h[j] = min(h[j] + short[k] * max(share, .3), {"cable_car": 90, "gondola": 24}.get(kind, 18))
        if worst < .05:
            break
    return h


def lift(g, r, pylons: Near, towers, houses: Near, ground, put: Places) -> bool:
    tags = json.loads(r["tags"] or "{}")
    kind = {"mixed_lift": "gondola", "t-bar": "drag_lift", "j-bar": "drag_lift", "platter": "drag_lift", "rope_tow": "drag_lift"}.get(tags.get("aerialway"), tags.get("aerialway"))
    line = max(lines(g), key=lambda l: l.length, default=None)
    if kind not in ROPE or line is None or line.length < 60 or tags.get("abandoned") == "yes":
        return False
    at = sorted({round(line.project(pylons.g[i]), 1) for i in pylons.ids(line, 8)})
    if kind != "cable_car":                                           # where no pylons are mapped: at the bends of the line, and every 90 m
        gaps = [(a, b) for a, b in zip([0.0, *at], [*at, line.length]) if b - a > 260]
        for a, b in gaps:
            bends = [a, *(s for q in line.coords[1:-1] if a + 15 < (s := round(line.project(shapely.Point(q)), 1)) < b - 15), b]
            for c, d in zip(bends, bends[1:]):
                k = max(1, round((d - c) / 90))
                at += [c + (d - c) * (j + 1) / k for j in range(k)]
        at = sorted(set(at))
    at = [0.0, *(s for s in at if 12 < s < line.length - 12), line.length]
    at = [s for i, s in enumerate(at) if i == 0 or s - at[i - 1] > 8]
    at[-1] = line.length
    xy = np.array([line.interpolate(s).coords[0] for s in at])
    what, fixed = ["station", *["mast"] * (len(at) - 2), "station"], {}
    model = ROPE[kind][4]
    for i, q in enumerate(xy):
        here = shapely.Point(q)
        tower = next((rope for f, rope in towers if f.buffer(4).contains(here)), None)
        if tower is not None:
            what[i], fixed[i] = "tower", tower
            continue
        if what[i] == "mast":
            continue
        fixed[i] = 5.0 if model == "gondola_station" else 4.6
        n = xy[1] if i == 0 else xy[-2]
        heading = math.degrees(math.atan2(n[1] - q[1], n[0] - q[0]))
        if not model:
            what[i], fixed[i] = "mast", 4.5
            continue
        seat = footprint(*q, heading, *SIZE[model])
        under = [houses.g[j] for j in houses.ids(seat)]
        if any(h.area > 900 for h in under):                          # a great hall of its own
            what[i] = "building"
            continue
        put.areas += [{"geom": shapely.MultiPolygon(polygons(h.buffer(.3))), "kind": "lift_station", "drop": "buildings", "ref": r["osm_id"]} for h in under]
        put.add(model, *q, heading, "lift", "osm", r["osm_id"], force=True)
    h = rope_heights(xy, ground, fixed, kind)
    for q, w in zip(xy, what):
        if w == "mast":
            put.take(shapely.Point(q).buffer(1.2))
    try:
        seats = int(float(str(tags.get("aerialway:occupancy", "")).split(";")[0]))
    except ValueError:
        seats = 0
    put.lines.append({"geom": shapely.LineString(xy), "kind": kind, "height": float(h.max()), "ref": r["osm_id"], "heights": ",".join(f"{v:.2f}" for v in h),
                      "supports": ",".join(what), "spacing": float(ROPE[kind][3]), "sag": ROPE[kind][2], "seats": seats})
    return True


def _litter(ws):
    """How much a place looks like open waste in the photo: rough and grey (about 10), where earth and grass are smooth or brown (below 0)."""
    p = ws.norm("ortho.tif")
    if not p.exists():
        return lambda x, y: 0.0
    ds = rasterio.open(p)

    def at(x, y, half=20.0):
        a = ds.read([1, 2, 3], window=rasterio.windows.from_bounds(x - half, y - half, x + half, y + half, ds.transform), boundless=True, fill_value=0).astype(float)
        if a.shape[1] < 3 or a.shape[2] < 3:
            return 0.0
        v, u = np.gradient(a.mean(axis=0), ds.res[0] * 2)      # (per half metre, whatever the photo's resolution)
        return float(np.hypot(u, v).mean() - (a.max(axis=0) - a.min(axis=0)).mean())
    return at


def _patchy(ws):
    """How far the light and the dark parts of an outline lie apart in the photo (0 to 255); brine is even, drying ground is not."""
    p = ws.norm("ortho.tif")
    if not p.exists():
        return lambda g: 0.0
    ds = rasterio.open(p)

    def spread(g):
        inner = g.buffer(-4)
        if inner.is_empty:
            return 0.0
        try:
            w = rasterio.features.geometry_window(ds, [inner])
        except rasterio.errors.WindowError:
            return 0.0
        a = ds.read([1, 2, 3], window=w).mean(axis=0)
        a = a[rasterio.features.geometry_mask([inner], a.shape, ds.window_transform(w), invert=True) & (a > 0)]
        return float(np.subtract(*np.percentile(a, (90, 10)))) if len(a) > 12 else 0.0
    return spread


def _canopy(ws):
    """(x, y) -> height of the trees there by the canopy map, 0 where there is none"""
    p = ws.norm("forest.tif")
    if not p.exists():
        return lambda x, y: 0.0
    with rasterio.open(p) as ds:
        a, t = ds.read(1), ds.transform

    def at(x, y):
        c, r = int((x - t.c) / t.a), int((y - t.f) / t.e)
        return float(a[r, c]) if 0 <= r < a.shape[0] and 0 <= c < a.shape[1] and a[r, c] < 90 else 0.0
    return at


# --- the build step -----------------------------------------------------------------------------------------------------------------
def run(ws, log) -> dict:
    db = ws.db_path
    if not db.exists():
        return {"skipped": "no database"}
    drop(db, LAYERS)
    have = set(pyogrio.list_layers(db)[:, 0])
    rural: dict[str, list] = {}
    for layer in ("osm_rural_areas", "osm_rural_lines", "osm_rural_points"):
        for g, r in _rows(db, layer, ["osm_id", "kind", "tags"]):
            # (a source can hold one thing under two of its themes, as land and as water)
            if not any(r["osm_id"] == o["osm_id"] and g.equals(h) for h, o in rural.get(r["kind"], [])):
                rural.setdefault(r["kind"], []).append((g, r))
    fields = set(pyogrio.read_info(db, layer="osm_buildings")["fields"]) if "osm_buildings" in have else set()
    houses = [(g, r.get("building") or "yes", r.get("name") or "", r["osm_id"])
              for g, r in _rows(db, "osm_buildings", [c for c in ("osm_id", "building", "name") if c in fields])]
    marks = [(g, r) for g, r in _rows(db, "landmarks", ["id", "rope_m"] if "landmarks" in have and "rope_m" in pyogrio.read_info(db, layer="landmarks")["fields"] else ["id"])]
    height_at = ground_of(ws)
    mills = windmills([(g, r["osm_id"]) for g, r in rural.get("windmill", [])], houses, height_at)
    marked = Near([g for g, _ in marks])
    mills = [m for m in mills if not len(marked.ids(m[0]))]
    gone = {ref for _, ref, _ in mills}
    graves = [(g, r["osm_id"]) for g, r in rural.get("cemetery", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    beaches = [(g, r["osm_id"]) for g, r in rural.get("beach", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    ponds = [(g, r["osm_id"]) for g, r in rural.get("salt_pond", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    dumps = [(g, r["osm_id"]) for g, r in rural.get("landfill", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    lifts = rural.get("lift", [])
    if not (mills or graves or beaches or ponds or dumps or lifts):
        log("  no cemeteries, beaches, salt pans, landfills, windmills or lifts here")
        return {"things": {}}
    # ---- what nothing may stand on
    everywhere = Near([g for g, *_ in houses])
    strips = Near([g for g, _ in graves])
    streets, lanes = street_areas(db), lane_areas(db)
    solid = [g.buffer(0.5) for g, _, _, ref in houses if ref not in gone and not (len(strips.ids(g)) and is_strip(g))]
    solid += [g.buffer(0.6) for g in streets] + [g.buffer(0.4) for g in lanes] + [g.buffer(1.1) for g, _ in _rows(db, "osm_paths", [])]
    solid += [g.buffer(0.5) for g, r in _rows(db, "osm_land", ["grp"]) if r["grp"] == "water"] + [g.buffer(0.5) for g, _ in _rows(db, "water_bodies", ["id"])]
    solid += [g.buffer(1.0) for n in ("osm_waterways", "osm_railways", "osm_barriers", "plot_borders", "rural_lines") for g, _ in _rows(db, n, [])]
    solid += [g.buffer(1.0) for n in ("osm_greenhouses", "osm_pools", "osm_energy", "industry_areas", "station_areas", "motorway_areas", "grounds_areas") for g, _ in _rows(db, n, [])]
    solid += [g.buffer(1.5) for n in ("osm_power_supports", "osm_energy_points", "osm_masts", "industry_objects", "industry_lines", "station_objects", "motorway_objects",
                                      "grounds_objects", "osm_street_furniture") for g, _ in _rows(db, n, [])]
    solid += [g.buffer(0.9) for g, _ in _rows(db, "osm_trees", [])] + [g.buffer(1.0) for g, _ in marks]
    solid += [g.buffer(max(r["length"], r["width"]) / 2) for g, r in _rows(db, "rural_things", ["length", "width"])]
    put = Places(Near(solid))
    ways = Near([*streets, *lanes])
    # ---- what the map has in its very place, then what is estimated round it
    for p, ref, source in mills:
        c = p.centroid
        group = seeded(round(c.x / 1500), round(c.y / 1500), "wind").uniform(0, 360)     # (mills of a hill look the same way)
        size = float(np.clip(2 * math.sqrt(p.area / math.pi) / 7.0, .75, 1.35))
        put.areas.append({"geom": shapely.MultiPolygon([p.buffer(.3)]), "kind": "windmill", "drop": "buildings", "ref": ref})
        put.add("windmill", c.x, c.y, group + seeded(ref).normal(0, 12), "windmill", source, ref, size, force=True)
    pylons = Near([g.centroid for g, _ in rural.get("lift_pylon", [])])
    towers = [(g, float(r["rope_m"])) for g, r in marks if np.isfinite(r.get("rope_m", np.nan))]
    n_lift = sum(lift(g, r, pylons, towers, everywhere, height_at, put) for g, r in lifts)
    count = {"niches": 0, "tombs": 0, "parasols": 0, "umbrellas": 0, "bars": 0}
    walls = Near([g for n in ("osm_barriers", "plot_borders") for g, _ in _rows(db, n, [])])
    for g, ref in graves:
        for k, n in cemetery(g, ref, everywhere, ways, walls, put, _canopy(ws)).items():
            count[k] += n
    sea = Near([*load_sea(ws), *(g for g, _ in _rows(db, "water_bodies", []) if g.area > 30000)])
    to_lonlat = Transformer.from_crs(ws.crs, 4326, always_xy=True).transform
    for g, ref in beaches:
        dry = dry_above(*to_lonlat(*g.representative_point().coords[0]))
        for k, n in beach(g, ref, sea, everywhere, put, height_at, dry).items():
            count[k] += n
    n_pond = salt_pans(ponds, ways, put, _photo(ws), _patchy(ws))
    n_dump = sum(landfill(g, ref, put, steepness(ws), _photo(ws), _litter(ws)) for g, ref in dumps)
    text, num = object, float
    if put.things:
        table(db, "place_things", put.things, {"model": text, "heading": num, "size": num, "length": num, "width": num, "group": text, "source": text, "ref": text}, "Point", ws.crs)
    if put.lines:
        table(db, "place_lines", put.lines, {"kind": text, "height": num, "heights": text, "supports": text, "spacing": num, "sag": num, "seats": num, "ref": text}, "LineString", ws.crs)
    if put.areas:
        table(db, "place_areas", put.areas, {"kind": text, "drop": text, "ref": text, "red": num, "green": num, "blue": num}, "MultiPolygon", ws.crs)
    if put.trees:
        table(db, "place_trees", put.trees, {"species": text, "height": num, "ref": text}, "Point", ws.crs)
    by: dict[str, int] = {}
    for t in put.things:
        by[t["model"]] = by.get(t["model"], 0) + 1
    log(f"  {len(graves)} cemeteries ({count['niches']} blocks of niches, {count['tombs']} tombs), {len(beaches)} beaches ({count['parasols']} parasols, {count['umbrellas']} umbrellas, "
        f"{count['bars']} bars), {n_pond} salt ponds, {n_dump} landfills, {len(mills)} windmills, {n_lift} lifts")
    return {"cemeteries": len(graves), "beaches": len(beaches), "salt_ponds": n_pond, "landfills": n_dump, "windmills": len(mills), "lifts": n_lift, **count,
            "things": dict(sorted(by.items())), "outputs": [f"{ws.rel(db)}#{n}" for n, rows in zip(LAYERS, (put.things, put.lines, put.areas, put.trees)) if rows]}
