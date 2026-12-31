"""Sports grounds, playgrounds, golf, camping and building sites: what stands where, for the tiler's layers sports and sites.

Reads the pitches, tracks, playgrounds, golf courses, camp sites, bullrings and construction sites of the map (osm_grounds_*) and lays
them out: which way a court lies and how many fit, what it is made of (its tags, else its colour in the photo), and what goes with it and
the map leaves out (rows with estimated = 1): fences, floodlights, benches, swings, tents, cranes, huts. Nothing it adds stands on a
building, a street, a railway, or on something else it added. The ground under courts and tracks is levelled in the DEM.

  grounds_objects   points: courts (sizes in metres, heading in degrees clockwise from north of the long side), masts, stands, play
                    equipment, tents, cranes, huts, machines ...
  grounds_lines     fences, ball nets, hoardings, painted lines
  grounds_areas     surfaces, half-built houses (kind frame), and the ground that `drop` says the other layers leave empty
`layer` is the tiler layer that draws a row: sports or sites."""
from __future__ import annotations

import colorsys
import json
import math
from dataclasses import dataclass, field

import numpy as np
import rasterio
import rasterio.features
import shapely

from ..classes import parse_length
from .rasters import write_array_cog
from .industry import chance, frame, rect, unit
from .landmarks import NODATA, flatten
from .osm import write_layer
from .roadnet import _rows, drop

LAYERS = ("grounds_objects", "grounds_lines", "grounds_areas")

# sport of the map -> how its court is drawn
SPORTS = {"soccer": "football", "football": "football", "futsal": "futsal", "five-a-side": "futsal", "handball": "handball", "basketball": "basketball",
          "streetball": "basketball", "tennis": "tennis", "padel": "padel", "paddle_tennis": "padel", "volleyball": "volleyball", "beachvolleyball": "beach_volleyball",
          "multi": "multi", "table_tennis": "table_tennis", "skateboard": "skate", "bmx": "skate", "pelota": "fronton", "frontenis": "fronton",
          "rugby": "rugby", "rugby_union": "rugby", "equestrian": "riding", "boules": "petanque", "petanque": "petanque", "roller_skating": "plain",
          "hockey": "football", "field_hockey": "football", "badminton": "volleyball"}
# design: playing length and width, the least and the usual ground that goes with one, smallest scale
COURTS = {"football": (105, 68, 107, 70, 111, 75, 0.35), "rugby": (100, 68, 104, 70, 120, 75, 0.6), "handball": (40, 20, 41, 21, 44, 24, 0.5),
          "futsal": (40, 20, 41, 21, 44, 24, 0.5), "multi": (40, 20, 41, 21, 44, 24, 0.5), "basketball": (28, 15, 28.5, 15.5, 32, 19, 0.5),
          "tennis": (23.77, 10.97, 23.6, 10.9, 36, 18, 0.88), "padel": (20, 10, 19.5, 9.7, 21.5, 11.5, 0.84), "volleyball": (18, 9, 19, 10, 24, 15, 0.6),
          "beach_volleyball": (16, 8, 17, 9, 22, 14, 0.7), "fronton": (30, 10, 26, 9, 36, 12, 0.6)}
PAINTS = {"blue": (0.035, 0.12, 0.30), "green": (0.045, 0.16, 0.085), "red": (0.30, 0.065, 0.040), "clay": (0.40, 0.155, 0.075), "grey": (0.27, 0.27, 0.265),
          "turf": (0.055, 0.135, 0.035), "grass": (0.085, 0.145, 0.035), "sand": (0.50, 0.40, 0.26), "earth": (0.27, 0.195, 0.125), "purple": (0.13, 0.05, 0.24)}
SURFACES = {"grass": "grass", "artificial_turf": "turf", "clay": "clay", "sand": "sand", "fine_gravel": "sand", "compacted": "sand", "dirt": "sand",
            "earth": "sand", "ground": "sand", "gravel": "sand", "tartan": "rubber", "rubber": "rubber", "plastic": "rubber", "acrylic": "rubber",
            "hard": "court", "concrete": "court", "asphalt": "court", "paved": "court", "paving_stones": "court", "decoturf": "court", "cement": "court"}
FLAT = ("pitch", "track")


@dataclass
class Plan:
    objects: list = field(default_factory=list)
    lines: list = field(default_factory=list)       # (points, dict)
    areas: list = field(default_factory=list)       # (polygon, dict)
    taken: list = field(default_factory=list)       # what must not be stood on
    trees: object = None                            # Clear of the trees of the map

    def add(self, layer, kind, design, x, y, **more):
        self.objects.append({"layer": layer, "kind": kind, "design": design, "x": float(x), "y": float(y), "estimated": 1, **more})
        return self.objects[-1]

    def area(self, layer, kind, ground, /, **more):
        for p in polygons(ground):
            self.areas.append((p, {"layer": layer, "kind": kind, **more}))

    def line(self, layer, kind, pts, **more):
        if len(pts) >= 2:
            self.lines.append((np.asarray(pts, float), {"layer": layer, "kind": kind, "estimated": 1, **more}))


def polygons(g, least=0.5) -> list:
    return [p for p in shapely.get_parts(shapely.make_valid(g)) for p in shapely.get_parts(p) if p.geom_type == "Polygon" and p.area > least]


class Clear:
    """What is in the way: buildings, streets, railways, water, walls."""

    def __init__(self, solids):
        self.g = [s for s in solids if not s.is_empty]
        self.tree = shapely.STRtree(self.g)

    def near(self, g):
        return [self.g[i] for i in self.tree.query(g, predicate="intersects")]

    def free(self, g) -> bool:
        return len(self.tree.query(g, predicate="intersects")) == 0

    def covered(self, g) -> float:
        n = self.near(g)
        return shapely.union_all(n).intersection(g).area / g.area if n and g.area > 0 else 0.0

    def cut(self, g, margin=0.0):
        n = self.near(g.buffer(margin) if margin else g)
        return g.difference(shapely.union_all(n).buffer(margin)) if n else g


class Spots:
    """Finds room in a polygon: places come from the key, so they are always the same."""

    def __init__(self, ground, key):
        self.ground, self.key, self.n, self.taken = ground, key, 0, []
        shapely.prepare(self.ground)
        self.box = ground.bounds

    def take(self, g):
        self.taken.append(g)

    def fits(self, g, gap=0.6) -> bool:
        return self.ground.contains(g) and not any(t.distance(g) < gap for t in self.taken)

    def find(self, length, width, heading=None, tries=40, gap=0.6, edge=False):
        """(x, y, heading) of a rectangle that lies free in the ground, or None. edge: as near to the border as there is room"""
        x0, y0, x1, y1 = self.box
        best = None
        for _ in range(tries):
            self.n += 1
            r = lambda k: chance(self.key, self.n, k)
            x, y = x0 + (x1 - x0) * r("x"), y0 + (y1 - y0) * r("y")
            h = heading if heading is not None else 360 * r("h")
            if heading is not None and r("t") < 0.5:
                h = (h + 90) % 360
            g = rect(x, y, h, length, width)
            if not self.fits(g, gap):
                continue
            if not edge:
                self.take(g)
                return x, y, h
            d = self.ground.exterior.distance(g)
            if best is None or d < best[0]:
                best = (d, x, y, h, g)
        if best:
            self.take(best[4])
            return best[1:4]
        return None


# --- colours -----------------------------------------------------------------------------------------------------------
def paint_of(rgb) -> str:
    """The paint a court has in the photo (0..255 as displayed), or "" when there is no telling."""
    if rgb is None:
        return ""
    h, s, v = colorsys.rgb_to_hsv(*(np.asarray(rgb, float) / 255))
    h *= 360
    if s < 0.13:
        return "grey"
    if h < 22 or h > 330:
        return "red"
    if h < 48:
        return "clay" if s > 0.30 else "sand"
    if h < 75:
        return "sand" if s < 0.3 else "grass"
    if h < 165:
        return "green"
    return "blue" if h < 255 else "purple"


def surface_of(design: str, tags: dict, rgb) -> tuple[str, str]:
    """(what a pitch is made of, its paint)"""
    seen = paint_of(rgb)
    kind = SURFACES.get(tags.get("surface", "").split(";")[0].split(":")[0], "")
    if kind == "sand" and design in ("football", "rugby") and seen == "green":
        kind = "turf"  # it has had a new surface since it was mapped
    if not kind:
        if design in ("football", "rugby"):
            kind = "sand" if seen in ("sand", "clay") else "turf" if seen in ("green", "grass", "") else "rubber"
        elif design in ("beach_volleyball", "riding", "petanque"):
            kind = "sand"
        elif design == "padel":
            kind = "turf"
        elif design == "tennis":
            kind = "clay" if seen == "clay" else "rubber"
        else:
            kind = "grass" if seen == "grass" else "court" if seen in ("grey", "sand", "") else "rubber"
    if kind == "turf" and design == "padel":
        return kind, seen if seen in ("blue", "green", "red", "purple") else "blue"
    if kind == "turf":
        return kind, seen if seen in ("blue", "red") and design not in ("football", "rugby") else "turf"
    if kind in ("grass", "clay", "sand"):
        return kind, kind
    if kind == "court":
        return kind, seen if seen in ("green", "red", "blue") else "grey"
    return kind, {"clay": "red", "sand": "red", "grass": "green", "": "green" if design in ("tennis", "basketball") else "red", "grey": "grey"}.get(seen, seen)


def tone(paint: str, key) -> dict:
    k = 0.9 + 0.2 * chance(key, "tone")
    return dict(zip("rgb", (round(c * k, 4) for c in PAINTS[paint])))


# --- courts ------------------------------------------------------------------------------------------------------------
def design_of(tags: dict, length: float, width: float) -> str:
    """How a pitch is drawn: its sport, or what its size says."""
    named = [SPORTS[s.strip()] for s in tags.get("sport", "").split(";") if s.strip() in SPORTS]
    if len(set(named)) > 1 and set(named) <= {"football", "futsal", "handball", "basketball", "volleyball", "multi"}:
        return "multi"
    if named and named[0] == "tennis" and length < 22.7 and width < 11.9:           # padel courts are often tagged as tennis courts
        return "padel"
    if named:
        return "futsal" if named[0] == "football" and length < 45 else named[0]
    if length >= 80 and width >= 40:
        return "football"
    if 33 <= length <= 46 and 17 <= width <= 26:
        return "multi"
    if 24 <= length <= 34 and 13 <= width <= 19:
        return "basketball"
    if 18.5 <= length <= 22.5 and 9 <= width <= 12:
        return "padel"
    return "plain"


def courts(design: str, c, length, width, heading) -> list[dict]:
    """The courts that fill a rectangle: centre, heading of their long side, playing length and width."""
    if design not in COURTS:
        return []
    pl, pw, least_l, least_w, use_l, use_w, small = COURTS[design]
    best = None
    for turn in (0, 90):
        l, w = (length, width) if turn == 0 else (width, length)
        n, m = max(1, int((l + 0.35 * use_l) // use_l)), max(1, int((w + 0.35 * use_w) // use_w))
        if design in ("football", "rugby"):
            n = m = 1
        while n > 1 and l / n < least_l:
            n -= 1
        while m > 1 and w / m < least_w:
            m -= 1
        k = min(1.0, (l / n) / least_l, (w / m) / least_w)
        if design in ("football", "rugby", "futsal", "multi", "handball", "basketball"):  # these are drawn as long and as wide as there is room
            k = min(1.0, (l / n) / least_l)
        score = n * m * min(1.0, k, (w / m) / least_w) ** 2 if k >= small else k * 0.01
        if best is None or score > best[0] + 1e-6:
            best = (score, turn, n, m, k, l / n, w / m)
    _, turn, n, m, k, cl, cw = best
    if k < small:
        return []
    h = (heading + turn) % 360
    u, v = unit(h), unit(h + 90)
    if design in ("football", "rugby", "futsal", "multi", "handball", "basketball"):
        margin = 1.0 if design in ("football", "rugby") else 0.5
        length, width = min(pl, cl - 2 * margin), min(pw, cw - 2 * margin)
        width = max(min(width, length * 0.85), length * 0.45) if cw - 2 * margin >= length * 0.45 else width
        if width < 0.35 * length:
            return []
    else:
        length, width = pl * k, pw * k
    out = []
    for i in range(n):
        for j in range(m):
            q = np.asarray(c) + u * (i - (n - 1) / 2) * cl + v * (j - (m - 1) / 2) * cw
            out.append({"x": float(q[0]), "y": float(q[1]), "heading": h, "length": round(length, 2), "width": round(width, 2), "ground_l": cl, "ground_w": cw})
    return out


def walk(g, gates, inset=0.0, step=None):
    """The outline of a polygon as lines, open where a gate is: [(points)]"""
    ring = shapely.LineString(g.exterior.coords) if inset == 0 else g.buffer(-inset, join_style="mitre")
    if inset:
        parts = polygons(ring)
        if not parts:
            return []
        ring = shapely.LineString(max(parts, key=lambda p: p.area).exterior.coords)
    cut = shapely.union_all([shapely.Point(q).buffer(w / 2) for q, w in gates]) if gates else shapely.Polygon()
    return [np.asarray(p.coords) for p in shapely.get_parts(shapely.line_merge(ring.difference(cut)) if gates else ring) if p.length > 0.8]


def fence(plan, clear, layer, g, key, kind, height, way=1.6, inset=0.15, gate_at=None, **more):
    """A fence around a polygon where none is on the map, with an opening on the side of the nearest street."""
    ring = g.exterior
    q = gate_at if gate_at is not None else ring.interpolate(chance(key, "gate"), normalized=True)
    for pts in walk(shapely.Polygon(ring), [((q.x, q.y), way)], inset):
        s = shapely.LineString(pts)
        near = clear.near(s.buffer(0.25))
        for p in shapely.get_parts(shapely.line_merge(s.difference(shapely.union_all(near).buffer(0.25))) if near else s):
            if p.geom_type == "LineString" and p.length > 1.0:
                plan.line(layer, kind, np.asarray(p.coords), height=height, grp=str(key), **more)


def mast(plan, clear, taken, x, y, height, heading, key, lamps) -> bool:
    foot = shapely.Point(x, y).buffer(0.45)
    if not clear.free(foot) or any(t.intersects(foot) for t in taken):
        return False
    plan.add("sports", "light_mast", "floodlight", x, y, height=height, heading=heading % 360, length=lamps, grp=str(key))
    plan.taken.append(foot)
    return True


def pitch(plan, clear, fences, g, oid, tags, rgb, inside=None):
    """One pitch of the map. fences: a tree of the walls and fences there are."""
    c, length, width, heading = frame(g)
    if length < 4 or width < 2.5:
        return None
    design = design_of(tags, length, width)
    if design == "football" and width < 25 and length < 60:
        design = "futsal"
    kind, paint = surface_of(design, tags, rgb)
    if design == "table_tennis":
        n = max(1, min(8, int(g.area // 28)))
        u = unit(heading)
        for i in range(n):
            q = c + u * (i - (n - 1) / 2) * min(5.5, length / n)
            plan.add("sports", "play", "table_tennis", *q, heading=heading + 90 if n > 1 else heading, osm_id=oid, estimated=0)
        if g.area > 9:
            plan.area("sports", "ground", g, design="court", osm_id=oid, drop="trees,furniture", **tone("grey", oid))
        return "table_tennis"
    if design == "skate":
        plan.area("sports", "ground", g, design="court", osm_id=oid, drop="trees,furniture", flat=1, **tone("grey", oid))
        skatepark(plan, clear, g, oid, heading)
        return design
    full = g.area / max(length * width, 1e-6)
    laid = courts(design, c, length, width, heading) if full > 0.8 else []
    laid = [q for q in laid if g.buffer(1.2).contains(rect(q["x"], q["y"], q["heading"], q["length"], q["width"])) or design in ("padel", "fronton")]
    for q in laid:
        plan.add("sports", "court", design, q["x"], q["y"], osm_id=oid, estimated=0, heading=q["heading"], length=q["length"], width=q["width"],
                 content=kind, pose=round(chance(oid, "wear"), 3), colour=paint, grp=oid, height=q["ground_w"], flat=1)
    around = "red" if paint == "green" and kind in ("rubber", "court") else "green" if paint in ("blue", "red") and kind == "rubber" else ""
    if laid and around and design == "tennis" and chance(oid, "two") < 0.7:           # the court in one colour, what lies around it in another
        inner = shapely.union_all([rect(q["x"], q["y"], q["heading"], q["length"], q["width"]) for q in laid])
        plan.area("sports", "ground", inner, design=kind, osm_id=oid, flat=1, heading=heading, **tone(paint, oid))
        plan.area("sports", "ground", g.difference(inner), design=kind, osm_id=oid, drop="trees,furniture", flat=1, heading=heading, **tone(around, oid))
    else:
        plan.area("sports", "ground", g, design=kind, osm_id=oid, drop="trees,furniture", flat=1, heading=laid[0]["heading"] if laid else heading, colour="stripes" if design in ("football", "rugby") and kind in ("grass", "turf") else "",
                  **tone(paint, oid))
    if not laid:
        return design
    # fences, where the map has none
    ring = g.exterior
    mapped = fences.near(ring.buffer(3.0))
    fenced = shapely.union_all(mapped).buffer(3.0).intersection(ring).length / ring.length > 0.35 if mapped else False
    big = design in ("football", "rugby") and length > 60
    if not fenced and kind != "grass" and not inside:
        if design == "tennis":
            fence(plan, clear, "sports", g, oid, "chain", 3.6, 1.4)
        elif design in ("futsal", "multi", "handball", "basketball") and chance(oid, "fence") < 0.75:
            fence(plan, clear, "sports", g, oid, "chain", 3.0 if design != "basketball" else 2.6, 1.6)
        elif big:
            fence(plan, clear, "sports", g.buffer(1.2, join_style="mitre"), oid, "rail", 1.1, 4.0, 0.0)
    if big:
        for q in laid:                                            # high nets behind the goals
            u, v = unit(q["heading"]), unit(q["heading"] + 90)
            for e in (-1, 1):
                p = np.array([q["x"], q["y"]]) + u * e * (q["ground_l"] / 2 + 0.6)
                a, b = p - v * min(20, q["width"] * 0.35), p + v * min(20, q["width"] * 0.35)
                if clear.free(shapely.LineString([a, b]).buffer(0.4)):
                    plan.line("sports", "ballnet", [a, b], height=6.0, grp=oid)
    # floodlights
    if tags.get("lit") == "no" or design in ("fronton",) or (tags.get("lit") != "yes" and kind == "grass" and not inside):
        return design
    here = [p for p, m in plan.areas if m.get("flat")]
    keep = [p for p in here if p.distance(g) < 0.6]
    if design in ("football", "rugby"):
        height, lamps, n = (18.0 if length > 80 else 14.0), 6 if length > 80 else 4, 3 if length > 80 else 2
        off = 2.6
    elif design == "padel":
        height, lamps, n, off = 6.0, 1, 2, 0.35
    else:
        height, lamps, n, off = 9.0, 2, 2, 0.45
        if tags.get("lit") != "yes" and chance(oid, "lit") > 0.6:
            return design
    u, v = unit(heading), unit(heading + 90)
    for i in range(n):
        for e in (-1, 1):
            along = (i - (n - 1) / 2) * length * (0.36 if n > 2 else 0.62)
            q = c + u * along + v * e * (width / 2 + off)
            mast(plan, clear, keep, q[0], q[1], height, heading + 90 + (180 if e > 0 else 0), oid, lamps)
    if big and length > 85 and not inside:
        for e in (-1, 1):                                            # dugouts on one side, a stand on the other
            q = c + unit(heading) * e * 12 + v * (width / 2 + 3.2)
            place(plan, clear, keep, "dugout", "", q, heading, 6.0, 1.6, 2.2, oid)
        for e in (-1, 1):
            q = c + v * e * (width / 2 + 8.6)
            if place(plan, clear, keep, "stand", "roofed" if chance(oid, "roof") < 0.55 else "open", q, heading, min(48.0, length * 0.45), 6.4, 3.4, oid, side=-e):
                break
    return design


def place(plan, clear, taken, kind, design, q, heading, length, width, height, key, side=0) -> bool:
    """Puts something beside a pitch if there is room. Its x axis (to the right of its heading) looks at the pitch when side is 1."""
    g = rect(q[0], q[1], heading, length, width).buffer(0.4)
    if not clear.free(g) or not plan.trees.free(g) or any(t.intersects(g) for t in taken + plan.taken):
        return False
    h = heading if side >= 0 and kind != "dugout" else heading + 180
    plan.add("sports", kind, design, *q, heading=h % 360, length=length, width=width, height=height, grp=str(key))
    plan.area("sports", "keep", g, drop="trees,furniture")
    plan.taken.append(g)
    return True


def track(plan, g, oid, tags):
    """A running track: the ring, or the line along its middle"""
    lanes = 0
    try:
        lanes = int(tags.get("lanes", ""))
    except ValueError:
        pass
    if g.geom_type != "Polygon":
        width = parse_length(tags.get("width")) or (lanes or 6) * 1.22
        g = g.buffer(width / 2, cap_style="flat")
    outer = shapely.Polygon(g.exterior)
    c, length, width, heading = frame(outer)
    paint = "blue" if "blue" in tags.get("colour", "") else "red"
    if not g.interiors:
        if width > 45 and tags.get("area") != "yes":                       # the outline of the whole: its infield is not track
            lanes = lanes or 6
            g = outer.difference(outer.buffer(-lanes * 1.22))
        else:
            lanes = lanes or max(1, min(8, int(width // 1.22)))
    else:
        inner = shapely.Polygon(max(g.interiors, key=lambda r: shapely.Polygon(r).area))
        middle = shapely.Point(*shapely.get_coordinates(inner.centroid)[0])
        lanes = lanes or max(1, min(9, int(round((outer.exterior.distance(middle) - inner.exterior.distance(middle)) / 1.22))))
    plan.area("sports", "ground", g, design="rubber", osm_id=oid, drop="trees,furniture", flat=1, heading=heading, **tone(paint, oid))
    for i in range(lanes + 1):
        ring = outer.buffer(-0.08 - i * 1.22)
        for p in polygons(ring):
            line = shapely.LineString(p.exterior.coords).intersection(g.buffer(0.02))
            for s in shapely.get_parts(shapely.line_merge(line) if line.geom_type != "LineString" else line):
                if s.geom_type == "LineString" and s.length > 3:
                    plan.line("sports", "paint", np.asarray(s.coords), width=0.05, grp=oid, flat=1, estimated=0)
    if g.interiors or width > 45:                                          # the finish, across all lanes
        u, v = unit(heading), unit(heading + 90)
        for e in (0.0,):
            a = c + v * width / 2 + u * (length * 0.27 + e)
            plan.line("sports", "paint", [a, a - v * lanes * 1.22], width=0.10, grp=oid, flat=1, estimated=0)
    return lanes


# --- playgrounds, gyms, skateparks ------------------------------------------------------------------------------------------
# design: length, width of the ground it needs (with the room to fall), how often
PLAY = {"tower": (9.0, 6.0, 5), "swings": (7.0, 5.0, 5), "springer": (2.6, 2.2, 4), "seesaw": (4.6, 2.4, 3), "net": (7.0, 7.0, 2), "carousel": (4.4, 4.4, 2),
        "slide": (6.0, 3.0, 2), "bars": (5.0, 2.6, 1), "house": (3.2, 3.2, 1)}
MAPPED = {"slide": "slide", "swing": "swings", "springy": "springer", "seesaw": "seesaw", "climbingframe": "net", "climbing_net": "net", "structure": "tower",
          "roundabout": "carousel", "basketswing": "swings", "sandpit": "", "playhouse": "house", "horizontal_bar": "bars", "climbing": "net"}
GYM = {"cross": (2.6, 1.6), "press": (2.6, 1.8), "bars": (4.0, 1.8), "bench": (2.2, 1.4), "wheel": (1.8, 1.2)}


def playground(plan, clear, g, oid, tags, mapped):
    ground = shapely.make_valid(clear.cut(g, 0.5))
    parts = sorted(polygons(ground, 6.0), key=lambda p: -p.area)
    if not parts:
        return
    # a playground on the map is often a whole corner of a park: the soft floor lies under the middle of it
    kind = SURFACES.get(tags.get("surface", ""), "")
    floor = "rubber" if kind in ("", "rubber", "court") and chance(oid, "floor") < 0.7 or kind == "rubber" else "turf" if kind == "turf" else "sand"
    paint = ("green", "red", "blue")[int(chance(oid, "paint") * 3)] if floor == "rubber" else floor
    main = parts[0]
    if main.area > 700:
        c, l, w, h = frame(main)
        inner = main.intersection(rect(*shapely.get_coordinates(main.representative_point())[0], h, min(l, 30), min(w, 22)))
        main = max(polygons(inner), key=lambda p: p.area, default=main)
    plan.area("sports", "ground", main, design=floor, osm_id=oid, drop="trees,furniture", **tone(paint, oid))
    inner = main.buffer(-0.7)
    inner = max(polygons(inner), key=lambda p: p.area, default=None)
    if inner is None:
        return
    spots = Spots(inner, oid)
    n = 0
    for (x, y), what in mapped:
        design = MAPPED.get(what, "")
        if design and inner.contains(shapely.Point(x, y)):
            l, w, _ = PLAY[design]
            r = rect(x, y, 360 * chance(oid, x), l, w)
            if spots.fits(r, 0.2):
                spots.take(r)
                plan.add("sports", "play", design, x, y, heading=360 * chance(oid, x), osm_id=oid, estimated=0, grp=oid, colour=str(int(chance(oid, "look") * 4)))
                n += 1
    want = max(2, min(9, int(main.area // 38)))
    bag = [d for d, (_, _, k) in PLAY.items() for _ in range(k)]
    order = (["tower"] if main.area > 90 else []) + (["swings"] if main.area > 70 else [])
    heading = frame(main)[3]
    for i in range(want * 3):
        if n >= want:
            break
        design = order[i] if i < len(order) else bag[int(chance(oid, "bag", i) * len(bag))]
        if design in ("tower", "net", "carousel") and any(o["design"] == design and o.get("grp") == oid for o in plan.objects[-12:]):
            continue
        l, w, _ = PLAY[design]
        at = spots.find(l, w, heading, 30, 0.3)
        if at:
            plan.add("sports", "play", design, at[0], at[1], heading=at[2], osm_id=oid, grp=oid, colour=str(int(chance(oid, "look") * 4)), pose=round(chance(oid, i), 3))
            n += 1
    if floor == "rubber":                                                   # patches of other colours
        for i in range(1 + int(main.area // 60)):
            q = shapely.Point(main.bounds[0] + (main.bounds[2] - main.bounds[0]) * chance(oid, "px", i), main.bounds[1] + (main.bounds[3] - main.bounds[1]) * chance(oid, "py", i))
            spot = q.buffer(0.8 + 1.4 * chance(oid, "pr", i)).intersection(main.buffer(-0.3))
            for p in polygons(spot, 1.0):
                plan.area("sports", "patch", p, design="rubber", osm_id=oid, **tone(("blue", "red", "green", "purple")[int(chance(oid, "pc", i) * 4)], i))
    if chance(oid, "fence") < 0.7:
        fence(plan, clear, "sports", main, oid, "pickets", 0.95, 1.4, 0.1, colour=str(int(chance(oid, "look") * 4)))


def gym(plan, clear, g, oid):
    if g.geom_type == "Point":
        c = shapely.get_coordinates(g)[0]
        g = clear.cut(rect(*c, 90 * chance(oid, "h"), 9.0, 5.0), 0.5)
    for p in sorted(polygons(clear.cut(g, 0.5), 5.0), key=lambda p: -p.area)[:1]:
        plan.area("sports", "ground", p, design="rubber", osm_id=oid, drop="trees,furniture", **tone("green" if chance(oid) < 0.5 else "grey", oid))
        spots = Spots(p.buffer(-0.3) if not p.buffer(-0.3).is_empty and p.buffer(-0.3).geom_type == "Polygon" else p, oid)
        h = frame(p)[3]
        for i in range(max(2, min(8, int(p.area // 9)))):
            design = list(GYM)[int(chance(oid, "g", i) * len(GYM))]
            if at := spots.find(*GYM[design], h, 25, 0.5):
                plan.add("sports", "gym", design, at[0], at[1], heading=at[2], osm_id=oid, grp=oid)


def skatepark(plan, clear, g, oid, heading):
    c, length, width, _ = frame(g)
    spots = Spots(g.buffer(-0.3) if g.buffer(-0.3).geom_type == "Polygon" else g, oid)
    u = unit(heading)
    if length > 14 and width > 6:                                            # a quarter pipe at each end
        for e in (-1, 1):
            q = c + u * e * (length / 2 - 2.0)
            r = rect(*q, heading, 3.0, min(width - 1.4, 9.0))
            if spots.fits(r, 0.1):
                spots.take(r)
                plan.add("sports", "skate", "quarter", *q, heading=(heading if e > 0 else heading + 180) % 360, length=3.0, width=min(width - 1.4, 9.0), height=1.5, osm_id=oid)
    for i in range(max(1, min(6, int(g.area // 90)))):
        design = ("rail", "box", "funbox", "bank")[int(chance(oid, "s", i) * 4)]
        l, w = {"rail": (4.0, 0.4), "box": (3.0, 1.0), "funbox": (6.0, 3.0), "bank": (3.0, 3.0)}[design]
        if at := spots.find(l, w, heading, 30, 2.0):
            plan.add("sports", "skate", design, at[0], at[1], heading=at[2], length=l, width=w, height=0.5 if design != "funbox" else 0.7, osm_id=oid)


# --- golf, camping, bullrings ---------------------------------------------------------------------------------------------
def golf(plan, clear, features):
    greens = []
    for g, oid, kind, _ in features:
        if g.geom_type != "Polygon":
            continue
        g = clear.cut(g, 0.3)
        if kind == "golf_green":
            plan.area("sports", "ground", g, design="grass", colour="green", osm_id=oid, drop="trees,furniture", **dict(zip("rgb", (0.075, 0.20, 0.035))))
            for p in polygons(g, 40.0)[:1]:
                q = p.representative_point()
                greens.append(q)
                plan.add("sports", "golf", "flag", q.x, q.y, heading=360 * chance(oid), osm_id=oid, height=2.2)
        elif kind == "golf_bunker":
            plan.area("sports", "ground", g, design="sand", colour="bunker", osm_id=oid, drop="trees,furniture", **dict(zip("rgb", (0.62, 0.53, 0.38))))
        elif kind == "golf_tee":
            plan.area("sports", "ground", g, design="grass", colour="tee", osm_id=oid, drop="trees,furniture", **dict(zip("rgb", (0.07, 0.17, 0.035))))
            for p in polygons(g, 10.0)[:1]:
                c, _, w, h = frame(p)
                for e in (-1, 1):
                    q = c + unit(h + 90) * e * min(2.5, w * 0.3)
                    plan.add("sports", "golf", "marker", *q, heading=h, osm_id=oid)
        elif kind == "golf_fairway":
            c, _, _, h = frame(g) if g.geom_type == "Polygon" else (0, 0, 0, 0)
            plan.area("sports", "ground", g, design="grass", colour="stripes", heading=h, osm_id=oid, drop="trees,furniture", **dict(zip("rgb", (0.075, 0.165, 0.035))))


def camp(plan, clear, g, oid, tags, pitches, ways):
    """Tents, caravans and vans on the pitches of the map, or along the ways of the camp site"""
    motor = tags.get("tourism") == "caravan_site" and tags.get("tents") != "yes"
    spots = []
    mine = [p for p in pitches if g.intersects(p)]
    for p in mine:
        c, l, w, h = frame(p) if p.geom_type == "Polygon" else (shapely.get_coordinates(p)[0], 8.0, 6.0, 360 * chance(oid, p.x))
        spots.append((c, max(l, 6.0), max(w, 5.0), h))
    if not mine:
        for i, w in enumerate(ways):
            for line in [s for s in shapely.get_parts(w.intersection(g)) if s.geom_type == "LineString" and s.length > 12]:
                n = int(line.length // 9.0)
                for k in range(n):
                    a, b = (shapely.get_coordinates(line.interpolate((k + t) * line.length / n))[0] for t in (0.4, 0.6))
                    d = (b - a) / max(1e-6, np.hypot(*(b - a)))
                    h = math.degrees(math.atan2(d[0], d[1]))
                    for e in (-1, 1):
                        spots.append(((a + b) / 2 + np.array([d[1], -d[0]]) * e * 7.5, 8.0, 7.0, h + 90 * e))
    taken = []
    count = 0
    for i, (c, l, w, h) in enumerate(spots):
        key = f"{c[0]:.1f}|{c[1]:.1f}"
        r = chance(key, "what")
        if chance(key, "empty") < 0.25 or count > 400:
            continue
        design = ("motorhome" if r < 0.6 else "caravan") if motor else "tent" if r < 0.34 else "big_tent" if r < 0.5 else "caravan" if r < 0.8 else "bungalow" if r < 0.88 else "motorhome"
        dl, dw = {"tent": (3.2, 2.4), "big_tent": (5.4, 3.4), "caravan": (6.6, 5.0), "motorhome": (6.8, 2.6), "bungalow": (7.0, 5.0)}[design]
        body = rect(*c, h, dl, dw)
        if not g.contains(body) or not clear.free(body.buffer(0.8)) or any(t.distance(body) < 1.2 for t in taken[-60:]):
            continue
        taken.append(body)
        count += 1
        plan.add("sports", "camp", design, *c, heading=h % 360, length=dl, width=dw, osm_id=oid, pose=round(r, 3), colour=str(int(chance(key, "c") * 6)))
        plan.area("sports", "keep", body.buffer(1.5), drop="trees,furniture")
    return count


def bullring(plan, g, oid, tags):
    c, l, w, _ = frame(shapely.convex_hull(g))
    if min(l, w) < 14:
        return
    d = (l + w) / 2
    stands = g.geom_type == "Polygon" and (tags.get("building") or d > 60)
    if stands:
        inner = max((shapely.Polygon(r) for r in g.interiors), key=lambda p: p.area, default=None)
        arena = math.sqrt(inner.area / math.pi) if inner is not None and inner.area > 200 else min(30.0, max(9.0, d * 0.27))
        plan.add("sports", "bullring", "stands", *c, osm_id=oid, estimated=0, radius=d / 2, length=arena, height=parse_length(tags.get("height")) or min(17.0, 5 + d * 0.11), name=tags.get("name", ""))
        plan.area("sports", "keep", shapely.Point(*c).buffer(d / 2 + 0.5), drop="buildings,trees,furniture")
        r = arena
    else:
        r = d / 2 - 1.6
        plan.add("sports", "bullring", "ring", *c, osm_id=oid, estimated=0, radius=d / 2, length=r, height=1.6, name=tags.get("name", ""))
    plan.area("sports", "ground", shapely.Point(*c).buffer(r + (1.4 if stands else 1.5), quad_segs=24), design="sand", osm_id=oid, drop="trees,furniture", flat=1, colour="arena",
              **dict(zip("rgb", (0.60, 0.42, 0.20))))


# --- building sites ----------------------------------------------------------------------------------------------------------
STOREY = 3.1
DEPOT = {"hut": (6.1, 2.5), "container": (6.1, 2.44), "toilet": (1.2, 1.2), "skip": (3.6, 1.8)}
STACKS = {"bricks": (3.4, 1.4), "pipes": (6.2, 2.2), "rebar": (8.0, 1.6), "timber": (4.2, 1.6), "formwork": (3.0, 1.6), "bags": (2.6, 1.3), "blocks": (3.0, 2.6)}


def crane_at(plan, clear, spots, key, height, reach):
    """A tower crane beside the houses under construction"""
    at = spots.find(6.0, 6.0, None, 60, 0.4)
    if not at:
        return False
    plan.add("sites", "crane", "tower", at[0], at[1], height=round(height, 1), length=round(reach, 1), heading=round(360 * chance(key, "jib"), 1), grp=str(key), colour="")
    return True


def site(plan, clear, g, oid, tags, around, roads, below=()):
    """A building site: hoarding, the houses going up, cranes, huts, heaps and machines. around: the usual height of the houses near;
    below: streets in tunnels (over those no houses are built, and none on the long strips of railway and road works)"""
    ground = clear.cut(g, 0.4)
    parts = [p for p in polygons(ground, 150.0)]
    made = 0
    for k, p in enumerate(sorted(parts, key=lambda p: -p.area)[:4]):
        key = f"{oid}/{k}"
        c, length, width, heading = frame(p)
        if width < 9 or p.area / (length * width) < 0.35 or p.area > 120000:
            continue
        gate = min((q for q in (p.exterior.interpolate(t, normalized=True) for t in np.linspace(0, 1, 40, endpoint=False))),
                   key=lambda q: min((r.distance(q) for r in roads), default=0.0) + 0.5 * chance(key, q.x))
        plan.area("sites", "ground", p, design="earth", osm_id=oid, heading=heading, drop="trees,furniture,crops", **tone("earth", key))
        fence(plan, Clear([]), "sites", p, key, "hoarding", 2.0, 6.0, 0.25, gate_at=gate, colour=str(int(chance(key, "hoard") * 5)))
        inner = max(polygons(p.buffer(-3.0)), key=lambda q: q.area, default=None)
        if inner is None:
            continue
        spots = Spots(inner, key)
        spots.take(gate.buffer(7.0).intersection(p.buffer(1)))
        floors = max(3, min(16, round((around or 15.0) / STOREY) + int(chance(key, "more") * 3) - 1))
        works = length > 4.5 * width or tags.get("construction") in ("railway", "road", "highway", "motorway") or any(t.intersects(p) for t in below)
        # houses: the widest rows that fit, along the long side
        want = 0 if works else max(1, min(6, int(p.area // 1500)))
        tops = []
        for i in range(want):
            share = 0.62 if want == 1 else 0.8
            l = min(48.0, max(12.0, length * share / max(1, round(want / max(1, width // 34)))))
            w = min(17.0, max(9.0, width * 0.5))
            for shrink in (1.0, 0.85, 0.7, 0.55, 0.42):
                a, b = max(9.0, l * shrink), max(8.0, w * (0.5 + 0.5 * shrink))
                at = spots.find(max(a, b), min(a, b), heading, 60, 7.0)
                if at:
                    done = chance(key, "done", i)
                    n = floors if done > 0.35 else max(1, int(floors * (0.15 + done * 2)))
                    plan.area("sites", "frame", rect(*at, max(a, b), min(a, b)), osm_id=oid, heading=at[2], floors=n, planned=floors, height=round(n * STOREY, 1), estimated=1,
                              pose=round(done, 3), drop="buildings", design="scaffold" if n == floors and chance(key, "scaf", i) < 0.6 else "bare")
                    tops.append(floors * STOREY)
                    break
        top = max(tops, default=9.0)
        cranes = 0 if p.area < 700 or not (tops or width > 25) else 1 if p.area < 5000 else 2 if p.area < 14000 else 3
        for i in range(cranes):
            crane_at(plan, clear, spots, f"{key}/{i}", top + 14 + 7 * i + 4 * chance(key, "h", i), min(60.0, max(28.0, 0.6 * math.sqrt(p.area) + 14)))
        furnish(plan, spots, key, p.area, heading)
        made += 1
    return made


def furnish(plan, spots, key, area, heading):
    """Huts, containers, heaps, stacks and machines of a building site"""
    n = 0
    row = min(4, 1 + int(area // 2500))
    if at := spots.find(row * 6.4 + 0.4, 2.7, heading, 60, 1.0, edge=True):
        u = unit(at[2])
        for i in range(row):
            q = np.array(at[:2]) + u * (i - (row - 1) / 2) * 6.35
            for up in range(2 if row > 1 and chance(key, "two") < 0.5 else 1):
                plan.add("sites", "hut", "hut", *q, heading=at[2], length=6.1, width=2.5, height=2.6, pose=up, colour=str(int(chance(key, "hut") * 4)), grp=str(key))
    for what, times in (("container", 1 + int(area // 4000)), ("toilet", 1), ("skip", 1 + int(area // 6000))):
        for i in range(min(3, times)):
            if at := spots.find(*DEPOT[what], heading, 40, 0.8, edge=True):
                plan.add("sites", what, what, at[0], at[1], heading=at[2], length=DEPOT[what][0], width=DEPOT[what][1], colour=str(int(chance(key, what, i) * 6)), grp=str(key))
    for i in range(min(5, 1 + int(area // 2200))):
        size = 4.5 + 6 * chance(key, "heap", i)
        if at := spots.find(size, size * 0.75, None, 40, 1.0):
            plan.add("sites", "heap", "earth" if chance(key, "hk", i) < 0.7 else "sand", at[0], at[1], heading=at[2], length=size, width=size * 0.75, height=size * 0.27, grp=str(key))
    for i in range(min(14, 3 + int(area // 500))):
        what = list(STACKS)[int(chance(key, "st", i) * len(STACKS))]
        if at := spots.find(*STACKS[what], heading, 30, 0.8):
            plan.add("sites", "stack", what, at[0], at[1], heading=at[2], length=STACKS[what][0], width=STACKS[what][1], pose=round(chance(key, "sp", i), 3), grp=str(key))
            n += 1
    for i in range(min(3, 1 + int(area // 3500))):
        what = ("excavator", "dumper", "mixer")[int(chance(key, "m", i) * 3)] if i else "excavator"
        l, w = {"excavator": (7.6, 3.0), "dumper": (4.6, 2.2), "mixer": (8.6, 2.6)}[what]
        if at := spots.find(l, w, None, 40, 1.0):
            plan.add("sites", "machine", what, at[0], at[1], heading=at[2], length=l, width=w, pose=round(chance(key, "mp", i), 3), grp=str(key))
    return n


# --- the ground -------------------------------------------------------------------------------------------------------------
def levels(areas, orth, transform, near=2.5, apart=0.7):
    """(polygon, height) of what is level: courts side by side share one height when theirs are nearly the same. Sets `level` of the areas."""
    flat = [(p, m) for p, m in areas if m.get("flat")]
    if not flat:
        return []
    heights = []
    for p, m in flat:
        w = rasterio.features.geometry_window(_Raster(orth, transform), [p.buffer(transform.a)])
        tr = rasterio.windows.transform(w, transform)
        part = orth[w.toslices()]
        inside = rasterio.features.geometry_mask([p], part.shape, tr, all_touched=True, invert=True)
        v = part[inside & np.isfinite(part)]
        heights.append(float(np.median(v)) if v.size else np.nan)
    tree = shapely.STRtree([p for p, _ in flat])
    group = [-1] * len(flat)
    out = []
    for i in range(len(flat)):
        if group[i] >= 0 or not np.isfinite(heights[i]):
            continue
        group[i] = i
        stack, members = [i], []
        while stack:
            a = stack.pop()
            members.append(a)
            for b in tree.query(flat[a][0].buffer(near), predicate="intersects"):
                if group[b] < 0 and np.isfinite(heights[b]) and (abs(heights[b] - heights[i]) < apart or flat[a][0].buffer(-0.3).intersects(flat[b][0])):
                    group[b] = i
                    stack.append(b)
        size = np.array([flat[a][0].area for a in members])
        z = float((np.array([heights[a] for a in members]) * size).sum() / size.sum())
        for a in members:
            flat[a][1]["level"] = z
        out.append((shapely.union_all([flat[a][0] for a in members]), z))
    return out


class _Raster:
    """What rasterio's geometry_window asks of a data set"""

    def __init__(self, a, transform):
        self.transform, self.height, self.width = transform, a.shape[0], a.shape[1]
        self.shape = a.shape


def _photo(ws):
    p = ws.norm("ortho.tif")
    if not p.exists():
        return lambda g: None
    ds = rasterio.open(p)

    def colour(g):
        inner = g.buffer(-min(2.0, 0.15 * math.sqrt(g.area)))
        if inner.is_empty:
            return None
        try:
            w = rasterio.features.geometry_window(ds, [inner])
        except rasterio.errors.WindowError:
            return None
        a = ds.read([1, 2, 3], window=w)
        m = rasterio.features.geometry_mask([inner], a.shape[1:], ds.window_transform(w), invert=True) & (a.sum(axis=0) > 0)
        if m.sum() < 12:
            return None
        return np.median(a[:, m], axis=1)
    return colour


def make(features, clear, fences, colour, around=lambda g: 15.0, roads=(), ways=(), below=(), trees=None, log=lambda s: None) -> Plan:
    """The plan. features: (geometry, osm id, kind, tags), polygons already single"""
    plan = Plan(trees=trees or Clear([]))
    count = {}
    note = lambda k, n=1: count.__setitem__(k, count.get(k, 0) + n)
    stadiums = [g for g, _, k, _ in features if k == "stadium" and g.geom_type == "Polygon"]
    sites = [g for g, _, k, _ in features if k == "site" and g.geom_type == "Polygon"]
    tracks = [(g if g.geom_type == "Polygon" else None) for g, _, k, _ in features if k == "track"]
    items = [(shapely.get_coordinates(g)[0], t.get("playground", "")) for g, _, k, t in features if k == "play_item" and g.geom_type == "Point"]
    done = []                                               # pitches drawn: the same one is often on the map twice
    first = lambda f: (f[2] != "pitch", -f[0].area)
    for g, oid, kind, tags in sorted(features, key=first):
        if kind == "pitch" and g.geom_type == "Polygon":
            if g.area < 8 or clear.covered(g) > 0.3 or any(d.intersection(g).area > 0.35 * min(g.area, d.area) for d in done if d.intersects(g)):
                continue
            keep = [s for s in clear.near(g)]
            clean = max(polygons(clear.cut(g, 0.25)), key=lambda p: p.area) if keep else g
            if clean.area > 0.92 * g.area:
                clean = g if not keep else clean
            design = pitch(plan, clear, fences, clean if clean.area < 0.92 * g.area else g if not keep else clean, oid, tags, colour(g), any(s.contains(g) for s in stadiums))
            if design:
                done.append(g)
                note(design)
        elif kind == "track":
            sport = tags.get("sport", "running")
            if any(s in sport for s in ("running", "athletics")) or not tags.get("sport"):
                if g.geom_type == "Polygon" and (clear.covered(g) > 0.3 or g.area < 60):
                    continue
                if g.geom_type == "LineString" and not g.is_closed and g.length < 40:
                    continue
                track(plan, g, oid, tags)
                note("track")
        elif kind == "playground":
            if g.geom_type == "Point":
                g = rect(*shapely.get_coordinates(g)[0], 90 * chance(oid, "h"), 12.0, 9.0)
            if g.geom_type == "Polygon" and g.area > 15 and not any(d.intersection(g).area > 0.3 * g.area for d in done if d.intersects(g)):
                playground(plan, clear, shapely.make_valid(g.difference(shapely.union_all([d for d in done if d.intersects(g)]))) if any(d.intersects(g) for d in done) else g, oid, tags, items)
                note("playground")
        elif kind == "gym" and g.geom_type != "LineString":
            gym(plan, clear, g, oid)
            note("gym")
        elif kind == "camp" and g.geom_type == "Polygon":
            note("tents and caravans", camp(plan, clear, g, oid, tags, [p for p, _, k, _ in features if k == "camp_pitch" and p.geom_type != "LineString"], ways) or 0)
        elif kind == "bullring" and g.geom_type == "Polygon":
            if not any(k == "bullring" and o is not g and o.geom_type == "Polygon" and o.area > g.area and o.intersects(g) for o, _, k, _ in features):
                bullring(plan, g, oid, tags)
                note("bullring")
        elif kind == "site" and g.geom_type == "Polygon":
            if clear.covered(g) < 0.25 and not any(s is not g and s.area > g.area and s.contains(g) for s in sites):
                note("building site", site(plan, clear, g, oid, tags, around(g), roads, below))
        elif kind == "frame" and g.geom_type == "Polygon" and 40 < g.area < 20000:
            c, l, w, h = frame(g)
            n = int(parse_length(tags.get("building:levels")) or max(2, round((around(g) or 12) / STOREY)))
            r = chance(oid, "done")
            up = n if r > 0.4 else max(1, int(n * (0.2 + 2 * r)))
            plan.area("sites", "frame", g, osm_id=oid, heading=h, floors=up, planned=n, height=round(up * STOREY, 1), pose=round(r, 3), drop="buildings,trees,furniture",
                      design="scaffold" if up == n and chance(oid, "scaf") < 0.6 else "bare")
            ring = shapely.make_valid(clear.cut(g.buffer(9.0).difference(g.buffer(2.5)), 0.5))
            room = max(polygons(ring), key=lambda p: p.area, default=None)
            if room is not None and n >= 3:
                crane_at(plan, clear, Spots(room, oid), oid, n * STOREY + 16, max(28.0, 0.6 * l + 10))
            note("half-built house")
    golf(plan, clear, [f for f in features if f[2].startswith("golf_")])
    log(f"  grounds: {count}")
    plan.count = count
    return plan


def run(ws, log) -> dict:
    db = ws.db_path
    drop(db, LAYERS)
    marks = [(shapely.make_valid(g), r["drop"] or "") for g, r in _rows(db, "landmarks", ["drop"])]
    built = shapely.union_all([g for g, d in marks if "buildings" in d]) if marks else shapely.Polygon()
    features = []
    for t in ("areas", "lines", "points"):
        for g, r in _rows(db, f"osm_grounds_{t}", ["osm_id", "kind", "tags"]):
            if t == "lines" and g.is_closed and r["kind"] != "track":
                g = shapely.make_valid(shapely.Polygon(g.coords))
            elif t == "lines" and g.is_closed:
                g = shapely.LineString(g.coords)
            for p in polygons(g) if t == "areas" or g.geom_type in ("Polygon", "MultiPolygon", "GeometryCollection") else [g]:
                if not built.is_empty and built.intersects(shapely.centroid(p)):
                    continue                                              # a landmark brings its own
                features.append((p, r["osm_id"], r["kind"], json.loads(r["tags"] or "{}")))
    if not features:
        return {"objects": 0}
    going_up = {r for _, r, k, _ in features if k in ("frame", "bullring")}
    houses, tall = [], []
    for g, r in _rows(db, "osm_buildings", ["osm_id", "height"]):
        if r["osm_id"] not in going_up:
            houses.append(shapely.make_valid(g))
            tall.append(r["height"] if r["height"] == r["height"] else 0.0)
    lines = [(g, r["width"] if r["width"] == r["width"] else 6.0) for g, r in _rows(db, "osm_roads", ["width", "tunnel"]) if not r["tunnel"]]
    solid = houses + [g.buffer(w / 2 + 0.4, cap_style="flat") for g, w in lines]
    solid += [g.buffer(2.6) for g, r in _rows(db, "osm_railways", ["tunnel"]) if not r["tunnel"]]
    solid += [shapely.make_valid(g) for n in ("osm_pools", "osm_greenhouses", "osm_energy") for g, _ in _rows(db, n, ["osm_id"])]
    solid += [shapely.make_valid(g) for g, r in _rows(db, "osm_land", ["grp"]) if r["grp"] == "water"]
    solid += [g.buffer(1.5) for n in ("osm_power_supports", "osm_masts") for g, _ in _rows(db, n, ["osm_id"])]
    tunnels = [g for g, r in _rows(db, "osm_roads", ["tunnel"]) if r["tunnel"]]
    trees = Clear([g.buffer(1.2) for g, _ in _rows(db, "osm_trees", ["osm_id"])])
    bars = Clear([g for g, _ in _rows(db, "osm_barriers", ["osm_id"])])
    paths = [g for g, _ in _rows(db, "osm_paths", ["highway"])] + [g for g, _ in lines]
    tree = shapely.STRtree(houses)

    def around(g):
        near = [tall[i] for i in tree.query(g.buffer(120), predicate="intersects") if tall[i] > 5]
        return float(np.percentile(near, 65)) if near else 0.0
    plan = make(features, Clear(solid), bars, _photo(ws), around, [g for g, _ in lines], paths, tunnels, trees, log)

    orth_path, ell_path = ws.norm("dem_orthometric.tif"), ws.norm("dem_ellipsoidal.tif")
    with rasterio.open(orth_path) as src:
        orth, transform, crs = src.read(1).astype(float), src.transform, src.crs
    with rasterio.open(ell_path) as src:
        ell = src.read(1).astype(float)
    nodata = (orth == NODATA) | (ell == NODATA)
    orth[nodata] = np.nan
    und = np.where(nodata, np.nan, ell - orth)
    middle = float(np.nanmedian(und))
    flat = levels(plan.areas, orth, transform)
    moved = [flatten(orth, transform, g.buffer(transform.a * 0.75), z, 6.0)[1] for g, z in flat]
    if flat:
        write_array_cog(np.where(nodata, NODATA, orth).astype("float32"), orth_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")
        write_array_cog(np.where(nodata, NODATA, orth + und).astype("float32"), ell_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")
        log(f"  {len(flat)} level grounds, the ground moved by up to {max(moved):.1f} m (median {np.median(moved):.2f} m)")

    def undulation(p):
        q = shapely.centroid(p)
        c, r = int((q.x - transform.c) / transform.a), int((transform.f - q.y) / transform.a)
        v = und[r, c] if 0 <= r < und.shape[0] and 0 <= c < und.shape[1] else np.nan
        return float(v) if np.isfinite(v) else middle
    for p, m in plan.areas:
        if "level" in m:
            m["level"] += undulation(p)
    save(db, plan, ws.crs)
    return {"objects": len(plan.objects), "areas": len(plan.areas), "estimated": sum(o.get("estimated", 0) for o in plan.objects), "kinds": plan.count,
            "outputs": [f"{ws.rel(db)}#{n}" for n in LAYERS] + (["norm/dem_orthometric.tif", "norm/dem_ellipsoidal.tif"] if flat else [])}


TEXT = ("layer", "osm_id", "kind", "design", "name", "content", "colour", "grp", "drop")


def save(db, plan, crs) -> None:
    def table(rows, keys):
        out = {}
        for k in keys:
            if k in TEXT:
                out[k] = np.array([str(r.get(k) or "") for r in rows], dtype=object)
            elif k in ("estimated", "flat"):
                out[k] = np.array([int(r.get(k) or 0) for r in rows], dtype=np.int32)
            else:
                out[k] = np.array([float(r.get(k, np.nan)) for r in rows], dtype=float)
        return out
    write_layer(db, "grounds_objects", [shapely.to_wkb(shapely.Point(o["x"], o["y"])) for o in plan.objects],
                table(plan.objects, ("layer", "osm_id", "kind", "design", "name", "content", "colour", "grp", "radius", "length", "width", "height", "heading", "pose", "flat", "estimated")),
                "Point", crs)
    write_layer(db, "grounds_lines", [shapely.to_wkb(shapely.LineString(p)) for p, _ in plan.lines],
                table([m for _, m in plan.lines], ("layer", "osm_id", "kind", "colour", "grp", "width", "height", "flat", "estimated")), "LineString", crs)
    write_layer(db, "grounds_areas", [shapely.to_wkb(g) for g, _ in plan.areas],
                table([m for _, m in plan.areas], ("layer", "osm_id", "kind", "design", "colour", "drop", "r", "g", "b", "heading", "level", "floors", "planned", "height", "pose", "flat", "estimated")),
                "MultiPolygon", crs)
