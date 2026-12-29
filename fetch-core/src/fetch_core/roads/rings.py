"""Roundabouts: found by their tag or by their shape, and drawn as the circle (or the smooth oval) they are."""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np
import shapely

from . import geom
from .graph import Graph

MAX_LENGTH = 650.0      # metres round; a longer loop is a ring road


@dataclass
class Ring:
    id: int
    centre: np.ndarray
    radius: float                # mean, of the middle of the carriageway
    circle: bool
    lanes: int
    lw: float
    tagged: bool
    name: str = ""


def _loop(g: Graph, leaving: dict, start: int):
    """The roads of the loop that always takes the left-most one-way street, back to its start."""
    out, i, total = [start], start, geom.length(g.roads[start].pts)
    while True:
        r = g.roads[i]
        d = -geom.heading(r.pts[::-1], 4)
        go = leaving.get(r.b, [])                # (a roundabout may cross a motorway on two bridges)
        tagged = [j for j in go if g.roads[j].ring]
        if r.ring and tagged:
            go = tagged
        if not go:
            return None
        i = max(go, key=lambda j: geom.angle(d, geom.heading(g.roads[j].pts, 4)))
        if i == start:
            return out
        total += geom.length(g.roads[i].pts)
        if i in out or total > MAX_LENGTH:
            return None
        out.append(i)


def _line(g: Graph, ids) -> np.ndarray:
    return geom.clean(np.vstack([g.roads[ids[0]].pts[:1]] + [g.roads[i].pts[1:] for i in ids]))


def _is_ring(g: Graph, ids, p, at, houses) -> bool:
    """p: the closed line, anticlockwise"""
    if len(p) < 4:
        return False
    poly = shapely.Polygon(p)
    if not poly.is_valid or not shapely.LinearRing(p).is_ccw:
        return False
    round_ = 4 * np.pi * poly.area / poly.length ** 2
    if all(g.roads[i].ring for i in ids):
        return round_ > 0.4
    oneway = all(g.roads[i].oneway for i in ids)
    if not 28 < poly.length < 440 or round_ < (0.86 if oneway else 0.93) or len({g.roads[i].name for i in ids if g.roads[i].name}) > 2:
        return False
    q = np.array(shapely.simplify(shapely.LinearRing(p), 0.4).coords)
    d = np.diff(np.vstack([q, q[1:2]]), axis=0)
    if max(abs(geom.angle(a, b)) for a, b in zip(d, d[1:])) > 62:
        return False
    if houses is not None:                       # a block of houses is no roundabout, a monument in the middle is part of one
        inside = houses.geometries[houses.query(poly, predicate="intersects")]
        if shapely.area(shapely.intersection(poly, inside)).sum() > (0.35 if round_ > 0.96 and poly.buffer(-5).contains(shapely.union_all(inside)) else 0.08) * poly.area:
            return False
    arms = 0
    for i in ids:
        for n in {g.roads[i].a, g.roads[i].b}:
            for j, e in at[n]:
                if j in ids:
                    continue
                q = g.roads[j].pts if e == 0 else g.roads[j].pts[::-1]
                if poly.contains(shapely.Point(geom.at(q, [min(4, geom.length(q) / 2)])[0])):
                    return False
                arms += 1
    return arms >= (2 if round_ > 0.94 else 6)       # (counted at both ends of the pieces)


def _faces(g: Graph):
    """Closed lines of streets with nothing inside, as [(road, against its direction)] anticlockwise. The map often has a
    roundabout as a plain street (Overture drops junction=roundabout, and with it the direction)."""
    ids = [i for i, r in g.roads.items() if r.cls not in ("pedestrian", "track") and not r.level[1] and not r.ring]
    lines = [shapely.LineString(g.roads[i].pts) for i in ids]
    mid = shapely.STRtree([m.interpolate(0.5, normalized=True) for m in lines])
    for face in shapely.polygonize(lines).geoms:
        L = face.length
        if not 28 < L < 440 or 4 * np.pi * face.area / L ** 2 < 0.93:
            continue
        edge = shapely.LinearRing(shapely.get_coordinates(face.exterior)[::1 if face.exterior.is_ccw else -1])
        found = []
        for k in mid.query(edge, predicate="dwithin", distance=0.01):
            p = g.roads[ids[k]].pts
            m = edge.project(mid.geometries[k])
            s = np.array([edge.project(shapely.Point(v)) for v in geom.at(p, np.array([0.45, 0.55]) * geom.length(p))])
            step = (s[1] - s[0] + L / 2) % L - L / 2
            found.append((m, ids[k], step < 0))
        found.sort()
        if found and abs(sum(geom.length(g.roads[i].pts) for _, i, _ in found) - L) < 0.5:
            yield [(i, back) for _, i, back in found]


def find(g: Graph, buildings=()) -> list[list[int]]:
    """[road ids in driving order] of every roundabout; marks the roads with its number"""
    leaving = {}
    for i, r in g.roads.items():
        if r.oneway and r.nf:
            leaving.setdefault(r.a, []).append(i)
    at, used, out = g.at_node(), set(), []
    houses = shapely.STRtree(buildings) if len(buildings) else None

    def take(ids, how=None):
        used.update(ids)
        out.append(ids)
        if how:
            g.fixed(how, _line(g, ids).mean(axis=0), g.roads[ids[0]].osm[0])
        for j in ids:
            g.roads[j].ring = len(out)
    for i in sorted((i for i, r in g.roads.items() if r.oneway and r.nf), key=lambda i: (not g.roads[i].ring, i)):
        if i in used:
            continue
        ids = _loop(g, leaving, i)
        if ids and not used & set(ids) and _is_ring(g, ids, _line(g, ids), at, houses):
            take(ids, None if any(g.roads[j].ring for j in ids) else "roundabout recognised by its shape")
    for face in _faces(g):
        ids = [i for i, _ in face]
        if used & set(ids) or any(back and g.roads[i].oneway for i, back in face):
            continue
        line = geom.clean(np.vstack([(g.roads[i].pts[::-1] if back else g.roads[i].pts)[k > 0:] for k, (i, back) in enumerate(face)]))
        if not _is_ring(g, ids, line, at, houses):
            continue
        two = sum(not g.roads[i].oneway for i in ids)
        for i, back in face:
            r = g.roads[i].flipped() if back else g.roads[i]
            if not r.oneway:                     # nobody drives against the ring
                r.nf, r.nb, r.turns, r.bus, r.shared = (r.lanes if r.counted else r.nf), 0, ((), ()), ((), ()), False
            g.roads[i] = r
        take(ids, "roundabout that was mapped as a two-way street" if two else "roundabout recognised by its shape")
    for r in g.roads.values():                   # a tag on something that is no ring
        if r.ring < 0:
            r.ring = 0
            g.fixed("roundabout tag on a street that does not go round", r.pts[0], r.osm[0])
    return out


def _circle(p: np.ndarray):
    q = geom.densify(p, 1.0)
    A = np.column_stack([2 * q, np.ones(len(q))])
    m = q.mean(axis=0)
    A[:, :2] -= 2 * m
    c = np.linalg.lstsq(A, ((q - m) ** 2).sum(axis=1), rcond=None)[0]
    centre, radius = c[:2], np.sqrt(c[2] + c[:2] @ c[:2])
    return centre + m, radius, np.sqrt(np.mean((np.hypot(*(q - m - centre).T) - radius) ** 2))


def _oval(p: np.ndarray):
    """A closed line without its corners, same area."""
    L = geom.length(p)
    n = max(48, int(L))
    q = geom.at(p, np.linspace(0, L, n, endpoint=False))
    f = np.fft.fftfreq(n) * n
    k = np.exp(-0.5 * (f / 5.0) ** 2)
    s = np.column_stack([np.fft.ifft(np.fft.fft(q[:, a]) * k).real for a in (0, 1)])
    area = lambda v: shapely.Polygon(v).area
    m = s.mean(axis=0)
    return (s - m) * np.sqrt(area(q) / area(s)) + m


def move_nodes(g: Graph, moved: dict, reach: float = 14.0, skip=()):
    """Nodes go to new places; the streets that end there bend towards them over their last metres."""
    for i, r in g.roads.items():
        if i in skip or not {r.a, r.b} & moved.keys():
            continue
        a, b = (moved[n] - g.xy[n] if n in moved else np.zeros(2) for n in (r.a, r.b))
        r.pts = geom.densify(r.pts, 5.0) if max(np.hypot(*a), np.hypot(*b)) > 0.3 else r.pts
        t = geom.stations(r.pts)
        f = max(min(reach, t[-1] / 2), 1e-6)
        r.pts = r.pts + a * np.clip(1 - t / f, 0, 1)[:, None] + b * np.clip(1 - (t[-1] - t) / f, 0, 1)[:, None]
    g.xy.update(moved)


def rebuild(g: Graph, found: list[list[int]]) -> list[Ring]:
    out = []
    where = {}
    for i, r in g.roads.items():
        if r.ring:
            where.setdefault(r.ring, []).append(i)
    at = g.at_node()
    for num in range(1, len(found) + 1):
        ids = where.get(num, [])
        if not ids:
            continue
        chain = [ids[0]]                         # in driving order again (join() may have made longer pieces)
        while len(chain) < len(ids):
            nxt = next((j for j in ids if j not in chain and g.roads[j].a == g.roads[chain[-1]].b), None)
            if nxt is None:
                break
            chain.append(nxt)
        if len(chain) < len(ids) or g.roads[chain[-1]].b != g.roads[chain[0]].a:
            for j in ids:
                g.roads[j].ring = 0
            continue
        p = _line(g, chain)
        centre, radius, off = _circle(p)
        circle = off < max(0.5, 0.06 * radius)
        starts = np.cumsum([0.0] + [geom.length(g.roads[i].pts) for i in chain])
        whole = starts[-1]
        if circle:
            ang = np.unwrap([np.arctan2(*(g.roads[i].pts[0] - centre)[::-1]) for i in chain] + [0])[:-1]
            ang = np.append(ang, ang[0] + 2 * np.pi)
            if np.any(np.diff(ang) <= 0.02):      # (nodes out of order: spread by the way between them)
                ang = ang[0] + starts / whole * 2 * np.pi
            arc = lambda k: centre + radius * np.column_stack([np.cos(t := np.linspace(ang[k], ang[k + 1], max(3, int(np.degrees(ang[k + 1] - ang[k]) / 6) + 1))), np.sin(t)])
            pieces = [arc(k) for k in range(len(chain))]
        else:
            q = _oval(p)
            q = np.vstack([q, q[:1]])
            scale = geom.length(q) / whole
            pieces = [geom.cut(q, a * scale, b * scale) for a, b in zip(starts, starts[1:])]
            radius = np.sqrt(shapely.Polygon(q).area / np.pi)
            centre = q[:-1].mean(axis=0)
        moved = {}
        for i, piece in zip(chain, pieces):
            moved[g.roads[i].a] = piece[0]
        shift = max(np.hypot(*(moved[n] - g.xy[n])) for n in moved)
        move_nodes(g, moved, skip=set(chain))
        for i, piece in zip(chain, pieces):
            r = g.roads[i]
            r.pts = piece.copy()
            r.pts[0], r.pts[-1] = g.xy[r.a], g.xy[r.b]
        rs = [g.roads[i] for i in chain]
        arms = [(g.roads[j], e) for n in moved for j, e in at[n] if j not in chain]
        entering = max([r.nb if e == 0 else r.nf for r, e in arms], default=1)
        told = [r.nf for r in rs if r.counted]
        lanes = max(told) if told else 2 if radius >= 16 and (entering > 1 or max([r.rank for r, _ in arms], default=0) >= 6) else 1
        lw = 5.0 if lanes == 1 and radius < 14 else 4.5 if lanes == 1 else 4.0
        if not told and radius >= 25 and sum((r.nb if e == 0 else r.nf) > 1 for r, e in arms) > 1:
            lanes = 3                            # the large ones where main streets meet
        while lanes > 1 and radius - lanes * lw / 2 < 4:
            lanes -= 1
        lw = max(3.0, min(lw, 2 * (radius - 1.5) / lanes))
        top = max(rs, key=lambda r: r.rank)
        for r in rs:
            r.nf, r.nb, r.lw, r.cls, r.park, r.speed, r.turns, r.bus = lanes, 0, round(lw, 2), top.cls, (0.0, 0.0), min(r.speed, 40.0), ((), ()), ((), ())
            r.shared, r.counted = False, bool(told)
        if shift > 0.4:
            g.fixed("roundabout made round", centre, rs[0].osm[0])
        out.append(Ring(num, centre, float(radius), circle, lanes, lw, True, next((r.name for r in rs if r.name), "")))
    return out
