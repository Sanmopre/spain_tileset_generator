"""(The file scripts/roofs.py of blender_procedural_generation, so that simple and detailed buildings get the same roofs: change it there first.)

Roofs over any outline, with courtyards: the straight skeleton of the polygon, by moving its edges inwards and following the
corners (a wavefront). prep.py calls it; Blender only turns the result into solids.

An edge moves with speed 1 (an eave: the roof rises from it) or 0 (a gable or a party wall: the roof ends there upright). The
point where the front of an edge arrives after the time t lies t metres inside, so a roof is a profile z(t):

  hipped, gabled, skillion   one slope (which edges move makes the difference)
  mansard, gambrel           steep below, flat above
  any of them with a cap     cut off level at that rise, as on deep city blocks

roof(rings, eaves, ...) -> {'faces': [{'poly': [[x, y, z], ...], 'edge': i, 'kind': 'slope' | 'flat'}], 'top': highest rise}

z is relative to the eaves line at the wall. Outlines with crossing or nearly parallel edges can defeat the wavefront; the
result is checked (area, one height per corner) and tried again with the edges moved by millimetres. None: no roof possible.
"""

from __future__ import annotations

from typing import Any
from collections.abc import Callable

import math, random

from shapely import union_all
from shapely.geometry import LineString, Polygon
from shapely.ops import polygonize

EPS = 1e-7
GRID = 0.001  # metres: the ends of the lines meet on it


class Edge:
    __slots__ = ('c', 'd', 'i', 'n', 'w')

    def __init__(self, a: tuple[float, float], b: tuple[float, float], w: float, i: int) -> None:
        L = math.dist(a, b)
        self.d = ((b[0] - a[0]) / L, (b[1] - a[1]) / L)
        self.n = (-self.d[1], self.d[0])  # inwards: outer rings run counter-clockwise, holes clockwise
        self.c = self.n[0] * a[0] + self.n[1] * a[1]
        self.w, self.i = w, i


class Corner:
    """meeting point of two moving edges"""

    __slots__ = ('alive', 'l', 'next', 'p', 'prev', 'r', 'reflex', 't', 'v')

    def __init__(self, l: Edge, r: Edge, p: tuple[float, float], t: float) -> None:
        self.l, self.r, self.p, self.t, self.alive = l, r, p, t, True
        det = l.n[0] * r.n[1] - l.n[1] * r.n[0]
        if abs(det) < 1e-6:  # the same line, or a ridge that is complete
            same = l.n[0] * r.n[0] + l.n[1] * r.n[1] > 0
            w = min(l.w, r.w) if same else 0
            self.v = (l.n[0] * w, l.n[1] * w)
            self.reflex = False
        else:
            self.v = ((l.w * r.n[1] - r.w * l.n[1]) / det, (l.n[0] * r.w - r.n[0] * l.w) / det)
            self.reflex = l.d[0] * r.d[1] - l.d[1] * r.d[0] < -1e-6

    def at(self, t: float) -> tuple[float, float]:
        return self.p[0] + self.v[0] * (t - self.t), self.p[1] + self.v[1] * (t - self.t)


def clean(poly: list, dist: float = 0.15, ang: float = 4.0) -> list[tuple[float, float]]:
    """drop near-duplicate and near-collinear vertices (catastro is full of them)"""
    pts = [tuple(p) for p in poly]
    changed = True
    while changed and len(pts) > 3:
        changed = False
        out = []
        n = len(pts)
        for i in range(n):
            p0, p1, p2 = (
                out[-1] if out else pts[-1],
                pts[i],
                pts[i + 1] if i + 1 < n else out[0] if out else pts[0],
            )  # (its neighbours that stay: of two points at a corner one has to)
            a = (p1[0] - p0[0], p1[1] - p0[1])
            b = (p2[0] - p1[0], p2[1] - p1[1])
            la, lb = math.hypot(*a), math.hypot(*b)
            if la < dist:
                changed = True
                continue
            cr = abs(a[0] * b[1] - a[1] * b[0]) / (la * lb + 1e-9)
            dot = a[0] * b[0] + a[1] * b[1]
            if cr < math.sin(math.radians(ang)) and dot > 0:
                changed = True
                continue
            out.append(p1)
        if len(out) < 3:
            break
        pts = out
    return pts


def crossing(l, r, t=0.0):
    det = l.n[0] * r.n[1] - l.n[1] * r.n[0]
    if abs(det) < 1e-6:
        return None
    a, b = l.c + l.w * t, r.c + r.w * t
    return (a * r.n[1] - b * l.n[1]) / det, (l.n[0] * b - r.n[0] * a) / det


def wavefront(loops, stop):
    """loops: [[Edge, ...]]. Returns the paths of the corners [(p, q)] and the outline that is left at the time `stop`"""
    corners, paths = [], []
    for edges in loops:
        ring = []
        for k, r in enumerate(edges):
            p = crossing(edges[k - 1], r)
            if p is None:
                return None
            ring.append(Corner(edges[k - 1], r, p, 0.0))
        for k, c in enumerate(ring):
            c.prev, c.next = ring[k - 1], ring[(k + 1) % len(ring)]
        corners += ring
    now = 0.0

    def end(c, t):
        c.alive = False
        q = c.at(t)
        if math.dist(c.p, q) > 1e-6:
            paths.append((c.p, q))
        return q

    def close(c, t):
        """two corners left: the ridge between them"""
        if c.next is c:
            end(c, t)
        elif c.next.next is c:
            a, b = end(c, t), end(c.next, t)
            if math.dist(a, b) > 1e-6:
                paths.append((a, b))
        else:
            return False
        return True

    for _ in range(12 * len(corners) + 40):
        live = [c for c in corners if c.alive]
        if not live:
            return paths, []
        best = None
        for c in live:
            n = c.next  # the edge between them shrinks to nothing
            d = c.r.d
            a, b = c.at(now), n.at(now)
            L = (b[0] - a[0]) * d[0] + (b[1] - a[1]) * d[1]
            s = (n.v[0] - c.v[0]) * d[0] + (n.v[1] - c.v[1]) * d[1]
            if s < -EPS or L < 1e-5:
                t = now + max(0.0, L / -s if s < -EPS else 0.0)
                if best is None or t < best[0] - 1e-9:
                    best = (t, 0, c, n)
        for c in live:
            if not c.reflex:
                continue
            for a in live:  # an inner corner runs into the edge a -> a.next
                e = a.r
                if a is c or a.next is c or e is c.l or e is c.r:
                    continue
                s = c.v[0] * e.n[0] + c.v[1] * e.n[1] - e.w
                p = c.at(now)
                h = p[0] * e.n[0] + p[1] * e.n[1] - e.c - e.w * now
                if s > -EPS or h < -1e-4:
                    continue
                t = now + max(0.0, h / -s)
                if best is not None and t > best[0] - 1e-9:
                    continue
                q, f, g = c.at(t), a.at(t), a.next.at(t)
                u = (q[0] - f[0]) * e.d[0] + (q[1] - f[1]) * e.d[1]
                if -1e-5 <= u <= (g[0] - f[0]) * e.d[0] + (g[1] - f[1]) * e.d[1] + 1e-5:
                    best = (t, 1, c, a)
        if best is None:
            return None
        t, split, c, o = best
        if t >= stop:
            rest, seen = [], set()
            for c in live:
                if id(c) in seen:
                    continue
                ring, k = [], c
                while id(k) not in seen:
                    seen.add(id(k))
                    ring.append(end(k, stop))
                    k = k.next
                rest.append(ring)
            return paths, rest
        now = t
        if split:
            q = end(c, t)
            x = Corner(c.l, o.r, q, t)
            y = Corner(o.r, c.r, q, t)
            nxt = o.next
            x.prev, x.next = c.prev, nxt
            y.prev, y.next = o, c.next
            c.prev.next, nxt.prev = x, x
            c.next.prev, o.next = y, y
            corners += [x, y]
            for k in (x, y):
                if k.alive:
                    close(k, t)
        else:
            q = end(c, t)
            end(o, t)
            if o is c.prev:  # (only the two of them)
                continue
            x = Corner(c.l, o.r, q, t)
            x.prev, x.next = c.prev, o.next
            c.prev.next = x
            o.next.prev = x
            if c.prev is o.next and x.prev is x.next and x.prev.next is x:
                pass
            corners.append(x)
            close(x, t)
    return None


def tidy(ring: list[tuple[float, float]], w: list[int]) -> tuple[list[tuple], list[int]]:
    """merges edges on one line; a very short or nearly straight neighbour takes the speed of the longer one"""
    ring, w = [tuple(p) for p in ring], list(w)
    k = 0
    while k < len(ring) and len(ring) > 3:
        a, b, c = ring[k - 1], ring[k], ring[(k + 1) % len(ring)]  # the corner b between the edges k-1 and k
        l, r = math.dist(a, b), math.dist(b, c)
        turn = abs((b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0])) / max(l * r, 1e-12)
        along = (b[0] - a[0]) * (c[0] - b[0]) + (b[1] - a[1]) * (c[1] - b[1]) > 0
        if min(l, r) < 0.05 or (turn < 0.02 and along):
            i = (k - 1) % len(ring)
            w[i] = w[i] if l >= r else w[k]
            del ring[k], w[k]
            k = max(0, k - 2)
            continue
        if turn < 0.30 and along and w[k - 1] != w[k]:
            v = w[k - 1] if l > r else w[k]
            w[k - 1] = w[k] = v
        k += 1
    return ring, w


def area(r: list) -> float:
    return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(r, r[1:] + r[:1])) / 2


def profile(shape: str, pitch: float) -> list[tuple[float, float]]:
    """[(t, z), ...]: rise over the distance from the eaves; the last slope goes on"""
    p = math.tan(math.radians(pitch))
    if shape in ('mansard', 'gambrel'):
        return [(0.0, 0.0), (1.25, 2.6), (2.25, 2.6 + 0.32)]
    return [(0.0, 0.0), (1.0, p)]


def rise(prof, t):
    for (a, za), (b, zb) in zip(prof, prof[1:]):
        if t <= b or (b, zb) == prof[-1]:
            return za + (zb - za) * (t - a) / (b - a)


def reach(prof, z):
    """the distance from the eaves where the profile gets as high as z"""
    for (a, za), (b, zb) in zip(prof, prof[1:]):
        if z <= zb or (b, zb) == prof[-1]:
            return a + (z - za) * (b - a) / (zb - za)


def _once(
    rings: list[list[tuple]],
    w: list[list[int]],
    prof: list[tuple[float, float]],
    over: float,
    cap: float,
    free: Polygon | None,
    jitter: float,
    rnd: random.Random,
) -> dict | None:
    """the roof over these rings: edges move inwards by their weights until they meet"""
    loops, n = [], 0
    base = []
    for ring, ws in zip(rings, w):
        edges = []
        for k, a in enumerate(ring):
            b = ring[(k + 1) % len(ring)]
            e = Edge(a, b, ws[k] * (1 + jitter * rnd.uniform(-1, 1)), n)
            if ws[k]:
                e.c -= over  # the eaves hang over the wall
            e.c += jitter * rnd.uniform(-1, 1)
            edges.append(e)
            n += 1
        loops.append(edges)
        pts = [crossing(edges[k - 1], e) for k, e in enumerate(edges)]
        if None in pts:
            return None
        for k, e in enumerate(edges):  # no edge may turn round
            a, b = pts[k], pts[(k + 1) % len(pts)]
            if (b[0] - a[0]) * e.d[0] + (b[1] - a[1]) * e.d[1] <= 0:
                return None
        base.append(pts)
    P = Polygon(base[0], base[1:])
    if not P.is_valid:
        return None
    r = wavefront(loops, reach(prof, cap) + over)
    if r is None:
        return None
    paths, rest = r
    lines = (
        [LineString(p + p[:1]) for p in base]
        + [LineString(s) for s in paths]
        + [LineString(q + q[:1]) for q in rest if len(q) > 2]
    )
    if free is not None:  # what may hang over, without the neighbours
        P = P.intersection(free)
        lines.append(P.boundary)
    edges = [e for l in loops for e in l]
    lines = union_all(lines, grid_size=GRID)

    def when(e, p):
        return (e.n[0] * p[0] + e.n[1] * p[1] - e.c) / e.w - over

    ringed = [
        (e, LineString([base[i][k], base[i][(k + 1) % len(base[i])]]))
        for i, l in enumerate(loops)
        for k, e in enumerate(l)
        if e.w
    ]

    def owner(f):
        """the edge that a face rises from"""
        q = f.representative_point()
        if rest and _winding(rest, q.x, q.y):
            return None
        best = max(
            ((f.boundary.intersection(s.buffer(0.003)).length, e.i, e) for e, s in ringed),
            key=lambda x: x[0],
            default=(0,),
        )
        if best[0] > 0.012:
            return best[2]
        # cut off from its edge by a neighbour: the lowest of the planes that rise towards here
        near = [(when(e, (q.x, q.y)), e.i, e) for e, s in ringed if s.distance(q) < 30]
        near = [x for x in near if x[0] > -over - 0.01]
        return min(near)[2] if near else False

    bends = [t for t, _ in prof[1:-1]]
    if bends:  # a mansard roof: every face is cut where the slope changes
        cuts = [lines]
        for f in polygonize(lines):
            e = owner(f)
            if e:
                for t in bends:
                    m = e.c + e.w * (t + over)
                    o = (e.n[0] * m, e.n[1] * m)
                    cuts.append(
                        LineString([(o[0] + e.d[0] * s, o[1] + e.d[1] * s) for s in (-1e4, 1e4)]).intersection(f)
                    )
        lines = union_all([c for c in cuts if not c.is_empty], grid_size=GRID)
    faces, seen, total, top = [], {}, 0.0, 0.0
    level = rise(prof, reach(prof, cap))
    for f in polygonize(lines):
        if f.area < 2e-4 or not P.buffer(0.002).contains(f.representative_point()):
            continue
        e = owner(f)
        if e is False:
            return None
        poly = []
        for x, y in list(f.exterior.coords)[:-1]:
            z = level if e is None else rise(prof, when(e, (x, y)))
            key = round(x, 3), round(y, 3)
            if key in seen and abs(seen[key] - z) > 0.06:
                return None  # two heights at one corner: not a roof
            z = seen.setdefault(key, z)
            if not poly or (poly[-1][0], poly[-1][1]) != key:
                poly.append([key[0], key[1], round(z, 4)])
            top = max(top, z)
        while len(poly) > 1 and poly[0][:2] == poly[-1][:2]:
            poly.pop()
        if f.interiors:
            return None
        total += f.area
        if len(poly) > 2:
            if area([v[:2] for v in poly]) < 0:
                poly.reverse()
            faces.append({'poly': poly, 'edge': None if e is None else e.i, 'kind': 'flat' if e is None else 'slope'})
    if not faces or abs(total - P.area) > 0.004 * P.area + 0.02:
        return None
    return {'faces': faces, 'top': top}


def _winding(rings, x, y):
    c = False
    for r in rings:
        for (x0, y0), (x1, y1) in zip(r, r[1:] + r[:1]):
            if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
                c = not c
    return c


def roof(rings, eaves, pitch=24.0, over=0.45, cap=4.5, shape='hipped', free=None, repaired=False):
    """rings: outer ring counter-clockwise, then the holes clockwise; eaves: 1 / 0 per edge of every ring; free: polygon that
    the roof must not leave (its overhang stops at higher neighbours)"""
    rs, ws = [], []
    for ring, w in zip(rings, eaves):
        ring, w = tidy(ring, w)
        if len(ring) < 3 or abs(area(ring)) < 0.5:
            continue
        rs.append(ring)
        ws.append(w)
    if not rs or not any(map(any, ws)):
        return None

    # an upright end next to an inner corner would go on as a cliff across the roof: there it slopes too
    def turn(r, k):
        return (r[k][0] - r[k - 1][0]) * (r[(k + 1) % len(r)][1] - r[k][1]) - (r[k][1] - r[k - 1][1]) * (
            r[(k + 1) % len(r)][0] - r[k][0]
        )

    ws = [
        [1 if v or turn(r, k) < 0 or turn(r, (k + 1) % len(r)) < 0 else 0 for k, v in enumerate(w)]
        for r, w in zip(rs, ws)
    ]
    prof = profile(shape, pitch)
    rnd = random.Random(7)
    for w in (ws, [[1] * len(v) for v in ws]):  # (all edges sloping always has a solution)
        for o in (over, over * 0.5, 0.0):
            for j in (0.0, 1e-4, 1e-3, 4e-3):
                r = _once(rs, w, prof, o, cap, free, j, rnd)
                if r:
                    r.update(over=o, rings=rs, eaves=w)
                    return r
    return None if repaired else _repaired(rs, ws, pitch, over, cap, shape, free)


def _repaired(rings, eaves, pitch, over, cap, shape, free):
    """the roof of an outline with spikes, slits or crossing edges: over what is left without everything narrower than 60 cm"""
    P = Polygon(rings[0]).buffer(0)
    for r in rings[1:]:
        P = P.difference(Polygon(r).buffer(0))
    P = (
        P.buffer(-0.3, join_style='mitre')
        .buffer(0.6, join_style='mitre')
        .buffer(-0.3, join_style='mitre')
        .simplify(0.08)
    )
    known = [(LineString([r[k], r[(k + 1) % len(r)]]), v) for r, w in zip(rings, eaves) for k, v in enumerate(w)]
    done = {'faces': [], 'top': 0.0, 'over': over, 'rings': [], 'eaves': []}
    for g in getattr(P, 'geoms', [P]):
        if g.area < 4:
            continue
        rs = [list(r.coords)[:-1] for r in [g.exterior, *g.interiors]]
        rs = [r if (area(r) > 0) == (i == 0) else r[::-1] for i, r in enumerate(rs)]
        ws = [
            [
                min(
                    known,
                    key=lambda e: (
                        e[0].hausdorff_distance(LineString([r[k], r[(k + 1) % len(r)]])) if e[0].length > 0.3 else 1e9
                    ),
                )[1]
                for k in range(len(r))
            ]
            for r in rs
        ]
        r = roof(rs, ws, pitch, over, cap, shape, free, repaired=True)
        if r:
            n = sum(map(len, done['rings']))
            done['faces'] += [{**f, 'edge': None if f['edge'] is None else f['edge'] + n} for f in r['faces']]
            done['rings'] += r['rings']
            done['eaves'] += r['eaves']
            done['top'] = max(done['top'], r['top'])
            done['over'] = min(done['over'], r['over'])
    return done if done['faces'] else None


def gable_edges(ring: list[tuple[float, float]], free_edges: list[int], shape: Any, long_axis: Any = None) -> list[int]:
    """which edges carry eaves when the map says the shape of the roof. free_edges: 1 for every edge that is not a party wall"""
    n = len(ring)
    if shape in (None, '', 'hipped', 'half-hipped', 'pyramidal', 'mansard', 'dome', 'onion', 'cone', 'round'):
        return list(free_edges)
    if long_axis is None:
        L = [max(math.dist(ring[k], ring[(k + 1) % n]), 1e-6) for k in range(n)]
        sx = sum(L[k] * math.cos(2 * _angle(ring, k)) for k in range(n))
        sy = sum(L[k] * math.sin(2 * _angle(ring, k)) for k in range(n))
        long_axis = math.atan2(sy, sx) / 2
        box = Polygon(ring).minimum_rotated_rectangle
        if box.geom_type == 'Polygon':
            c = list(box.exterior.coords)
            k = max((0, 1), key=lambda i: math.dist(c[i], c[i + 1]))
            long_axis = math.atan2(c[k + 1][1] - c[k][1], c[k + 1][0] - c[k][0])
    along = [abs(math.cos(_angle(ring, k) - long_axis)) > 0.7 for k in range(n)]
    if shape in ('skillion', 'lean_to'):  # one side: the longest free edge along the building
        q = [k for k in range(n) if along[k] and free_edges[k]] or [k for k in range(n) if free_edges[k]]
        if not q:
            return [0] * n
        best = max(q, key=lambda k: math.dist(ring[k], ring[(k + 1) % n]))
        a = _angle(ring, best)
        return [int(k in q and math.cos(_angle(ring, k) - a) > 0.9) for k in range(n)]
    return [int(f and a) for f, a in zip(free_edges, along)]


def _angle(ring: list[tuple[float, float]], k: int) -> float:
    a, b = ring[k], ring[(k + 1) % len(ring)]
    return math.atan2(b[1] - a[1], b[0] - a[0])


def split_holes(P: Polygon, cost: Callable = lambda p: 0.0) -> list[Polygon]:
    """a polygon with courtyards as touching pieces without holes. The cuts run through the middle of a courtyard; cost(point)
    says how bad it is to end one at that place of the outline (a street front would show the seam)"""
    if not P.interiors:
        return [P]
    from shapely.ops import split

    x0, y0, x1, y1 = P.bounds
    R = 2 * math.hypot(x1 - x0, y1 - y0)
    ring = list(P.exterior.coords)[:-1]
    main = [
        _angle(ring, k)
        for k in sorted(range(len(ring)), key=lambda k: -math.dist(ring[k], ring[(k + 1) % len(ring)]))[:3]
    ]
    hole = max(P.interiors, key=lambda h: Polygon(h).area)
    c = Polygon(hole).representative_point()
    best = None
    for a in [m + q for m in main for q in (0, math.pi / 2, 0.6, -0.6)]:
        d = math.cos(a), math.sin(a)
        cut = LineString([(c.x - d[0] * R, c.y - d[1] * R), (c.x + d[0] * R, c.y + d[1] * R)])
        hits = cut.intersection(P)
        segs = [s for s in getattr(hits, 'geoms', [hits]) if s.geom_type == 'LineString']
        bits = [g for g in split(P, cut).geoms if g.area > 0.5]
        if len(bits) < 2:
            continue
        thin = sum(1 for g in bits if g.buffer(-0.4).is_empty)
        k = (
            sum(cost(p) for s in segs for p in (s.coords[0], s.coords[-1]))
            + 6 * thin
            + 0.05 * sum(s.length for s in segs)
        )
        if best is None or k < best[0]:
            best = (k, bits)
    if best is None:
        return [Polygon(P.exterior)]
    return [q for g in best[1] for q in split_holes(g, cost)]
