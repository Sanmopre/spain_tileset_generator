"""Motorways and what goes with them: what stands where, for the tiler's layer motorway.

Reads the curated streets (road_segments, road_junctions), what the map knows of exits, toll booths, petrol stations and noise barriers (osm_transport_*), what
the signs say (destination=* of the streets) and the kilometre posts of the national map. Nothing it adds stands on a carriageway: signs and lamps keep to the
verge, gantries put their legs there, toll islands stand between the lanes. What the map does not have is marked estimated = 1.

  motorway_objects   points: models of assets/transport, gantries and signs; heading in degrees of the front (clockwise from north); wide, long, high: how much
                     the model is stretched; signs: JSON, the panels [{x: metres to the right of the middle (as one reads it), z: its lower edge, w, h, cap:
                     height of a capital, colour, lines}] with symbols like <exit> and other colours like {red:N-603}
  motorway_lines     guard_rail, noise_barrier: the carriageway is on their left; height
  motorway_areas     toll_canopy, fuel_canopy (height of the lower edge), forecourt and plaza (paved ground, heading of its slabs), and the ground that `drop` says the other layers leave empty
  road_marks         gets the stripes between a carriageway and its exit (junction = "gore")"""
from __future__ import annotations

import json
import math
import re
import sqlite3
from collections import defaultdict
from dataclasses import dataclass, field, replace

import numpy as np
import rasterio
import shapely
import shapely.ops

from .industry import chance, frame, heading_of, rect, unit
from .osm import write_layer
from .roadnet import _rows, drop
from .stations import Plan as Things, national, solid_free, sports_grounds

LAYERS = ("motorway_objects", "motorway_lines", "motorway_areas")
FAST = ("motorway", "trunk")
VERGE = 0.6                       # guard rail behind the edge of the carriageway
GANTRY_LEG = 1.5


@dataclass
class Way:
    line: shapely.LineString
    highway: str
    width: float
    lanes: int
    oneway: bool
    a: str
    b: str
    speed: float
    bridge: bool
    ids: list
    tags: dict = field(default_factory=dict)

    @property
    def fast(self):
        return self.highway in FAST and self.oneway

    @property
    def link(self):
        return self.highway.endswith("_link")


# --- lanes that the map does not tell -------------------------------------------------------------------------------------------
def lanes_from_photo(ws, ways, log=lambda *_: None) -> int:
    """Motorways without lanes=* get them from the width of the asphalt in the orthophoto. ways: [(id, tags, points)] as the step roadnet has them (tags are
    completed). Returns how many."""
    p = ws.norm("ortho.tif")
    todo = [(t, np.asarray(c, float)) for _, t, c in ways if t.get("highway") in FAST and not t.get("lanes") and not t.get("tunnel") and (t.get("oneway") == "yes" or t["highway"] == "motorway")]
    if not p.exists() or not todo:
        return 0
    n = 0
    off = np.arange(-15, 15.01, 0.5)
    with rasterio.open(p) as ds:
        for t, c in todo:
            line = shapely.LineString(c)
            if line.length < 40:
                continue
            s = np.arange(10, line.length - 5, max(12.0, line.length / 60))
            q = shapely.get_coordinates(line.interpolate(s))
            d = shapely.get_coordinates(line.interpolate(np.minimum(s + 2, line.length))) - shapely.get_coordinates(line.interpolate(np.maximum(s - 2, 0)))
            d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
            xy = q[:, None] + np.stack([d[:, 1], -d[:, 0]], 1)[:, None] * off[None, :, None]            # (to the right)
            v = np.array(list(ds.sample(xy.reshape(-1, 2), indexes=[1, 2, 3])), float).reshape(len(s), len(off), 3)
            w = asphalt_width(v, off)
            if w is None:
                continue
            t["lanes"] = str(int(min(max(math.floor((w - 2.9) / 3.5), 2 if t["highway"] == "motorway" else 1), 5)))
            n += 1
    # the two carriageways of a motorway do not run into each other
    lines = [shapely.LineString(c) for _, c in todo]
    tree = shapely.STRtree(lines)
    for i, (t, c) in enumerate(todo):
        k = int(t.get("lanes") or 2)
        room = []
        for s in np.arange(5, lines[i].length, 25.0):
            q = lines[i].interpolate(s)
            d = side_point(lines[i], s, 0)[1]
            across = [lines[j].distance(q) for j in tree.query(q, predicate="dwithin", distance=24) if j != i and side_point(lines[j], lines[j].project(q), 0)[1] @ d < -.7]
            if across:
                room.append(min(across))
        if room and t.get("lanes"):
            while k > 2 and k * 3.5 + 3 + 1.6 > np.percentile(room, 30):
                k -= 1
            t["lanes"] = str(k)
    if n:
        log(f"  {n} motorways: number of lanes from the width of the asphalt in the photo")
    return n


def asphalt_width(v, off) -> float | None:
    """Width of the grey strip around the middle of a road in rows of pixels across it (rows x places x RGB); None: not clear"""
    grey, sat = v.mean(axis=2), v.max(axis=2) - v.min(axis=2)
    middle = np.abs(off) < 3
    base, tint = np.median(grey[:, middle]), np.median(v[:, middle].reshape(-1, 3), axis=0)
    if base < 25 or np.median(sat[:, middle]) > 45:
        return None
    like = (np.abs(v - tint).max(axis=2) < 34) | (grey > base + 34) & (sat < 32)                       # asphalt, or paint on it
    ends = []
    for side in (np.where(off >= 0)[0], np.where(off <= 0)[0][::-1]):
        reach = []
        for row in like[:, side]:
            miss = 0
            last = 0
            for k, ok in enumerate(row):
                miss = 0 if ok else miss + 1
                if ok:
                    last = k
                if miss > 2:
                    break
            reach.append(last * 0.5)
        ends.append(np.percentile(reach, 40))
    w = float(sum(ends)) + 0.5
    return w if w > 5 else None


# --- signs ------------------------------------------------------------------------------------------------------------------------
def ref_colour(ref: str) -> str:
    return "blue" if re.match(r"(A|AP|R|E)-?\d", ref) else "red" if ref.startswith("N") else "orange"


def shield(ref: str, panel: str) -> str:
    c = ref_colour(ref)
    return ref if c == panel else "{" + c + ":" + ref + "}"


def split(v) -> list:
    return [q.strip() for q in str(v or "").split(";") if q.strip()]


def short(name: str) -> str:
    for a, b in (("Estación de ferrocarril", "Estación"), ("Parque Nacional", "P. N."), ("Avenida", "Avda."), ("Área", "Área"), ("Vía de servicio", "Vía servicio")):
        name = name.replace(a, b)
    name = name[:1].upper() + name[1:]
    return name if len(name) <= 24 else name[:23].rsplit(" ", 1)[0]


def panel(lines, colour, cap, x=0.0, z=0.0, least=0.0) -> dict:
    size = lambda s: len(re.sub(r"\{\w+:([^}]*)\}", r"\1", re.sub(r"<\w+>", "MM", s)))
    w = max(max(size(s) for s in lines) * cap * 0.86 + 1.5 * cap, least)
    return {"x": round(x, 2), "z": z, "w": round(w, 2), "h": round((1.62 * len(lines) + .7) * cap, 2), "cap": cap, "colour": colour, "lines": lines}


def places(tags, colour, most=3) -> list:
    """The lines of a direction sign: number of the road, names"""
    refs = split(tags.get("destination:ref")) or split(tags.get("ref"))
    names = [short(n) for n in split(tags.get("destination"))]
    names = [n for n in dict.fromkeys(names) if n not in refs]
    lines = ([" ".join(shield(r, colour) for r in refs[:2])] if refs else []) + names[:most - bool(refs)]
    return lines


# --- the motorway -------------------------------------------------------------------------------------------------------------------
def side_point(line, s, off):
    """(point `off` to the right of a line at s, unit vector along)"""
    s = min(max(s, 0), line.length)
    a, b = (shapely.get_coordinates(line.interpolate(min(max(v, 0), line.length)))[0] for v in (s - 1.5, s + 1.5))
    d = (b - a) / max(np.hypot(*(b - a)), 1e-9)
    return shapely.get_coordinates(line.interpolate(s))[0] + np.array([d[1], -d[0]]) * off, d


def turn(a, b) -> float:
    """positive: b points to the left of a"""
    return float(a[0] * b[1] - a[1] * b[0])


def upstream(way, ways_in, dist):
    """(way, distance along it) `dist` metres before the end of a carriageway, along what leads to it; None where the map ends first"""
    seen = set()
    while way is not None and id(way) not in seen:
        seen.add(id(way))
        if way.line.length >= dist:
            return way, way.line.length - dist
        dist -= way.line.length
        d = side_point(way.line, 0, 0)[1]
        before = [w for w in ways_in.get(way.a, []) if w.fast and side_point(w.line, w.line.length, 0)[1] @ d > .9]
        way = max(before, key=lambda w: (w.width, side_point(w.line, w.line.length, 0)[1] @ d), default=None)
    return None


def gore(main, leaving_):
    """(distance along the exit where a wedge of 2.6 m has opened between it and the carriageway, the point in its middle, unit vector along); None: they never part"""
    for s in np.arange(6, min(leaving_.line.length, 300), 2.0):
        p, d = side_point(leaving_.line, s, 0)
        g = shapely.Point(p)
        k = main.line.project(g)
        gap = g.distance(main.line) - main.width / 2 - leaving_.width / 2
        if gap > 2.6:
            q = shapely.get_coordinates(main.line.interpolate(k))[0]
            u = (p - q) / np.hypot(*(p - q))
            return s, q + u * (main.width / 2 + gap / 2), side_point(main.line, k, 0)[1]
    return None


class Ground:
    """what is taken"""

    def __init__(self, paved, solid, rails):
        self.paved, self.solid, self.rails = paved, solid, rails
        shapely.prepare(self.paved)

    def free(self, shape, room=0.3) -> bool:
        return not self.paved.dwithin(shape, room) and solid_free(self.solid, shape.buffer(.3)) and not self.rails.intersects(shape)


def exits(ways, junctions, ground, plan, marks, log):
    ways_in, ways_out = defaultdict(list), defaultdict(list)
    for w in ways:
        ways_out[w.a].append(w)
        ways_in[w.b].append(w)
        if not w.oneway:
            continue
    done = 0
    for j, outs in ways_out.items():
        come = [w for w in ways_in[j] if w.fast]
        if not come:
            continue
        inn = max(come, key=lambda w: w.width)
        d = side_point(inn.line, inn.line.length, 0)[1]
        fair = [w for w in outs if w.oneway and side_point(w.line, min(8, w.line.length), 0)[1] @ d > .7 and w is not inn]
        mains = [w for w in fair if w.fast]
        if not mains or len(fair) < 2:
            continue
        main = max(mains, key=lambda w: (w.highway == inn.highway, w.width, side_point(w.line, min(8, w.line.length), 0)[1] @ d))
        at = shapely.Point(side_point(inn.line, inn.line.length, 0)[0])
        number = next((r for g, r in sorted(((g.distance(at), r) for g, r in junctions), key=lambda q: q[0]) if g < 60 and r), "")
        for ex in fair:
            if ex is main or not (ex.link or ex.fast):
                continue
            p, _ = side_point(ex.line, min(30, ex.line.length), 0)
            right = turn(d, p - np.array([at.x, at.y])) < 0
            done += 1
            sign_exit(plan, ground, ways_in, inn, main, ex, number, right, marks)
    log(f"  {done} exits")


def sign_exit(plan, ground, ways_in, inn, main, ex, number, right, marks):
    colour = "blue"
    to_exit, to_main = places(ex.tags, colour), places(main.tags, colour, 2) or places(inn.tags, colour, 2)
    ref = next(iter(split(main.tags.get("ref")) or split(inn.tags.get("ref"))), "")
    arrow = "<upright>" if right else "<upleft>"
    head = f"<exit> {number}" if number else "Salida"
    # over the carriageway, a little before the exit: where to go straight on, and the exit
    if to_exit:
        for back in (45, 70, 100, 130, 25):
            at = upstream(inn, ways_in, back)
            if at and not at[0].bridge and gantry(plan, ground, at[0], at[1], to_main or ([ref] if ref else []), to_exit, number, arrow, right):
                break
        else:
            side_sign(plan, ground, inn, inn.line.length - 30, [panel([*to_exit[:-1], f"{to_exit[-1]} {arrow}"], colour, .30, 0, 2.0)])
        for far, text in ((1000, "1000 m"), (500, "500 m"), (300, "300 m")):                    # announced on the verge
            at = upstream(inn, ways_in, far)
            if at and not at[0].bridge:
                done = any(side_sign(plan, ground, at[0], at[1] + more, [panel([f"{head}   {text}", *to_exit], colour, .28, 0, 2.0)]) for more in (0, -15, 15, -30))
                if done and far <= 500:
                    break
    # (the streets of the network begin where they are clear of the junction: here both begin where they part)
    start = side_point(inn.line, inn.line.length, 0)[0]
    whole = lambda w: replace(w, line=shapely.LineString(np.concatenate([[start], shapely.get_coordinates(w.line)]))) if 1 < np.hypot(*(shapely.get_coordinates(w.line)[0] - start)) < 160 else w
    main, ex = whole(main), whole(ex)
    g = gore(main, ex)
    if g is None:
        return
    s, tip, along = g
    # painted stripes in the wedge before that
    for k in np.arange(8, s - 1, 2.4):
        p, e = side_point(ex.line, k, 0)
        c = shapely.Point(p)
        m = main.line.project(c)
        q = shapely.get_coordinates(main.line.interpolate(m))[0]
        r = np.hypot(*(p - q))
        u = (p - q) / max(r, 1e-9)
        a, b = main.width / 2 - 1.25, r - ex.width / 2 + 0.45
        if b - a < 0.9 or m < .5 or m > main.line.length - .5:
            continue
        w = b - a
        mid = q + u * (a + w / 2)
        for x0, x1 in ((q + u * (a + .12), mid + e * w * .28), (mid + e * w * .28, q + u * (b - .12))):
            marks.append(shapely.LineString([x0 - e * w * .14, x1 - e * w * .14]))
    # the nose: a cushion, the board with chevrons, and the number of the exit
    h = heading_of(*-along)
    front = tip + along * 3.0
    box = rect(*(front + along * 5.3), heading_of(*along), 10.6, 1.0)
    if ground.free(box, 0.35) and plan.add("crash_cushion", front + along * 5.3, h, "ground", shape=box):
        front = front + along * 11.6
    else:
        front = front + along * 6
    for k in range(6):
        q = front + along * k * 2
        box = rect(*q, h + 90, 2.1, .5)
        if ground.free(box, 0.25) and plan.add("chevron_board", q, h, "ground", shape=box):
            break
    for k in range(3, 14):
        q = front + along * k * 2
        sign = panel([f"{head} {arrow}"], colour, .34, 0, 2.1, 2.2)
        box = rect(*q, h + 90, sign["w"] + .2, .4)
        if ground.free(box, 0.35) and plan.add("sign", q, h, "ground", shape=box, signs=[sign]):
            break


def gantry(plan, ground, way, s, main, exit_, number, arrow, right) -> bool:
    """A gantry over a carriageway with its signs; False where its legs find no place"""
    legs = []
    for side in (-1, 1):
        for off in np.arange(way.width / 2 + GANTRY_LEG, way.width / 2 + 7, .5):
            p, d = side_point(way.line, s, side * off)
            if ground.free(rect(*p, heading_of(*d), 1.3, 1.3), .5):
                legs.append((p, off))
                break
    if len(legs) < 2:                                                    # no room in the median: an arm from the verge, with the exit only
        side = 1 if right else -1
        for off in np.arange(way.width / 2 + GANTRY_LEG, way.width / 2 + 7, .5):
            p, d = side_point(way.line, s, side * off)
            box = rect(*p, heading_of(*d), 1.3, 1.3)
            if ground.free(box, .5) and not any(box.intersects(t) for t in plan.taken):
                q = panel([f"<exit> {number}   {exit_[0]}" if number else exit_[0], *exit_[1:-1], f"{exit_[-1]} {arrow}"] if len(exit_) > 1 else [f"{exit_[0]} {arrow}"], "blue", .34)
                reach = off - way.width / 2 + q["w"] + 1.0
                q["x"], q["z"] = round(-side * (reach - q["w"] / 2 - .2), 2), 5.6
                plan.taken.append(box)
                plan.objects.append({"kind": "cantilever", "x": float(p[0]), "y": float(p[1]), "heading": heading_of(*-d), "base": "ground", "long": float(reach * -side), "signs": [q], "estimated": 1})
                return True
        return False
    (a, l), (b, r) = legs
    long, mid = l + r, (a + b) / 2
    p, d = side_point(way.line, s, 0)
    if any(shapely.Point(q).buffer(1.0).intersects(t) for q in (a, b) for t in plan.taken):
        return False
    cap = .34
    # as the driver reads it: x grows to the right, from the middle of the gantry; the middle of the road is at (l - r) / 2
    road = (l - r) / 2
    ex = panel([f"<exit> {number}   {exit_[0]}" if number else exit_[0], *exit_[1:-1], f"{exit_[-1]} {arrow}"] if len(exit_) > 1 else [f"{exit_[0]} {arrow}"], "blue", cap)
    signs = [ex]
    if main:
        signs.insert(0, panel([*main, "<down>" + "     <down>" * (max(way.lanes, 2) - 1)] if way.lanes > 1 else main, "blue", cap))
    gap = .5
    shrink = min(1.0, (long - 1.2 - gap * (len(signs) - 1)) / sum(q["w"] for q in signs))
    for q in signs:
        for k in ("w", "h", "cap"):
            q[k] = round(q[k] * shrink, 3)
    if len(signs) == 2:
        signs = signs if right else signs[::-1]
        x = min(max(road - (signs[0]["w"] + signs[1]["w"] + gap) / 2, -long / 2 + .6), long / 2 - .6 - signs[0]["w"] - signs[1]["w"] - gap)
        for q in signs:
            q["x"] = round(x + q["w"] / 2, 2)
            x += q["w"] + gap
    else:
        signs[0]["x"] = round(min(max(road + (way.width / 4 if right else -way.width / 4), -long / 2 + .6 + ex["w"] / 2), long / 2 - .6 - ex["w"] / 2), 2)
    tall = max(q["h"] for q in signs)
    for q in signs:
        q["z"] = round(5.6 + (tall - q["h"]) / 2, 2)
    plan.taken += [shapely.Point(a).buffer(.8), shapely.Point(b).buffer(.8)]
    plan.objects.append({"kind": "gantry", "x": float(mid[0]), "y": float(mid[1]), "heading": heading_of(*-d), "base": "ground", "long": float(long), "signs": signs, "estimated": 1})
    return True


def side_sign(plan, ground, way, s, signs) -> bool:
    wide = max(q["w"] for q in signs)
    for off in (way.width / 2 + 1.3 + wide / 2, way.width / 2 + 2.6 + wide / 2, way.width / 2 + 4.5 + wide / 2):
        p, d = side_point(way.line, s, off)
        box = rect(*p, heading_of(*d) + 90, wide + .2, .5)
        if ground.free(box, .8) and plan.add("sign", p, heading_of(*-d), "ground", shape=box, signs=signs):
            return True
    return False


# --- kilometre posts, posts for help, delineators -----------------------------------------------------------------------------------------
def posts(plan, ground, ways, kms, tree):
    done = []
    for g, r in kms:
        if r["network"] != "road":
            continue
        near = [ways[i] for i in tree.query(g, predicate="dwithin", distance=30)]
        ref = lambda w: next(iter(split(w.tags.get("ref"))), "")
        best = min((w for w in near if ref(w) and not w.link), key=lambda w: w.line.distance(g), default=None)
        if best is None:
            continue
        for w in near:
            if ref(w) != ref(best) or w.link or w.bridge or w is not best and not (w.fast and best.fast):
                continue
            p, d = side_point(w.line, w.line.project(g), w.width / 2 + 1.1)
            if any(k == r["km"] and np.hypot(*(q - p)) < 12 for q, k in done):
                continue
            top = panel([ref(w), f"km {r['km']}"], "blue" if w.highway in FAST and ref_colour(ref(w)) == "blue" else ref_colour(ref(w)), .13, 0, 1.0, .7)
            if ground.free(shapely.Point(p).buffer(.4), .35) and plan.add("km_post", p, heading_of(*-d), "ground", .45, signs=[top], estimated=0):
                done.append((p, r["km"]))
                if w.fast and r["km"] % 2 == 0:                                    # every two kilometres one to call for help
                    q, _ = side_point(w.line, w.line.project(g) + 12, w.width / 2 + 1.5)
                    if ground.free(shapely.Point(q).buffer(.5), .5):
                        plan.add("sos_post", q, heading_of(*side_point(w.line, w.line.project(g) + 12, -1)[0] - q), "ground", .6)


def rails(plan, ground, ways, mapped, tree):
    """Guard rails: on the side of the median where the other carriageway is near, and on the right before what one could run into"""
    out = []
    things = [t for t in plan.taken]
    grid = shapely.STRtree(things) if things else None
    for w in ways:
        if not w.fast or w.bridge or w.line.length < 25:
            continue
        s = np.arange(0, w.line.length + 2, 4.0)
        for side in (-1, 1):
            keep = []
            for v in s:
                p, d = side_point(w.line, v, side * (w.width / 2 + VERGE))
                if side < 0:
                    ray = shapely.LineString([p, side_point(w.line, v, -(w.width / 2 + 26))[0]])
                    need = any(ways[i].fast and ways[i] is not w and side_point(ways[i].line, ways[i].line.project(shapely.Point(p)), 0)[1] @ d < -.5 for i in tree.query(ray, predicate="intersects"))
                else:
                    ahead, _ = side_point(w.line, v + 12, w.width / 2 + 3)
                    need = grid is not None and len(grid.query(shapely.LineString([p, ahead]).buffer(4), predicate="intersects")) > 0
                keep.append((p, need))
            run = []
            for p, need in [*keep, (None, False)]:
                if need:
                    run.append(p)
                    continue
                if len(run) > 5:
                    line = shapely.LineString(run if side > 0 else run[::-1])
                    out.append(line)
                run = []
    cut = shapely.union_all([ground.paved.buffer(.3)] + [m.buffer(3) for m in mapped] + [t.buffer(.25) for t in things])
    for line in out:
        walls = ground.solid.geometries[ground.solid.query(line, predicate="dwithin", distance=.3)]                 # a wall there does the work of a rail
        for q in shapely.get_parts(line.difference(shapely.union_all([cut] + [b.buffer(.3) for b in walls]))):
            if q.geom_type == "LineString" and q.length > 14:
                plan.lines.append((q, {"kind": "guard_rail", "height": .75, "estimated": 1}))
    return out


def delineators(plan, ground, ways, railed):
    near = shapely.STRtree([q for q, m in plan.lines]) if plan.lines else None
    plazas = [g.centroid.buffer(170) for g, m in plan.areas if m["kind"] == "toll_canopy"]
    for w in ways:
        if not (w.fast or w.link and w.oneway) or w.bridge:
            continue
        for v in np.arange(20, w.line.length - 10, 50 if w.fast else 25):
            p, d = side_point(w.line, v, w.width / 2 + .55)
            c = shapely.Point(p)
            if any(z.contains(c) for z in plazas):
                continue
            if ground.free(c.buffer(.08), .2) and (near is None or not len(near.query(c, predicate="dwithin", distance=1.2))):
                plan.add("delineator", p, heading_of(*-d), "ground", .12)


# --- noise barriers ---------------------------------------------------------------------------------------------------------------------------
def noise(plan, ground, ways, mapped, homes, solid):
    """The mapped ones, and one where a motorway runs close to many houses"""
    lines = [(shapely.get_coordinates(g), 0) for g in mapped]
    tree = shapely.STRtree(homes) if homes else None
    fast = shapely.STRtree([w.line for w in ways]) if ways else None
    for w in ways if tree is not None else []:
        if not w.fast or w.bridge or w.speed < 80 or w.line.length < 80:
            continue
        run = []
        s = np.arange(0, w.line.length, 10.0)
        want = []
        for v in s:
            p, d = side_point(w.line, v, w.width / 2 + 2.6)
            far, _ = side_point(w.line, v, w.width / 2 + 60)
            zone = shapely.LineString([p, far]).buffer(35, cap_style="flat")
            want.append((p, len(tree.query(zone, predicate="intersects")) >= 5))
        for i, (p, ok) in enumerate([*want, (None, False)]):
            if ok:
                run.append(p)
                continue
            if len(run) > 9:
                lines.append((np.array(run), 1))
            run = []
    blocks = [ground.paved.buffer(1.0), ground.rails.buffer(1)] + [t.buffer(.5) for t in plan.taken]
    cut = shapely.union_all(blocks)
    placed = shapely.Polygon()
    for c, guessed in lines:
        g = shapely.LineString(c).simplify(.3).difference(cut).difference(placed)
        near = solid.geometries[solid.query(g, predicate="dwithin", distance=1.0)]
        g = g.difference(shapely.union_all([b.buffer(1.0) for b in near])) if len(near) else g
        for q in shapely.get_parts(g):
            if q.geom_type != "LineString" or q.length < (24 if guessed else 6):
                continue
            m = shapely.get_coordinates(q.interpolate(q.length / 2))[0]
            if fast is not None:                                               # the road on its left
                near_ = ways[int(fast.nearest(shapely.Point(m)))].line
                r = shapely.get_coordinates(near_.interpolate(near_.project(shapely.Point(m))))[0] - m
                d = side_point(q, q.length / 2, 0)[1]
                q = q if turn(d, r) > 0 else shapely.reverse(q)
            plan.lines.append((q, {"kind": "noise_barrier", "height": 3.5 + round(chance(round(m[0]), round(m[1])) * 2) * .5, "estimated": guessed}))
            plan.taken.append(q.buffer(.3))
            placed = placed.union(q.buffer(8))


# --- toll plazas ------------------------------------------------------------------------------------------------------------------------------
def tolls(plan, ground, booths, ways, tree):
    """booths: points. Islands between the lanes, a roof over all, a light over every lane"""
    left = list(range(len(booths)))
    n = 0
    lone = shapely.STRtree(booths) if booths else None
    while left:
        group, todo = [], [left[0]]
        while todo:
            i = todo.pop()
            if i not in left:
                continue
            left.remove(i)
            group.append(i)
            todo += [k for k in lone.query(booths[i], predicate="dwithin", distance=14) if k in left]
        P = shapely.get_coordinates([booths[i] for i in group])
        near = tree.query(shapely.MultiPoint(P), predicate="dwithin", distance=4)
        lanes = [ways[i] for i in near if ways[i].oneway or len(P) == 1]
        if not lanes:
            continue
        if len(P) > 1:
            u = np.linalg.svd(P - P.mean(0))[2][0]
        else:
            d = side_point(lanes[0].line, lanes[0].line.project(shapely.Point(P[0])), 0)[1]
            u = np.array([d[1], -d[0]])
        mid = P.mean(0)
        across = np.array([-u[1], u[0]])
        # where the lanes cross the line of the booths
        cross = {}
        L = (np.abs((P - mid) @ u).max() if len(P) > 1 else 0) + 6
        row = shapely.LineString([mid - u * L, mid + u * L])
        for w in lanes:
            for q in shapely.get_parts(w.line.intersection(row)):
                if q.geom_type == "Point":
                    v = float(np.array([q.x - mid[0], q.y - mid[1]]) @ u)
                    if all(abs(v - k) > 2.2 for k in cross):
                        cross[v] = side_point(w.line, w.line.project(q), 0)[1]
        at = sorted(cross)
        if not at:
            continue
        gaps = [(at[0] - 2.75, 1.0)] + [((a + b) / 2, min(max((b - a - 2.95) / 1.9, .55), 1.0)) for a, b in zip(at, at[1:]) if b - a < 9] + [(at[-1] + 2.75, 1.0)]
        for a, b in zip(at, at[1:]):
            if b - a >= 9:
                gaps += [(a + 2.75, 1.0), (b - 2.75, 1.0)]
        gaps.sort()
        key = (round(mid[0]), round(mid[1]))
        for i, (v, wide) in enumerate(gaps):
            k = min(at, key=lambda q: (abs(q - v), q > v))
            left_lane = [q for q in at if q < v]
            d = cross[k]
            c = mid + u * v
            head = -d                                                      # the front of an island looks at the traffic
            box = rect(*c, heading_of(*d), 24.0, 1.9 * wide)
            if any(box.buffer(-.1).intersects(t) for t in plan.taken):
                continue
            plan.taken.append(box)
            plan.objects.append({"kind": "toll_island", "x": float(c[0]), "y": float(c[1]), "heading": heading_of(*head), "base": "ground", "wide": float(wide), "estimated": 0})
            if i % 2 == 0 or i == len(gaps) - 1:
                for e in (-4.6, 4.6):
                    q = c + across * e
                    plan.objects.append({"kind": "toll_column", "x": float(q[0]), "y": float(q[1]), "heading": heading_of(*across), "base": "mid", "estimated": 1, "ax": float(mid[0]), "ay": float(mid[1])})
        for v in at:
            d = cross[v]
            c = mid + u * v - d * 7.15
            plan.objects.append({"kind": "lane_light", "x": float(c[0]), "y": float(c[1]), "heading": heading_of(*-d), "base": "mid", "high": 1.0, "ax": float(mid[0]), "ay": float(mid[1]), "lift": 5.45, "estimated": 1})
        a, b = gaps[0][0] - 1.6, gaps[-1][0] + 1.6
        roof = rect(*(mid + u * (a + b) / 2), heading_of(*u), b - a, 14.0)
        plan.areas.append((roof, {"kind": "toll_canopy", "height": 6.0, "drop": "buildings,trees,furniture", "colour": "toll", "name": "PEAJE", "estimated": 1}))
        plan.taken.append(roof)
        near = [w.line.intersection(shapely.Point(mid).buffer(max(b - a, 30) * .5 + 25)) for w in lanes]
        ground_ = shapely.union_all([*near, roof]).convex_hull.buffer(1.2)
        plan.areas.append((ground_, {"kind": "plaza", "heading": heading_of(*u) % 90, "drop": "trees,furniture,crops", "estimated": 1}))
        n += 1
        # lamps along both ends of the plaza
        for side in (-1, 1):
            for e in (-60, -32, 32, 60):
                for more in np.arange(1.5, 26, 1.5):
                    q = mid + u * (b + more if side > 0 else a - more) + across * e
                    if ground.free(shapely.Point(q).buffer(.5), 1.0):
                        plan.add("motorway_lamp", q, heading_of(*(u * -side)), "ground", .5)
                        break
    return n


# --- petrol stations ---------------------------------------------------------------------------------------------------------------------------
def fuel(plan, ground, stations, houses, paved_all, ways, tree):
    """stations: [(area or point, name)]; houses: [(polygon, building=*)]"""
    n = 0
    for g, name in stations:
        c = g.centroid
        zone = g.buffer(6) if g.geom_type != "Point" else g.buffer(32)
        inside = [(h, b) for h, b in houses if h.intersects(zone)]
        roofs = [h for h, b in inside if b == "roof" and 40 < h.area < 1200 and h.intersection(zone).area > .5 * h.area]
        shops = [h for h, b in inside if not any(h is r for r in roofs)]
        if roofs:
            roof = max(roofs, key=lambda h: h.area)
            m, long, wide, head = frame(roof)
            guessed = 0
        else:
            block = shapely.union_all([paved_all.buffer(.8)] + [h.buffer(3) for h in shops]) if shops else paved_all.buffer(.8)
            free = (g if g.geom_type != "Point" else zone).difference(block)
            best = None
            base = frame(g)[3] if g.geom_type != "Point" else (heading_of(*side_point(ways[int(tree.nearest(c))].line, ways[int(tree.nearest(c))].line.project(c), 0)[1]) if ways else 0)
            x0, y0, x1, y1 = free.bounds if not free.is_empty else (0, 0, 0, 0)
            for long, wide in ((22, 10), (18, 9), (14, 8), (10, 7)):
                for head in (base, base + 90):
                    for x in np.arange(x0 + 3, x1, 2.5):
                        for y in np.arange(y0 + 3, y1, 2.5):
                            q = rect(x, y, head, long, wide)
                            if free.contains(q):
                                v = q.centroid.distance(c)
                                if best is None or v < best[0]:
                                    best = (v, np.array([x, y]), long, wide, head)
                if best:
                    break
            if best is None:
                continue
            _, m, long, wide, head = best
            roof = rect(*m, head, long, wide)
            guessed = 1
        if any(roof.buffer(-.2).intersects(t) for t in plan.taken):
            continue
        n += 1
        plan.areas.append((roof, {"kind": "fuel_canopy", "height": 4.9, "drop": "buildings,trees,furniture", "colour": "fuel", "name": name, "estimated": guessed}))
        u, v = unit(head), unit(head + 90)
        rows = [0.0] if wide < 11 else [-(wide / 4), wide / 4] if wide < 22 else [-wide / 3, 0.0, wide / 3]
        k = max(1, int((long - 5) // 7.5) + 1)
        clear = lambda q: not ground.paved.dwithin(q, .15) and not any(h.intersects(q) for h in shops)      # (the roof itself is a building of the map)
        along = [(i - (k - 1) / 2) * min(7.5, (long - 5) / max(k - 1, 1)) if k > 1 else 0 for i in range(k)]
        slack = wide / 2 / len(rows) - 1.0
        for j, r in enumerate(rows):                                           # beside the lane that the map leads under the roof, not on it
            place = lambda o: [q for q in (m + v * (r + o) + u * e for e in along) if clear(rect(*q, head, 4.4, 1.4))]
            shift = max((o for o in np.arange(-slack, slack + .01, .25)), key=lambda o: (len(place(o)), -abs(o)), default=0.0)
            for q in place(shift):
                plan.add("fuel_pump", q, head, "ground", shape=rect(*q, head, 4.4, 1.4))
            rows[j] = r + shift
        for r in rows:
            for e in (-1, 1):
                q = m + v * r + u * e * (long / 2 - 1.0)
                if not clear(shapely.Point(q).buffer(.25)):
                    continue
                plan.objects.append({"kind": "toll_column", "x": float(q[0]), "y": float(q[1]), "heading": head % 360, "base": "mid", "high": .82, "ax": float(m[0]), "ay": float(m[1]), "estimated": 1})
        plan.taken.append(roof)
        lot = (g if g.geom_type != "Point" else roof.buffer(6)).union(roof.buffer(1.5))
        lot = lot.difference(shapely.union_all([h.buffer(.05) for h in shops])) if shops else lot
        lot = max(shapely.get_parts(lot), key=lambda q: q.area)
        plan.areas.append((lot, {"kind": "forecourt", "heading": head % 90, "drop": "trees,crops", "estimated": 1}))
        ring = shapely.get_coordinates((g if g.geom_type != "Point" else roof.buffer(9)).buffer(-1.6).exterior.segmentize(3)) if (g if g.geom_type != "Point" else roof).geom_type == "Polygon" and not (g if g.geom_type != "Point" else roof.buffer(9)).buffer(-1.6).is_empty and (g if g.geom_type != "Point" else roof.buffer(9)).buffer(-1.6).geom_type == "Polygon" else np.zeros((0, 2))
        road = ways[int(tree.nearest(c))].line if ways else None
        done = 0
        for q in sorted(ring, key=lambda q: shapely.Point(q).distance(road) if road is not None else 0):                          # the totem with the prices where the road is
            box = shapely.Point(q).buffer(1.3)
            if ground.free(box, .3) and not roof.dwithin(box, 1.5):
                near = shapely.get_coordinates(road.interpolate(road.project(shapely.Point(q))))[0] - q if road is not None else np.array([0, 1.0])
                t = np.array([near[1], -near[0]])
                if plan.add("fuel_totem", q, heading_of(*t), "ground", 1.2, signs=[panel([name[:14] or "GASOLINERA"], "blue", .22, 0, 0)]):
                    done += 1
                    break
        for q in ring[::-1]:
            if ground.free(shapely.Point(q).buffer(.8), .3) and not roof.dwithin(shapely.Point(q), 3) and plan.add("air_water", q, heading_of(*(m - q)), "ground", .8):
                break
    return n


def make(ways, junctions, polygons, booths, stations, barriers, kms, houses, solid, tracks, mapped_rails, all_paved, log=lambda *_: None):
    """ways: [Way] (all streets that motor vehicles use on the ground or a bridge); junctions: [(point, number of the exit)]; polygons: paved junctions; the rest: what the tables
    of the map have. Returns (what stands where, lines to paint)"""
    plan, marks = Things(), []
    paved = shapely.union_all([w.line.buffer(w.width / 2, cap_style="flat") for w in ways] + polygons) if ways else shapely.Polygon()
    ground = Ground(paved, solid, tracks)
    fast = [w for w in ways if w.highway in FAST or w.link]
    tree = shapely.STRtree([w.line for w in ways]) if ways else None
    plazas = tolls(plan, ground, booths, ways, tree) if booths and ways else 0
    pumps = fuel(plan, ground, stations, houses, paved, ways, tree)
    if fast:
        exits(ways, junctions, ground, plan, marks, log)
    if ways:
        posts(plan, ground, ways, kms, tree)
    homes = [h for h, b in houses if b in ("house", "detached", "residential", "apartments", "semidetached_house", "terrace", "yes") and 40 < h.area < 3000]
    noise(plan, ground, ways, barriers, homes, solid)
    if fast:
        rails(plan, ground, ways, mapped_rails, tree)
        delineators(plan, ground, ways, None)
    marks = [m for m in marks if m.length > .5]
    log(f"  motorway: {plazas} toll plazas, {pumps} petrol stations, {len(marks)} stripes")
    return plan, marks


def paint(db, marks, crs):
    """the stripes in road_marks (those of an earlier run go)"""
    con = sqlite3.connect(db)
    try:
        if not con.execute("SELECT 1 FROM sqlite_master WHERE name='road_marks'").fetchone():
            return
    finally:
        con.close()
    rows = [(g, r) for g, r in _rows(db, "road_marks", None) if r["junction"] != "gore"]
    was = sum(1 for _ in _rows(db, "road_marks", ["junction"]))
    if not marks and was == len(rows):
        return
    keys = list(rows[0][1]) if rows else ["road", "kind", "s0", "s1", "off", "width", "dash", "gap", "turns", "junction"]
    new = {"road": "", "kind": "lane", "turns": "", "junction": "gore", "s0": 0.0, "off": 0.0, "width": .55, "dash": 0.0, "gap": 0.0}
    rows += [(m, {**new, "s1": m.length}) for m in marks]
    text = ("road", "kind", "turns", "junction")
    drop(db, ("road_marks",))
    write_layer(db, "road_marks", [shapely.to_wkb(g) for g, _ in rows], {k: np.array([(r[k] or "") if k in text else r[k] for _, r in rows], dtype=object if k in text else float) for k in keys}, "LineString", crs)


def run(ws, log) -> dict:
    db = ws.db_path
    drop(db, LAYERS)
    by_id = defaultdict(list)
    for g, r in _rows(db, "osm_roads", ["osm_id", "tags"]):
        t = json.loads(r["tags"] or "{}")
        if any(k in t for k in ("destination", "destination:ref", "ref")):
            by_id[r["osm_id"]].append((g, t))
    ways = []
    for g, r in _rows(db, "road_segments", ["osm_id", "highway", "width", "lanes", "oneway", "from_junction", "to_junction", "speed", "bridge", "tunnel", "tags"]):
        if r["tunnel"] or r["highway"] in ("pedestrian", "track"):
            continue
        ids = json.loads(r["tags"] or "{}").get("osm") or [r["osm_id"]]
        tags = {}
        m = g.interpolate(min(5, g.length / 2))
        for i in ids:
            for h, t in sorted(by_id.get(i, []), key=lambda q: q[0].distance(m))[:1]:
                tags = {**t, **tags}
        ways.append(Way(g, r["highway"], float(r["width"]), int(r["lanes"]) if r["lanes"] == r["lanes"] else 1, r["oneway"] in ("yes", "1"), r["from_junction"], r["to_junction"],
                        float(r["speed"]) if r["speed"] == r["speed"] else 50.0, bool(r["bridge"]), ids, tags))
    f = {t: [(g, r) for g, r in _rows(db, f"osm_transport_{t}", ["kind", "name", "tags"])] for t in ("areas", "lines", "points")}
    tag = lambda r, k: json.loads(r["tags"] or "{}").get(k, "")
    junctions = [(g, tag(r, "ref")) for g, r in f["points"] if r["kind"] == "motorway_junction"]
    booths = [g if g.geom_type == "Point" else g.centroid for t in ("points", "areas") for g, r in f[t] if r["kind"] == "toll_booth"]
    named = lambda r: tag(r, "brand") or r["name"] or tag(r, "operator") or ""
    stations = [(max(shapely.get_parts(shapely.make_valid(g)), key=lambda q: q.area), named(r)) for g, r in f["areas"] if r["kind"] == "fuel"]
    stations += [(g, named(r)) for g, r in f["points"] if r["kind"] == "fuel" and not any(s.distance(g) < 25 for s, _ in stations)]
    if not any(w.highway in FAST or w.link for w in ways) and not booths and not stations and not any(r["kind"] == "noise_barrier" for _, r in f["lines"]):
        paint(db, [], ws.crs)
        return {"objects": 0}
    barriers = [p for g, r in f["lines"] if r["kind"] == "noise_barrier" for p in shapely.get_parts(g)]
    houses = [(shapely.make_valid(g), r["building"]) for g, r in _rows(db, "osm_buildings", ["building"])]
    blocks = [h for h, _ in houses] + [g.buffer(.4) for layer in ("osm_barriers", "osm_masts", "osm_power_supports") for g, _ in _rows(db, layer, ["osm_id"])]
    blocks += [shapely.make_valid(g) for g, r in _rows(db, "station_areas", ["kind"])] + [shapely.make_valid(g) for g, _ in _rows(db, "water_bodies", ["osm_id"])]
    blocks += sports_grounds(db)
    solid = shapely.STRtree(blocks)
    tracks = shapely.union_all([g.buffer(3.4) for g, r in _rows(db, "osm_railways", ["tunnel"]) if not r["tunnel"]] or [shapely.Polygon()])
    polygons = [shapely.make_valid(g) for g, r in _rows(db, "road_junctions", ["tunnel"]) if not r["tunnel"]]
    guard = [g for g, r in _rows(db, "osm_barriers", ["barrier"]) if r["barrier"] in ("guard_rail", "jersey_barrier")]
    plan, marks = make(ways, junctions, polygons, booths, stations, barriers, national(ws, "km_posts"), houses, solid, tracks, guard, None, log)
    paint(db, marks, ws.crs)
    text, whole = ("kind", "base", "signs", "name", "drop", "colour"), ("estimated",)
    clean = lambda r, k: json.dumps(r["signs"], ensure_ascii=False) if k == "signs" and r.get(k) else r.get(k) or ""
    table = lambda v, keys: {k: np.array([clean(r, k) for r in v] if k in text else [int(r.get(k) or 0) for r in v] if k in whole else [float(r.get(k, 1.0 if k in ("wide", "long", "high") else 0.0 if k == "lift" else np.nan)) for r in v],
                                         dtype=object if k in text else np.int32 if k in whole else float) for k in keys}
    if plan.objects:
        write_layer(db, "motorway_objects", [shapely.to_wkb(shapely.Point(o["x"], o["y"])) for o in plan.objects], table(plan.objects, ("kind", "base", "signs", "heading", "wide", "long", "high", "lift", "ax", "ay", "estimated")), "Point", ws.crs)
    if plan.lines:
        write_layer(db, "motorway_lines", [shapely.to_wkb(g) for g, _ in plan.lines], table([m for _, m in plan.lines], ("kind", "height", "estimated")), "LineString", ws.crs)
    if plan.areas:
        write_layer(db, "motorway_areas", [shapely.to_wkb(g) for g, _ in plan.areas], table([m for _, m in plan.areas], ("kind", "name", "height", "heading", "colour", "drop", "estimated")), "MultiPolygon", ws.crs)
    counts = defaultdict(int)
    for o in [*plan.objects, *(m for _, m in plan.lines), *(m for _, m in plan.areas)]:
        counts[o["kind"]] += 1
    log(f"  motorway: {dict(counts)}")
    return {"objects": dict(counts), "stripes": len(marks), "outputs": [f"{ws.rel(db)}#{n}" for n in LAYERS]}
