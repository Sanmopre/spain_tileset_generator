"""The working countryside: farmyards, bales, irrigation booms, quarries, firebreaks, pasture fences, huts and wells, and where animals live.

Reads   osm_rural_* (farmyards, quarries, cutlines, wells, squares), osm_buildings, the streets and tracks, water, barriers, plot_borders, trees,
        crop_fields; from the country's own steps: pastures and irrigated circles (`Pasture`, `Circle`).
Writes  rural_things    points with a model, the heading of its front (degrees, counter-clockwise from east) and a size
        rural_lines     cattle fences, sheep nets and dry-stone walls, with their gates left open for the model `farm_gate`
        firebreaks      strips where no tree stands
        animal_paths    one line per animal of a herd, through the places where it grazes
        bird_places     where birds live: an area with species and number

The places of yards, quarries, booms, firebreaks, pastures and mapped wells are data. What stands in a yard, the bales on the stubble, the fence of
a pasture and its herd are not in any source: they are estimated here, the same way in every run. Nothing overlaps: every thing is put
where its footprint is free of buildings, streets, water, trees, fences and of all things put before it.
"""
from __future__ import annotations

import json
import math
import zlib
from dataclasses import dataclass, field, replace

import numpy as np
import pyogrio
import shapely
from shapely import affinity

from .plots import Near, lane_areas, lines, pick, polygons, rnd, street_areas, table
from .roadnet import _rows, drop

LAYERS = ("rural_things", "rural_lines", "firebreaks", "animal_paths", "bird_places")
FARM = ("farm", "farm_auxiliary", "barn", "cowshed", "stable", "sty", "livestock", "agricultural")
# model: length along its front axis and width, m (tools/models/farm.py)
SIZE = {"tractor_red": (5.4, 2.5), "tractor_blue": (5.4, 2.5), "tractor_green": (5.4, 2.5), "farm_trailer": (7.4, 2.5), "baler": (4.6, 2.9),
        "disc_harrow": (2.6, 3.2), "bales_round_stack": (6.2, 2.8), "bales_square_stack": (5.0, 7.4), "bale_round": (1.6, 1.4), "bale_wrapped": (1.6, 1.4),
        "bale_square": (2.4, 1.3), "feed_silo": (3.4, 3.4), "grain_silo": (7.6, 7.6), "fuel_tank": (3.2, 1.6), "water_trough": (1.2, 3.4), "hay_feeder": (2.6, 2.6),
        "beehives": (1.0, 7.0), "stone_hut": (4.6, 5.2), "stone_chozo": (3.8, 3.6), "stone_well": (2.4, 3.4), "noria_pump": (3.6, 5.0),
        "excavator": (11.4, 3.6), "wheel_loader": (8.4, 3.2), "dump_truck": (8.0, 4.4), "conveyor": (19.0, 2.6), "crusher": (26.0, 22.0)}
SPAN, OVERHANG = 48.0, 13.0      # of a centre pivot, m
CIRCLE = 0.90                    # 4 pi area / perimeter^2 of a field that a boom waters


@dataclass
class Pasture:
    geom: object
    ref: str
    wooded: bool = False         # oaks over grass: the dehesa


@dataclass
class Country:
    """what the provider knows better than the map"""
    pastures: list = field(default_factory=list)
    irrigated: list = field(default_factory=list)     # (geometry, ref) of fields that are watered
    credits: list = field(default_factory=list)


def footprint(x, y, heading, length, width, grow=0.0):
    """the rectangle that a model takes, its front towards `heading` (degrees)"""
    b = shapely.box(-length / 2 - grow, -width / 2 - grow, length / 2 + grow, width / 2 + grow)
    return affinity.translate(affinity.rotate(b, heading, origin=(0, 0)), x, y)


class Ground:
    """What is free. `solid` never changes; things put down are remembered."""

    def __init__(self, solid: Near):
        self.solid = solid
        self.put: dict = {}

    def cells(self, g):
        x0, y0, x1, y1 = g.bounds
        return [(i, j) for i in range(int(x0 // 40), int(x1 // 40) + 1) for j in range(int(y0 // 40), int(y1 // 40) + 1)]

    def free(self, g) -> bool:
        if len(self.solid.tree.query(g, predicate="intersects")) if len(self.solid.g) else False:
            return False
        return not any(o.intersects(g) for c in self.cells(g) for o in self.put.get(c, ()))

    def take(self, g):
        for c in self.cells(g):
            self.put.setdefault(c, []).append(g)

    def place(self, things, model, x, y, heading, group, source="estimated", ref="", grow=0.4, inside=None, size=1.0) -> bool:
        f = footprint(x, y, heading, *(s * size for s in SIZE[model]), grow)
        if (inside is not None and not inside.covers(f)) or not self.free(f):
            return False
        self.take(f)
        things.append({"geom": shapely.Point(x, y), "model": model, "heading": round(heading % 360, 2), "size": size, "group": group, "source": source, "ref": ref})
        return True


def seeded(*key) -> np.random.Generator:
    return np.random.default_rng(zlib.crc32("|".join(map(str, key)).encode()))


# --- farmyards ----------------------------------------------------------------------------------------------------------------------
def yards(mapped, buildings) -> list[tuple]:
    """(ground, its buildings, id): the mapped farmyards, and farm buildings on their own with the ground round them"""
    out = [(p, k) for g, k in mapped for p in polygons(g) if p.area > 150]
    near = Near([p for p, _ in out])
    farm = [(g, k) for g, kind, k in buildings if kind in FARM and g.area > 60 and not len(near.ids(g))]
    if farm:
        groups = shapely.union_all([g.buffer(14) for g, _ in farm])
        for p in polygons(groups):
            out.append((p, "near " + min(k for g, k in farm if p.intersects(g))))
    solid = Near([g for g, *_ in buildings])
    return [(p, [solid.g[i] for i in solid.ids(p)], k) for p, k in out]


def along_walls(yard, houses, length, width, rng, tries=40):
    """places beside the buildings of a yard, then anywhere in it: (x, y, heading along the wall)"""
    edges = []
    for h in houses:
        for p in polygons(h):
            xy = shapely.get_coordinates(shapely.orient_polygons(p).exterior)
            edges += [(a, b) for a, b in zip(xy[:-1], xy[1:]) if math.dist(a, b) > length + 0.5]
    for _ in range(tries if edges else 0):
        a, b = edges[rng.integers(len(edges))]
        n = math.dist(a, b)
        d = (b - a) / n
        s, off = rng.uniform(length / 2, n - length / 2), width / 2 + rng.uniform(1.0, 2.2)
        p = a + d * s + np.array([d[1], -d[0]]) * off
        yield *p, math.degrees(math.atan2(d[1], d[0])) + (180 if rng.random() < 0.5 else 0)
    x0, y0, x1, y1 = yard.bounds
    turn = math.degrees(math.atan2(*(edges[0][1] - edges[0][0])[::-1])) if edges else 0.0
    for _ in range(tries):
        yield rng.uniform(x0, x1), rng.uniform(y0, y1), turn + 90 * rng.integers(4) + rng.normal(0, 8)


def furnish_yard(yard, houses, key, ground: Ground, things: list, livestock: bool):
    rng = seeded(key, "yard")
    big = yard.area
    tractor = lambda: f"tractor_{pick([('red', 0, 3), ('blue', 0, 3), ('green', 0, 3)], rng.random())[0]}"
    want = [tractor()]
    want += [m for m, p in (("farm_trailer", .75), ("disc_harrow", .55), ("baler", .35), ("fuel_tank", .5), ("feed_silo", .75 if livestock else .15),
                            ("bales_round_stack", .7), ("bales_square_stack", .35 if big > 1500 else 0), ("water_trough", .7 if livestock else .1),
                            ("hay_feeder", .5 if livestock else 0), ("grain_silo", .25 if big > 2500 and not livestock else 0)) if rng.random() < p]
    if big > 3000:
        want += [tractor(), "farm_trailer", "bales_round_stack"]
    if big < 500:
        want = want[:3]
    for m in want:
        length, width = SIZE[m]
        for x, y, h in along_walls(yard, houses, length, width, rng):
            if ground.place(things, m, x, y, h, "farmyard", ref=key, grow=0.7, inside=yard):
                break


# --- fields ---------------------------------------------------------------------------------------------------------------------------
def bales(fields, ground: Ground, things: list, share=0.4) -> int:
    """round or square bales in rows on the stubble, as the baler left them"""
    n = 0
    for g, r in fields:
        if r["species"] != "stubble" or g.area < 6000 or rnd(r["ref"], "bales") > share:
            continue
        rng = seeded(r["ref"], "bales")
        model = "bale_round" if rng.random() < 0.65 else "bale_square"
        a = r["row_angle"] if np.isfinite(r["row_angle"]) else 0.0
        inner = g.buffer(-6)
        if inner.is_empty:
            continue
        flat = affinity.rotate(inner, -a, origin=(0, 0))
        x0, y0, x1, y1 = flat.bounds
        every, apart = rng.uniform(26, 40), rng.uniform(15, 20)
        for j in range(int((y1 - y0) / apart)):
            s = x0 + rng.uniform(2, every)
            while s < x1:
                q = affinity.rotate(shapely.Point(s, y0 + (j + .5) * apart + rng.normal(0, .6)), a, origin=(0, 0))
                if inner.covers(q):
                    n += ground.place(things, model, q.x, q.y, a + rng.normal(0 if model == "bale_round" else 90, 9), "field", ref=r["ref"])
                s += every * rng.uniform(.8, 1.2)
    return n


def booms(circles, ground: Ground, things: list) -> int:
    """Centre pivots on round fields: the pyramid in the middle, spans of 48 m to the edge, stopped somewhere on their way round."""
    n = 0
    for g, ref in circles:
        for p in polygons(g):
            p = shapely.Polygon(p.exterior)
            c, r = p.centroid, math.sqrt(p.area / math.pi)
            if 4 * math.pi * p.area / p.length ** 2 < CIRCLE or not 85 < r < 700:
                continue
            spans = int((r - 4) // SPAN)
            tail = r - spans * SPAN > OVERHANG + 1
            a0 = 360 * rnd(ref, round(c.x), "boom")
            for k in range(72):                                      # (not over a building, a pole or a tree)
                a = a0 + k * 5
                d = math.cos(math.radians(a)), math.sin(math.radians(a))
                reach = spans * SPAN + (OVERHANG if tail else 1)
                strip = shapely.LineString([(c.x, c.y), (c.x + d[0] * reach, c.y + d[1] * reach)]).buffer(2.6)
                if ground.free(strip):
                    break
            else:
                continue
            ground.take(strip)
            ground.take(c.buffer(3))
            row = dict(heading=round(a % 360, 3), size=1.0, group="pivot", source="estimated", ref=ref)
            things.append({**row, "geom": c, "model": "pivot_centre"})
            for i in range(spans):
                things.append({**row, "geom": shapely.Point(c.x + d[0] * i * SPAN, c.y + d[1] * i * SPAN), "model": "pivot_span"})
            if tail:
                things.append({**row, "geom": shapely.Point(c.x + d[0] * spans * SPAN, c.y + d[1] * spans * SPAN), "model": "pivot_end"})
            for t in range(12):                                      # its pump, at the edge
                q = a0 + 40 + t * 23
                x, y = c.x + math.cos(math.radians(q)) * (r + 6), c.y + math.sin(math.radians(q)) * (r + 6)
                if ground.place(things, "noria_pump", x, y, q + 180, "pivot", ref=ref):
                    break
            n += 1
    return n


# --- quarries -------------------------------------------------------------------------------------------------------------------------
def quarries(mapped, ground: Ground, things: list, slope_at) -> int:
    """Heaps of sorted stone on the flat floor, with the machines between them. slope_at(x, y, r): steepness of the ground there"""
    n = 0
    for g, ref in mapped:
        for p in polygons(g):
            if p.area < 5000:
                continue
            rng, inner = seeded(ref, "quarry"), p.buffer(-8)
            if inner.is_empty:
                continue
            x0, y0, x1, y1 = inner.bounds

            def spots(tries, r):
                for _ in range(tries):
                    x, y = rng.uniform(x0, x1), rng.uniform(y0, y1)
                    if inner.covers(shapely.Point(x, y)) and slope_at(x, y, r) < 0.09:
                        yield x, y
            plant = None
            if p.area > 30000:
                for x, y in spots(150, 14):
                    h = rng.uniform(0, 360)
                    if ground.place(things, "crusher", x, y, h, "quarry", ref=ref, inside=inner):
                        plant = x, y, h
                        break
            heaps = 0

            def heap(x, y, r, kind):
                b = shapely.Point(x, y).buffer(r + 0.6)
                if not p.covers(b) or not ground.free(b):
                    return False
                ground.take(b)
                things.append({"geom": shapely.Point(x, y), "model": f"heap_{kind}", "heading": round(rng.uniform(0, 360), 1), "size": round(r, 2), "group": "quarry",
                               "source": "estimated", "ref": ref})
                return True
            if plant:                                                # under the three belts
                x, y, h = plant
                a = math.radians(h - 90)
                for (u, v), kind in (((10.5, 6.5), "gravel"), ((-10.5, 6.5), "sand"), ((0.0, 17.5), "grit")):
                    # (off the footprint of the plant itself: the belts end outside)
                    k = 1.0 + 5.2 / math.hypot(u, v)
                    heaps += heap(x + (u * math.cos(a) - v * math.sin(a)) * k, y + (u * math.sin(a) + v * math.cos(a)) * k, 5.0, kind)
            for x, y in spots(400, 6):
                if heaps >= min(4 + p.area / 9000, 26):
                    break
                heaps += heap(x, y, rng.uniform(3.5, 8.5), pick([("gravel", 0, 4), ("sand", 0, 3), ("grit", 0, 3), ("rock", 0, 2)], rng.random())[0])
            for m, share in (("excavator", 1.0), ("wheel_loader", 1.0), ("dump_truck", 1.0), ("conveyor", .5), ("dump_truck", .6), ("fuel_tank", .3)):
                if rng.random() < share and (p.area > 12000 or m != "conveyor"):
                    for x, y in spots(60, 5):
                        if ground.place(things, m, x, y, rng.uniform(0, 360), "quarry", ref=ref, grow=1.0, inside=inner):
                            break
            n += 1
    return n


# --- firebreaks, pastures ------------------------------------------------------------------------------------------------------------
def firebreaks(cut) -> list[dict]:
    out = []
    for g, r in cut:
        w = json.loads(r["tags"] or "{}").get("width", "")
        try:
            w = float(str(w).split()[0])
        except (ValueError, IndexError):
            w = 12.0
        out += [{"geom": l, "width": min(max(w, 4.0), 60.0), "ref": r["osm_id"]} for l in lines(g) if l.length > 15]
    return out


def outside(pastures: list[Pasture], pits: list) -> list[Pasture]:
    """Pastures end where a quarry begins, whatever the declared plot says."""
    if not pits:
        return pastures
    pits = shapely.union_all([g.buffer(5.0) for g in pits])
    return [replace(p, geom=q) for p in pastures if not (q := shapely.difference(p.geom, pits)).is_empty]


def under_trees(pastures: list[Pasture], trees: list) -> list[Pasture]:
    """The plots with a scatter of trees are dehesa too, whatever was declared."""
    if not trees or not pastures:
        return pastures
    plot, _ = shapely.STRtree(trees).query([p.geom for p in pastures], predicate="contains")
    n = np.bincount(plot, minlength=len(pastures))
    return [replace(p, wooded=p.wooded or bool(k > DEHESA * p.geom.area / 1e4)) for p, k in zip(pastures, n)]


DEHESA = 5.0   # trees to the hectare, from which on a pasture is one under trees
MIN_HALF_WIDTH = 12.0   # of an enclosure (m)


def merged(pastures: list[Pasture]) -> list[Pasture]:
    """Neighbouring plots under one use are one enclosure; tongues and slivers narrower than 24 m are left outside its fence."""
    if not pastures:
        return []
    out = []
    for wooded in (False, True):
        g = [p for p in pastures if p.wooded == wooded]
        if not g:
            continue
        for p in polygons(shapely.union_all([q.geom.buffer(1.0) for q in g]).buffer(-1.0 - MIN_HALF_WIDTH).buffer(MIN_HALF_WIDTH)):
            p = shapely.Polygon(p.exterior, [h for h in p.interiors if shapely.Polygon(h).area > 400]).simplify(1.5)
            if p.is_valid and p.area > 2500 and p.area > 15.0 * p.exterior.length:
                c = p.representative_point()
                out.append(Pasture(p, f"{c.x:.0f},{c.y:.0f}", wooded))
    return out


def enclose(pastures, tracks, keep_out: Near, mapped: Near, ground: Ground, things: list, lines_out: list) -> float:
    """The fence round every pasture: wire on posts, a sheep net or a dry-stone wall. It opens where a track crosses it, with a gate."""
    km, drawn = 0.0, Near([])
    ways = Near([g for g, _ in tracks])
    for p in pastures:
        rng = seeded(p.ref, "fence")
        kind, height = pick([("cattle_fence", 1.25, 4), ("sheep_net", 1.15, 4), ("dry_stone_wall", 1.05, 3 if p.wooded else 1)], rng.random())
        inside = max(polygons(p.geom.buffer(-0.8, join_style="mitre")), key=lambda q: q.area, default=None)
        if inside is None or inside.exterior.length < 80:
            continue
        ring = shapely.LineString(inside.exterior.coords)
        cuts, gates = [], []
        for i in ways.ids(ring, 0.0):
            x = shapely.intersection(ring, ways.g[i])
            for q in shapely.get_parts(x):
                if q.length > 14:
                    cuts.append(q.buffer(0.6))                        # a lane that runs along the fence
                elif q.length > 0.5:
                    s = ring.project(q.centroid)
                    gates.append(s)
        if not gates:
            gates = [rng.uniform(0, ring.length)]
        rest = ring
        taken = keep_out.union(ring, 1.0)
        rest = rest.difference(shapely.union_all([taken, mapped.union(ring, 2.0), drawn.union(ring, 1.2), *cuts]))
        for s in sorted(gates):
            s = min(max(s, 2.5), ring.length - 2.5)
            a, b = ring.interpolate(s - 2.2), ring.interpolate(s + 2.2)
            m = shapely.LineString([a, b])
            if m.length < 4.1 or rest.distance(m.interpolate(0.5, normalized=True)) > 3 and len(gates) > 0 and rest.is_empty:
                continue
            along = math.degrees(math.atan2(b.y - a.y, b.x - a.x))
            c = m.interpolate(0.5, normalized=True)
            if keep_out.ids(m.buffer(0.3)).size or not ground.free(m.buffer(0.3)):
                continue
            rest = rest.difference(m.buffer(0.35, cap_style="flat").union(shapely.Point(a).buffer(0.2)).union(shapely.Point(b).buffer(0.2)))
            things.append({"geom": c, "model": "farm_gate", "heading": round((along + 90) % 360, 2), "size": 1.0, "group": "pasture", "source": "estimated", "ref": p.ref})
            ground.take(m.buffer(0.4))
        new = [l for l in lines(rest) if l.length > 4]
        for l in new:
            lines_out.append({"geom": l, "kind": kind, "height": height, "ref": p.ref})
            ground.take(l.buffer(0.4))
            km += l.length / 1000
        drawn = Near([*drawn.g, *new])
    return km


def in_pastures(pastures, ground: Ground, things: list):
    """a trough and a feeder near the gate, now and then a hut or a well"""
    for p in pastures:
        rng, inner = seeded(p.ref, "things"), p.geom.buffer(-6)
        if inner.is_empty:
            continue
        x0, y0, x1, y1 = inner.bounds
        want = [m for m, q in (("water_trough", .8), ("hay_feeder", .45 if p.geom.area > 15000 else .2), ("stone_chozo" if rng.random() < .5 else "stone_hut", .22),
                               ("stone_well", .16), ("beehives", .10)) if rng.random() < q]
        for m in want:
            for _ in range(40):
                x, y = rng.uniform(x0, x1), rng.uniform(y0, y1)
                if ground.place(things, m, x, y, rng.uniform(0, 360), "pasture", ref=p.ref, grow=1.0, inside=inner):
                    break


# --- animals --------------------------------------------------------------------------------------------------------------------------
HERD = {"pig": (3.0, 45, 3.2), "cow": (1.4, 40, 6.5), "sheep": (9.0, 130, 1.9), "goat": (5.0, 50, 2.6)}   # per ha, at most, metres apart
WALK = {"pig": 14.0, "cow": 16.0, "sheep": 12.0, "goat": 16.0}                                              # how far the herd moves from one place to the next


def herds(pastures, ground: Ground, rows: list) -> int:
    """One herd to an enclosure: Iberian pigs and cattle under the oaks, sheep and cattle on open grass. Every animal gets the places where
    it grazes one after the other, as a line that it can walk without running into a tree, a wall or a trough."""
    n_herds = 0
    for p in pastures:
        rng, ha = seeded(p.ref, "herd"), p.geom.area / 1e4
        inner = p.geom.buffer(-3)
        if inner.is_empty or rng.random() < 0.15:                    # (empty: resting)
            continue
        species = pick([("pig", 0, 4), ("cow", 0, 3), ("sheep", 0, 3)] if p.wooded else [("sheep", 0, 5), ("cow", 0, 4), ("goat", 0, 1)], rng.random())[0]
        per, most, apart = HERD[species]
        n = int(np.clip(ha * per * rng.uniform(.6, 1.4), rng.integers(6, 14), most))
        shapely.prepare(inner)
        x0, y0, x1, y1 = inner.bounds
        start = next((q for q in ((rng.uniform(x0, x1), rng.uniform(y0, y1)) for _ in range(200)) if inner.contains(shapely.Point(q).buffer(2))), None)
        if start is None:
            continue
        way, stops = rng.uniform(0, 2 * math.pi), [np.array(start)]
        for _ in range(3):                                           # where the herd goes
            for _ in range(12):
                q = stops[-1] + WALK[species] * rng.uniform(.7, 1.3) * np.array([math.cos(way), math.sin(way)])
                way += rng.normal(0, .8)
                if inner.contains(shapely.Point(q)):
                    stops.append(q)
                    break
        made, there = 0, [[] for _ in stops]                         # (who stands where at each of the places)
        for k in range(n * 6):                                       # a loose spiral of places round the middle, none closer than `apart`
            if made >= n:
                break
            r, t = apart * 1.05 * math.sqrt(k + .5) * .92, k * 2.39996
            off = np.array([math.cos(t), math.sin(t)]) * r + rng.normal(0, apart * .13, 2)
            path: list = []
            for i, q in enumerate(stops):
                g = shapely.Point(q + off + rng.normal(0, apart * .13, 2))
                if not inner.contains(g) or not ground.free(shapely.LineString([path[-1], g]).buffer(.45) if path else g.buffer(1.0)):
                    if not path:
                        break
                    g = path[-1]                                     # it stays where it is while the others go on
                if any(g.distance(o) < apart * .6 for o in there[i]):
                    path = []
                    break
                path.append(g)
            if not path:
                continue
            for i, g in enumerate(path):
                there[i].append(g)
            if len(path) == 1:
                path.append(shapely.Point(path[0].x + .3, path[0].y))
            rows.append({"geom": shapely.LineString(path), "species": species, "ref": p.ref})
            made += 1
        n_herds += made > 0
    return n_herds


def birds(db, buildings, squares, water, rows: list) -> None:
    """storks on church towers, pigeons on squares, swifts over the roofs of a town, gulls over harbours"""
    around = lambda q, r: shapely.MultiPolygon([q.buffer(r, quad_segs=4)])
    for g, tags, ref in squares:
        if g.area > 250:
            rows.append({"geom": shapely.MultiPolygon(polygons(g)), "species": "pigeon", "count": int(np.clip(g.area / 90, 8, 60)), "ref": ref})
    towers = [(g, k) for g, kind, k in buildings if kind in ("church", "cathedral", "monastery", "bell_tower", "chapel", "convent")]
    for g, k in towers:
        if g.area > 80 and rnd(k, "stork") < 0.7:
            rows.append({"geom": shapely.MultiPolygon(polygons(g)), "species": "stork", "count": 1 + int(rnd(k, "pair") < .7), "ref": k})
    if buildings:
        xy = np.array([(g.centroid.x, g.centroid.y) for g, *_ in buildings])
        cell, count = np.unique(np.floor(xy / 300).astype(int), axis=0, return_counts=True)
        for (i, j), n in zip(cell, count):
            if n >= 45:
                rows.append({"geom": around(shapely.Point((i + .5) * 300, (j + .5) * 300), 140), "species": "swift", "count": int(np.clip(n / 6, 8, 30)),
                             "ref": f"{i},{j}"})
    for g, ref in water:
        c = g.representative_point()
        rows.append({"geom": around(c, 160), "species": "gull", "count": 14, "ref": ref})


# --- the build step --------------------------------------------------------------------------------------------------------------------
def steepness(ws):
    """slope_at(x, y, r) from the elevation model"""
    import rasterio
    try:
        ds = rasterio.open(ws.norm("dem_orthometric.tif"))
    except rasterio.errors.RasterioIOError:
        return lambda x, y, r: 0.0
    a, t = ds.read(1), ds.transform

    def z(x, y):
        c, r = int((x - t.c) / t.a), int((y - t.f) / t.e)
        return float(a[r, c]) if 0 <= r < a.shape[0] and 0 <= c < a.shape[1] else math.nan

    def at(x, y, r):
        v = np.array([z(x + dx * r, y + dy * r) for dx, dy in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1), (.7, .7), (-.7, .7), (.7, -.7), (-.7, -.7))])
        return float((v.max() - v.min()) / (2 * r)) if np.isfinite(v).all() and v.min() > -500 else 9.0
    return at


def run(ws, log, country: Country | None = None) -> dict:
    db, country = ws.db_path, country or Country()
    if not db.exists():
        return {"skipped": "no database"}
    drop(db, LAYERS)
    fields = set(pyogrio.read_info(db, layer="osm_buildings")["fields"]) if "osm_buildings" in set(pyogrio.list_layers(db)[:, 0]) else set()
    houses = []
    for g, r in _rows(db, "osm_buildings", [c for c in ("osm_id", "building", "cadastre_use") if c in fields]):
        kind = r.get("building") or "yes"
        houses.append((g, "farm" if kind in ("yes", "industrial") and r.get("cadastre_use") == "2_agriculture" else kind, r["osm_id"]))
    rural: dict[str, list] = {}
    for layer in ("osm_rural_areas", "osm_rural_lines", "osm_rural_points"):
        for g, r in _rows(db, layer, ["osm_id", "kind", "tags"]):
            rural.setdefault(r["kind"], []).append((g, r))
    if not rural and "osm_rural_areas" not in set(pyogrio.list_layers(db)[:, 0]):
        log("  no osm_rural_areas layer (the database is from an older version): run the osm step again")
    # ---- what nothing may stand on
    lanes = lane_areas(db)
    solid = [g.buffer(0.8) for g, *_ in houses] + [g.buffer(1.0) for g in street_areas(db)] + [g.buffer(0.7) for g in lanes]
    solid += [g.buffer(1.0) for g, r in _rows(db, "osm_land", ["grp"]) if r["grp"] == "water"] + [g.buffer(1.0) for g, _ in _rows(db, "water_bodies", ["id"])]
    solid += [g.buffer(1.5) for n in ("osm_waterways", "osm_railways", "osm_barriers", "plot_borders") for g, _ in _rows(db, n, [])]
    solid += [g.buffer(1.0) for n in ("osm_greenhouses", "osm_pools", "osm_energy", "industry_areas") for g, _ in _rows(db, n, [])]
    solid += [g.buffer(3.0) for n in ("osm_power_supports", "osm_energy_points", "osm_masts", "industry_objects", "industry_lines") for g, _ in _rows(db, n, [])]
    transport = [g.buffer(1.0) for n in ("station_areas", "motorway_areas") for g, _ in _rows(db, n, [])]         # (platforms, petrol stations)
    transport += [g.buffer(2.0) for n in ("station_objects", "station_lines", "motorway_objects", "motorway_lines") for g, _ in _rows(db, n, [])]
    solid += transport + [g.buffer(1.3) for g, _ in _rows(db, "osm_trees", [])]
    solid += [g.buffer(min(r["radius"], 1.6) if np.isfinite(r["radius"]) else 1.0) for g, r in _rows(db, "crop_trees", ["radius"])]
    solid += [g.buffer(1.0) for g, _ in _rows(db, "crop_rows", [])]
    ground = Ground(Near(solid))
    things: list[dict] = []
    fence_rows: list[dict] = []
    # ---- the map's own places first
    for kind, model in (("well", "stone_well"), ("trough", "water_trough"), ("beehives", "beehives")):
        for g, r in rural.get(kind, []):
            c = g.centroid
            for k in range(8):                                       # (its front to where there is room)
                if ground.place(things, model, c.x, c.y, 45 * k + 360 * rnd(r["osm_id"]), "mapped", "osm", r["osm_id"], grow=0.1):
                    break
    n_boom = booms(country.irrigated, ground, things)
    n_quarry = quarries([(g, r["osm_id"]) for g, r in rural.get("quarry", [])], ground, things, steepness(ws))
    breaks = firebreaks(rural.get("cutline", []))
    # ---- farmyards
    trees = [g for g, _ in _rows(db, "osm_trees", [])]
    pastures = country.pastures or [Pasture(g, r["osm_id"]) for g, r in rural.get("pasture", [])]
    sown = [Pasture(g, r["ref"]) for g, r in _rows(db, "crop_fields", ["ref", "species"]) if r["species"] in ("stubble", "fallow") and g.area > 5000]
    pits = [g for g, _ in rural.get("quarry", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    pastures, sown = outside(pastures, pits), outside(sown, pits)
    pastures = merged(under_trees(pastures, trees) + [p for p in under_trees(sown, trees) if p.wooded])   # (oaks on a field: grazed stubble)
    near = Near([p.geom for p in pastures])
    farm = yards([(g, r["osm_id"]) for g, r in rural.get("farmyard", [])], houses)
    for yard, its, key in farm:
        furnish_yard(yard, its, key, ground, things, livestock=bool(len(near.ids(yard, 150))))
    # ---- pastures: not under houses, in water or on somebody's crops
    n_street = Near([g.buffer(0.6) for g in street_areas(db)])
    houses_near = Near([g.buffer(1.5) for g, *_ in houses])
    wet = Near([g.buffer(1.0) for g, r in _rows(db, "osm_land", ["grp"]) if r["grp"] == "water"] + [g.buffer(1.0) for g, _ in _rows(db, "water_bodies", ["id"])] +
               [g.buffer(1.5) for n in ("osm_waterways", "osm_railways") for g, _ in _rows(db, n, [])] + [g.buffer(1.0) for g, _ in _rows(db, "osm_trees", [])])
    mapped = Near([g for n in ("osm_barriers", "plot_borders") for g, _ in _rows(db, n, [])])
    keep = Near([*n_street.g, *houses_near.g, *wet.g, *transport])
    km = enclose(pastures, [(g, 0) for g in lanes], keep, mapped, ground, things, fence_rows)
    in_pastures(pastures, ground, things)
    n_bales = bales([(g, r) for g, r in _rows(db, "crop_fields", ["ref", "species", "row_angle"])], ground, things)
    # ---- animals
    animals: list[dict] = []
    n_herds = herds(pastures, ground, animals)
    flocks: list[dict] = []
    squares = [(g, r["tags"], r["osm_id"]) for g, r in rural.get("square", []) if g.geom_type in ("Polygon", "MultiPolygon")]
    harbour = [(g, r["osm_id"]) for n in ("osm_waterworks", "osm_waterworks_areas") for g, r in _rows(db, n, ["osm_id", "kind"]) if r["kind"] in ("pier", "breakwater", "quay") and g.length > 60]
    birds(db, houses, squares, harbour[:40], flocks)
    text, num = object, float
    for t in things:
        t["length"], t["width"] = (2 * t["size"],) * 2 if t["model"].startswith("heap") else SIZE.get(t["model"], (0.0, 0.0))
    if things:
        table(db, "rural_things", things, {"model": text, "heading": num, "size": num, "length": num, "width": num, "group": text, "source": text, "ref": text}, "Point", ws.crs)
    if fence_rows:
        table(db, "rural_lines", fence_rows, {"kind": text, "height": num, "ref": text}, "LineString", ws.crs)
    if breaks:
        table(db, "firebreaks", breaks, {"width": num, "ref": text}, "LineString", ws.crs)
    if animals:
        table(db, "animal_paths", animals, {"species": text, "ref": text}, "LineString", ws.crs)
    if flocks:
        table(db, "bird_places", flocks, {"species": text, "count": num, "ref": text}, "MultiPolygon", ws.crs)
    count: dict[str, int] = {}
    for t in things:
        count[t["model"]] = count.get(t["model"], 0) + 1
    kinds: dict[str, int] = {}
    for a in animals + flocks:
        kinds[a["species"]] = kinds.get(a["species"], 0) + a.get("count", 1)
    log(f"  {len(farm)} farmyards, {n_boom} irrigation booms, {n_quarry} quarries, {len(breaks)} firebreaks, {len(pastures)} pastures with {km:.1f} km of fence, "
        f"{n_bales} bales; {n_herds} herds, animals {json.dumps(kinds)}")
    return {"farmyards": len(farm), "pivots": n_boom, "quarries": n_quarry, "firebreaks": len(breaks), "pastures": len(pastures), "fence_km": round(km, 2),
            "bales": n_bales, "things": dict(sorted(count.items())), "herds": n_herds, "animals": kinds, "credits": country.credits}
