"""One graph of streets out of the ways of the map: nodes where streets meet, and between two nodes one street with the
same lanes all along. Everything put right on the way is counted in Graph.fixes."""
from __future__ import annotations

import itertools
import re
from collections import Counter, defaultdict
from dataclasses import dataclass, field, replace

import numpy as np
import shapely

from ..classes import parse_length
from . import geom

# class: rank (who has priority), lanes in each direction (two-way street, one-way street), lane width, km/h
CLASSES = {
    "motorway": (13, 2, 2, 3.5, 120), "trunk": (12, 1, 2, 3.5, 90), "primary": (10, 1, 2, 3.3, 50),
    "secondary": (8, 1, 1, 3.25, 50), "tertiary": (6, 1, 1, 3.2, 50), "unclassified": (4, 1, 1, 3.0, 50),
    "residential": (3, 1, 1, 3.0, 30), "living_street": (2, 1, 1, 2.75, 20), "service": (1, 1, 1, 2.75, 20),
    "pedestrian": (0, 1, 1, 2.5, 10), "track": (0, 1, 1, 2.5, 20),
    "motorway_link": (11, 1, 1, 3.5, 60), "trunk_link": (11, 1, 1, 3.5, 60), "primary_link": (9, 1, 1, 3.4, 50),
    "secondary_link": (7, 1, 1, 3.3, 50), "tertiary_link": (5, 1, 1, 3.2, 50),
}
URBAN_SPEED = {"primary": 50, "secondary": 50, "tertiary": 50}
OPEN_SPEED = {"primary": 90, "secondary": 90, "tertiary": 90, "unclassified": 70}
SNAP = 2.5             # metres: a street that ends this near another one was meant to meet it
SPLIT = 30.0           # a street mapped with another lane count for less than this, between two equal pieces, is a slip of the pen
SIDEWALK = 0.8         # metres left free in front of a building
MIN_LANE = 2.4
YES = {"yes", "1", "true"}
_ends = itertools.count(1)


@dataclass
class Road:
    a: object                    # node ids: from ...
    b: object                    # ... to
    pts: np.ndarray
    osm: list
    cls: str
    name: str = ""
    nf: int = 1                  # lanes in the direction of the line
    nb: int = 1                  # lanes against it
    lw: float = 3.0
    counted: bool = False        # the number of lanes is in the map, not guessed
    shared: bool = False         # both directions use the same narrow strip
    speed: float = 50.0
    limit: bool = False          # the speed is in the map
    surface: str = ""
    bridge: str = ""
    tunnel: str = ""
    layer: float = 0.0
    access: str = ""             # "", private, no, destination, delivery...
    service: str = ""
    turns: tuple = ((), ())      # per direction: what the arrows of each lane say, right-most lane first
    bus: tuple = ((), ())        # per direction: numbers of the lanes only for buses and taxis
    park: tuple = (0.0, 0.0)     # metres of parking left and right of the lanes
    told: bool = False           # the map says something about parking
    width: float = 0.0           # carriageway width of the map, 0: not given
    ring: int = 0                # number of the roundabout it is part of
    urban: bool = True
    ends: tuple = field(default_factory=lambda: (next(_ends), next(_ends)))   # stay the same when streets are joined or turned

    @property
    def rank(self):
        return CLASSES[self.cls][0]

    @property
    def oneway(self):
        return self.nb == 0

    @property
    def lanes(self):
        return self.nf + self.nb

    @property
    def level(self):
        return (bool(self.bridge), bool(self.tunnel) and self.tunnel != "building_passage", self.layer)

    @property
    def half(self):
        """half of the lanes, without edges and parking"""
        return self.lanes * self.lw / 2

    @property
    def margin(self):
        """metres of asphalt between the outer lanes and the edge"""
        if self.cls in ("motorway", "trunk"):
            return 1.5
        return 0.15 if self.shared or self.cls in ("service", "living_street", "pedestrian", "track") else 0.3

    def side(self, left: bool):
        return self.half + self.margin + self.park[0 if left else 1]

    def flipped(self):
        return replace(self, a=self.b, b=self.a, pts=self.pts[::-1].copy(), nf=self.nb, nb=self.nf, turns=self.turns[::-1],
                       bus=self.bus[::-1], park=self.park[::-1], ends=self.ends[::-1])

    def same(self, o: "Road") -> bool:
        k = lambda r: (r.cls, r.name, r.nf, r.nb, round(r.lw, 2), r.speed, r.surface, r.level, r.bridge, r.tunnel, r.access, r.service,
                       r.turns, r.bus, r.park, r.ring)
        return k(self) == k(o)


class Graph:
    def __init__(self):
        self.xy: dict = {}
        self.roads: dict[int, Road] = {}
        self.bans: set = set()           # (end, end): this turn is forbidden
        self.fixes: Counter = Counter()
        self.places: list = []           # (what, x, y, map id) of every correction
        self._n = 0

    def add(self, r: Road) -> int:
        self._n += 1
        self.roads[self._n] = r
        return self._n

    def at_node(self) -> dict:
        d = defaultdict(list)
        for i, r in self.roads.items():
            d[r.a].append((i, 0))
            d[r.b].append((i, 1))
        return d

    def fixed(self, what: str, p, osm=""):
        self.fixes[what] += 1
        self.places.append((what, float(p[0]), float(p[1]), str(osm)))


# --------------------------------------------------------------------------------------------- tags
def number(v, lo=1, hi=8):
    x = parse_length(v)
    return int(np.clip(round(x), lo, hi)) if x else None


def speed_of(v) -> float | None:
    if not v:
        return None
    v = str(v).lower()
    zone = re.fullmatch(r"es:(urban|rural|motorway|living_street|trunk)", v)
    if zone:
        return {"urban": 50, "rural": 90, "trunk": 90, "motorway": 120, "living_street": 20}[zone[1]]
    if v == "walk":
        return 10
    x = parse_length(v)
    return None if not x else round(x * 1.609) if "mph" in v else x


def per_lane(v: str | None, n: int) -> tuple:
    """'left|through;right' (from left to right in the map) as a tuple from the right-most lane on; () if it does not fit"""
    p = [x.strip() for x in v.split("|")] if v else []
    return tuple("" if x == "none" else x for x in reversed(p)) if len(p) == n else ()


def parking(t: dict, side: str) -> float:
    v = t.get(f"parking:{side}") or t.get("parking:both") or ""
    old = t.get(f"parking:lane:{side}") or t.get("parking:lane:both") or ""
    if v in ("lane", "street_side", "half_on_kerb", "yes"):
        o = t.get(f"parking:{side}:orientation") or t.get("parking:both:orientation") or "parallel"
    elif old in ("parallel", "diagonal", "perpendicular"):
        o = old
    else:
        return 0.0
    return {"parallel": 2.1, "diagonal": 4.4, "perpendicular": 4.8}.get(o, 2.1)


def road_of(oid: str, t: dict, pts: np.ndarray) -> Road | None:
    """A street with what its tags say, or None if nothing drives there."""
    cls = t.get("highway", "")
    if cls == "road":
        cls = "unclassified"
    if cls not in CLASSES or t.get("area") == "yes" or len(pts) < 2:
        return None
    _, two, one, lw, speed = CLASSES[cls]
    ring = t.get("junction") in ("roundabout", "circular")
    oneway = t.get("oneway", "")
    back = oneway in ("-1", "reverse")
    single = oneway in YES or back or (oneway != "no" and (ring or cls == "motorway"))
    if back:
        pts = pts[::-1]
        t = {**t, **{k: t.get(k.replace("forward", "backward") if "forward" in k else k.replace("backward", "forward"), "")
                     for k in t if "forward" in k or "backward" in k}}
    total, f, b = (number(t.get(k)) for k in ("lanes", "lanes:forward", "lanes:backward"))
    tf = t.get("turn:lanes") if single else t.get("turn:lanes:forward")
    tb = None if single else t.get("turn:lanes:backward")
    counted = bool(total or f or b or tf or tb)
    if single:
        nf, nb = total or f or (tf.count("|") + 1 if tf else one), 0
    else:
        f = f or (tf.count("|") + 1 if tf else None)
        b = b or (tb.count("|") + 1 if tb else None)
        if total and total > 1:
            f = f or (total - b if b and total > b else total - total // 2)
            b = b or max(1, total - f)
        nf, nb = f or two, b or two
    shared = not single and total == 1
    lanes = nf + nb
    width = parse_length(t.get("width:carriageway")) or parse_length(t.get("width")) or 0.0
    park = (parking(t, "left"), parking(t, "right"))
    if back:
        park = park[::-1]
    if shared:
        lw = 2.2
    if 2.5 <= width <= 40:
        lw = float(np.clip((width - sum(park) - 0.6) / lanes, 2.0 if shared else MIN_LANE, 3.75))
    speed_map = speed_of(t.get("maxspeed") or t.get("maxspeed:type") or t.get("source:maxspeed"))
    bus = []
    for key in (("", ":forward") if single else (":forward",)), (":backward",):
        got = ()
        for k, d in itertools.product(("bus:lanes", "psv:lanes", "lanes:bus", "lanes:psv"), key):
            v = t.get(k + d)
            n = nf if len(bus) == 0 else nb
            if not v or got:
                continue
            if k.endswith("lanes"):
                got = tuple(i for i, x in enumerate(per_lane(v, n)) if x == "designated")
            elif number(v) and number(v) < n:
                got = tuple(range(number(v)))        # (on the right, next to the stops)
        bus.append(got if len(got) < max(1, nf if len(bus) == 0 else nb) else ())
    motor = next((t[k] for k in ("motor_vehicle", "motorcar", "vehicle", "access") if t.get(k)), "")
    return Road(None, None, pts, [oid], cls, t.get("name", ""), nf, nb, round(lw, 2), counted, shared, float(speed_map or speed), bool(speed_map),
                t.get("surface", ""), "" if t.get("bridge", "no") == "no" else t["bridge"], "" if t.get("tunnel", "no") == "no" else t["tunnel"],
                layer_of(t.get("layer")), motor if motor in ("private", "no", "destination", "delivery", "permit", "agricultural", "customers") else "",
                t.get("service", ""), (per_lane(tf, nf), per_lane(tb, nb)), tuple(bus), park,
                any(k.startswith("parking") for k in t), width, -1 if ring else 0)


def layer_of(v) -> float:
    m = re.match(r"-?\d+", str(v or "0"))
    return float(m[0]) if m else 0.0


# --------------------------------------------------------------------------------------------- the graph
def _key(p):
    return (round(float(p[0]), 2), round(float(p[1]), 2))


def build(ways, restrictions=()) -> Graph:
    """ways: [(map id, tags, points)]; restrictions: [((x, y) before, (x, y) of the junction, (x, y) after, "no" or "only")]"""
    g = Graph()
    raw = [r for oid, t, p in ways if (r := road_of(oid, t, geom.clean(p, 0.005))) is not None and geom.length(r.pts) > 0.05]
    use = Counter()
    for r in raw:
        ks = [_key(p) for p in r.pts]
        use.update(set(ks))
        use.update((ks[0], ks[-1]))              # (an end is a node, whoever else is there)
        for k, n in Counter(ks[1:-1]).items():
            if n > 1:
                use[k] += 1
    touching = defaultdict(list)                 # node -> [(point next to it, end)]
    for r in raw:
        ks = [_key(p) for p in r.pts]
        cuts = [0] + [i for i in range(1, len(ks) - 1) if use[ks[i]] > 1] + [len(ks) - 1]
        for i, j in zip(cuts, cuts[1:]):
            s = replace(r, a=ks[i], b=ks[j], pts=r.pts[i:j + 1].copy(), ends=(next(_ends), next(_ends)))
            s.turns = (r.turns[0] if j == len(ks) - 1 else (), r.turns[1] if i == 0 else ())    # (the arrows are for the end of the way)
            g.xy[s.a], g.xy[s.b] = s.pts[0], s.pts[-1]
            g.add(s)
            touching[s.a].append((ks[i + 1], s.ends[0]))
            touching[s.b].append((ks[j - 1], s.ends[1]))
    for before, via, after, kind in restrictions:
        here = touching.get(_key(via), [])
        near = lambda p: [e for q, e in here if np.hypot(q[0] - p[0], q[1] - p[1]) < 0.05]
        f, t = near(before), near(after)
        if f and t:
            if kind == "only":
                g.bans |= {(x, e) for x in f for _, e in here if e not in t and e != x}
            else:
                g.bans |= {(x, y) for x in f for y in t}
    return g


def drop_copies(g: Graph):
    """The same street drawn twice between the same two nodes."""
    by = defaultdict(list)
    for i, r in g.roads.items():
        by[frozenset((r.a, r.b))].append(i)
    for ids in by.values():
        ids.sort(key=lambda i: (-g.roads[i].rank, -g.roads[i].lanes, i))
        kept = []
        for i in ids:
            r = g.roads[i]
            line = shapely.LineString(r.pts)
            twin = next((k for k in kept if shapely.hausdorff_distance(line, shapely.LineString(g.roads[k].pts)) < (1.0 if g.roads[k].level == r.level else 0.05)), None)
            if twin is None:
                kept.append(i)
                continue
            k = g.roads[twin]
            if k.oneway and r.oneway and k.a != r.a and k.a != k.b:      # each drawn for one direction: together a two-way street
                k.nb, k.turns, k.bus = r.nf, (k.turns[0], r.turns[0]), (k.bus[0], r.bus[0])
            k.osm = k.osm + [o for o in r.osm if o not in k.osm]
            g.fixed("street drawn twice", r.pts[0], r.osm[0])
            del g.roads[i]


def close_gaps(g: Graph, buildings=None):
    """Streets that end just short of another one reach it."""
    at = g.at_node()
    loose = [n for n, e in at.items() if len(e) == 1]
    if not loose:
        return
    ids = list(g.roads)
    lines = [shapely.LineString(g.roads[i].pts) for i in ids]
    tree = shapely.STRtree(lines)
    pts = shapely.points([g.xy[n] for n in loose])
    hits = defaultdict(list)
    for k, j in zip(*tree.query(pts, predicate="dwithin", distance=SNAP)):
        hits[int(k)].append(int(j))
    cuts = defaultdict(list)                     # road -> [(distance along, node)]
    for k, found in hits.items():
        n = loose[k]
        i, end = at[n][0]
        me = g.roads[i]
        others = [(lines[j].distance(pts[k]), ids[j]) for j in found if ids[j] != i and g.roads[ids[j]].level == me.level
                  and n not in (g.roads[ids[j]].a, g.roads[ids[j]].b)]
        if not others or geom.length(me.pts) < 2 * SNAP:
            continue
        _, j = min(others)
        o = g.roads[j]
        s = shapely.LineString(o.pts).project(pts[k])
        near = o.a if s < SNAP else o.b if s > geom.length(o.pts) - SNAP else None
        g.fixed("street end joined to the street next to it", g.xy[n], me.osm[0])
        if near is None:
            cuts[j].append((s, n))
            g.xy[n] = geom.at(o.pts, [s])[0]
        else:
            other = me.b if end == 0 else me.a
            if other == near:
                continue
            me.pts = np.vstack([g.xy[near], me.pts]) if end == 0 else np.vstack([me.pts, g.xy[near]])
            me.a, me.b = (near, me.b) if end == 0 else (me.a, near)
            continue
        me.pts[0 if end == 0 else -1] = g.xy[n]
    for j, where in cuts.items():
        r = g.roads.pop(j)
        where.sort()
        stops = [(0.0, r.a)] + where + [(geom.length(r.pts), r.b)]
        for k, ((s0, n0), (s1, n1)) in enumerate(zip(stops, stops[1:])):
            if s1 - s0 < 0.05:
                continue
            g.add(replace(r, a=n0, b=n1, pts=geom.cut(r.pts, s0, s1), turns=(r.turns[0] if n1 == r.b else (), r.turns[1] if n0 == r.a else ()),
                          ends=(r.ends[0] if k == 0 else next(_ends), r.ends[1] if k == len(stops) - 2 else next(_ends))))


def merge_near_nodes(g: Graph, limit: float = 1.5):
    """Nodes a step apart, joined by a crumb of a street, are one."""
    for i in sorted(g.roads, key=lambda i: geom.length(g.roads[i].pts)):
        r = g.roads.get(i)
        if r is None or r.ring:
            continue
        if r.a == r.b and geom.length(r.pts) < 8:
            del g.roads[i]
            continue
        if geom.length(r.pts) > limit or r.a == r.b:
            continue
        at = [j for j, o in g.roads.items() if j != i and r.b in (o.a, o.b)]
        if any(g.roads[j].ring for j in at) or not at:
            continue
        for j in at:
            o = g.roads[j]
            if o.a == r.b:
                o.a, o.pts = r.a, np.vstack([g.xy[r.a], o.pts[1:]])
            if o.b == r.b:
                o.b, o.pts = r.a, np.vstack([o.pts[:-1], g.xy[r.a]])
        g.fixed("junctions less than 1.5 m apart joined", g.xy[r.a], r.osm[0])
        del g.roads[i]


def _pairs(g: Graph):
    """(node, road, road) where exactly two streets meet, one going on in the other"""
    for n, e in g.at_node().items():
        if len(e) == 2 and e[0][0] != e[1][0]:
            yield n, e[0], e[1]


def spread_lanes(g: Graph):
    """What the map says about one piece of a street holds for the next one it says nothing about; pieces of a few metres that differ from
    both neighbours do not."""
    for _ in range(6):
        changed = 0
        beside = defaultdict(dict)
        for n, (i, ei), (j, ej) in _pairs(g):
            beside[i][ei], beside[j][ej] = (j, ej), (i, ei)
        for i, sides in beside.items():
            r = g.roads[i]
            told = []
            for e, (j, ej) in sides.items():
                o = g.roads[j] if ej != e else g.roads[j].flipped()
                if o.cls == r.cls and o.oneway == r.oneway:
                    told.append(o)
            if not told:
                continue
            o = max(told, key=lambda o: geom.length(o.pts))
            if not r.limit and o.limit:
                r.speed, r.limit = o.speed, True
                changed += 1
            if not r.counted and any(t.counted for t in told):
                o = next(t for t in told if t.counted)
                if (r.nf, r.nb, r.shared) != (o.nf, o.nb, o.shared):
                    g.fixed("lane count taken from the next piece of the street", r.pts[len(r.pts) // 2], r.osm[0])
                r.nf, r.nb, r.lw, r.shared, r.counted = o.nf, o.nb, o.lw, o.shared, True
                r.turns, r.bus = ((), ()), ((), ())
                changed += 1
            elif len(told) == 2 and len(sides) == 2 and geom.length(r.pts) < SPLIT and not any(any(t) for t in r.turns):
                p, q = told
                if (p.nf, p.nb) == (q.nf, q.nb) != (r.nf, r.nb) and min(geom.length(p.pts), geom.length(q.pts)) > geom.length(r.pts):
                    g.fixed("odd lane count of a short piece", r.pts[len(r.pts) // 2], r.osm[0])
                    r.nf, r.nb, r.lw, r.shared, r.bus = p.nf, p.nb, p.lw, p.shared, ((), ())
                    changed += 1
        if not changed:
            break


def join(g: Graph):
    """Pieces that are the same street become one line."""
    at = g.at_node()
    for n in [n for n, e in at.items() if len(e) == 2]:
        (i, ei), (j, ej) = at[n]
        if i == j or i not in g.roads or j not in g.roads:
            continue
        r, o = g.roads[i], g.roads[j]
        r = r if r.b == n else r.flipped()           # r ends at n, o starts there
        o = o if o.a == n else o.flipped()
        if r.oneway and o.nf == 0 or r.nf == 0 and o.oneway or r.a == o.b:
            continue
        if r.nf == 0 and o.nf == 0:
            r, o = o.flipped(), r.flipped()
        t0, t1 = r.turns, o.turns
        r2, o2 = replace(r, turns=((), t0[1])), replace(o, turns=(t1[0], ()))
        if not replace(r2, turns=((), ())).same(replace(o2, turns=((), ()))) or t0[0] or t1[1]:
            continue
        m = replace(r, b=o.b, pts=np.vstack([r.pts, o.pts[1:]]), osm=r.osm + [x for x in o.osm if x not in r.osm], turns=(t1[0], t0[1]),
                    counted=r.counted or o.counted, ends=(r.ends[0], o.ends[1]))
        del g.roads[i], g.roads[j]
        k = g.add(m)
        for node in (m.a, m.b):
            at[node] = [(k if x in (i, j) else x, (0 if m.a == node else 1) if x in (i, j) else e) for x, e in at[node]]


# --------------------------------------------------------------------------------------------- the room between the buildings
def room(g: Graph, buildings: list, reach: float = 18.0) -> dict:
    """road -> (distances along, free metres to the left, to the right): up to the walls, and half way to the street next to it"""
    ids, spots, dirs, stat = [], [], [], {}
    for i, r in g.roads.items():
        if r.tunnel or r.bridge:
            continue
        L = geom.length(r.pts)
        s = np.linspace(0, L, max(3, int(L / 5) + 1))[1:-1]
        p, q = geom.at(r.pts, np.maximum(s - 1, 0)), geom.at(r.pts, np.minimum(s + 1, L))
        d = q - p
        d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
        stat[i] = s
        ids += [i] * len(s)
        spots.append(geom.at(r.pts, s))
        dirs.append(np.column_stack([-d[:, 1], d[:, 0]]))
    if not ids:
        return {}
    spots, dirs, ids = np.vstack(spots), np.vstack(dirs), np.array(ids)
    order = list(g.roads)
    lines = [shapely.LineString(g.roads[i].pts) for i in order]
    btree, ltree = shapely.STRtree(buildings), shapely.STRtree(lines)
    walls = np.array(buildings, dtype=object)
    free, wall = {}, {}
    for side, sign in (("l", 1), ("r", -1)):
        rays = shapely.linestrings(np.stack([spots, spots + dirs * sign * reach], axis=1))
        start = shapely.points(spots)
        d = np.full(len(rays), reach)
        if len(buildings):
            k, j = btree.query(rays, predicate="intersects")
            np.minimum.at(d, k, shapely.distance(start[k], shapely.intersection(rays[k], walls[j])))
        wall[side] = d.copy()
        k, j = ltree.query(rays, predicate="intersects")
        other = np.array(order)[j]
        level = np.array([g.roads[a].level == g.roads[b].level and not {g.roads[a].a, g.roads[a].b} & {g.roads[b].a, g.roads[b].b} if a != b else False
                          for a, b in zip(ids[k], other)], dtype=bool) if len(k) else np.zeros(0, bool)
        k, j = k[level], j[level]
        if len(k):
            np.minimum.at(d, k, shapely.distance(start[k], shapely.intersection(rays[k], np.array(lines, dtype=object)[j])) / 2)
        free[side] = d
    out = {}
    for i, s in stat.items():
        m = ids == i if len(stat) < 50 else slice(np.searchsorted(ids, i), np.searchsorted(ids, i, "right"))
        out[i] = (s, free["l"][m], free["r"][m], wall["l"][m], wall["r"][m])
    return out


def urban(g: Graph, space: dict, around: float = 200.0) -> dict:
    """a street between houses, judged with the streets around it: both carriageways of an avenue get the same answer"""
    ids = list(space)
    if not ids:
        return {}
    mid = shapely.points([geom.at(g.roads[i].pts, [geom.length(g.roads[i].pts) / 2])[0] for i in ids])
    share = np.array([np.mean(np.minimum(space[i][3], space[i][4]) < 17.5) for i in ids])
    size = np.array([min(geom.length(g.roads[i].pts), around) for i in ids])
    a, b = shapely.STRtree(mid).query(mid, predicate="dwithin", distance=around)
    total, weight = np.zeros(len(ids)), np.zeros(len(ids))
    np.add.at(total, a, (share * size)[b]), np.add.at(weight, a, size[b])
    return {i: bool(t > 0.25 * w) for i, t, w in zip(ids, total, weight)}


def fit(g: Graph, buildings: list):
    """Lanes that fit between the houses: guessed counts follow the room there is, widths shrink, and lines that run into a wall move away
    from it."""
    space = room(g, buildings)
    shift = {}
    town = urban(g, space)
    for i, (s, l, r, wl, wr) in space.items():
        o = g.roads[i]
        if o.ring:
            continue
        o.urban = town[i]
        if not o.limit:
            o.speed = float((URBAN_SPEED if o.urban else OPEN_SPEED).get(o.cls, o.speed))
        have = float(np.percentile(l + r, 25)) - 2 * SIDEWALK
        if not o.counted and o.oneway and o.nf > 1 and have < o.nf * 3.0:
            o.nf = 1
        if o.width and o.counted is False and o.oneway and o.cls not in ("service", "living_street", "pedestrian") and o.width - sum(o.park) > 6.4:
            o.nf = max(o.nf, int((o.width - sum(o.park)) / 3.2))
        if o.lanes * o.lw > have:
            lw = max(MIN_LANE, round(have / o.lanes, 2))
            if not o.oneway and o.lanes == 2 and have < 2 * MIN_LANE:
                o.shared, lw = True, max(1.6, round(have / 2, 2))
            if lw < o.lw:
                g.fixed("lanes narrowed to the room between the houses", o.pts[len(o.pts) // 2], o.osm[0])
                o.lw = lw
        need = np.maximum(0, o.half + SIDEWALK - np.minimum(wl, wr))
        if need.max(initial=0) > 0.15:
            # towards the middle of the street, never further than there, 1.8 m at most
            d = np.clip((wl - wr) / 2, -np.minimum(need, 1.8), np.minimum(need, 1.8))
            d = np.convolve(np.pad(d, 2, mode="edge"), np.ones(5) / 5, "valid")
            shift[i] = (s, d)
    if not shift:
        return
    move = defaultdict(list)                     # what the streets want at their nodes: the junction goes along
    for i, (s, d) in shift.items():
        o = g.roads[i]
        n = geom.normals(geom.at(o.pts, np.array([0, min(3, geom.length(o.pts) / 2)])))[0]
        m = geom.normals(geom.at(o.pts, np.array([max(geom.length(o.pts) - 3, geom.length(o.pts) / 2), geom.length(o.pts)])))[0]
        move[o.a].append(n * d[0]), move[o.b].append(m * d[-1])
    at = g.at_node()
    ringed = {n for r in g.roads.values() if r.ring for n in (r.a, r.b)}
    moved = {n: sum(v) / len(at[n]) for n, v in move.items() if n not in ringed}
    for i, o in g.roads.items():
        a, b = moved.get(o.a), moved.get(o.b)
        if i not in shift and a is None and b is None:
            continue
        L = geom.length(o.pts)
        if i in shift:
            o.pts = geom.densify(o.pts, 6.0)
            g.fixed("street moved off a building", o.pts[len(o.pts) // 2], o.osm[0])
        t = geom.stations(o.pts)
        d = np.interp(t, *shift[i])[:, None] * geom.normals(o.pts) if i in shift else np.zeros_like(o.pts)
        fade = max(min(10.0, L / 2), 1e-6)
        wa, wb = np.clip(1 - t / fade, 0, 1)[:, None], np.clip(1 - (L - t) / fade, 0, 1)[:, None]
        zero = np.zeros(2)
        o.pts = o.pts + d * (1 - wa) * (1 - wb) + (a if a is not None else zero) * wa + (b if b is not None else zero) * wb
    for n, v in moved.items():
        g.xy[n] = g.xy[n] + v
    for o in g.roads.values():                   # (exactly on the node, whatever the fading did)
        o.pts[0], o.pts[-1] = g.xy[o.a], g.xy[o.b]
