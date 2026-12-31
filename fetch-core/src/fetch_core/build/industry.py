"""Ports and industry: what stands where, for the tiler's industry layer.

Reads the tanks, silos, cranes, conveyors and pipelines of the map (osm_industry_*), decides what each one looks like, and adds
what goes with them and the map leaves out (rows with estimated = 1): the cranes and stacks of a container terminal, dykes around
tanks, walkways from tank to tank, conveyors over a row of silos, the process units of a refinery (refinery.py). Ships: ships.py. Nothing it adds stands on a street, a railway, a building
or on something else it added.

  industry_objects   points: tanks, silos, cranes, container blocks, light masts; sizes in metres, heading in degrees (clockwise
                     from north) of the object's own long side, or the way a crane's jib points
  industry_lines     dykes, walkways, conveyors, pipes, crane rails
  industry_areas     paved yards, and the ground that `drop` says the other layers leave empty (as in the landmarks table)"""
from __future__ import annotations

import json
import math
import zlib
from dataclasses import dataclass, field

import numpy as np
import rasterio
import shapely

from ..classes import parse_length
from .osm import write_layer
from .roadnet import _rows, drop

LAYERS = ("industry_objects", "industry_lines", "industry_areas", "ships")

# container stacks: a bay is one 40 ft container, a block 6 rows and the lane for lorries under the yard crane
BAY, ROW, ROWS, PITCH, CROSS_LANE = 12.65, 2.79, 6, 27.0, 18.0
# ship-to-shore cranes: first rail behind the quay's edge, distance of the rails, ground kept free behind the edge
RAIL, GAUGE, APRON = 3.5, 30.5, 62.0
CRANE_STEP = 34.0


@dataclass
class Plan:
    objects: list = field(default_factory=list)     # dicts with x, y, kind, design ...
    lines: list = field(default_factory=list)       # (points, dict)
    areas: list = field(default_factory=list)       # (polygon, dict)

    def add(self, kind, design, x, y, **more):
        self.objects.append({"kind": kind, "design": design, "x": float(x), "y": float(y), **more})
        return self.objects[-1]


def chance(*key) -> float:
    """0..1, always the same for the same key"""
    return (zlib.crc32("|".join(map(str, key)).encode()) % 100003) / 100003


def heading_of(dx, dy) -> float:
    return math.degrees(math.atan2(dx, dy)) % 360


def unit(heading) -> np.ndarray:
    a = math.radians(heading)
    return np.array([math.sin(a), math.cos(a)])


def frame(g):
    """(centre, length, width, heading of the long side) of the smallest rectangle around a polygon"""
    r = shapely.get_coordinates(shapely.minimum_rotated_rectangle(g))
    if len(r) < 5:
        return shapely.get_coordinates(shapely.centroid(g))[0], 0.0, 0.0, 0.0
    a, b = r[1] - r[0], r[2] - r[1]
    if np.hypot(*a) < np.hypot(*b):
        a, b = b, a
    return r[:4].mean(axis=0), float(np.hypot(*a)), float(np.hypot(*b)), heading_of(*a)


def is_round(g) -> bool:
    _, l, w, _ = frame(g)
    return w > 0 and l / w < 1.25 and 4 * math.pi * g.area / g.length ** 2 > 0.86


def rect(x, y, heading, length, width) -> shapely.Polygon:
    u = unit(heading) * length / 2
    v = np.array([u[1], -u[0]]) * (width / length)
    c = np.array([x, y])
    return shapely.Polygon([c - u - v, c + u - v, c + u + v, c - u + v])


# --- tanks and silos ---------------------------------------------------------------------------------------------------
WATERY = ("water", "drinking_water", "sewage", "wastewater", "slurry", "manure", "rainwater", "fire_water")
OPEN = ("sewage", "wastewater", "slurry", "manure")
FINE = ("wine", "milk", "beer", "olive_oil", "must", "juice")
GASES = ("gas", "lpg", "butane", "propane", "natural_gas", "ammonia", "butano", "propano")


def tank_design(kind: str, tags: dict, d: float, industrial: bool, key="") -> tuple[str, float]:
    """(design, height in metres) of a round tank of diameter d"""
    content = (tags.get("content") or tags.get("substance") or tags.get("contents") or "").lower().split(";")[0].replace("private", "")
    r = chance(key, round(d))
    if kind == "gasometer" and d >= 26 and content != "biogas":
        design, h = "gas_holder", 0.75 * d
    elif content == "biogas" or (kind == "gasometer" and not industrial and d >= 8):
        design, h = "membrane", 0.62 * d
    elif kind == "gasometer" or (content in GASES and 7 <= d < 27):
        design, h = "sphere", d + 2.6
    elif content == "lng" and d >= 30:
        design, h = "lng", 0.55 * d
    elif content in FINE:
        design, h = "stainless", min(max(1.7 * d, 2.5), 12.0)
    elif content in OPEN:
        design, h = "open", min(max(0.25 * d, 2.5), 6.0)
    elif content in WATERY or not industrial:
        design, h = "concrete", min(max(0.3 * d, 2.2), 6.5)
    elif d >= 34:
        design, h = "floating_roof", 14.6 + 3.0 * r
    else:
        design, h = ("steel_dome" if r < 0.45 else "steel_cone"), min(max(1.25 * d, 3.0), 11.0 + 5.0 * r)
    return design, tagged_height(tags, h, 1.0, 80.0)


def tagged_height(tags, default, low, high) -> float:
    h = parse_length(tags.get("height"))
    if h is None and (n := parse_length(tags.get("building:levels"))):
        h = 3.0 * n if n > 1 else None
    return float(h) if h and low <= h <= high else round(default, 2)


def no_overlap(items: list) -> list:
    """Circles as they are mapped can cut each other: one that lies in another goes, the others shrink until they just touch."""
    items = sorted(items, key=lambda o: -o["radius"])
    pts = shapely.points([(o["x"], o["y"]) for o in items]) if items else []
    tree = shapely.STRtree(pts)
    gone = set()
    for i, o in enumerate(items):
        if i in gone:
            continue
        for j in tree.query(shapely.buffer(pts[i], 2 * o["radius"] + 0.1)):
            if j <= i or j in gone:
                continue
            p = items[j]
            dist = math.hypot(o["x"] - p["x"], o["y"] - p["y"])
            if dist < 0.7 * o["radius"]:
                gone.add(int(j))
            elif dist < o["radius"] + p["radius"]:
                k = dist / (o["radius"] + p["radius"]) * 0.997
                o["radius"], p["radius"] = o["radius"] * k, p["radius"] * k
    return [o for i, o in enumerate(items) if i not in gone]


def groups(items: list, gap) -> list[list]:
    """round things whose edges are at most gap apart, together"""
    if not items:
        return []
    disks = [shapely.Point(o["x"], o["y"]).buffer(o["radius"] + gap / 2) for o in items]
    parent = list(range(len(items)))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    for i, j in zip(*shapely.STRtree(disks).query(disks, predicate="intersects")):
        parent[root(int(i))] = root(int(j))
    out = {}
    for i, o in enumerate(items):
        out.setdefault(root(i), []).append(o)
    return list(out.values())


def rows_of(group: list) -> tuple[float, list[list]]:
    """(heading, rows): the lines the silos of a group stand in, each sorted along its line"""
    p = np.array([(o["x"], o["y"]) for o in group])
    c, _, _, head = frame(shapely.MultiPoint(p).convex_hull) if len(p) > 2 else (None, 0, 0, 0.0)
    if len(p) == 2 or shapely.MultiPoint(p).convex_hull.geom_type == "LineString":
        k = np.argmax(np.hypot(*(p - p[0]).T))
        head = heading_of(*(p[k] - p[0]))
    u = unit(head)
    s, t = p @ u, p @ np.array([u[1], -u[0]])
    size = np.median([o["radius"] for o in group])
    rows, last = [], None
    for i in np.argsort(t):
        if last is None or t[i] - last > 0.8 * size:
            rows.append([])
        rows[-1].append(int(i))
        last = t[i]
    return head, [[group[i] for i in sorted(r, key=lambda i: s[i])] for r in rows]


def silos(plan: Plan, items: list):
    """The kind of each silo follows from its size and its neighbours: a battery of touching cells is concrete, others are steel."""
    for g in groups(items, 3.0):
        d = 2 * float(np.median([o["radius"] for o in g]))
        key = f"{g[0]['x']:.0f},{g[0]['y']:.0f}"
        touching = max(len(x) for x in groups(g, 0.6))
        concrete = any(o["tags"].get("building:material", o["tags"].get("material", "")) == "concrete" for o in g) or (touching >= 6 and 4.5 <= d <= 14)
        height = (24 + 12 * chance(key)) if concrete else 9.5 + 2.2 * chance(key) if d < 5 else min(max(0.95 * d, 9.0), 24.0)
        for o in g:
            small = 2 * o["radius"] < 5.0
            o["design"] = "concrete_silo" if concrete else "hopper_silo" if small else "steel_silo"
            o["height"] = tagged_height(o["tags"], height if concrete or not small else min(height, 5.5 * o["radius"] + 2.0), 2.0, 90.0)
            o["grp"] = f"silos_{key}"
        big = [o for o in g if o["radius"] >= 2.5]
        if len(big) < 2:
            continue
        head, rows = rows_of(big)
        u = unit(head)
        if concrete:                      # one gallery over the whole battery, with the tower of the elevators at its middle
            p = np.array([(o["x"], o["y"]) for o in big])
            v = np.array([u[1], -u[0]])
            s, t = p @ u, p @ v
            mid, w = (t.min() + t.max()) / 2, min(max(t.max() - t.min(), 4.0), 9.0)
            top = max(o["height"] for o in big)
            ends = [u * x + v * mid for x in (s.min(), s.max())]
            plan.lines.append((ends, {"kind": "silo_house", "width": w, "height": top, "grp": g[0]["grp"], "estimated": 1}))
            continue
        for r in rows:
            r = [o for o in r if o["design"] == "steel_silo"]
            if len(r) < 2:
                continue
            ends = [np.array([r[0]["x"], r[0]["y"]]), np.array([r[-1]["x"], r[-1]["y"]])]
            top = max(o["height"] + 0.36 * o["radius"] for o in r)
            line = {"kind": "gallery", "width": 1.6, "height": top + 1.2, "grp": g[0]["grp"], "estimated": 1}
            # a bucket elevator beside the first silo where there is room for it, at either end
            for end, o, way in ((1, r[-1], 1), (0, r[0], -1)):
                e = ends[end] + way * u * (o["radius"] + 2.6)
                if all(math.hypot(e[0] - q["x"], e[1] - q["y"]) > q["radius"] + 1.8 for q in items):
                    ends[end] = e
                    plan.add("elevator", "bucket", *e, height=top + 4.0, heading=head, grp=g[0]["grp"], estimated=1)
                    break
            plan.lines.append((ends, line))


def round_things(plan: Plan, features: list, industrial):
    """The tanks, silos and cooling towers of the map: features are (geometry, osm_id, kind, tags)"""
    tanks, sil, seen = [], [], set()
    for g, oid, kind, tags in features:
        if oid in seen or kind not in ("storage_tank", "silo", "gasometer", "cooling_tower"):
            continue
        seen.add(oid)
        item = {"osm_id": oid, "tags": tags, "name": tags.get("name", ""), "content": tags.get("content") or tags.get("substance") or "",
                "colour": tags.get("building:colour") or tags.get("colour") or ""}
        if g.geom_type == "Point":
            d = parse_length(tags.get("diameter")) or (3.4 if kind == "silo" else 5.0)
            item.update(x=g.x, y=g.y, radius=min(max(d, 1.0), 90.0) / 2)
        else:
            g = max(shapely.get_parts(g), key=lambda p: p.area)
            c, l, w, head = frame(g)
            if not is_round(g):
                # a long one on its side; other outlines stay the buildings they are
                if kind != "silo" and kind != "cooling_tower" and w > 1.0 and 1.8 <= l / w <= 14 and w <= 7 and g.area > 0.8 * l * w and not tags.get("content") in WATERY:
                    plan.add("storage_tank", "bullet", *c, grp=f"tank_{oid}", radius=w / 2, length=l, height=w + 1.2, heading=head, **{k: v for k, v in item.items() if k != "tags"})
                continue
            c = shapely.get_coordinates(shapely.centroid(g))[0]
            item.update(x=float(c[0]), y=float(c[1]), radius=math.sqrt(g.area / math.pi))
        if item["radius"] < 0.6:
            continue
        item["kind"] = kind
        (sil if kind == "silo" else tanks).append(item)
    everything = no_overlap(tanks + sil)
    tanks = [o for o in everything if o["kind"] != "silo"]
    sil = [o for o in everything if o["kind"] == "silo"]
    for g in groups(tanks, 14.0):
        key = f"{g[0]['x']:.0f},{g[0]['y']:.0f}"
        for o in g:
            d = 2 * o["radius"]
            if o["kind"] == "cooling_tower":
                o["design"], o["height"] = ("hyperboloid", tagged_height(o["tags"], 1.35 * d, 5, 220)) if d > 25 else ("fan", tagged_height(o["tags"], 0.8 * d, 3, 60))
            else:
                o["design"], o["height"] = tank_design(o["kind"], o["tags"], d, industrial(o["x"], o["y"]), key)
            o["grp"] = f"tanks_{key}"
    silos(plan, sil)
    for o in tanks + sil:
        plan.objects.append({k: v for k, v in o.items() if k != "tags"})


STEEL = ("steel_dome", "steel_cone", "floating_roof")


def tank_farms(plan: Plan, obstacles):
    """Dykes around the tanks that hold something that burns, and walkways from roof to roof where they stand close together"""
    tanks = [o for o in plan.objects if o["design"] in STEEL and o["radius"] >= 2.5]
    others = [shapely.Point(o["x"], o["y"]).buffer(o.get("radius", 2.0) + 1.0) for o in plan.objects if o not in tanks and o["kind"] != "container_block"]
    keep_out = shapely.union_all([obstacles, *others])
    room, land = [], keep_out
    for g in groups(tanks, 8.0):          # straight walls around a block of tanks where nothing is in their way, else walls that follow the tanks
        disks = shapely.union_all([shapely.Point(o["x"], o["y"]).buffer(o["radius"]) for o in g])
        box = shapely.minimum_rotated_rectangle(disks).buffer(5.0, join_style="mitre")
        if box.intersection(keep_out).area > 0.02 * box.area:
            box = disks.buffer(12.0).buffer(-6.0, join_style="mitre").simplify(1.5)
        room.append(box)
    room = shapely.union_all(room)
    for _ in range(3):
        free = room.difference(land).buffer(-1.2, join_style="mitre").buffer(1.2, join_style="mitre").simplify(0.5)
        parts = [p for p in shapely.get_parts(free) if p.geom_type == "Polygon"]
        shapely.prepare(parts)
        disk = [(o, shapely.Point(o["x"], o["y"]).buffer(o["radius"] + 1.3)) for o in tanks]
        cut = [d for o, d in disk if not any(p.contains(d) for p in parts)]
        if not cut:
            break
        land = shapely.union_all([land, *cut])       # a tank the walls would run into stays outside all of them
    for p in parts:
        held = [o for o, d in disk if p.contains(d)]
        if not held:
            continue
        h = 1.3 + 0.7 * chance(held[0]["grp"], len(held))
        ring = shapely.Polygon(p.exterior)
        plan.lines.append((shapely.get_coordinates(ring.exterior), {"kind": "dyke", "height": round(h, 2), "width": 0.3, "grp": held[0]["grp"], "estimated": 1}))
        plan.areas.append((ring, {"kind": "tank_yard", "drop": "trees,furniture", "grp": held[0]["grp"], "estimated": 1}))
    for g in groups(tanks, 14.0):
        for i, a in enumerate(g):
            near = sorted((math.hypot(a["x"] - b["x"], a["y"] - b["y"]) - a["radius"] - b["radius"], j) for j, b in enumerate(g) if j != i)
            for gap, j in near[:1]:
                b = g[j]
                if j < i and near and sorted((math.hypot(b["x"] - c["x"], b["y"] - c["y"]) - b["radius"] - c["radius"], k) for k, c in enumerate(g) if k != j)[0][1] == i:
                    continue        # (the other one has made it)
                if 0.8 <= gap <= 6.0 and abs(a["height"] - b["height"]) < 0.4 and "floating_roof" not in (a["design"], b["design"]):
                    p, q = np.array([a["x"], a["y"]]), np.array([b["x"], b["y"]])
                    u = (q - p) / np.hypot(*(q - p))
                    plan.lines.append(([p + u * a["radius"], q - u * b["radius"]],
                                       {"kind": "walkway", "width": 0.8, "height": min(a["height"], b["height"]), "grp": a["grp"], "estimated": 1}))


# --- quays and container terminals -----------------------------------------------------------------------------------------
def is_container_yard(tags: dict) -> bool:
    return "container" in (tags.get("port:category"), tags.get("depot"), tags.get("cargo"), tags.get("industrial")) or \
        "container_terminal" in (tags.get("man_made"), tags.get("industrial"), tags.get("landuse")) or tags.get("cargo") == "containers"


def straight(line: np.ndarray, shortest: float, bend=4.0) -> list[np.ndarray]:
    """The long straight stretches of a line: [2 x 2 points]"""
    p = shapely.get_coordinates(shapely.LineString(line).simplify(3.0))
    out, start = [], 0
    for i in range(1, len(p)):
        if i + 1 < len(p):
            a, b = p[i] - p[start], p[i + 1] - p[i]
            turn = abs((heading_of(*b) - heading_of(*a) + 180) % 360 - 180)
            if turn < bend:
                continue
        if np.hypot(*(p[i] - p[start])) >= shortest:
            out.append(np.array([p[start], p[i]]))
        start = i
    return out


def berths(near, water, quays: list, shortest=150.0) -> list[tuple]:
    """Straight quays within the polygon `near`, longest first: (start, unit vector along, unit vector to the water, length)"""
    out = []
    for g in [*(q for q in quays if q.intersects(near)), water.boundary]:      # the mapped quay before the edge of the water beside it
        cut = g.intersection(near)
        for part in shapely.get_parts(shapely.line_merge(cut) if cut.geom_type == "MultiLineString" else cut):
            if part.geom_type != "LineString":
                continue
            for a, b in straight(shapely.get_coordinates(part), shortest):
                length = float(np.hypot(*(b - a)))
                u = (b - a) / length
                n = np.array([u[1], -u[0]])
                wet = [water.intersection(shapely.Polygon([a + s * n * 8, b + s * n * 8, b + s * n * 45, a + s * n * 45])).area / (37 * length) for s in (1, -1)]
                side = 1 if wet[0] > wet[1] else -1
                known = any(abs(o @ (n * side)) > 0.9 and shapely.LineString([p, p + w * m]).distance(shapely.Point((a + b) / 2)) < 30 for p, w, o, m in out)
                if max(wet) > 0.9 and min(wet) < 0.3 and not known:
                    out.append((a, u, n * side, length))
    return sorted(out, key=lambda b: -b[3])


def _runs(flags, shortest: int) -> list[tuple]:
    """[(start, end)] of the runs of true values"""
    out, start = [], None
    for i, f in enumerate([*flags, False]):
        if f and start is None:
            start = i
        elif not f and start is not None:
            if i - start >= shortest:
                out.append((start, i))
            start = None
    return out


def quay_cranes(plan: Plan, yard, near_quays: list, obstacles, roads, name: str, mapped: list, rails=()) -> list:
    """Ship-to-shore cranes on the quays with a free apron: streets may run along it, between the legs of the cranes, never under
    their wheels. Rails along the quay that the map has are the cranes' own. Returns the aprons."""
    aprons, room = [], yard.buffer(12)
    taken = shapely.Polygon()
    for a, u, out, length in near_quays:
        at = lambda d, half, s0, s1: shapely.Polygon([a + u * s0 - out * (d - half), a + u * s1 - out * (d - half), a + u * s1 - out * (d + half), a + u * s0 - out * (d + half)])
        own, others = [], []
        for r in rails:
            p = shapely.get_coordinates(r)
            way = p[-1] - p[0]
            d = -((p - a) @ out).mean()
            (own if 1 < d < 50 and r.length > 0.4 * length and abs(way @ out) < 0.06 * np.hypot(*way) else others).append((r, d))
        offsets = sorted(d for _, d in own)
        own_rails = len(offsets) == 2 and 12 <= offsets[1] - offsets[0] <= 40
        crossing = shapely.union_all([r.buffer(3.0) for r, _ in others]) if others else shapely.Polygon()
        blocked = shapely.union_all([obstacles.intersection(at(24, 24, -9, length + 9)), crossing.intersection(at(24, 24, -9, length + 9))])
        n = int((length - 8) // CRANE_STEP)
        # the places along the quay where a crane has room, and runs of three or more of them
        free = [room.intersection(p := at(24, 23, 4 + i * CRANE_STEP, 4 + (i + 1) * CRANE_STEP)).area > 0.85 * p.area and blocked.intersection(p).area < 0.03 * p.area
                and not taken.intersects(p) for i in range(n)]
        for start, end in _runs(free, 3):
            s0, s1 = 4 + start * CRANE_STEP, 4 + end * CRANE_STEP
            apron = at(APRON / 2 - 2.5, APRON / 2 + 2.5, s0 - 4, s1 + 4)
            aprons.append(apron)
            taken = taken.union(apron)
            first, gauge = min(((f, w) for w in (GAUGE, 27.0, 34.0, 24.0, 21.0, 18.0) for f in (RAIL, 5.0, 6.5, 8.0)),
                               key=lambda r: sum(roads.intersection(at(d, 1.4, s0, s1)).area for d in (r[0], r[0] + r[1])))
            if own_rails:
                first, gauge = offsets[0], offsets[1] - offsets[0]
            for d in (first, first + gauge) if not own_rails else ():
                plan.lines.append(([a + u * s0 - out * d, a + u * s1 - out * d], {"kind": "crane_rail", "width": 0.6, "height": 0.0, "grp": name, "estimated": 1}))
            if any(apron.buffer(30).contains(shapely.Point(p)) for p in mapped):
                continue
            for i in range(start, end):
                # in groups, the way ships are worked: two or three beside each other, then room
                key = (name, round(length), i // 4)
                if i % 4 == 3 or chance("ship", *key) > 0.85:
                    continue
                c = a + u * (4 + (i + 0.5) * CRANE_STEP) - out * first
                if blocked.intersects(rect(*(c - out * (gauge / 2 + 4)), heading_of(*out), gauge + 22, 28)) or \
                        any(roads.intersects(rect(*(c - out * d), heading_of(*u), 28, 2.6)) for d in (0, gauge)):
                    continue
                plan.add("crane", "ship_to_shore", *c, heading=heading_of(*out), length=gauge, width=18.0, height=42.0,
                         pose=80.0 if chance("boom", *key) < 0.45 else 0.0, grp=name, estimated=1)
    return aprons


def stacks_along(photo, region, u) -> bool | None:
    """Do the containers in the aerial photo lie along u (True) or across it? None: cannot tell. A container is five times as long as
    wide, so brightness changes more often across the containers than along them."""
    if photo is None or region.is_empty:
        return None
    c = shapely.get_coordinates(shapely.point_on_surface(max(shapely.get_parts(region), key=lambda p: p.area)))[0]
    s, t = np.meshgrid(np.arange(-180, 180, 0.5), np.arange(-180, 180, 0.5), indexing="ij")
    v = np.array([u[1], -u[0]])
    x, y = c[0] + s * u[0] + t * v[0], c[1] + s * u[1] + t * v[1]
    shapely.prepare(region)
    grey = photo(x, y)
    ok = shapely.contains_xy(region, x, y) & np.isfinite(grey)
    if ok.sum() < 40000:
        return None
    along, across = np.abs(np.diff(grey, axis=0))[:, :-1], np.abs(np.diff(grey, axis=1))[:-1]
    m = ok[:-1, :-1] & ok[1:, :-1] & ok[:-1, 1:]
    q = float(along[m].mean() / max(across[m].mean(), 1e-6))
    return True if q < 0.93 else False if q > 1.075 else None


def container_yard(plan: Plan, yard, oid, tags, water, quays, obstacles, roads, photo=None, mapped=(), rails=(), log=lambda *_: None):
    name = f"yard_{oid}"
    near = yard.buffer(70)
    found = berths(near, water, quays)
    before = len(plan.objects)
    aprons = quay_cranes(plan, yard, found, obstacles, roads, name, list(mapped), rails)
    u = found[0][1] if found else unit(frame(yard)[3])
    aprons_all = shapely.union_all(aprons) if aprons else shapely.Polygon()
    region = yard.buffer(-3).difference(shapely.union_all([obstacles, roads.buffer(1.5), *[r.buffer(4.0) for r in rails], aprons_all, water.buffer(12)]))
    if stacks_along(photo, region, u) is False:
        u = np.array([u[1], -u[0]])
    v = np.array([u[1], -u[0]])
    head = heading_of(*u)
    xy = shapely.get_coordinates(yard)
    s, t = xy @ u, xy @ v
    shapely.prepare(region)
    period = 18 * BAY + CROSS_LANE
    # the grid starts where most of the blocks find room
    best = (0, 0.0, 0.0)
    for ds in np.arange(0, period, period / 6):
        for dt in np.arange(0, PITCH, PITCH / 6):
            best = max(best, (len(_bays(region, u, v, s, t, ds, dt)[0]), ds, dt))
    cells, S, T = _bays(region, u, v, s, t, best[1], best[2])
    blocks = 0
    runs = {}
    for i, j, k in sorted(cells):
        r = runs.setdefault((j, k), [])
        if r and r[-1][-1] == i - 1:
            r[-1].append(i)
        else:
            r.append([i])
    for (j, k), rs in runs.items():
        for r in rs:
            if len(r) < 3:
                continue
            s0 = S + k * period + r[0] * BAY
            mid = u * (s0 + len(r) * BAY / 2) + v * (T + j * PITCH)
            stack = mid - v * (PITCH / 2 - 1.8 - ROWS * ROW / 2)                    # the lorries' lane is on the other side
            tiers = 3 + int(3 * chance(name, j, k, r[0]))
            plan.add("container_block", "stack", *stack, heading=head, length=len(r) * BAY, width=ROWS * ROW, height=tiers * 2.6, grp=name,
                     osm_id=oid, name=tags.get("name", ""), estimated=1)
            plan.areas.append((rect(*mid, head, len(r) * BAY, PITCH), {"kind": "stack", "drop": "trees,furniture", "grp": name, "estimated": 1}))
            blocks += 1
            if len(r) >= 6 and chance(name, "crane", j, k) < 0.75:
                at = mid + u * ((int(chance(name, "bay", j, k) * (len(r) - 1)) + 0.5) * BAY - len(r) * BAY / 2 + BAY / 2)
                plan.add("crane", "yard_gantry", *at, heading=head, length=PITCH - 3.0, width=7.2, height=21.5, grp=name, estimated=1)
            if j % 2 == 0 and len(r) >= 6:                        # light masts in the cross lanes
                p = u * (s0 + len(r) * BAY + CROSS_LANE / 2) + v * (T + (j + 0.5) * PITCH)
                spot = shapely.Point(p)
                if yard.contains(spot) and not obstacles.intersects(spot.buffer(1.5)) and not roads.intersects(spot.buffer(1.5)) and not aprons_all.contains(spot):
                    plan.add("light_mast", "high_mast", *p, height=32.0, grp=name, estimated=1)
    if blocks:
        plan.areas.append((yard.difference(water), {"kind": "yard", "drop": "trees", "grp": name, "estimated": 1, "heading": head}))
    log(f"  container terminal {tags.get('name') or oid}: {blocks} blocks, {len(plan.objects) - before} objects")


def _bays(region, u, v, s, t, ds, dt):
    """Places (bay, row of blocks, block in the row) whose ground is free, and the origin of their grid"""
    period = 18 * BAY + CROSS_LANE
    S, T = s.min() - period + ds, t.min() - PITCH + dt
    k, i, j = np.meshgrid(np.arange(int((s.max() - S) / period) + 1), np.arange(18), np.arange(int((t.max() - T) / PITCH) + 1), indexing="ij")
    k, i, j = k.ravel(), i.ravel(), j.ravel()
    c = np.outer(S + k * period + (i + 0.5) * BAY, u) + np.outer(T + j * PITCH, v)
    a, b = u * BAY / 2, v * PITCH / 2
    cells = shapely.polygons(np.stack([c - a - b, c + a - b, c + a + b, c - a + b], axis=1))
    ok = shapely.contains(region, cells)
    return [(int(x), int(y), int(z)) for x, y, z in zip(i[ok], j[ok], k[ok])], S, T


# --- other cranes, lines ----------------------------------------------------------------------------------------------------
CRANES = {"portal_crane": "portal", "gantry_crane": "gantry", "travel_lift": "travel_lift", "floor-mounted_crane": "pillar",
          "tower_crane": "tower", "mobile_crane": "harbour_mobile"}


def mapped_cranes(plan: Plan, features, water, yards, obstacles):
    for g, oid, kind, tags in features:
        if kind != "crane":
            continue
        c = shapely.get_coordinates(shapely.centroid(g))[0]
        spot = shapely.Point(c)
        near = shapely.get_coordinates(shapely.shortest_line(spot, water)) if not water.is_empty and spot.distance(water) < 120 else None
        design = CRANES.get(tags.get("crane:type", ""), "portal" if near is not None else "tower")
        more = {"osm_id": oid, "name": tags.get("name", ""), "grp": f"crane_{oid}"}
        if near is not None and design in ("portal", "gantry") and any(y.buffer(60).contains(spot) for y in yards):
            way = near[1] - near[0]
            plan.add("crane", "ship_to_shore", *c, heading=heading_of(*way) if np.hypot(*way) > 0.5 else 0.0, length=GAUGE, width=18.0,
                     height=42.0, pose=0.0, **more)
            continue
        _, l, w, head = frame(g) if g.geom_type != "Point" else (c, 0.0, 0.0, 0.0)
        if design in ("gantry", "travel_lift"):
            size = max(l, 12.0) if design == "travel_lift" else min(max(l, 24.0), 90.0)
            plan.add("crane", design, *c, heading=(head + 90) % 360, length=size, width=max(min(w, 14.0), 8.0), height=tagged_height(tags, 12.0 if design == "travel_lift" else 22.0, 5, 100), **more)
            continue
        reach = {"portal": 32.0, "harbour_mobile": 40.0, "tower": 45.0, "pillar": 7.0}[design]
        plan.add("crane", design, *c, heading=clear_heading(c, reach, obstacles, near), length=reach, width=10.0,
                 height=tagged_height(tags, {"portal": 14.0, "harbour_mobile": 22.0, "tower": 38.0, "pillar": 6.0}[design], 3, 120), **more)


def clear_heading(c, reach, obstacles, near=None) -> float:
    """The way a jib of this reach points over the least of what stands around it; towards the water when that is as good"""
    first = heading_of(*(near[1] - near[0])) if near is not None and np.hypot(*(near[1] - near[0])) > 0.5 else 0.0
    return min((obstacles.intersection(shapely.LineString([c, np.asarray(c) + unit(first + d) * reach]).buffer(2.0)).area + 0.02 * abs(d), first + d)
               for d in range(-180, 180, 20))[1] % 360


def cargo_cranes(plan: Plan, ports: list, water, quays, obstacles):
    """Mobile harbour cranes on the quays of cargo ports and beside port silos, where the map has no crane"""
    taken = [shapely.Point(o["x"], o["y"]) for o in plan.objects if o["kind"] == "crane"]
    big = [o for o in plan.objects if o["design"] in ("steel_silo", "concrete_silo") and o["radius"] >= 3.0]
    areas = [(p, oid) for p, oid in ports] + [(shapely.MultiPoint([(o["x"], o["y"]) for o in g]).convex_hull.buffer(130), g[0]["grp"]) for g in groups(big, 30.0) if len(g) >= 5]
    for area, name in areas:
        for a, u, out, length in berths(area.buffer(40), water, quays, 120.0):
            for i in range(max(1, int(length // 210))):
                c = a + u * (length * (i + 0.5) / max(1, int(length // 210)) + 20 * (chance(name, i) - 0.5)) - out * 13
                foot = rect(*c, heading_of(*u), 19, 13)
                if obstacles.intersects(foot) or water.intersects(foot) or any(foot.distance(t) < 70 for t in taken):
                    continue
                taken.append(shapely.Point(c))
                side = u if chance(name, "side", i) < 0.5 else -u
                plan.add("crane", "harbour_mobile", *c, heading=clear_heading(c, 38.0, obstacles, np.array([[0, 0], side + 0.6 * out])), length=38.0,
                         width=heading_of(*u), height=22.0, grp=f"crane_{name}", estimated=1)


def lines(plan: Plan, features, roads):
    """Pipelines and conveyors; where pipes meet a street they cross it on a bridge"""
    seen = set()
    for g, oid, kind, tags in features:
        if g.geom_type != "LineString" or kind not in ("pipeline", "conveyor") or g.length < 2 or oid in seen:
            continue
        seen.add(oid)
        more = {"osm_id": oid, "name": tags.get("name", ""), "content": tags.get("substance") or tags.get("content") or "", "grp": f"{kind}_{oid}"}
        if kind == "conveyor":
            plan.lines.append((shapely.get_coordinates(g), {"kind": "conveyor", "width": 2.6, "height": tagged_height(tags, 7.0, 1.0, 60.0), **more}))
            continue
        n = int(min(max(parse_length(tags.get("count")) or 0, 0), 12)) or 3 + int(4 * chance(oid))
        high = g if tags.get("location") == "overhead" else g.intersection(roads)
        low = g.difference(high) if high.length < g.length else shapely.LineString()
        for geom, k, h in ((low, "pipes", 0.7), (high, "pipe_bridge", 6.2)):
            for p in shapely.get_parts(shapely.line_merge(geom) if geom.geom_type == "MultiLineString" else geom):
                if p.geom_type == "LineString" and p.length > 0.5:
                    plan.lines.append((shapely.get_coordinates(p), {"kind": k, "width": 0.55 * n, "height": h, **more}))


# --- the step ----------------------------------------------------------------------------------------------------------------
def make(features, yards, ports, industrial, water, quays, solid, roads, photo=None, rails=(), log=lambda *_: None, ships=(), works=None) -> Plan:
    """features: (geometry, osm_id, kind, tags); yards: (polygon, osm_id, tags); ports: (polygon, osm_id); solid: what stands there already;
    ships: those at the quays, which the cranes work on; works: function (plan, ground taken) that adds the units of refineries"""
    plan = Plan()
    shapely.prepare(water)
    round_things(plan, features, industrial)
    for o in plan.objects:
        plan.areas.append((shapely.Point(o["x"], o["y"]).buffer(o["radius"], quad_segs=6) if "length" not in o and "radius" in o
                           else rect(o["x"], o["y"], o.get("heading", 0), o.get("length", 3.0), 2 * o.get("radius", 1.5)),
                           {"kind": o["kind"], "drop": "buildings,trees,furniture", "grp": o["grp"], "estimated": o.get("estimated", 0)}))
    footprints = shapely.union_all([a for a, _ in plan.areas]) if plan.areas else shapely.Polygon()
    pipes = shapely.union_all([g.buffer(3.0) for g, _, k, _ in features if k in ("pipeline", "conveyor")] or [shapely.Polygon()])
    # a tank that is a building in the map too is not in its own way
    solid = [b for b in solid if b.intersection(footprints).area < 0.6 * b.area]
    built = shapely.union_all([*solid, roads, *[r.buffer(3.0) for r in rails]])
    tank_farms(plan, built.buffer(0.8))
    lines(plan, features, roads)
    obstacles = shapely.union_all([*[b.buffer(2.0) for b in solid], footprints.buffer(4.0), pipes, *[shapely.Polygon(p).buffer(1.5) for p, m in plan.lines if m["kind"] == "dyke"]])
    shapely.prepare(obstacles)
    masts = [(g if g.geom_type == "Point" else shapely.centroid(g), oid, tags) for g, oid, k, tags in features if k == "light_mast"]
    for g, oid, tags in masts:
        plan.add("light_mast", "high_mast", g.x, g.y, height=tagged_height(tags, 30.0, 8, 60), osm_id=oid, grp=f"mast_{oid}")
    no_road = shapely.union_all([obstacles, roads.buffer(1.0), *[r.buffer(4.0) for r in rails]])
    mapped_cranes(plan, features, water, [y for y, _, _ in yards], obstacles)
    cranes = [o for o in plan.objects if o["kind"] == "crane"]
    busy = shapely.union_all([obstacles, *[g.buffer(2.5) for g, _, _ in masts], *[shapely.Point(o["x"], o["y"]).buffer(16) for o in cranes if o["design"] != "ship_to_shore"]])
    shapely.prepare(busy)
    for yard, oid, tags in yards:
        container_yard(plan, yard, oid, tags, water, quays, busy, roads, photo, [(o["x"], o["y"]) for o in cranes], rails, log)
    cargo_cranes(plan, ports, water, quays, shapely.union_all([busy, no_road]))
    over_ships(plan, ships)
    for g, oid, k, tags in features:
        if k == "flare":
            c = shapely.centroid(g)
            plan.add("flare", "flare", c.x, c.y, height=tagged_height(tags, 90.0, 20, 200), heading=0.0, osm_id=oid, grp=f"flare_{oid}")
    if works:
        works(plan, shapely.union_all([busy, no_road, water, *[a.buffer(3.0) for a, m in plan.areas], *[shapely.Point(o["x"], o["y"]).buffer(16) for o in plan.objects if o["kind"] == "flare"]]))
    return plan


def over_ships(plan: Plan, ships):
    """The boom of a quay crane is up beside a bridge or a funnel; over the boxes its spreader hangs higher than they do (`radius`)"""
    from .ships import superstructure
    for o in plan.objects:
        if o["design"] != "ship_to_shore":
            continue
        n = unit(o["heading"])
        c = np.array([o["x"], o["y"]])
        boom = shapely.LineString([c + 6 * n, c + 66 * n]).buffer(7.0, cap_style="flat")
        under = [s for s in ships if rect(s["x"], s["y"], s["heading"], s["length"], s["beam"]).intersects(boom)]
        if not under:
            o["pose"] = 80.0                 # no ship to work on
        elif any(s["design"] != "container" and s["length"] > 60 for s in under) or any(b.intersects(boom) for s in under for b in superstructure(s)):
            o["pose"] = 80.0
        else:
            o["pose"], o["radius"] = 0.0, 32.0


def _photo(ws):
    p = ws.norm("ortho.tif")
    if not p.exists():
        return None

    def grey(x, y):
        with rasterio.open(p) as ds:
            r = (x.min(), y.min(), x.max(), y.max())
            w = rasterio.windows.from_bounds(*r, ds.transform).round_offsets().round_lengths()
            a = ds.read([1, 2, 3], window=w, boundless=True, fill_value=0).astype(np.float32).mean(axis=0)
            tr = ds.window_transform(w)
            c = np.clip(((x - tr.c) / tr.a).astype(int), 0, a.shape[1] - 1)
            q = np.clip(((y - tr.f) / tr.e).astype(int), 0, a.shape[0] - 1)
            return np.where(a[q, c] > 0, a[q, c], np.nan)
    return grey


def _solid_lines(db):
    for layer, half in (("osm_barriers", 0.4), ("osm_power_supports", 3.0), ("osm_masts", 4.0)):
        for g, _ in _rows(db, layer, ["osm_id"]):
            yield g.buffer(half)
    for layer in ("osm_energy", "osm_greenhouses"):
        for g, _ in _rows(db, layer, ["osm_id"]):
            yield shapely.make_valid(g)


def under(houses: list, footprints: list, share=0.3) -> list:
    """The buildings that are mostly the silos or tanks standing there: the outline around a battery, the hall drawn under it."""
    if not houses or not footprints:
        return []
    taken = shapely.union_all(footprints)
    shapely.prepare(taken)
    return [g for g in houses if g.area > 0 and taken.intersects(g) and taken.intersection(g).area > share * g.area]


def _ships(ws, db, fleet, water, roads, rails, quays, landuse, yards, features) -> list:
    """The ships of the workspace, from its photo or for its berths (ships.py)"""
    if water.is_empty:
        return []
    from .sea import load_sea
    sea = shapely.union_all([shapely.make_valid(g) for g in load_sea(ws)] or [shapely.Polygon()])
    union = lambda v: shapely.union_all(v) if v else shapely.Polygon()
    piers, works = [], []
    for g, r in _rows(db, "osm_waterworks", ["kind", "width"]):
        if r["kind"] == "quay":
            continue
        w = r["width"] if r["width"] == r["width"] else 6.0 if r["kind"] != "breakwater" else 14.0
        works.append(g.buffer(w / 2))
        if r["kind"] == "pier":
            piers += [(p, w) for p in shapely.get_parts(g)]
    works += [shapely.make_valid(g) for g, r in _rows(db, "osm_waterworks_areas", ["kind"]) if r["kind"] != "quay"]
    solid = union([w for w in works if w.intersects(water)] + [roads.intersection(water)] + [r.buffer(4.0) for r in rails if r.intersects(water)])
    marinas = [shapely.make_valid(g) for g, r in _rows(db, "osm_land", ["tags"]) if json.loads(r["tags"] or "{}").get("leisure") == "marina"]
    ferries = [g for g, _, k, _ in features if k == "ferry_terminal"]
    has = lambda *words: union([g for g, t in landuse if any(w in (t.get("cargo", ""), t.get("industrial", ""), t.get("port:category", "")) for w in words)])
    h = fleet.Harbour(containers=union(yards), oil=has("liquid_bulk", "oil", "gas", "fuel", "refinery"), cars=has("vehicle", "vehicles"),
                      ferries=union(ferries + [has("passengers", "passenger", "ferry")]), boats=union(marinas))
    floats = water.difference(solid)
    seen = fleet.look(ws, water.buffer(-1.0).difference(solid.buffer(1.5)), shapely.union_all([water.envelope.buffer(100).difference(water), solid]))
    ports = [g for g, t in landuse if "port" in (t.get("industrial"), t.get("landuse")) or t.get("landuse") == "harbour"] + yards
    found = [] if seen or not (quays or ports) else berths(union(ports + [q.buffer(20) for q in quays]).buffer(40), floats, quays, 40.0)
    open_water = fleet.reach(water, sea, ports, lambda p: _level(ws, p))
    return fleet.make(seen, floats, solid, sea, h, found, piers, marinas, fleet.busy(ws, piers) if seen else (), open_water)


def _level(ws, p) -> float:
    """Height above the sea at a point, m; endless where it is not known"""
    path = ws.norm("dem_orthometric.tif")
    if not path.exists():
        return math.inf
    with rasterio.open(path) as ds:
        v = float(next(ds.sample([(p.x, p.y)], masked=True)).filled(np.nan)[0])
    return v if math.isfinite(v) else math.inf


def run(ws, log) -> dict:
    from . import refinery, ships as fleet
    db = ws.db_path
    features = [(g if g.geom_type != "MultiPolygon" else shapely.make_valid(g), r["osm_id"], r["kind"], json.loads(r["tags"] or "{}"))
                for t in ("areas", "lines", "points") for g, r in _rows(db, f"osm_industry_{t}", ["osm_id", "kind", "tags"])]
    works, yards, ports, plants, landuse = [], [], [], [], []
    for g, r in _rows(db, "osm_land", ["osm_id", "tags"]):
        t = json.loads(r["tags"] or "{}")
        if t.get("landuse") not in ("industrial", "port", "harbour") and not is_container_yard(t):
            continue
        g = shapely.make_valid(g)
        works.append(g)
        landuse.append((g, t))
        kind = t.get("industrial", "")
        if kind in ("refinery", "oil_refinery", "chemical", "petrochemical") and g.area > 20000:
            plants.append((g, r["osm_id"], "refinery" in kind or "petro" in kind))
        if is_container_yard(t):
            yards += [(p, r["osm_id"], t) for p in shapely.get_parts(g) if p.geom_type == "Polygon" and p.area > 15000]
        elif "port" in (t.get("industrial"), t.get("landuse")) and t.get("cargo", "") not in ("liquid_bulk", "vehicle", "vehicles", "passengers", "gas", "oil", "fuel"):
            ports += [(p, r["osm_id"]) for p in shapely.get_parts(g) if p.geom_type == "Polygon"]
    drop(db, LAYERS)
    works = shapely.union_all(works) if works else shapely.Polygon()
    shapely.prepare(works)
    wet = [shapely.make_valid(g) for g, _ in _rows(db, "water_bodies", ["osm_id"])]
    from .sea import load_sea
    water = shapely.union_all([shapely.make_valid(g) for g in load_sea(ws)] + wet)
    quays = [g for g, r in _rows(db, "osm_waterworks", ["kind"]) if r["kind"] == "quay"] + \
            [shapely.boundary(g) for g, r in _rows(db, "osm_waterworks_areas", ["kind"]) if r["kind"] == "quay"]
    plants.sort(key=lambda p: not p[2])
    units = []
    if plants:
        around = shapely.union_all([p[0] for p in plants])
        units = refinery.in_units([shapely.make_valid(g) for g, r in _rows(db, "osm_buildings", ["building"]) if r["building"] in ("yes", "industrial", "") and not is_round(g)], ws, around)
    is_unit = {shapely.to_wkb(g) for g in units}
    solid, mistaken, houses = [], list(units), []
    grounds = shapely.union_all([y for y, _, _ in yards]) if yards else shapely.Polygon()
    shapely.prepare(grounds)
    for g, r in _rows(db, "osm_buildings", ["osm_id", "building", "height"]):
        g = shapely.make_valid(g)
        # Overture fills OpenStreetMap up with buildings found in satellite pictures: in a container yard those are stacks and cranes
        if str(r["osm_id"]).lstrip("nwr").startswith("ov") and g.area < 600 and grounds.contains(shapely.centroid(g)):
            mistaken.append(g)
            continue
        if shapely.to_wkb(g) in is_unit:
            continue
        solid.append(g)
        houses.append(g)
        # many tanks are on the map as plain buildings: a round one in a works or a port is a tank
        if r["building"] in ("yes", "industrial", "service", "") and g.area > 12 and is_round(g) and works.contains(shapely.centroid(g)):
            features.append((g, r["osm_id"], "storage_tank", {"height": str(r["height"])} if r["height"] == r["height"] else {}))
    solid += list(_solid_lines(db))
    roads = shapely.union_all([g.buffer((r["width"] if r["width"] == r["width"] else 6.0) / 2 + 1.0, cap_style="flat")
                               for g, r in _rows(db, "osm_roads", ["width", "tunnel"]) if not r["tunnel"]] or [shapely.Polygon()])
    rails = [p for g, r in _rows(db, "osm_railways", ["tunnel"]) if not r["tunnel"] for p in shapely.get_parts(g)]
    at_sea = _ships(ws, db, fleet, water, roads, rails, quays, landuse, [y for y, _, _ in yards], features)
    streets = [g for g, r in _rows(db, "osm_roads", ["tunnel"]) if not r["tunnel"]]
    tall = [g for g, r in _rows(db, "osm_masts", ["kind"]) if r["kind"] == "chimney"]
    plan = make(features, yards, ports, lambda x, y: works.intersects(shapely.Point(x, y)), water, quays, solid, roads, _photo(ws), rails, log, at_sea,
                (lambda p, taken: refinery.place(p, ws, plants, taken, streets, tall, log)) if plants else None)
    if not plan.objects and not plan.lines and not at_sea:
        return {"objects": 0}
    mistaken += under(houses, [g for g, m in plan.areas if "buildings" in m["drop"]])
    # (a building goes when its middle is covered, and that of an L lies outside its walls)
    plan.areas += [(shapely.union(g, shapely.centroid(g).buffer(0.5)), {"kind": "no_building", "drop": "buildings"}) for g in mistaken]

    text = ("osm_id", "kind", "design", "name", "content", "colour", "grp", "drop")
    clean = lambda v, k: [r.get(k) or "" for r in v] if k in text else [int(r.get(k) or 0) for r in v] if k == "estimated" else [float(r.get(k, np.nan)) for r in v]
    table = lambda v, keys: {k: np.array(clean(v, k), dtype=object if k in text else np.int32 if k == "estimated" else float) for k in keys}
    write_layer(db, "industry_objects", [shapely.to_wkb(shapely.Point(o["x"], o["y"])) for o in plan.objects],
                table(plan.objects, ("osm_id", "kind", "design", "name", "content", "colour", "grp", "radius", "length", "width", "height", "heading", "pose", "estimated")),
                "Point", ws.crs)
    write_layer(db, "industry_lines", [shapely.to_wkb(shapely.LineString(p)) for p, _ in plan.lines],
                table([m for _, m in plan.lines], ("osm_id", "kind", "name", "content", "grp", "width", "height", "estimated")), "LineString", ws.crs)
    write_layer(db, "industry_areas", [shapely.to_wkb(g) for g, _ in plan.areas],
                table([m for _, m in plan.areas], ("kind", "drop", "grp", "heading", "estimated")), "MultiPolygon", ws.crs)
    if at_sea:
        write_layer(db, "ships", [shapely.to_wkb(shapely.Point(s["x"], s["y"])) for s in at_sea],
                    {k: np.array([s[k] for s in at_sea], dtype=t) for k, t in (("design", object), ("grp", object), ("length", float), ("beam", float), ("heading", float),
                     ("side", float), ("gap", float), ("tiers", float), ("sea", np.int32), ("estimated", np.int32))}, "Point", ws.crs)
        kinds = {}
        for s in at_sea:
            kinds[s["design"]] = kinds.get(s["design"], 0) + 1
        log(f"  ships: {kinds}")
    counts = {}
    for o in plan.objects:
        counts[o["design"]] = counts.get(o["design"], 0) + 1
    log(f"  industry: {counts}")
    return {"objects": len(plan.objects), "ships": len(at_sea), "estimated": sum(o.get("estimated", 0) for o in plan.objects), "designs": counts,
            "outputs": [f"{ws.rel(db)}#{n}" for n in LAYERS if n != "ships" or at_sea]}
