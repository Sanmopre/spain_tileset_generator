"""Roads under the ground: how deep each tunnel runs, where its ramps are cut into the ground, and its walls, ceilings, mouths and fittings.

The map knows where a tunnel starts and ends and on which level it runs, not how deep. The depth follows from what it has to pass
under: the ground above it less a clear height and a slab, and the tunnels of higher levels. From there the road climbs to the mouth
no steeper than a street of its kind, in an open cutting where the slab would stand out of the ground. The same heights are in
roads.xml, in the SUMO network and in what is drawn, so that traffic runs on the road that is seen.

Everything works on points every few metres along the streets, joined at the junctions."""
from __future__ import annotations

import heapq
import math
from collections import defaultdict
from dataclasses import dataclass, field

import numpy as np
import shapely

from . import geom

STEP = 5.0
SLAB = 0.8                # metres: ceiling and what lies on it
COVER = 0.5               # metres of ground over the slab, where there is room
VERGE = 0.6               # metres between kerb and wall
CUT = 0.12                # metres: a road this far under the ground needs a cutting
REACH = 260.0             # metres: how far a ramp may start before the mouth
SAME = 1.2                # metres: two roads beside each other are in one tunnel when their heights differ by less


@dataclass
class Kind:
    """What a class of street needs: clear height (the asphalt is drawn 0.36 m over the profile), the least it can do with, slopes (wished for, and the steepest ones to try)"""
    clear: float
    least: float
    slope: float
    steep: tuple


ROAD = Kind(5.3, 4.8, 0.06, (0.08, 0.11, 0.15, 0.2, 0.26))
SERVICE = Kind(3.9, 3.1, 0.12, (0.14, 0.17, 0.21, 0.26, 0.3))


def kind_of(r) -> Kind:
    return SERVICE if r.cls in ("service", "living_street", "pedestrian", "track") else ROAD


@dataclass
class Sunk:
    """The heights of a street (or of the mouths of a junction) that leaves the ground"""
    s: np.ndarray                 # metres along net.line
    z: np.ndarray                 # the road
    top: np.ndarray               # the ceiling, NaN: open to the sky
    ground: np.ndarray


@dataclass
class Tunnels:
    roads: dict = field(default_factory=dict)          # road -> Sunk
    junctions: dict = field(default_factory=dict)      # junction -> (points x y z, ceiling or NaN)
    skipped: set = field(default_factory=set)          # tunnels of the map that are passages on the ground, under a building
    report: dict = field(default_factory=dict)

    def height(self, i, line: np.ndarray, t: np.ndarray) -> np.ndarray:
        """of the road at the fractions t of its length"""
        k = self.roads[i]
        return np.interp(t * k.s[-1], k.s, k.z)

    def over(self, k, p) -> np.ndarray:
        """of a junction at points: between the heights of its streets"""
        return blend(self.junctions[k][0], p)


def blend(known: np.ndarray, p) -> np.ndarray:
    p = np.asarray(p, float).reshape(-1, 2)
    w = 1.0 / (((p[:, None, :] - known[None, :, :2]) ** 2).sum(axis=2) + 0.01) ** 1.5
    return (w * known[None, :, 2]).sum(axis=1) / w.sum(axis=1)


def _under_buildings(line, buildings, tree) -> float:
    g = shapely.LineString(line)
    hit = tree.query(g, predicate="intersects") if tree is not None else ()
    return shapely.union_all([buildings[k] for k in hit]).intersection(g).length / max(g.length, 1e-6) if len(hit) else 0.0


class Solver:
    def __init__(self, net, ground, buildings=(), measured=None):
        self.net, self.ground, self.measured = net, ground, measured
        g = net.graph
        self.tree = shapely.STRtree(buildings) if len(buildings) else None
        self.buildings = buildings
        out = self.out = Tunnels()
        mapped = [i for i in net.line if g.roads[i].level[1]]
        out.skipped = {i for i in mapped if g.roads[i].layer >= 0 and _under_buildings(net.line[i], buildings, self.tree) > 0.5}
        self.deep = {i for i in mapped if i not in out.skipped}
        if not self.deep:
            return
        self._streets()
        self._points()
        self._solve()
        self._results()

    # ------------------------------------------------------------------------------------- which streets, which points
    def _streets(self):
        net, g, J = self.net, self.net.graph, self.net.junctions
        self.anchor = set()
        for k, j in J.items():
            up = [i for i, _ in j.arms if i not in self.deep]
            if any(g.roads[i].bridge or i in self.out.skipped for i in up) or (up and (len(j.arms) == 1 or len(j.arms) > 2 and len(up) > 1)):
                self.anchor.add(k)
        self.ramps = set()
        todo = [(0.0, net.at[i, e]) for i in self.deep for e in (0, 1)]
        seen = {}
        heapq.heapify(todo)
        while todo:
            d, k = heapq.heappop(todo)
            if d >= seen.get(k, math.inf) or d > REACH:
                continue
            seen[k] = d
            if k in self.anchor:
                continue
            for i, e in J[k].arms:
                if i not in self.deep and not g.roads[i].bridge:
                    self.ramps.add(i)
                    heapq.heappush(todo, (d + geom.length(net.line[i]), net.at[i, 1 - e]))
        self.used = sorted(self.deep | self.ramps)

    def _points(self):
        net, g = self.net, self.net.graph
        self.at, xy, road, deep, clear, least, slope = {}, [], [], [], [], [], []
        self.s = {}
        links = []
        n = 0
        for i in self.used:
            p = net.line[i]
            L = geom.length(p)
            s = self.s[i] = np.linspace(0, L, max(2, int(math.ceil(L / STEP)) + 1))
            self.at[i] = np.arange(n, n + len(s))
            k = kind_of(g.roads[i])
            xy.append(geom.at(p, s))
            road += [i] * len(s)
            deep += [i in self.deep] * len(s)
            clear += [k.clear] * len(s)
            least += [k.least] * len(s)
            slope += [k.slope] * len(s)
            links += [(n + a, n + a + 1, float(s[a + 1] - s[a])) for a in range(len(s) - 1)]
            n += len(s)
        self.joint = {}
        ends = defaultdict(list)
        for i in self.used:
            for e in (0, 1):
                ends[net.at[i, e]].append(int(self.at[i][0 if e == 0 else -1]))
        points = np.vstack(xy)
        for k, e in sorted(ends.items()):
            self.joint[k] = n
            xy.append(np.asarray(net.junctions[k].xy, float)[None])
            arms = [i for i, _ in net.junctions[k].arms]
            under = all(i in self.deep for i in arms)
            kinds = [kind_of(g.roads[i]) for i in arms]
            road.append(-k)
            deep.append(under)
            clear.append(max(q.clear for q in kinds))
            least.append(max(q.least for q in kinds))
            slope.append(min(q.slope for q in kinds))
            links += [(n, a, max(float(np.hypot(*(points[a] - net.junctions[k].xy))), 0.5)) for a in e]
            n += 1
        self.xy, self.road = np.vstack(xy), np.array(road)
        self.under, self.clear, self.least, self.slope = np.array(deep), np.array(clear), np.array(least), np.array(slope)
        self.fixed = np.zeros(n, bool)
        for k, a in self.joint.items():
            self.fixed[a] = k in self.anchor
        self.near = [[] for _ in range(n)]
        for a, b, d in links:
            self.near[a].append((b, d)), self.near[b].append((a, d))
        self.g = self.ground(self.xy)
        # no road lies higher than what was measured in the cutting of its ramp; a few centimetres of difference say nothing
        dent = np.maximum(self.g - self.measured(self.xy), 0) if self.measured is not None else np.zeros(n)
        u = np.clip((dent - 0.1) / 0.5, 0, 1)
        self.bed = self.g - np.where(self.fixed, 0, dent * u * u * (3 - 2 * u))
        # a mouth in the elevation model is a dent of the ramp outside: what the tunnel passes under is the ground around it
        high = self.g.copy()
        for _ in range(3):
            last = high.copy()
            for a in np.flatnonzero(self.under) if self.measured is None else ():
                high[a] = max([last[a]] + [last[b] for b, _ in self.near[a] if self.under[b]])
        self.high = high
        self.part = self._parts()
        self._crossings()

    def _parts(self):
        part = np.full(len(self.xy), -1)
        for a in range(len(self.xy)):
            if part[a] >= 0:
                continue
            todo = [a]
            part[a] = a
            while todo:
                for b, _ in self.near[todo.pop()]:
                    if part[b] < 0:
                        part[b] = a
                        todo.append(b)
        return part

    def half(self, a) -> float:
        i = self.road[a]
        if i < 0:
            o = self.net.junctions[-i].outline
            return 4.0 if o is None else max(3.0, math.sqrt(o.area / math.pi))
        r = self.net.graph.roads[i]
        return max(r.side(True), r.side(False))

    def layer(self, a) -> float:
        i = self.road[a]
        return self.net.junctions[-i].level[2] if i < 0 else self.net.graph.roads[i].layer

    def _crossings(self):
        """pairs of points, the second under the first; and where something stands over a point: streets, houses"""
        net, g = self.net, self.net.graph
        half = np.array([self.half(a) for a in range(len(self.xy))])
        layer = np.array([self.layer(a) if self.under[a] else 0.0 for a in range(len(self.xy))])
        pts = shapely.points(self.xy)
        tree = shapely.STRtree(pts)
        self.pairs = []
        for a in np.flatnonzero(self.under):
            for b in tree.query(pts[a].buffer(half[a] + 14.0)):
                if layer[b] > layer[a] and np.hypot(*(self.xy[a] - self.xy[b])) < half[a] + half[b] + STEP / 2 and not self._close(a, b, 45.0):
                    self.pairs.append((int(b), int(a)))
        used = set(self.used)
        over = [geom.ribbon(net.line[i], g.roads[i].side(True), g.roads[i].side(False)) for i in net.line if i not in used and not g.roads[i].bridge]
        over += [j.outline for k, j in net.junctions.items() if j.outline is not None and (k not in self.joint or k in self.anchor)]
        over += list(self.buildings)
        self.busy = np.zeros(len(self.xy), bool)
        if over:
            hit = shapely.STRtree(over).query(pts[self.under].tolist(), predicate="dwithin", distance=1.5)
            self.busy[np.flatnonzero(self.under)[np.unique(hit[0])]] = True

    def _close(self, a, b, most) -> bool:
        """one is reached from the other within so many metres of road"""
        seen, todo = {a: 0.0}, [(0.0, a)]
        while todo:
            d, k = heapq.heappop(todo)
            if k == b:
                return True
            for n, L in self.near[k]:
                if d + L < min(most, seen.get(n, math.inf)):
                    seen[n] = d + L
                    heapq.heappush(todo, (d + L, n))
        return False

    # ------------------------------------------------------------------------------------- the heights
    def _spread(self, start: np.ndarray, slope, sign: int) -> np.ndarray:
        """sign 1: the highest heights under all of start that climb no faster than the slope; -1: the lowest ones over them"""
        z = start.copy() * sign
        heap = [(v, a) for a, v in enumerate(z) if np.isfinite(v)]
        heapq.heapify(heap)
        while heap:
            v, a = heapq.heappop(heap)
            if v > z[a]:
                continue
            for b, d in self.near[a]:
                w = v + d * (slope[a] + slope[b]) / 2
                if w < z[b] - 1e-9:
                    z[b] = w
                    heapq.heappush(heap, (w, b))
        return z * sign

    def _solve(self):
        cap = np.where(self.under, self.high - self.clear - SLAB - COVER, np.inf)
        steps = len(ROAD.steep)
        level = defaultdict(int)                             # part -> which of the steep slopes
        steep = {0: np.array([(SERVICE if c == SERVICE.clear else ROAD).steep for c in self.clear])}[0]
        for _ in range(steps + 6):
            slope = np.array([steep[a, level[p]] for a, p in enumerate(self.part)])
            wished = np.minimum(self._spread(np.minimum(cap, self.bed), self.slope, 1), self.g)
            floor = self._spread(np.where(self.fixed, self.g, -np.inf), slope, -1)
            z = np.minimum(np.maximum(wished, floor), np.where(self.under, np.inf, self.g))
            z = np.minimum(z, self.g)
            z = self._smooth(z)
            self.z = z
            again = False
            for up, low in self.pairs:                       # a tunnel under another road that lies deep itself
                most = z[up] - SLAB - 0.2 - self.clear[low]
                if most < cap[low] - 0.05:
                    cap[low], again = most, True
            bad = self._open() & self.busy
            for p in {self.part[a] for a in np.flatnonzero(bad)}:
                if level[p] < steps - 1:
                    level[p] += 1
                    again = True
            if not again:
                break
        self.out.report["open under streets or houses"] = int((self._open() & self.busy).sum())

    def _open(self) -> np.ndarray:
        """points of a tunnel where no slab fits between the road and the ground"""
        return self.under & (self.z + self.least + SLAB > self.high - 0.05)

    def _smooth(self, z):
        z = z.copy()
        idx = [(a, [b for b, _ in n]) for a, n in enumerate(self.near) if n and not self.fixed[a]]
        width = max((len(n) for _, n in idx), default=1)
        who = np.array([a for a, _ in idx])
        other = np.array([n + [n[0]] * (width - len(n)) for _, n in idx])
        weight = np.array([[1.0 / len(n)] * len(n) + [0.0] * (width - len(n)) for _, n in idx])
        for _ in range(10):
            z[who] = 0.5 * z[who] + 0.5 * (z[other] * weight).sum(axis=1)
            z = np.minimum(z, self.g)
        return np.where(~self.under & (self.g - z < 0.04), self.g, z)

    def _results(self):
        open_ = self._open() | ~self.under
        top = np.where(open_, np.nan, np.maximum(self.z + self.least, np.minimum(self.z + self.clear, self.high - SLAB - 0.05)))
        out, net = self.out, self.net
        for i in self.used:
            a = self.at[i]
            if i in self.deep or (self.g[a] - self.z[a]).max() > 0.03:
                out.roads[i] = Sunk(self.s[i], self.z[a], top[a], self.g[a])
        for k, a in self.joint.items():
            arms = [(i, e) for i, e in net.junctions[k].arms]
            if not any(i in out.roads for i, _ in arms):
                continue
            known = []
            for i, e in arms:
                line = net.line[i]
                r = net.graph.roads[i]
                cross = np.array([geom.offset(line, d)[0 if e == 0 else -1] for d in (r.side(True), 0.0, -r.side(False))])
                if i in out.roads:
                    known += [(*p, out.roads[i].z[0 if e == 0 else -1]) for p in cross]
                else:
                    known += [(*p, z) for p, z in zip(cross, self.ground(cross))]
            if k in self.anchor:                             # the streets on the ground keep it: also the corners of the junction
                o = net.junctions[k].outline
                if o is not None:
                    c = shapely.get_coordinates(o)
                    far = c[[min(np.hypot(*(q - p[:2])) for p in known) > 1.5 for q in c]] if len(c) else c
                    known += [(*p, z) for p, z in zip(far, self.ground(far))] if len(far) else []
            out.junctions[k] = (np.array(known), float(top[a]) if all(i in self.deep for i, _ in arms) else math.nan)
        covered = sum(float(np.diff(k.s)[~np.isnan(k.top[1:]) & ~np.isnan(k.top[:-1])].sum()) for k in out.roads.values())
        out.report.update({"streets": len(self.deep), "covered m": round(covered), "deepest m": round(float((self.g - self.z).max()), 1),
                           "passages on the ground": len(out.skipped)})


def solve(net, ground, buildings=(), measured=None) -> Tunnels:
    return Solver(net, ground, buildings, measured).out


def dents(net, ground, buildings=()) -> list:
    """Where the measured ground shows a tunnel's ramps or openings: pieces of its streets that lie below the ground on both sides,
    with a steep edge on one side at least (the slopes of a cutting through a hill are ground like any other)."""
    s = Solver(net, ground, buildings)
    out = []
    if not s.deep:
        return out
    low = defaultdict(list)
    for i in s.used:
        r, line = net.graph.roads[i], net.line[i]
        p = geom.at(line, s.s[i])
        L = geom.length(line)
        n = geom.normals(p)
        z = ground(p)
        side = []
        for sign, half in ((1, r.side(True)), (-1, r.side(False))):
            side.append(np.array([ground(p + n * sign * (half + d)) - z for d in (5.0, 9.0, 14.0, 20.0)]))
        rise = np.minimum(side[0].max(axis=0), side[1].max(axis=0))
        dent = (rise > 0.35) & (np.maximum(side[0][0], side[1][0]) > 0.6 * rise)
        for a in range(len(p) - 1):
            if dent[a] or dent[a + 1]:
                out.append(shapely.make_valid(geom.ribbon(geom.cut(line, s.s[i][a], min(s.s[i][a + 1], L)), r.side(True) + VERGE, r.side(False) + VERGE)))
        for e in (0, 1):
            low[net.at[i, e]].append(bool(dent[0 if e == 0 else -1]))
    for k, d in low.items():
        o = net.junctions[k].outline
        if any(d) and k not in s.anchor and o is not None and not o.is_empty:
            out.append(o)
    return out


# --------------------------------------------------------------------------------------------- what is built
@dataclass
class Piece:
    area: object                  # the ground between the kerbs
    state: str                    # covered, open, ground
    road: int                     # or minus the junction
    a: int = 0                    # first station of a street's piece
    z: float = 0.0


def _rows(p) -> str:
    return ";".join(",".join(f"{v:.2f}" for v in q) for q in p)


class Builder:
    def __init__(self, net, tun: Tunnels, ground):
        self.net, self.tun, self.ground = net, tun, ground
        self.parts, self.areas, self.things = [], [], []
        self._pieces()
        self._walls()
        self._ceilings()
        self._mouths()
        self._fittings()
        self._areas()

    def _pieces(self):
        net, g = self.net, self.net.graph
        self.pieces = []
        for i, k in sorted(self.tun.roads.items()):
            r, deep = g.roads[i], bool(g.roads[i].level[1])
            drop = k.ground - k.z
            for a in range(len(k.s) - 1):
                covered = not np.isnan(k.top[a:a + 2]).any()
                state = "covered" if covered else "open" if deep or drop[a:a + 2].max() > CUT else "ground"
                band = geom.ribbon(geom.cut(net.line[i], k.s[a], k.s[a + 1]), r.side(True), r.side(False))
                self.pieces.append(Piece(shapely.make_valid(band), state, i, a, float(k.z[a:a + 2].mean())))
        for j, (known, top) in sorted(self.tun.junctions.items()):
            o = net.junctions[j].outline
            if o is None or o.is_empty:
                continue
            deep = (self.ground(known[:, :2]) - known[:, 2]).max() > CUT
            self.pieces.append(Piece(o, "covered" if not math.isnan(top) else "open" if deep else "ground", -j, 0, float(known[:, 2].mean())))
            for i, e in net.junctions[j].arms:             # the streets on the ground that start here
                if i not in self.tun.roads:
                    r, line = g.roads[i], net.line[i]
                    L = geom.length(line)
                    near = geom.cut(line, 0, min(6.0, L)) if e == 0 else geom.cut(line, max(0.0, L - 6.0), L)
                    self.pieces.append(Piece(geom.ribbon(near, r.side(True), r.side(False)), "ground", i, -1, float(self.ground(near).mean())))
        # with the verges: a street's piece only to its sides, a junction where no street begins
        self.wide = []
        for p in self.pieces:
            if p.road >= 0 and p.a >= 0:
                r, k = g.roads[p.road], self.tun.roads[p.road]
                self.wide.append(shapely.make_valid(geom.ribbon(geom.cut(net.line[p.road], k.s[p.a], k.s[p.a + 1]), r.side(True) + VERGE, r.side(False) + VERGE)))
            else:
                self.wide.append(p.area)
        by = defaultdict(list)
        for p, w in zip(self.pieces, self.wide):
            by[p.road].append(w)
        for n, p in enumerate(self.pieces):
            if p.road < 0:
                arms = [w for i, _ in net.junctions[-p.road].arms for w in by.get(i, ())]
                self.wide[n] = p.area.buffer(VERGE, join_style="mitre", mitre_limit=1.5).difference(shapely.union_all(arms))
        self.tree = shapely.STRtree(self.wide)

    def _linked(self, p: Piece, q: Piece) -> bool:
        if p.road == q.road:
            return abs(p.a - q.a) <= 1
        for x, y in ((p, q), (q, p)):
            if x.road < 0 <= y.road:
                return any(i == y.road for i, _ in self.net.junctions[-x.road].arms) and abs(x.z - y.z) < 2.0
        return abs(p.z - q.z) < SAME

    def heights(self, p: Piece, q: np.ndarray):
        """road, ceiling (NaN under the sky) and metres along the street at points"""
        if p.road < 0:
            known, top = self.tun.junctions[-p.road]
            z = blend(known, q)
            return z, np.full(len(q), top if p.state == "covered" else np.nan) , geom.stations(q)
        k, line = self.tun.roads[p.road], shapely.LineString(self.net.line[p.road])
        s = np.clip(shapely.line_locate_point(line, shapely.points(q)), k.s[p.a], k.s[p.a + 1])
        return np.interp(s, k.s, k.z), np.interp(s, k.s, k.top) if p.state == "covered" else np.full(len(q), np.nan), s

    def _lanes(self):
        """every street of the tunnels, a little narrower than its asphalt and a metre longer: no wall may stand there"""
        g = self.net.graph
        self.lane, self.lane_of = [], sorted(self.tun.roads)
        for i in self.lane_of:
            r, p = g.roads[i], np.asarray(self.net.line[i], float)
            a, b = p[0] - p[1], p[-1] - p[-2]
            p = np.vstack([p[0] + a / max(np.hypot(*a), 1e-9), p, p[-1] + b / max(np.hypot(*b), 1e-9)])
            self.lane.append(shapely.make_valid(geom.ribbon(p, max(r.side(True) - 0.4, 0.3), max(r.side(False) - 0.4, 0.3))))
        self.lanes = shapely.STRtree(self.lane)

    def _clear_of_lanes(self, p: Piece, w):
        """what is left of a wall where a street runs through it at its height: pieces that do not quite meet in a bend, tunnels that join"""
        for m in self.lanes.query(w, predicate="intersects"):
            i, part = self.lane_of[m], w.intersection(self.lane[m])
            if part.length < 0.05:
                continue
            c = part.interpolate(0.5, normalized=True) if part.geom_type == "LineString" else part.centroid
            q = np.array([[c.x, c.y]])
            low, top, _ = self.heights(p, q)
            k = self.tun.roads[i]
            z = float(np.interp(shapely.LineString(self.net.line[i]).project(c), k.s, k.z))
            high = top[0] if p.state == "covered" else self.ground(q)[0]
            if high > z + 0.3 and low[0] < z + kind_of(self.net.graph.roads[i]).least:
                w = w.difference(self.lane[m])
        return w

    def _walls(self):
        self.wall = []
        self._lanes()
        for n, p in enumerate(self.pieces):
            if p.state == "ground":
                continue
            others = [self.wide[m] for m in self.tree.query(self.wide[n], predicate="intersects") if m != n and self._linked(p, self.pieces[m])]
            rings = [shapely.LineString(a.exterior) for a in geom.polygons(self.wide[n])]
            rest = shapely.union_all(rings)
            if others:
                rest = rest.difference(shapely.union_all(others).buffer(0.01))
            rest = self._clear_of_lanes(p, rest)
            if rest.is_empty:
                continue
            lines = [rest] if rest.geom_type == "LineString" else list(getattr(shapely.line_merge(rest), "geoms", [shapely.line_merge(rest)]))
            for w in lines:
                if w.geom_type != "LineString" or w.length < 0.1:
                    continue
                c = shapely.get_coordinates(w)
                for end, by in ((0, 1), (-1, -2)):         # a hair longer, so that no light falls through the joints
                    d = c[end] - c[by]
                    c[end] += d / max(np.hypot(*d), 1e-9) * 0.03
                c = geom.densify(c, 2.5)
                mid, d = (c[0] + c[1]) / 2, c[1] - c[0]
                left = np.array([-d[1], d[0]]) / max(np.hypot(*d), 1e-9)
                if not self.wide[n].contains(shapely.Point(mid + left * 0.03)):
                    c = c[::-1]                            # the road is to the left of its walls
                z, top, s = self.heights(p, c)
                g = self.ground(c)
                lid = p.state == "covered" and (g < top + SLAB - 0.1).any()
                kind = "wall" if p.state == "covered" else "cutting"
                upper = top if p.state == "covered" else np.maximum(g, z)
                self.parts.append((kind, p.road, np.column_stack([c, z, upper, s]), 0.0))
                if lid:
                    self.parts.append(("outside", p.road, np.column_stack([c, np.minimum(g, top) - 0.4, top + SLAB, s]), 0.0))
                self.wall.append(shapely.LineString(c))

    def _runs(self, i):
        """[(first, last station)] of the covered parts of a street"""
        t = ~np.isnan(self.tun.roads[i].top)
        out, a = [], None
        for n, c in enumerate([*t, False]):
            if c and a is None:
                a = n
            elif not c and a is not None:
                if n - 1 > a:
                    out.append((a, n - 1))
                a = None
        return out

    def _ceilings(self):
        g = self.net.graph
        for i, k in sorted(self.tun.roads.items()):
            r = g.roads[i]
            for a, b in self._runs(i):
                line = geom.densify(geom.cut(self.net.line[i], k.s[a], k.s[b]), STEP)
                s = k.s[a] + geom.stations(line)
                l, rt = r.side(True) + VERGE, r.side(False) + VERGE
                mid = geom.offset(line, (l - rt) / 2) if abs(l - rt) > 0.01 else line
                top, ground = np.interp(s, k.s[a:b + 1], k.top[a:b + 1]), self.ground(mid)     # (only this run: next to it there is no ceiling)
                self.parts.append(("ceiling", i, np.column_stack([mid, top, top, s]), (l + rt) / 2))
                bare = ground < top + SLAB - 0.1
                n = 0
                while n < len(bare):
                    m = n
                    while m + 1 < len(bare) and bare[m + 1] == bare[n]:
                        m += 1
                    if bare[n]:
                        u, v = max(n - 1, 0), min(m + 2, len(bare))
                        if v - u > 1:
                            self.parts.append(("lid", i, np.column_stack([mid, top + SLAB, top + SLAB, s])[u:v], (l + rt) / 2))
                    n = m + 1

    def _mouths(self):
        """where the sky begins: a face over the road from the ceiling up to a parapet on the ground above"""
        g = self.net.graph
        self.mouth = []
        def face(i, s, out):
            r, k = g.roads[i], self.tun.roads[i]
            p = geom.at(self.net.line[i], [s])[0]
            n = geom.normals(geom.at(self.net.line[i], [max(s - 1, 0), min(s + 1, k.s[-1])]))[0]
            a, b = p + n * (r.side(True) + VERGE + 0.3), p - n * (r.side(False) + VERGE + 0.3)
            if out < 0:
                a, b = b, a                                # seen from outside the face runs from right to left
            line = geom.densify(np.array([a, b]), 2.0)
            z, top = np.interp(s, k.s, k.z), float(k.top[np.argmin(np.abs(k.s - s))])
            up = np.maximum(self.ground(line), top + SLAB).max()
            self.parts.append(("mouth", i, np.column_stack([line, np.full(len(line), top), np.full(len(line), up), np.full(len(line), z)]), 0.0))
            self.mouth.append((i, s, out, top, up))
        for i, k in sorted(self.tun.roads.items()):
            for a, b in self._runs(i):
                for at, end, out in ((a, 0, -1), (b, len(k.s) - 1, 1)):
                    if at != end:
                        face(i, k.s[at], out)
                    else:
                        j = self.net.at[i, 0 if out < 0 else 1]
                        if j in self.tun.junctions and math.isnan(self.tun.junctions[j][1]):
                            face(i, k.s[at], out)

    def _at_wall(self, p, tree, walls) -> bool:
        return len(tree.query(shapely.Point(p), predicate="dwithin", distance=0.35)) > 0

    def _fittings(self):
        g = self.net.graph
        tree = shapely.STRtree(self.wall) if self.wall else None
        def put(kind, i, s, off, z, top, along=1.0):
            line = self.net.line[i]
            p = geom.at(line, [s])[0]
            e = geom.at(line, [max(s - 0.5, 0), min(s + 0.5, geom.length(line))])
            d = (e[1] - e[0]) / max(np.hypot(*(e[1] - e[0])), 1e-9)
            q = p + np.array([-d[1], d[0]]) * off
            a = math.atan2(d[1], d[0]) + (0 if along > 0 else math.pi)
            self.things.append((kind, i, q, z, top, a))
        for i, k in sorted(self.tun.roads.items()):
            r = g.roads[i]
            l, rt = r.side(True) + VERGE, r.side(False) + VERGE
            for a, b in self._runs(i):
                s0, s1 = k.s[a], k.s[b]
                L = s1 - s0
                f = lambda s: (float(np.interp(s, k.s, k.z)), float(np.interp(s, k.s, k.top)))
                every = 9.0 if kind_of(r) is ROAD else 11.0
                rows = (0.0,) if l + rt < 7.5 else (l - 1.1, -rt + 1.1) if l + rt < 17 else (l - 1.1, 0.0, -rt + 1.1)
                n = max(1, int(round(L / every)))
                for s in s0 + (np.arange(n) + 0.5) * L / n:
                    for off in rows:
                        put("lamp", i, s, off, *f(s))
                wall = lambda s, off: tree is not None and self._at_wall(geom.offset(geom.at(self.net.line[i], [max(s - 1, 0), min(s + 1, k.s[-1])]), off).mean(axis=0), tree, self.wall)
                for name, step, start, side in (("exit_sign", 48.0, 20.0, 0), ("sos", 150.0, 35.0, -1), ("door", 200.0, 90.0, -1)):
                    if name == "door" and L < 160 or kind_of(r) is SERVICE and name != "exit_sign":
                        continue
                    for s in np.arange(s0 + start, s1 - 8.0, step):
                        for off in ((-rt,) if side < 0 else (l, -rt)):
                            if wall(s, off):
                                put(name, i, s, off, *f(s), along=1.0 if off > 0 else -1.0)
                            elif name == "door" and wall(s, l):
                                put(name, i, s, l, *f(s), along=1.0)
                if L > 220 and l + rt > 7.5:
                    for s in np.arange(s0 + 60, s1 - 40, 90.0):
                        z, top = f(s)
                        if top - z > 4.9:
                            for off in (-1.3, 1.3):
                                put("fan", i, s, off + (l - rt) / 2, z, top)
        for i, s, out, top, up in self.mouth:
            r = g.roads[i]
            if kind_of(r) is ROAD and up - top > 0.75 and net_goes_in(r, out):
                put("limit_sign", i, s, (r.side(True) - r.side(False)) / 2, top, up, along=out)

    def _areas(self):
        by = defaultdict(list)
        for p, w in zip(self.pieces, self.wide):
            if p.state == "ground":
                continue
            by["open" if p.state == "open" else "covered"].append(w)
            if p.state == "covered":
                c = shapely.get_coordinates(w)
                _, top, _ = self.heights(p, c)
                if (self.ground(c) < top + SLAB - 0.1).any():
                    by["lid"].append(w)
                if p.road < 0:
                    known, flat = self.tun.junctions[-p.road]
                    tops = []
                    for i, e in self.net.junctions[-p.road].arms:
                        k = self.tun.roads[i]
                        q = self.net.line[i][0 if e == 0 else -1]
                        t = k.top[0 if e == 0 else -1]
                        tops.append((*q, flat if np.isnan(t) else t))
                    for a in geom.polygons(w):
                        self.areas.append(("ceiling", a, _rows(tops)))
        for kind, a in by.items():
            for q in geom.polygons(shapely.union_all(a).buffer(0.05).buffer(-0.05).simplify(0.02)):
                if q.area > 0.5:
                    self.areas.append((kind, q, ""))


def net_goes_in(r, out) -> bool:
    """traffic drives into the tunnel at this mouth"""
    return r.nb > 0 if out > 0 else r.nf > 0


LAYERS = ("tunnel_parts", "tunnel_areas", "tunnel_objects")


def tables(net, tun: Tunnels, ground) -> dict:
    if not tun.roads:
        return {}
    b = Builder(net, tun, ground)
    name = lambda i: f"j{-i}" if i < 0 else str(net.graph.roads[i].osm[0])
    out = {"tunnel_parts": ("LineString", [shapely.LineString(p[:, :2]) for _, _, p, _ in b.parts],
                            {"kind": [k for k, *_ in b.parts], "road": [name(i) for _, i, *_ in b.parts],
                             "points": [_rows(p) for _, _, p, _ in b.parts], "half": [float(h) for *_, h in b.parts]}),
           "tunnel_areas": ("Polygon", [a for _, a, _ in b.areas], {"kind": [k for k, *_ in b.areas], "heights": [h for *_, h in b.areas]}),
           "tunnel_objects": ("Point", [shapely.Point(q) for _, _, q, *_ in b.things],
                              {"kind": [t[0] for t in b.things], "road": [name(t[1]) for t in b.things], "z": [float(t[3]) for t in b.things],
                               "top": [float(t[4]) for t in b.things], "angle": [float(t[5]) for t in b.things]})}
    return {k: v for k, v in out.items() if v[1]}
