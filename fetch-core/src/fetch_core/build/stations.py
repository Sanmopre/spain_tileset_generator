"""Railway stations and what stands on sidings: what stands where, for the tiler's layer stations.

Reads the platforms, stations, signals and buffer stops of the map (osm_transport_*) and the tracks (osm_railways). Platforms are fitted to the tracks beside
them; what a platform has on it, signals and parked trains are made up (estimated = 1), always the same for the same map. Trains stand only on tracks that no
train on its way anywhere needs: sidings, yards and depots. All running lines stay empty.

  station_objects   points: models of assets/transport and signs (kind; text), heading in degrees of the front (clockwise from north), base: what its foot
                    stands on: "platform", "rail" (head of the nearest rails) or "ground"; for trains x and y are the middle of a car, and ax .. by the places
                    of its two bogies on the track; wide: how much the model is stretched sideways
  station_areas     platforms (height: metres above the heads of the rails), and the ground that `drop` says the other layers leave empty
  station_lines     edges of the platforms towards a track, the platform on their left

It also completes osm_railways: which tracks have wires, where the map does not say so at all (its Overture edition never does)."""
from __future__ import annotations

import json
import math
import sqlite3
from collections import defaultdict
from dataclasses import dataclass, field

import numpy as np
import shapely
import shapely.ops
from pyproj import Transformer

from .. import config
from ..classes import parse_length
from .industry import chance, heading_of, rect, unit
from .osm import write_layer
from .roadnet import _rows, drop

LAYERS = ("station_objects", "station_areas", "station_lines")

EDGE = {"rail": 1.72, "tram": 1.42}          # from the middle of a track to the edge of its platform
HEIGHT = {"rail": 0.68, "tram": 0.28}        # platform above the heads of the rails
KEEP = 1.80                                  # canopies stay this far behind the edge: the masts of the wires stand there (3.2 m from the track)
CLEAR = 3.55                                 # from a parked car's track to the next one
CARS = {  # model: (length over the couplers, bogies before and behind the middle)
    "train_commuter_end": (22.7, 6.9, -9.2), "train_commuter_mid": (18.3, 7.0, -7.0), "train_highspeed_end": (25.8, 8.2, -8.7), "train_highspeed_mid": (25.1, 8.7, -8.7),
    "train_metro_end": (18.1, 5.6, -5.6), "train_metro_mid": (17.9, 5.6, -5.6), "train_tram_end": (10.7, 2.6, -1.9), "train_tram_mid": (7.7, 2.2, -2.2), "train_locomotive": (18.8, 5.2, -5.2),
    "train_flat": (19.6, 7.0, -7.0), "train_containers_a": (19.6, 7.0, -7.0), "train_containers_b": (19.6, 7.0, -7.0), "train_tank": (15.4, 4.9, -4.9), "train_hopper": (13.8, 4.1, -4.1), "train_covered": (16.5, 5.45, -5.45)}


@dataclass
class Track:
    line: shapely.LineString
    a: tuple
    b: tuple
    tags: dict
    osm_id: str
    parked: bool = False


@dataclass
class Plan:
    objects: list = field(default_factory=list)
    areas: list = field(default_factory=list)
    lines: list = field(default_factory=list)
    taken: list = field(default_factory=list)

    def add(self, kind, p, heading, base, r=0.5, shape=None, **more):
        """r: how much room it needs (shape: exactly that); False when something is there already"""
        s = shape if shape is not None else shapely.Point(p).buffer(r)
        if any(s.intersects(t) for t in self.taken):
            return False
        self.taken.append(s)
        self.objects.append({"kind": kind, "x": float(p[0]), "y": float(p[1]), "heading": heading % 360, "base": base, "estimated": 1, **more})
        return True


def kind_of(tags) -> str:
    return "tram" if tags.get("railway") == "tram" else "rail"


# --- the tracks ------------------------------------------------------------------------------------------------------------
def network(rows) -> tuple[list, dict]:
    """(tracks between the switches, node -> tracks): ways cut where another one touches them"""
    ways, count = [], defaultdict(int)
    key = lambda c: (round(c[0], 2), round(c[1], 2))
    for g, r in rows:
        for p in shapely.get_parts(g):
            c = shapely.get_coordinates(p)
            if len(c) > 1 and p.length > 0.5:
                ways.append((c, r))
                for k in {key(q) for q in c}:
                    count[k] += 1
    tracks, nodes = [], defaultdict(list)
    for c, r in ways:
        i0 = 0
        for i in range(1, len(c)):
            if i == len(c) - 1 or count[key(c[i])] > 1:
                line = shapely.LineString(c[i0:i + 1])
                if line.length > 0.01:
                    t = Track(line, key(c[i0]), key(c[i]), r, r["osm_id"])
                    tracks.append(t)
                    nodes[t.a].append(t)
                    nodes[t.b].append(t)
                i0 = i
    return tracks, nodes


def leaving(t: Track, node) -> np.ndarray:
    """unit vector along a track away from one of its ends"""
    c = shapely.get_coordinates(t.line)
    c = c if t.a == node else c[::-1]
    d = c[min(len(c) - 1, 2)] - c[0]
    return d / max(np.hypot(*d), 1e-9)


def running_lines(tracks, nodes, inside) -> set:
    """Ids of the tracks that trains pass on: those on the shortest ways from one end of the network at the edge of the map to another. A train does not turn
    round at a switch. inside: the area of the map, less its edge."""
    exits = [n for n, ts in nodes.items() if len(ts) == 1 and not inside.contains(shapely.Point(n))]
    exits += [n for n, ts in nodes.items() if len(ts) > 0 and any(t.tags.get("tunnel") for t in ts) and n not in exits]
    used = {id(t) for t in tracks if t.tags.get("tunnel") or t.tags.get("bridge") and t.tags.get("service") not in ("yard", "siding", "spur")}
    import heapq
    for start in exits:
        best, back, heap, k = {}, {}, [], 0
        for t in nodes[start]:
            heap.append((t.line.length, k, t, t.b if t.a == start else t.a, None))
            k += 1
        heapq.heapify(heap)
        ends = {}
        while heap:
            d, _, t, n, prev = heapq.heappop(heap)
            if (id(t), n) in best:
                continue
            best[(id(t), n)] = d
            back[(id(t), n)] = prev
            if n in exits and n != start and n not in ends:
                ends[n] = (t, n)
            came = -leaving(t, n)
            for q in nodes[n]:
                m = q.b if q.a == n else q.a
                if q is t or (id(q), m) in best or leaving(q, n) @ came < 0.55:
                    continue
                slow = 1.6 if q.tags.get("service") else 1.0
                heapq.heappush(heap, (d + q.line.length * slow, k, q, m, (id(t), n)))
                k += 1
        for t, n in ends.values():
            at = (id(t), n)
            while at:
                used.add(at[0])
                at = back[at]
    return used


# --- platforms -------------------------------------------------------------------------------------------------------------
def fit_platform(g, tracks, tree):
    """The polygon of a platform moved up to the tracks beside it and cut free of them; also its edges [(line with the platform on its left)]"""
    kind = "rail"
    near = [tracks[i] for i in tree.query(g, predicate="dwithin", distance=4.6)]
    near = [t for t in near if not t.tags.get("tunnel")]
    if near and all(kind_of(t.tags) == "tram" for t in near):
        kind = "tram"
    e = EDGE[kind]
    for t in near:
        by = t.line.intersection(g.buffer(4.6))
        for p in shapely.get_parts(by):
            if p.geom_type == "LineString" and p.length > 8:
                g = g.union(p.buffer(e + 1.6, cap_style="flat").intersection(g.buffer(2.6, join_style="mitre")))
    middle = shapely.union_all([t.line.buffer(e) for t in near]) if near else shapely.Polygon()
    g = g.difference(middle).buffer(-0.7, join_style="mitre").buffer(0.7, join_style="mitre").difference(middle).simplify(0.03)
    parts = [p for p in shapely.get_parts(shapely.make_valid(g)) if p.geom_type == "Polygon" and p.area > 14]
    out = []
    for p in parts:
        p = shapely.Polygon(p.exterior).difference(middle) if p.interiors else p
        p = max(shapely.get_parts(p), key=lambda q: q.area)
        edges = []
        band = shapely.union_all([t.line.buffer(e + 0.25, cap_style="flat") for t in near]) if near else shapely.Polygon()
        ring = shapely.geometry.polygon.orient(p, 1.0).exterior                          # counter-clockwise: the platform is on the left
        cut = ring.intersection(band)
        if not cut.is_empty:
            cut = shapely.line_merge(cut) if cut.geom_type != "LineString" else cut
            for q in shapely.get_parts(cut):
                if q.geom_type == "LineString" and q.length > 6:
                    edges.append(q if ring.project(q.interpolate(1.0)) >= ring.project(q.interpolate(0.5)) or q.length > ring.length * .45 else shapely.reverse(q))
        out.append((p, edges, kind))
    return out


def signpost(edge, s) -> tuple[np.ndarray, np.ndarray]:
    """(point, unit vector to the left) of a line at s"""
    a, b = (shapely.get_coordinates(edge.interpolate(min(max(v, 0), edge.length)))[0] for v in (s - 1.5, s + 1.5))
    d = (b - a) / max(np.hypot(*(b - a)), 1e-9)
    return shapely.get_coordinates(edge.interpolate(s))[0], np.array([-d[1], d[0]])


def furnish(plan, platform, edges, kind, name, solid, key, covered):
    """What stands on a platform: a row along its middle (tracks on both sides) or its back."""
    if not edges:
        return
    main = max(edges, key=lambda q: q.length)
    others = [q for q in edges if q is not main]
    L, n = main.length, int((main.length - 6) // 3)
    if n < 2:
        return
    rows = []
    for i in range(n + 1):
        s = 3 + (L - 6) * i / n
        p, left = signpost(main, s)
        ray = shapely.LineString([p + left * 0.05, p + left * 30]).intersection(platform)
        first = shapely.get_parts(ray)
        first = [q for q in first if q.geom_type == "LineString" and q.distance(shapely.Point(p)) < 0.4]
        w = first[0].length if first else 0.0
        far = shapely.Point(p + left * w)
        rows.append((p, left, w, any(q.distance(far) < 0.8 for q in others)))
    wide = float(np.median([r[2] for r in rows]))
    island = sum(r[3] for r in rows) > len(rows) / 2
    tram = kind == "tram"
    back = lambda w: w / 2 if island else min(w - 0.95, 5.2)
    step = (L - 6) / n                                                       # about 3 m
    stands = {}
    room = wide - 2 * KEEP if island else wide - KEEP - 0.2
    if not tram and L > 45 and room > 2.6:
        # roofs over the middle: every second place is a bay
        bays = min(max(int(L * (0.55 if covered else 0.3) / (2 * step)), 3), 16)
        i0 = max(1, int(n / 2 - bays))
        stretch = min(room / (6.4 if island else 3.4), 1.0)
        for b in range(bays):
            i = i0 + 2 * b
            if i >= n:
                break
            p, left, w, _ = rows[i]
            if abs(w - wide) > 1.2:
                continue
            at = p + left * (w / 2 if island else w - 0.4)
            across = room if island else room + 0.3
            shape = rect(*(at if island else at - left * (across / 2 - .2)), heading_of(*left) + 90, 2 * step - 0.05, across)
            if not solid_free(solid, shape) or any(shape.intersects(t) for t in plan.taken):
                continue
            ok = plan.add("canopy_island" if island else "canopy_side", at, heading_of(*left) + 90 if island else heading_of(*-left), "platform", 0.35, wide=float(stretch), long=float(2 * step / 6.0))
            if ok:
                stands[i] = "column"
    under_roof = {i + d for i in stands for d in (-1, 0, 1)}
    # the rest, place by place
    roof = [i for i in sorted(under_roof) if i not in stands and 0 <= i <= n]
    order = ["bench", "screen", "bench", "ticket", "vending", "bench", "clock", "bench"]
    wish = {i: order[j % len(order)] if j % len(order) not in (1, 3, 4, 6) or j < len(order) else "bench" for j, i in enumerate(roof)}
    if roof and wide > 6.2 and island and max(roof) + 3 < n and not tram:
        wish[max(roof) + 2] = "underpass"
    first = 1 + int(chance(key, "lamp") * 3)
    for i in range(n + 1):
        if i in wish or i in stands:
            continue
        if (i - first) % 7 == 0 and i not in under_roof:
            wish[i] = "lamp"
        elif (i - first) % 14 == 3 or n < 14 and i == n // 2:
            wish[i] = "sign"
        elif (i - first) % 14 == 9 and not tram and i not in under_roof and not roof:
            wish[i] = "shelter"
        elif (i - first) % 7 == 5:
            wish[i] = "bench"
    if tram and n > 3:
        wish = {i: k for i, k in wish.items() if k in ("lamp", "sign")} | {n // 2: "shelter"}
    if name and not any(k == "sign" for k in wish.values()):
        wish[n // 4] = "sign"
    if roof and name:
        wish[roof[len(roof) // 2]] = "sign"
    size = {"bench": (2.2, .8), "bin": (.5, .5), "screen": (2.1, .5), "ticket": (.9, .9), "vending": (1.0, .9), "clock": (.5, .5), "lamp": (.6, .6), "sign": (3.0, .3), "shelter": (4.4, 1.9), "underpass": (3.4, 7.6)}
    model = {"bench": "platform_bench", "bin": "platform_bin", "screen": "platform_screen", "ticket": "ticket_machine", "vending": "vending_machine", "clock": "platform_clock", "lamp": "platform_lamp",
             "sign": "name_sign", "shelter": "platform_shelter", "underpass": "underpass"}
    for i in sorted(wish):
        k = wish[i]
        p, left, w, _ = rows[i]
        long, deep = size[k]
        d = back(w)
        if w < 1.8 or d < (1.6 if k in ("lamp", "sign", "clock", "bin") else 2.2 if not tram else 1.5):
            continue
        at = p + left * d
        out = -left                                                             # they face the track of the main edge
        h = heading_of(*out)
        turn = 90 if k == "underpass" else 0
        shape = rect(*at, h + 90 - (0 if k != "underpass" else 90) if k != "underpass" else h + 90, long if k != "underpass" else deep, deep if k != "underpass" else long)
        if not platform.buffer(-0.12).contains(shape) or not solid_free(solid, shape):
            continue
        if k == "sign" and not name:
            continue
        more = {"text": name} if k == "sign" else {}
        if plan.add(model[k], at, h + turn, "platform", shape=shape, **more) and k == "bench":
            along = np.array([left[1], -left[0]])
            q = at + along * 1.35
            plan.add("platform_bin", q, h, "platform", 0.22) if platform.contains(shapely.Point(q)) else None


def solid_free(solid, shape) -> bool:
    return not len(solid.query(shape, predicate="intersects"))


def station_name(p, stations) -> str:
    near = sorted((g.distance(p), n) for g, n in stations if n)
    return near[0][1] if near and near[0][0] < 450 else ""


def made_up_platforms(stations, platforms, tracks, tree, solid, roads):
    """Stations whose platforms are not on the map: one along each outer side of the tracks there"""
    out = []
    for g, name in stations:
        c = g.centroid
        if any(p.distance(c) < 260 for p in platforms) or any(p.distance(c) < 260 for p, _ in out):
            continue
        near = [tracks[i] for i in tree.query(c, predicate="dwithin", distance=45) if kind_of(tracks[i].tags) == "rail" and not tracks[i].tags.get("tunnel") and not tracks[i].tags.get("bridge") and not tracks[i].parked]
        if not near:
            continue
        t = min(near, key=lambda q: q.line.distance(c))
        line = t.line
        s = line.project(c)
        a, b = max(0.0, s - 60), min(line.length, s + 60)
        if b - a < 50:
            continue
        ref = shapely.ops.substring(line, a, b)
        all_ = shapely.union_all([q.line.buffer(EDGE["rail"], cap_style="flat") for q in (tracks[i] for i in tree.query(ref, predicate="dwithin", distance=30))])
        for side in (1, -1):
            for off in np.arange(1.72, 26, 0.5):                      # out to where nothing but the platform is
                strip = shapely.Polygon(np.concatenate([shapely.get_coordinates(ref.offset_curve(side * (off + 0.02))), shapely.get_coordinates(ref.offset_curve(side * (off + 4.2)))[::-1]])) \
                    if ref.offset_curve(side * (off + 4.2)).geom_type == "LineString" and ref.offset_curve(side * (off + 0.02)).geom_type == "LineString" else None
                if strip is None or not strip.is_valid:
                    continue
                if strip.intersection(all_).area < 1:
                    if solid_free(solid, strip) and not strip.intersects(roads):
                        out.append((strip, name))
                    break
    return out


# --- parked trains ---------------------------------------------------------------------------------------------------------
def consist(kind, length, key, yard) -> list:
    """The cars of a train that fits on a track, front first: [(model, turned round)]"""
    r = chance(key, "set")
    total = lambda cs: sum(CARS[c][0] for c, _ in cs)
    sets = {"tram": ("train_tram_end", "train_tram_mid", (2, 4)), "metro": ("train_metro_end", "train_metro_mid", (1, 4)), "fast": ("train_highspeed_end", "train_highspeed_mid", (1, 6)), "commuter": ("train_commuter_end", "train_commuter_mid", (1, 3))}
    if kind in sets:
        end, mid, (few, many) = sets[kind]
        for n in range(many, few - 1, -1):
            cs = [(end, False)] + [(mid, False)] * n + [(end, True)]
            if total(cs) <= length:
                return cs + [(c, t) for c, t in cs] if 2 * total(cs) + 1 <= length and kind in ("commuter", "tram", "metro") and r < 0.4 else cs
        return []
    cars = ("train_containers_a", "train_containers_b", "train_flat") if r < .4 else ("train_tank",) if r < .6 else ("train_hopper",) if r < .8 else ("train_covered",)
    cs = [("train_locomotive", False)] if chance(key, "loco") < .45 and length > 60 else []
    want = length * (0.45 + 0.5 * chance(key, "long"))
    while len(cs) < 22:
        c = cars[int(chance(key, len(cs)) * len(cars))]
        if total(cs) + CARS[c][0] > want:
            break
        cs.append((c, chance(key, len(cs), "turn") < .5))
    return cs if len(cs) > 1 else []


def park(plan, tracks, tree, solid, crossings, key_share=0.72):
    """Trains on the tracks marked as parked"""
    cars = 0
    chains = []
    left = [t for t in tracks if t.parked and not t.tags.get("tunnel") and not t.tags.get("bridge")]
    lines = shapely.line_merge(shapely.MultiLineString([t.line for t in left])) if left else None
    parked = shapely.STRtree([t.line for t in left]) if left else None
    for line in shapely.get_parts(lines) if left else []:
        chains.append(line)
    for line in sorted(chains, key=lambda q: -q.length):
        mid = shapely.get_coordinates(line.interpolate(line.length / 2))[0]
        key = (round(mid[0]), round(mid[1]))
        if line.length < 34 or chance(*key) > key_share:
            continue
        t = left[int(parked.nearest(line.interpolate(line.length / 2)))]
        w = t.tags["railway"]
        gauge = t.tags["gauge"]
        if w not in ("rail", "light_rail", "tram", "subway") or gauge == gauge and gauge < 1400:
            continue
        around = [q for q in (tracks[i].line for i in tree.query(line, predicate="dwithin", distance=CLEAR)) if not line.buffer(0.05).contains(q)]
        # where a train may stand: far enough from every other track, off level crossings, bridges and buildings, and off the ends
        free = shapely.ops.substring(line, 6, line.length - 6)
        if around:
            free = free.difference(shapely.union_all([q.buffer(CLEAR) for q in around]))
        if crossings is not None:
            free = free.difference(crossings)
        bodies = solid.geometries[solid.query(line, predicate="dwithin", distance=1.75)]
        if len(bodies):
            free = free.difference(shapely.union_all([b.buffer(1.75) for b in bodies]))
        pieces = [q for q in shapely.get_parts(free) if q.geom_type == "LineString" and q.length > 30]
        many = len(parked.query(line.interpolate(line.length / 2).buffer(22), predicate="intersects"))
        for i, piece in enumerate(pieces):
            r = chance(*key, i, "kind")
            fast = gauge == gauge and 1430 < gauge < 1440 or "high" in t.tags.get("usage", "")
            kind = "tram" if w == "tram" else "metro" if w in ("subway", "light_rail") else "fast" if fast else "commuter" if t.tags.get("electrified") == "contact_line" and r < (.62 if many > 4 else .3) else "freight"
            cs = consist(kind, piece.length - 4, (*key, i), many > 4)
            L = sum(CARS[c][0] for c, _ in cs)
            if not cs:
                continue
            s = 2 + (piece.length - 4 - L) * chance(*key, i, "at")
            for c, turned in cs:
                l, front, rear = CARS[c]
                f, b = (rear, front) if turned else (front, rear)                 # (the bogie nearer to the start of the line)
                m = s + l / 2
                pa = shapely.get_coordinates(piece.interpolate(m - abs(f)))[0]
                pb = shapely.get_coordinates(piece.interpolate(m + abs(b)))[0]
                d = (pa - pb) / max(np.hypot(*(pa - pb)), 1e-9)                    # the train looks towards the start of the line
                c0 = pa - d * abs(f)
                body = rect(*c0, heading_of(*d), l - 0.6, 3.0)
                s += l
                if any(body.intersects(x) for x in plan.taken) or not solid_free(solid, body):
                    break                                                          # (cut short rather than through something)
                plan.add(c, c0, heading_of(*(-d if turned else d)), "rail", shape=body, ax=float(pa[0]), ay=float(pa[1]), bx=float(pb[0]), by=float(pb[1]))
                cars += 1
    return cars


# --- signals and the like ----------------------------------------------------------------------------------------------------
def beside(line, s, off, tree, tracks, least=2.0):
    """(point beside a track on either side, unit vector along) that keeps off all other tracks, or None"""
    p, left = signpost(line, s)
    for side in (-1, 1):
        q = p + left * side * off
        if all(tracks[i].line.distance(shapely.Point(q)) > least for i in tree.query(shapely.Point(q), predicate="dwithin", distance=least + .1)):
            return q, np.array([left[1], -left[0]])
    return None


def signals(plan, tracks, tree, platforms, points, used, solid):
    seen = []

    def put(kind, line, s, forward, off, r, gap):
        at = beside(line, s, off, tree, tracks, off - 0.05)
        if at is None:
            return False
        q, along = at
        pt = shapely.Point(q)
        if any(pt.distance(o) < gap for o in seen) or not solid_free(solid, pt.buffer(r)) or any(p.distance(pt) < 1 for p, _, _ in platforms):
            return False
        # it looks at the trains that come towards it
        if plan.add(kind, q, heading_of(*(-along if forward else along)), "rail", r):
            seen.append(pt)
            return True
    for g, r in points:
        if r["kind"] == "signal":
            i = tree.nearest(g)
            line = tracks[i].line
            t = json.loads(r["tags"] or "{}")
            put("signal_main" if "main" in str(t) or "combined" in str(t) else "signal_dwarf", line, line.project(g), t.get("railway:signal:direction") != "backward", 2.45, .4, 1.5)
    for p, edges, kind in platforms:
        if kind == "tram":
            continue
        for e in edges:
            m = e.interpolate(e.length / 2)
            line = tracks[tree.nearest(m)].line
            merged = _through(line, tracks, tree)
            a, b = sorted((merged.project(shapely.Point(e.coords[0])), merged.project(shapely.Point(e.coords[-1]))))
            for s, forward in ((b, True), (a, False)):
                for more in (14, 22, 32, 45):
                    v = s + more if forward else s - more
                    if 2 < v < merged.length - 2 and put("signal_main", merged, v, forward, 2.45, .4, 6):
                        break
    for t in tracks:                                                                   # a dwarf signal where a siding meets the line
        if t.parked and t.line.length > 60 and kind_of(t.tags) == "rail":
            for s, forward in ((t.line.length - 1, True), (1, False)):
                node = shapely.Point(t.line.coords[-1 if forward else 0])
                other = [q for q in (tracks[i] for i in tree.query(node, predicate="dwithin", distance=.05)) if q is not t]
                if len(other) < 2:
                    continue
                for more in range(20, 60, 5):                                        # back to where the tracks are far enough apart
                    if put("signal_dwarf", t.line, s - more if forward else s + more, forward, 1.95, .3, 2.5):
                        break


def _through(line, tracks, tree, most=140.0):
    """the line with what goes straight on at both ends"""
    cs = shapely.get_coordinates(line)
    for end in (0, 1):
        grown = 0.0
        while grown < most:
            c = cs if end else cs[::-1]
            tip, d = shapely.Point(c[-1]), c[-1] - c[-2]
            d = d / max(np.hypot(*d), 1e-9)
            best = None
            for i in tree.query(tip, predicate="dwithin", distance=.05):
                q = shapely.get_coordinates(tracks[i].line)
                for r in (q, q[::-1]):
                    if np.hypot(*(r[0] - c[-1])) < .06:
                        u = r[1] - r[0]
                        u = u / max(np.hypot(*u), 1e-9)
                        if u @ d > 0.9 and (best is None or u @ d > best[0]):
                            best = (u @ d, r)
            if best is None:
                break
            c = np.concatenate([c, best[1][1:]])
            grown += shapely.LineString(best[1]).length
            cs = c if end else c[::-1]
    return shapely.LineString(cs)


# --- wires ------------------------------------------------------------------------------------------------------------------
def electrify(rows, source) -> dict:
    """osm_id -> "contact_line" or "no" for tracks the map says nothing about. source: tracks of the national map, [(line, properties)].
    Trams, light railways and standard gauge always have wires; of the others, where the map says it of few tracks only, those of lines with two tracks and more."""
    out, known = {}, sum(bool(r["electrified"]) for _, r in rows) > 0.4 * len(rows)
    tree = shapely.STRtree([g for g, _ in source]) if source else None
    lines = shapely.STRtree([g for g, _ in rows]) if rows else None
    for g, r in rows:
        if r["electrified"]:
            continue
        m = g.interpolate(g.length / 2)
        said = [source[i][1].get("electrified") for i in tree.query(m, predicate="dwithin", distance=12)] if tree is not None else []
        said = [s for s in said if s]
        if said:
            out[r["osm_id"]] = "contact_line" if "yes" in said else "no"
        elif known:
            continue
        elif r["railway"] in ("tram", "light_rail") or r["gauge"] == r["gauge"] and 1430 < r["gauge"] < 1440:
            out[r["osm_id"]] = "contact_line"
        elif r["railway"] == "rail" and len(lines.query(m, predicate="dwithin", distance=9)) > 1:
            out[r["osm_id"]] = "contact_line"
    return out


def national(ws, name) -> list:
    """raw/transport/<name>.geojson of the fetcher, in the workspace's coordinates: [(geometry, properties)]"""
    p = ws.p("raw", "transport", f"{name}.geojson")
    if not p.exists():
        return []
    to = Transformer.from_crs(config.GEO_CRS, ws.crs, always_xy=True)
    out = []
    for f in json.loads(p.read_text(encoding="utf-8"))["features"]:
        g = shapely.force_2d(shapely.geometry.shape(f["geometry"]))
        out.append((shapely.transform(g, lambda xy: np.column_stack(to.transform(xy[:, 0], xy[:, 1]))), f["properties"]))
    return out


def km_posts(plan, posts, tracks, tree, solid):
    done = []
    for g, p in posts:
        if p["network"] != "rail" or any(k == p["km"] and g.distance(q) < 400 for q, k in done):
            continue
        near = tree.query(g, predicate="dwithin", distance=25)
        for i in sorted(near, key=lambda i: tracks[i].line.distance(g)):
            line = tracks[i].line
            at = beside(line, line.project(g), 2.55, tree, tracks, 2.5) if not tracks[i].tags.get("tunnel") and not tracks[i].tags.get("bridge") else None
            if at is not None and solid_free(solid, shapely.Point(at[0]).buffer(.3)) and plan.add("rail_km_post", at[0], heading_of(*-at[1]), "rail", .3, text=str(p["km"]), estimated=0):
                done.append((g, p["km"]))
                break


def make(rails, areas, lines, points, solid, roads, crossings, inside, posts=(), names=()) -> tuple[Plan, set]:
    """rails, areas, lines, points: [(geometry, fields)]; solid: buildings and the like; roads: carriageways (all of them); crossings: those at the level of the
    tracks; inside: the area less its edge"""
    plan = Plan()
    tracks, nodes = network(rails)
    if not tracks:
        return plan, set()
    tree = shapely.STRtree([t.line for t in tracks])
    houses = [(g, r) for g, r in solid]
    stations = [(g, r["name"]) for g, r in [*points, *areas] if r["kind"] == "station"]
    raw = [(g, r) for g, r in areas if r["kind"] == "platform"]
    for g, r in lines:
        if r["kind"] == "platform":
            raw.append((g.buffer(1.5, cap_style="flat"), r))
    # roofs and shelters that are on the map as buildings, on a platform: this layer draws its own
    ground = shapely.union_all([g for g, _ in raw]) if raw else shapely.Polygon()
    shapely.prepare(ground)
    gone, kept = [], []
    for g, r in houses:
        roof = r.get("building") in ("roof", "train_station", "transportation", "shed", "yes", "shelter") and ground.intersects(g) and ground.intersection(g).area > (0.35 if r.get("building") == "roof" else 0.75) * g.area
        (gone if roof else kept).append(g)
    solid = shapely.STRtree(kept)
    used = running_lines(tracks, nodes, inside)
    by = [t for t in tracks if len(raw) and any(g.dwithin(t.line, 4.6) and t.line.intersection(g.buffer(4.6)).length > 12 for g, _ in raw)]
    beside_platform = {id(t) for t in by}
    for t in tracks:
        t.parked = not t.tags.get("tunnel") and t.tags.get("service") != "crossover" and (t.tags.get("service") in ("yard", "siding", "spur") or id(t) not in used) and id(t) not in beside_platform \
            and id(t) not in ({id(q) for q in tracks if q.tags.get("bridge")})
    # what is next to a switch on the line belongs to the line: short links between tracks are crossovers
    for t in tracks:
        if t.parked and t.line.length < 34 and len(nodes[t.a]) > 1 and len(nodes[t.b]) > 1 and not t.tags.get("service"):
            t.parked = False
    todo = [(g, r["name"], r, False) for g, r in raw] + [(g, n, {"tags": "{}", "osm_id": ""}, True) for g, n in made_up_platforms(stations, [g for g, _ in raw], tracks, tree, solid, roads)]
    platforms, taken = [], shapely.Polygon()
    for g, name, r, guessed in sorted(todo, key=lambda q: -q[0].area):
        g = shapely.make_valid(g).difference(taken)
        blocks = kept_near(solid, g)
        if blocks:
            g = g.difference(shapely.union_all(blocks))
        t = json.loads(r["tags"] or "{}")
        for p, edges, kind in fit_platform(g, tracks, tree):
            if not edges:
                continue
            platforms.append((p, edges, kind))
            taken = taken.union(p.buffer(0.3))
            title = station_name(p, [(q, n) for q, n in stations]) or (name.split(" (")[0] if name else "")
            tall = parse_length(t.get("height"))
            plan.areas.append((p, {"kind": "platform", "osm_id": r["osm_id"], "name": title, "height": float(tall) if tall and .2 < tall < 1.3 else HEIGHT[kind], "drop": "trees,furniture,crops", "estimated": int(guessed)}))
            plan.lines += [(e, {"kind": "edge", "osm_id": r["osm_id"], "height": plan.areas[-1][1]["height"], "tram": int(kind == "tram")}) for e in edges]
            furnish(plan, p, edges, kind, title, solid, (r["osm_id"], round(p.centroid.x)), t.get("shelter") == "yes" or t.get("covered") == "yes" or bool(gone))
    plan.areas += [(g, {"kind": "no_building", "osm_id": "", "name": "", "height": np.nan, "drop": "buildings", "estimated": 0}) for g in gone]
    # buffer stops: mapped ones, and where a siding ends inside the map
    ends = [(shapely.Point(n), ts[0], n) for n, ts in nodes.items() if len(ts) == 1 and inside.contains(shapely.Point(n)) and not ts[0].tags.get("tunnel") and kind_of(ts[0].tags) == "rail"]
    marked = [g for g, r in points if r["kind"] == "buffer_stop"]
    for pt, t, n in ends:
        d = leaving(t, n)
        if t.line.length > 15 and (t.parked or any(m.distance(pt) < 4 for m in marked)) and solid_free(solid, pt.buffer(1.2)):
            plan.add("buffer_stop", np.array(n) + d * 1.6, heading_of(*d), "rail", 1.4)
    cars = park(plan, tracks, tree, solid, crossings)
    signals(plan, tracks, tree, platforms, points, used, solid)
    km_posts(plan, posts, tracks, tree, solid)
    # a hut for the relays near every station
    for p, edges, kind in platforms[:1] if platforms and platforms[0][2] == "rail" else []:
        c = shapely.get_coordinates(p.centroid)[0]
        for d in range(40, 160, 8):
            for side in (0, 1, 2, 3):
                e = max(edges, key=lambda q: q.length)
                a = signpost(e, e.length / 2)[1]
                along = np.array([a[1], -a[0]]) * (1 if side < 2 else -1)
                for off in (9, 13, 17, 22, 28):
                    q = c + along * (e.length / 2 + d - 30) + a * off * (1 if side % 2 else -1)
                    box = rect(*q, heading_of(*along), 3.4, 2.8)
                    if tree.query(box, predicate="dwithin", distance=2.6).size == 0 and solid_free(solid, box) and not box.intersects(roads) and plan.add("relay_hut", q, heading_of(*a), "ground", shape=box):
                        break
                else:
                    continue
                break
            else:
                continue
            break
    return plan, {t.osm_id for t in tracks if t.parked}


def kept_near(solid, g) -> list:
    return [b.buffer(0.3) for b in solid.geometries[solid.query(g, predicate="intersects")]]



def sports_grounds(db) -> list:
    """What the build step grounds has placed: nothing of a station or a motorway stands on a court, a playground or a crane. (The rest
    of a building site is free: many are the works on a line or a road.)"""
    out = [shapely.make_valid(g) for g, r in _rows(db, "grounds_areas", ["layer", "kind"]) if r["layer"] == "sports" or r["kind"] == "frame"]
    out += [g.buffer(max(r["radius"], 0.5) if r["radius"] == r["radius"] else 1.0) for g, r in _rows(db, "grounds_objects", ["radius"])]
    return out + [g.buffer(0.4) for g, _ in _rows(db, "grounds_lines", ["kind"])]


def run(ws, log) -> dict:
    db = ws.db_path
    drop(db, LAYERS)
    fields = ["osm_id", "railway", "usage", "service", "gauge", "electrified", "bridge", "tunnel", "layer"]
    rails = [(g, {k: ("" if v is None else v) if k not in ("gauge", "layer") else float("nan") if v is None else float(v) for k, v in r.items()}) for g, r in _rows(db, "osm_railways", fields)]
    if not rails:
        return {"tracks": 0}
    wires = electrify(rails, national(ws, "railways"))
    if wires:
        con = sqlite3.connect(db)
        try:
            for name in ("ST_IsEmpty", "ST_MinX", "ST_MaxX", "ST_MinY", "ST_MaxY"):     # named by the triggers of the spatial index, which no change of this column runs
                con.create_function(name, 1, lambda _: 0)
            con.executemany('UPDATE osm_railways SET electrified=? WHERE osm_id=?', [(v, k) for k, v in wires.items()])
            con.commit()
        finally:
            con.close()
        for _, r in rails:
            r["electrified"] = wires.get(r["osm_id"], r["electrified"])
    f = lambda t: [(shapely.make_valid(g) if t == "areas" else p, r) for g, r in _rows(db, f"osm_transport_{t}", ["osm_id", "kind", "name", "tags"]) for p in (shapely.get_parts(g) if t == "lines" else [g])]
    areas, lines, points = f("areas"), f("lines"), f("points")
    solid = [(shapely.make_valid(g), r) for g, r in _rows(db, "osm_buildings", ["building"])]
    solid += [(g.buffer(.4), {}) for layer in ("osm_barriers", "osm_power_supports", "osm_masts") for g, _ in _rows(db, layer, ["osm_id"])]
    solid += [(g.buffer((r["radius"] or 1) if r["radius"] == r["radius"] else 1), {}) for g, r in _rows(db, "industry_objects", ["radius"])]
    solid += [(g, {}) for g in sports_grounds(db)]
    ways = [(g, r) for g, r in _rows(db, "road_segments", ["width", "bridge", "tunnel"])] or [(g, r) for g, r in _rows(db, "osm_roads", ["width", "bridge", "tunnel"])]
    wide = lambda g, r: g.buffer((r["width"] if r["width"] == r["width"] else 6) / 2 + 1.0, cap_style="flat")
    on_ground = lambda r: not r.get("tunnel") and not r.get("bridge")
    roads = shapely.union_all([wide(g, r) for g, r in ways if on_ground(r)] or [shapely.Polygon()])
    crossings = shapely.union_all([roads] + [shapely.make_valid(g) for g, _ in _rows(db, "road_junctions", ["junction"])]) if ways else None
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    whole = next(shapely.geometry.shape(q["geometry"]) for q in aoi["features"] if q["properties"].get("role") == "buffered")
    to = Transformer.from_crs(config.GEO_CRS, ws.crs, always_xy=True)
    whole = shapely.transform(whole, lambda xy: np.column_stack(to.transform(xy[:, 0], xy[:, 1])))
    plan, parked = make(rails, areas, lines, points, solid, roads, crossings, whole.buffer(-25), national(ws, "km_posts"))
    if plan.objects or plan.areas:
        text = ("kind", "base", "text", "osm_id", "name", "drop")
        table = lambda v, keys: {k: np.array([r.get(k) or "" for r in v] if k in text else [int(r.get(k) or 0) for r in v] if k in ("estimated", "tram") else [float(r.get(k, 1.0 if k in ("wide", "long") else np.nan)) for r in v],
                                             dtype=object if k in text else np.int32 if k in ("estimated", "tram") else float) for k in keys}
        write_layer(db, "station_objects", [shapely.to_wkb(shapely.Point(o["x"], o["y"])) for o in plan.objects],
                    table(plan.objects, ("kind", "base", "text", "heading", "wide", "long", "ax", "ay", "bx", "by", "estimated")), "Point", ws.crs)
        write_layer(db, "station_areas", [shapely.to_wkb(g) for g, _ in plan.areas], table([m for _, m in plan.areas], ("osm_id", "kind", "name", "height", "drop", "estimated")), "MultiPolygon", ws.crs)
        write_layer(db, "station_lines", [shapely.to_wkb(g) for g, _ in plan.lines], table([m for _, m in plan.lines], ("osm_id", "kind", "height", "tram")), "LineString", ws.crs)
    counts = defaultdict(int)
    for o in plan.objects:
        counts[o["kind"]] += 1
    log(f"  stations: {sum(m['kind'] == 'platform' for _, m in plan.areas)} platforms, wires on {sum(v == 'contact_line' for v in wires.values())} more tracks, {dict(counts)}")
    return {"platforms": sum(m["kind"] == "platform" for _, m in plan.areas), "objects": dict(counts), "tracks_with_wires_added": sum(v == "contact_line" for v in wires.values()),
            "cars": sum(v for k, v in counts.items() if k.startswith("train_")), "outputs": [f"{ws.rel(db)}#{n}" for n in LAYERS]}
