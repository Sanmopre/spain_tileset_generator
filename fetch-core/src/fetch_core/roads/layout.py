"""The graph as ground: junctions with an outline, streets cut where their junctions begin, lanes, the turns between them, who has to
wait, and the lines painted on it all."""
from __future__ import annotations

from collections import defaultdict, deque
from dataclasses import dataclass, field, replace

import numpy as np
import shapely

from . import geom
from .graph import CLASSES, Graph, Road
from .rings import Ring

CORNER = {13: 10, 12: 10, 11: 10, 10: 8, 9: 8, 8: 7, 7: 7, 6: 6, 5: 6, 4: 5, 3: 4.5, 2: 3, 1: 3, 0: 2}     # radius of the kerb, by rank
LARGEST = 45.0          # metres across that junctions joined into one may have
STEP = 0.75
STRAIGHT = 48.0         # degrees
SIGNAL_REACH = 45.0     # metres before the junction at which a traffic light still belongs to it

SOFT = ("unpaved", "dirt", "ground", "compacted", "fine_gravel", "gravel", "sand", "earth", "grass")


@dataclass
class Turn:
    """from one lane to another"""
    src: tuple                   # (road, "f" or "b", lane)
    dst: tuple
    turn: str                    # through, left, right, uturn
    line: np.ndarray


@dataclass
class Junction:
    id: int
    nodes: set
    xy: np.ndarray
    kind: str = "priority"       # traffic_light, priority, right_before_left, roundabout, joint, dead_end
    arms: list = field(default_factory=list)      # [(road, end)]
    inner: list = field(default_factory=list)     # streets that lie inside it
    outline: object = None
    turns: list = field(default_factory=list)
    signs: dict = field(default_factory=dict)     # (road, "f" or "b") -> priority, yield, stop, signal
    ring: int = 0
    level: tuple = (False, False, 0.0)


@dataclass
class Mark:
    """paint: a line along the street (lane, centre, edge) or across it (stop, yield, zebra), or an arrow. s0..s1 along the street from the
    place where it leaves its first junction, off: metres to the left of its middle"""
    road: int
    kind: str
    s0: float
    s1: float
    off: float
    width: float
    line: np.ndarray
    dash: float = 0.0
    gap: float = 0.0
    turns: str = ""


@dataclass
class Net:
    graph: Graph
    rings: list
    junctions: dict
    line: dict                   # road -> its middle between the junctions
    at: dict                     # (road, end) -> junction
    marks: list = field(default_factory=list)
    crossings: list = field(default_factory=list)      # (road, distance along, with lights)
    over: list = field(default_factory=list)           # lines painted across junctions: (junction, kind, line, width, dash, gap)
    part: dict = field(default_factory=dict)           # (road, dir) -> number of the group of streets that reach each other

    def lanes(self, i: int, d: str) -> int:
        r = self.graph.roads[i]
        return r.nf if d == "f" else r.nb

    def off(self, i: int, d: str, k: int) -> float:
        """middle of a lane, metres to the left of the line of the road; lane 0 is at the kerb"""
        r = self.graph.roads[i]
        return -r.half + r.lw * (k + 0.5) if d == "f" else r.half - r.lw * (k + 0.5)

    def lane(self, i: int, d: str, k: int) -> np.ndarray:
        p = geom.offset(self.line[i], self.off(i, d, k))
        return p if d == "f" else p[::-1]


def outward(r: Road, end: int) -> np.ndarray:
    return r.pts if end == 0 else r.pts[::-1]


def smooth(g: Graph):
    for r in g.roads.values():
        if not r.ring:
            r.pts = geom.rounded(r.pts)


# --------------------------------------------------------------------------------------------- which nodes are one junction
def group(g: Graph, tight=()) -> tuple[dict, dict]:
    """Two streets with a median crossing each other are four nodes in the map and one junction on the ground. tight: streets that turned
    out to be too short for a vehicle to stand on."""
    at = g.at_node()
    up = {n: n for n in at}

    def root(n):
        while up[n] != n:
            up[n] = up[up[n]]
            n = up[n]
        return n
    members = {n: [n] for n in at}
    ringed = {n for r in g.roads.values() if r.ring for n in (r.a, r.b)}

    def across(n, i, e):
        """half the width of what crosses street i at node n"""
        d = geom.heading(outward(g.roads[i], e))
        w = [max(g.roads[j].side(True), g.roads[j].side(False)) for j, k in at[n] if j != i
             and 25 < abs(geom.angle(d, geom.heading(outward(g.roads[j], k)))) < 155]
        return max(w, default=0.0)
    for i in sorted(g.roads, key=lambda i: geom.length(g.roads[i].pts)):
        r = g.roads[i]
        if r.a == r.b or r.bridge or r.level[1] or {r.a, r.b} & ringed or len(at[r.a]) < 3 or len(at[r.b]) < 3:
            continue
        L = geom.length(r.pts)
        if i not in tight and (L > 30 or L > across(r.a, i, 0) + across(r.b, i, 1) + 4.0):
            continue
        a, b = root(r.a), root(r.b)
        if a == b:
            continue
        p = np.array([g.xy[n] for n in members[a] + members[b]])
        if np.hypot(*(p.max(axis=0) - p.min(axis=0))) > (LARGEST if i not in tight else 30.0):
            continue
        up[b] = a
        members[a] += members.pop(b)
    junctions, where = {}, {}
    for k, n in enumerate(sorted((n for n in at if root(n) == n), key=str), 1):
        ns = set(members[n])
        j = junctions[k] = Junction(k, ns, np.mean([g.xy[m] for m in ns], axis=0))
        j.ring = next((g.roads[i].ring for m in ns for i, _ in at[m] if g.roads[i].ring), 0)
        for m in ns:
            for i, e in at[m]:
                r = g.roads[i]
                within = r.a in ns and r.b in ns and r.a != r.b and not r.ring and geom.length(r.pts) < 1.3 * LARGEST
                if within:
                    if i not in j.inner:
                        j.inner.append(i)
                else:
                    j.arms.append((i, e))
                    where[i, e] = k
        levels = [g.roads[i].level for i, _ in j.arms]
        j.level = (bool(levels) and all(v[0] for v in levels), bool(levels) and any(v[1] for v in levels), max([v[2] for v in levels], default=0.0))
    return junctions, where


# --------------------------------------------------------------------------------------------- outlines
def _section(r: Road):
    return (r.nf + r.nb, round(r.lw, 2), r.park, r.margin)


def reach(g: Graph, j: Junction) -> list[float]:
    """how far the junction goes into each of its streets"""
    arms = [(g.roads[i], e) for i, e in j.arms]
    if len(arms) == 1 and not j.inner:
        return [0.0]
    out = [outward(r, e) for r, e in arms]
    if len(arms) == 2 and not j.inner:
        (r, e), (o, f) = arms
        bend = 180 - abs(geom.angle(geom.heading(out[0], 4), geom.heading(out[1], 4)))
        o2 = o if e != f else o.flipped()
        if _section(r) == _section(o2):
            d = 0.0 if bend < 3 else min(8.0, bend / 6)
        else:
            d = min(10.0, 2.0 + 3.0 * abs(r.side(True) + r.side(False) - o.side(True) - o.side(False)))
        return [d, d]
    left = right = [r.half + 0.1 for r, _ in arms]          # (the lanes alone: two carriageways side by side may share their edges)
    ends = [min(geom.length(p), 60.0) for p in out]
    ribbons = [geom.ribbon(geom.cut(p, 0, d), a, b) for p, d, a, b in zip(out, ends, left, right)]
    inner = [geom.ribbon(g.roads[i].pts, g.roads[i].half, g.roads[i].half) for i in j.inner]
    res = []
    for k, p in enumerate(out):
        others = shapely.union_all([x for m, x in enumerate(ribbons) if m != k] + inner)
        s = np.arange(0.4, ends[k], STEP)
        if not len(s):
            res.append(0.4)
            continue
        q = geom.at(p, s)
        d = geom.at(p, np.minimum(s + 0.6, ends[k])) - geom.at(p, np.maximum(s - 0.6, 0))
        d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
        n = np.column_stack([-d[:, 1], d[:, 0]])
        rows = shapely.linestrings(np.stack([q + n * (left[k] + 0.15), q - n * (right[k] + 0.15)], axis=1))
        shapely.prepare(others)
        hit = np.flatnonzero(shapely.intersects(others, rows))
        # up to the last place that is still on another street; what comes back much later is another meeting
        stop = 0.4
        for h in hit:
            if s[h] - stop > 6.0:
                break
            stop = s[h] + STEP
        res.append(float(stop))
    # room for the round kerbs
    dirs = [geom.at(p, [min(t + 8, geom.length(p))])[0] - geom.at(p, [min(t, geom.length(p) - 0.5)])[0] for p, t in zip(out, res)]
    order = sorted(range(len(arms)), key=lambda k: np.arctan2(dirs[k][1], dirs[k][0]))
    extra = [0.0] * len(arms)
    for a, b in zip(order, order[1:] + order[:1]):
        gap = geom.angle(dirs[a], dirs[b]) % 360
        if a == b or gap > 150:
            continue
        rad = min(CORNER[arms[a][0].rank], CORNER[arms[b][0].rank]) if not j.ring else 7.0
        e = min(rad / np.tan(np.radians(max(gap, 40) / 2)), rad * 1.4)
        extra[a], extra[b] = max(extra[a], e), max(extra[b], e)
    return [t + e for t, e in zip(res, extra)]


def outline(g: Graph, j: Junction, cuts: dict, houses):
    if len(j.arms) + len(j.inner) < 2 or not any(cuts[a] > 0.05 for a in j.arms) and not j.inner:
        return None
    parts, beyond = [], []
    for i, e in j.arms:
        r, p, t = g.roads[i], outward(g.roads[i], e), cuts[i, e]
        w = (r.side(e == 0), r.side(e == 1))
        L = geom.length(p)
        if t > 0.05:
            parts.append(geom.ribbon(geom.cut(p, 0, min(t, L)), *w))
        if L - t > 0.3:
            beyond.append(geom.ribbon(geom.cut(p, t, L - cuts[i, 1 - e] if (i, 1 - e) in cuts and L - cuts[i, 1 - e] > t else L), *w))
    parts += [geom.ribbon(g.roads[i].pts, g.roads[i].side(True), g.roads[i].side(False)) for i in j.inner]
    if len(j.arms) > 1:
        at = [(i, e) for i, e in j.arms] + [(i, e) for i in j.inner for e in (0, 1)]
        for n in j.nodes:
            w = [min(g.roads[i].side(True), g.roads[i].side(False)) for i, e in at if (g.roads[i].a, g.roads[i].b)[e] == n]
            if w:
                parts.append(shapely.Point(g.xy[n]).buffer(min(w), 8))
    ranks = sorted((g.roads[i].rank for i, _ in j.arms), reverse=True)
    rad = 6.0 if j.ring else min(CORNER[ranks[min(1, len(ranks) - 1)]], 8)
    core = shapely.union_all(parts)
    area = core.buffer(rad, 8).buffer(-rad, 8).union(core)
    if beyond:
        area = area.difference(shapely.union_all(beyond))
    if houses is not None:
        near = houses.query(area)
        if len(near):
            area = area.difference(shapely.union_all(houses.geometries[near]).buffer(0.4)).union(core)
            area = area.difference(shapely.union_all(beyond)) if beyond else area
    keep = [q for q in geom.polygons(area) if q.area > 0.5]
    return shapely.MultiPolygon(keep).simplify(0.03) if keep else None


def pave_turns(net: Net, houses):
    """a wide junction with far corners: what the vehicles drive over is paved too"""
    for j in net.junctions.values():
        if j.outline is None:
            continue
        ways = [shapely.LineString(t.line) for t in j.turns if t.turn != "uturn" and geom.length(t.line) > 0.3]
        if shapely.union_all(ways).difference(j.outline).length < 0.3:
            continue
        # each way by itself: the buffer of all of them at once takes minutes where hundreds of ways almost coincide
        more = shapely.union_all([j.outline, *shapely.buffer(ways, 1.5, quad_segs=16)])
        more = more.buffer(2.0, 8).buffer(-2.0, 8)
        if houses is not None and len(near := houses.query(more)):
            more = more.difference(shapely.union_all(houses.geometries[near]).buffer(0.4)).union(j.outline)
        arms = shapely.union_all([geom.ribbon(net.line[i], net.graph.roads[i].side(True), net.graph.roads[i].side(False)) for i, _ in j.arms])
        keep = [q for q in geom.polygons(more.difference(arms)) if q.area > 0.5]
        j.outline = shapely.MultiPolygon(keep).simplify(0.03) if keep else j.outline


# --------------------------------------------------------------------------------------------- turns
ARROWS = {"right": ("right", "slight_right", "sharp_right"), "left": ("left", "slight_left", "sharp_left"),
          "through": ("through",), "uturn": ("reverse", "left")}


def share(n: int, outs: list, marks: tuple = ()) -> list[tuple[int, int, int]]:
    """Which lane goes where. n lanes arrive (0 at the kerb); outs: [(lanes, turn)] from the right-most street to the left-most one.
    -> [(lane, number of the street, its lane)]"""
    kinds = [t for _, t in outs]
    main = next((k for k, t in enumerate(kinds) if t == "through"), None)
    rights = [k for k, t in enumerate(kinds) if t == "right"]
    lefts = [k for k, t in enumerate(kinds) if t in ("left", "uturn")]
    use = {}
    for k, (m, t) in enumerate(outs):
        if marks and t != "through":
            use[k] = [i for i in range(n) if {x for x in marks[i].split(";")} & set(ARROWS[t])]
        elif marks:
            use[k] = [i for i in range(n) if marks[i] == "" or "through" in marks[i] or "merge" in marks[i]]
        if use.get(k):
            continue
        if t == "through":
            use[k] = list(range(n))
        elif t == "right":
            use[k] = [0] if main is not None or lefts else list(range(n))
            if main is None and lefts and n > 1:
                use[k] = list(range((n + 1) // 2))
        else:
            use[k] = [n - 1] if main is not None or rights else list(range(n))
            if main is None and rights and n > 1 and t == "left":
                use[k] = list(range((n + 1) // 2, n))
    out = []
    for k, (m, t) in enumerate(outs):
        lanes = use[k]
        if len(lanes) > m:                       # more lanes than go on: the ones that also turn, or the one at the kerb, end
            drop = len(lanes) - m
            if t == "right":
                lanes = lanes[:m]
            elif t in ("left", "uturn"):
                lanes = lanes[-m:]
            elif lefts and not rights:
                lanes = lanes[:-drop]
            else:
                lanes = lanes[drop:]
        shift = m - len(lanes) if t in ("left", "uturn") else 0
        out += [(i, k, q + shift) for q, i in enumerate(lanes)]
    return out


def ways_through(g: Graph, j: Junction, at: dict, i: int, e: int) -> list[tuple[int, int]]:
    """The arms of the junction that one can leave by, coming from street i, with the one-way streets and forbidden turns inside it"""
    r = g.roads[i]
    found, seen, todo = [], set(), deque([((r.a, r.b)[e], r.ends[e], i)])
    while todo:
        n, token, last = todo.popleft()
        if (n, token) in seen:
            continue
        seen.add((n, token))
        for k, f in at[n]:
            o = g.roads[k]
            go = o.nf if f == 0 else o.nb
            if k == last or not go or (token, o.ends[f]) in g.bans:
                continue
            if k in j.inner:
                todo.append(((o.a, o.b)[1 - f], o.ends[1 - f], k))
            elif (k, f) in j.arms and k != i and (k, f) not in found:
                found.append((k, f))
    return found


def connect(net: Net):
    g = net.graph
    at = g.at_node()
    for j in net.junctions.values():
        for i, e in j.arms:
            d = "f" if e == 1 else "b"
            n = net.lanes(i, d)
            if not n:
                continue
            r = g.roads[i]
            go = ways_through(g, j, at, i, e)
            arrive = net.line[i] if d == "f" else net.line[i][::-1]
            head = -geom.heading(arrive[::-1], 8)
            outs = []
            for k, f in go:
                leave = net.line[k] if f == 0 else net.line[k][::-1]
                outs.append((k, "f" if f == 0 else "b", geom.angle(head, geom.heading(leave, 8))))
            if not outs:
                if len(j.arms) == 1 and not r.oneway:       # end of the street: turn round
                    back = "b" if d == "f" else "f"
                    m = net.lanes(i, back)
                    p, q = net.lane(i, d, n - 1), net.lane(i, back, m - 1)
                    j.turns.append(Turn((i, d, n - 1), (i, back, m - 1), "uturn", geom.bezier(p[-1], head, q[0], -head, 8)))
                continue
            outs.sort(key=lambda o: o[2])
            if j.ring and r.ring:                # round it goes; leaving is to the right
                names = ["through" if g.roads[k].ring else "right" for k, _, _ in outs]
            else:
                best = min(range(len(outs)), key=lambda k: abs(outs[k][2]))
                names = []
                for k, (o, _, a) in enumerate(outs):
                    if k == best and (abs(a) < STRAIGHT or len(outs) == 1 and len(j.arms) == 2):
                        names.append("through")
                    elif abs(a) > 150 and (a > 0 or abs(a) > 170):
                        names.append("uturn")
                    else:
                        names.append("right" if (k < best or k == best and a < 0) else "left")
            if len(outs) > 1:                    # turning back needs room, and a street that is not the only way on
                room = lambda o: np.hypot(*(net.line[o[0]][0 if o[1] == "f" else -1] - arrive[-1])) > 8
                ok = [k for k, o in enumerate(outs) if names[k] != "uturn" or room(o)]
                outs, names = ([v[k] for k in ok] for v in (outs, names)) if ok else (outs, names)
            lanes = [net.lanes(k, f) for k, f, _ in outs]
            marks = r.turns[0 if d == "f" else 1]
            if j.ring and r.ring:
                pairs = [(q, k, q) for k, m in enumerate(lanes) for q in range(min(n, m))]
            elif j.ring and len(outs) == 1:
                pairs = [(q, 0, q) for q in range(min(n, lanes[0]))] + [(q, 0, lanes[0] - 1) for q in range(lanes[0], n)]
            else:
                pairs = share(n, list(zip(lanes, names)), marks)
            for a, k, b in pairs:
                o, f, _ = outs[k]
                p, q = net.lane(i, d, a), net.lane(o, f, b)
                j.turns.append(Turn((i, d, a), (o, f, b), names[k],
                                    geom.bezier(p[-1], -geom.heading(p[::-1], 3), q[0], geom.heading(q, 3))))


# --------------------------------------------------------------------------------------------- who waits
def rule(net: Net, points: list):
    """points: [(kind, x, y, tags)] of the map: traffic_signals, give_way, stop"""
    g = net.graph
    ids = [i for i in net.line]
    tree = shapely.STRtree([shapely.LineString(g.roads[i].pts) for i in ids])
    signs, lights = {}, set()
    for kind, x, y, t in points:
        p = shapely.Point(x, y)
        close = tree.query(p, predicate="dwithin", distance=3.5)
        if not len(close):
            continue
        dist = shapely.distance(tree.geometries[close], p)
        face = str(t.get("direction") or t.get("traffic_signals:direction") or "")
        if kind == "traffic_signals":
            j = next((net.at[ids[k], e] for k in close[np.argsort(dist)] for e in (0, 1)
                      if np.hypot(*(np.array(outward(g.roads[ids[k]], e)[0]) - (x, y))) < 4), None)
            if j is not None and len(net.junctions[j].arms) > 2:
                lights.add(j)
                continue
        i = ids[close[np.argmin(dist)]]
        r = g.roads[i]
        L, s = geom.length(r.pts), shapely.LineString(r.pts).project(p)
        ways = [(L - s, i, 1)] * (r.nf > 0) + [(s, i, 0)] * (r.nb > 0)
        if len(ways) == 2 and face in ("forward", "backward"):
            ways = ways[:1] if face == "forward" else ways[1:]
        d, i, e = min(ways)
        if d > SIGNAL_REACH:
            continue
        if kind == "traffic_signals":
            if len(net.junctions[net.at[i, e]].arms) > 2:
                lights.add(net.at[i, e])
        else:
            signs[i, "f" if e == 1 else "b"] = "stop" if kind == "stop" else "yield"
    for q in net.rings:                          # one lit crossing beside a roundabout does not make it a junction with lights
        entries = {k for k, j in net.junctions.items() if j.ring == q.id and any(net.lanes(i, "f" if e == 1 else "b") and not g.roads[i].ring for i, e in j.arms)}
        if len(entries & lights) < max(2, len(entries) / 2):
            lights -= {k for k, j in net.junctions.items() if j.ring == q.id}
    for j in net.junctions.values():
        n = len(j.arms)
        ways_in = [(i, "f" if e == 1 else "b") for i, e in j.arms if net.lanes(i, "f" if e == 1 else "b")]
        if n == 1 and not j.inner:
            j.kind = "dead_end"
        elif n == 2 and not j.inner:
            j.kind = "joint"
            j.signs = {w: "priority" for w in ways_in}
        elif j.ring:
            j.kind = "roundabout"
            j.signs = {w: "priority" if g.roads[w[0]].ring else signs.get(w, "yield") for w in ways_in}
            if j.id in lights:
                j.kind, j.signs = "traffic_light", {w: "signal" for w in ways_in}
        elif j.id in lights:
            j.kind, j.signs = "traffic_light", {w: "signal" for w in ways_in}
        else:
            told = {w: signs[w] for w in ways_in if w in signs}
            rank = {w: g.roads[w[0]].rank for w in ways_in}
            top = max(rank.values(), default=0)
            if not told and (len(set(rank.values())) == 1 and top <= 4):
                j.kind = "right_before_left"
                j.signs = {w: "none" for w in ways_in}
                continue
            j.kind = "priority"
            first = {w for w in ways_in if rank[w] == top and w not in told}
            if len({w[0] for w in first}) > 2 or not first:
                # equals: the two that lie most in line go first
                pool = sorted(first or set(ways_in))
                head = {w: geom.heading(outward(g.roads[w[0]], 1 if w[1] == "f" else 0), 12) for w in pool}
                pair = max(((abs(geom.angle(head[a], head[b])), a, b) for x, a in enumerate(pool) for b in pool[x + 1:]), default=None)
                first = {pair[1], pair[2]} if pair else set(pool)
            j.signs = {w: told.get(w, "priority" if w in first else "yield") for w in ways_in}


# --------------------------------------------------------------------------------------------- what reaches what
def groups(net: Net) -> dict:
    """Streets from which one can drive to each other and back share a number, 1 is the largest group (Tarjan)."""
    after = defaultdict(set)
    for j in net.junctions.values():
        for t in j.turns:
            after[t.src[:2]].add(t.dst[:2])
    index, low, stack, on, out, count = {}, {}, [], set(), [], 0
    for v in [(i, d) for i in net.line for d in "fb" if net.lanes(i, d)]:
        if v in index:
            continue
        work = [(v, iter(sorted(after[v])))]
        index[v] = low[v] = count = count + 1
        stack.append(v), on.add(v)
        while work:
            u, it = work[-1]
            for w in it:
                if w not in index:
                    index[w] = low[w] = count = count + 1
                    stack.append(w), on.add(w)
                    work.append((w, iter(sorted(after[w]))))
                    break
                if w in on:
                    low[u] = min(low[u], index[w])
            else:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[u])
                if low[u] == index[u]:
                    comp = []
                    while True:
                        w = stack.pop()
                        on.discard(w), comp.append(w)
                        if w == u:
                            break
                    out.append(comp)
    out.sort(key=len, reverse=True)
    return {w: k for k, comp in enumerate(out, 1) for w in comp}


# --------------------------------------------------------------------------------------------- paint
def paint(net: Net, crossings: list):
    """crossings: [(x, y, with lights)]"""
    g = net.graph
    ids = list(net.line)
    lines = [shapely.LineString(net.line[i]) for i in ids]
    tree = shapely.STRtree(lines)
    zebras = defaultdict(list)
    for x, y, lit in crossings:
        p = shapely.Point(x, y)
        near = [k for k in tree.query(p, predicate="dwithin", distance=12.0) if g.roads[ids[k]].cls not in ("pedestrian", "track", "motorway")]
        if not near:
            continue
        k = min(near, key=lambda k: lines[k].distance(p))
        L, s = lines[k].length, lines[k].project(p)
        r = g.roads[ids[k]]
        lo, hi = 2.6, L - 2.6
        # one that the map has inside the junction moves to where the street begins
        if hi < lo or lines[k].distance(p) > (12.0 if s < 0.1 or s > L - 0.1 else r.side(True) + 1):
            continue
        s = float(np.clip(s, lo, hi))
        if all(abs(s - q) > 9 for q, _ in zebras[ids[k]]):
            zebras[ids[k]].append((s, lit))
    for i in ids:
        r, p = g.roads[i], net.line[i]
        L = geom.length(p)
        add = lambda kind, s0, s1, off, w, dash=0.0, gap=0.0, turns="": net.marks.append(
            Mark(i, kind, s0, s1, off, w, geom.cut(geom.offset(p, off), *(np.array([s0, s1]) / L * geom.length(geom.offset(p, off)))), dash, gap, turns))

        def across(kind, s, thick, a, b):
            q, h = geom.at(p, [s])[0], geom.at(p, [min(s + 0.5, L)])[0] - geom.at(p, [max(s - 0.5, 0)])[0]
            h /= max(np.hypot(*h), 1e-9)
            n = np.array([-h[1], h[0]])
            net.marks.append(Mark(i, kind, s - thick / 2, s + thick / 2, (a + b) / 2, abs(b - a), np.array([q + n * a, q + n * b])))
        soft = r.surface in SOFT
        paved = not soft and r.cls not in ("track", "pedestrian")
        for s, lit in sorted(zebras.get(i, ())):
            net.crossings.append((i, s, lit))
            if paved:
                across("zebra", s, 4.0 if r.rank > 3 else 3.0, -r.side(False) + 0.2, r.side(True) - 0.2)
        if not paved or L < 3:
            continue
        busy = [(s - 2.6, s + 2.6) for s, _ in zebras.get(i, ())]
        free = lambda a, b: [(x, y) for x, y in _minus(a, b, busy) if y - x > 1.0]
        stops = {}                               # end -> where the vehicles wait
        for d, e in (("f", 1), ("b", 0)):
            if not net.lanes(i, d):
                continue
            j = net.junctions[net.at[i, e]]
            sign = j.signs.get((i, d), "")
            if sign not in ("signal", "stop", "yield") or r.cls == "service" and sign == "yield" and not j.ring:
                continue
            back = 0.4
            for s, _ in zebras.get(i, ()):
                gap = L - s if e == 1 else s
                if gap < 9:
                    back = max(back, gap + 3.0)
            s = L - back if e == 1 else back
            if not 0.3 < s < L - 0.3:
                continue
            a, b = (-r.half, -r.half + r.nf * r.lw) if d == "f" else (r.half - r.nb * r.lw, r.half)
            across("yield" if sign == "yield" else "stop", s, 0.4, a + 0.1, b - 0.1)
            stops[e] = back
        lo, hi = stops.get(0, 0.0) + (0.4 if 0 in stops else 0), L - stops.get(1, 0.0) - (0.4 if 1 in stops else 0)
        if hi - lo < 1:
            continue
        # between lanes of one direction: dashes, unbroken where one waits; between the directions: a line of its own
        for d, e in (("f", 1), ("b", 0)):
            n = net.lanes(i, d)
            hold = 0.0 if e not in stops else min(15.0, (hi - lo) / 2)
            for k in range(1, n):
                off = -r.half + k * r.lw if d == "f" else r.half - k * r.lw
                cut = hi - hold if e == 1 else lo + hold
                loose, tight = ((lo, cut), (cut, hi)) if e == 1 else ((cut, hi), (lo, cut))
                for a, b in free(*loose):
                    add("lane", a, b, off, 0.10, 2.0 if r.speed <= 60 else 3.5, 5.5 if r.speed <= 60 else 9.0)
                for a, b in free(*tight) if hold else ():
                    add("lane", a, b, off, 0.10)
        if r.nf and r.nb and not r.shared and (r.rank >= 5 or r.lanes > 2 or r.rank == 4 and not r.urban):
            off = -r.half + r.nf * r.lw
            hold = [min(12.0, (hi - lo) / 3) if e in stops else 0.0 for e in (0, 1)]
            many = r.lanes > 2
            for a, b in free(lo + hold[0], hi - hold[1]):
                add("centre", a, b, off, 0.15 if many else 0.10, *((0.0, 0.0) if many else (2.0, 5.5) if r.speed <= 60 else (3.5, 9.0)))
            for a, b in ((lo, lo + hold[0]), (hi - hold[1], hi)):
                for x, y in free(a, b) if b - a > 1 else ():
                    add("centre", x, y, off, 0.15 if many else 0.10)
        if r.cls in ("motorway", "trunk") or r.rank >= 5 and not r.urban and not r.ring:
            for a, b in free(0.0, L):
                add("edge", a, b, -r.half, 0.15), add("edge", a, b, r.half, 0.15)
        # arrows on the lanes in front of a junction where there is a choice of lanes
        for d, e in (("f", 1), ("b", 0)):
            n = net.lanes(i, d)
            j = net.junctions[net.at[i, e]]
            if n < 2 or r.ring or j.kind not in ("traffic_light", "priority") or r.rank < 5:
                continue
            for k in range(n):
                to = {t.turn for t in j.turns if t.src == (i, d, k)} - {"uturn"}
                if not to:
                    continue
                for back in (6.0, 30.0):
                    s = (hi - back - 5) if e == 1 else (lo + back)
                    if s < lo + 1 or s + 5 > hi - 1 or any(a - 1 < s + 5 and s < b + 1 for a, b in busy):
                        continue
                    add("arrow", s, s + 5, net.off(i, d, k), 1.2, turns=(";".join(sorted(to)) + ("" if e == 1 else "|back")))


def paint_over(net: Net):
    """the lines between lanes go on through a junction for those who do not wait there: round a roundabout, along a main street past
    its side streets, and where a street only changes its width"""
    g = net.graph
    for j in net.junctions.values():
        way = {}
        for t in j.turns:
            r, o = g.roads[t.src[0]], g.roads[t.dst[0]]
            if t.turn == "through" and (r.ring and o.ring if j.ring else j.kind == "joint" or j.signs.get(t.src[:2]) == "priority" and r.rank >= 5 and o.rank >= 5):
                way.setdefault(t.src, []).append(t)
        way = {k: v[0] for k, v in way.items() if len(v) == 1}
        between = lambda a, b: (geom.at(a, np.linspace(0, geom.length(a), 12)) + geom.at(b, np.linspace(0, geom.length(b), 12))) / 2
        for (i, d, k), t in way.items():
            r = g.roads[i]
            if r.surface in SOFT or r.cls in ("track", "pedestrian", "service") or geom.length(t.line) < 1.5:
                continue
            u = way.get((i, d, k + 1))
            fast = r.speed > 60
            if u and u.dst[:2] == t.dst[:2] and u.dst[2] == t.dst[2] + 1:
                net.over.append((j.id, "lane", between(t.line, u.line), 0.10, 2.0, 2.0 if j.ring else 9.0 if fast else 5.5))
            elif not u and d == "f" and r.nb and not r.shared and k == r.nf - 1:
                o, f, m = t.dst
                back = way.get((o, "b" if f == "f" else "f", g.roads[o].nb - 1 if f == "f" else g.roads[o].nf - 1))
                if back and back.dst == (i, "b", r.nb - 1) and m == net.lanes(o, f) - 1:
                    net.over.append((j.id, "centre", between(t.line, back.line[::-1]), 0.10, 2.0, 2.0))


def _minus(a, b, busy):
    out = [(a, b)]
    for x, y in busy:
        out = [q for p in out for q in ((p[0], min(p[1], x)), (max(p[0], y), p[1])) if q[1] > q[0]]
    return out


# --------------------------------------------------------------------------------------------- all of it
def lay_out(g: Graph, rings: list[Ring], buildings: list, points: list, crossings: list) -> Net:
    smooth(g)
    junctions, where = group(g)
    known, tight = {}, set()
    for _ in range(6):
        want = {}
        for j in junctions.values():
            key = (frozenset(j.arms), frozenset(j.inner))
            if key not in known:
                known[key] = dict(zip(j.arms, reach(g, j)))
            want.update(known[key])
        # two junctions with no room for a car between them are one
        more = {i for i, r in g.roads.items() if (i, 0) in want and not r.ring and i not in tight and geom.length(r.pts) < 16 and r.cls != "service"
                and geom.length(r.pts) - want[i, 0] - want[i, 1] < 4.0 and all(len(junctions[where[i, e]].arms) > 2 and not junctions[where[i, e]].ring for e in (0, 1))}
        loops = [i for i in g.roads if (i, 0) in where and where[i, 0] == where.get((i, 1))]
        for i in loops:                              # a street back to where it began: two halves, SUMO has no edge from a junction to itself
            r = g.roads.pop(i)
            half, n = geom.length(r.pts) / 2, ("half", i)
            g.xy[n] = geom.at(r.pts, [half])[0]
            g.add(replace(r, b=n, pts=geom.cut(r.pts, 0, half), ends=(r.ends[0], -2 * i), turns=((), r.turns[1])))
            g.add(replace(r, a=n, pts=geom.cut(r.pts, half, 2 * half), ends=(-2 * i - 1, r.ends[1]), turns=(r.turns[0], ())))
        if not more and not loops:
            break
        tight |= more
        junctions, where = group(g, tight)
    for j in junctions.values():
        if len(j.nodes) > 1:
            g.fixed("several nodes of the map that are one junction", j.xy)
    inner = {i for j in junctions.values() for i in j.inner}
    line = {}
    for i, r in g.roads.items():
        if i in inner:
            continue
        L = geom.length(r.pts)
        a, b = want[i, 0], want[i, 1]
        most = max(L - 2.0, 0.6 * L) if not r.ring else max(L - 2.5, 0.55 * L)
        if a + b > most:                         # short streets keep a piece of their own
            x, y = min(a, most / 2), min(b, most / 2)
            a, b = (min(a, most - y), y) if a > b else (x, min(b, most - x))
        want[i, 0], want[i, 1] = a, b
        line[i] = geom.clean(geom.cut(r.pts, a, L - b), 0.01)
    houses = shapely.STRtree(buildings) if len(buildings) else None
    for j in junctions.values():
        j.outline = outline(g, j, want, houses)
    net = Net(g, rings, junctions, line, where)
    connect(net)
    pave_turns(net, houses)
    rule(net, points)
    net.part = groups(net)
    paint(net, crossings)
    paint_over(net)
    return net
