"""Swimming pools, and the walls, fences, hedges and gates around plots.

Reads   osm_pools (leisure=swimming_pool) and, where the country's own steps wrote them, cadastre_pools and parcels (the plots of
        the cadastre: ref, and the geometry); osm_buildings, the streets, osm_paths, osm_barriers and water.
Writes  pools         one row per pool: the basin, its depths, where it is known from
        pool_ground   what lies around the basins: coping, terrace, and the hole to cut into the terrain
        pool_items    ladders, sunloungers, parasols (points with a heading)
        plot_borders  lines with the interior of the plot on their left: walls, fences, hedges and gates

Pools are measured data. Which plots are closed, and with what, is not in any source: it is estimated here from what stands on the
plot. Only the lines are real. A plot whose border is mapped in OSM (barrier=*) keeps the mapped one there.

Nothing overlaps: borders keep clear of buildings, streets, water, pools and mapped barriers; terraces stay inside their plot and
off the buildings; a border between two closed plots is drawn once.
"""
from __future__ import annotations

import json
import zlib

import numpy as np
import pyogrio
import shapely
from shapely import affinity
from shapely.ops import linemerge, substring

from .osm import write_layer
from .roadnet import _rows, drop

LAYERS = ("pools", "pool_ground", "pool_items", "plot_borders")
COPING = 0.30                  # width of the edge stones, m
HOLE = 0.14                    # the terrain ends this far outside the basin, under the edge stones
POOL_AREA = (4.0, 3000.0)      # smaller is a hot tub or a mapping error, larger a lake
HOUSE_PLOT = (90.0, 12000.0)   # plots of houses that are closed, m2
FRONT = 9.0                    # a side of a plot no further than this from a street is its front, m
LANE_GATE = 7.0                # a lane that meets a plot on more than this runs along it, m
MIN_PIECE = 0.8                # shorter leftovers of a border are dropped, m
CAR_GATE, DOOR, POST = 3.2, 1.0, 0.35

# front: towards the street; party: towards a neighbour or open land. (style, height m, weight)
STYLES = {
    "house": {"front": [("wall_railing", 1.8, 4), ("wall_hedge", 1.9, 3), ("wall", 2.0, 2), ("railing_hedge", 1.8, 1)],
              "party": [("mesh_hedge", 1.8, 4), ("wall", 2.0, 3), ("mesh", 1.6, 2), ("wall_mesh", 1.8, 2)]},
    "terrace": {"front": [("wall_railing", 1.6, 4), ("wall_hedge", 1.7, 2), ("wall", 1.4, 2)],
                "party": [("wall", 1.9, 4), ("wall_mesh", 1.8, 2)]},
    "flats": {"front": [("wall_railing", 2.0, 4), ("railing_hedge", 2.0, 3)], "party": [("wall_railing", 2.0, 2), ("mesh_hedge", 2.0, 3)]},
    "industry": {"front": [("wall_railing", 2.2, 2), ("wall_mesh", 2.2, 3), ("sheet", 2.2, 1)], "party": [("mesh", 2.2, 4), ("wall", 2.4, 2)]},
    "public": {"front": [("wall_railing", 2.2, 3), ("railing", 2.2, 2)], "party": [("mesh", 2.2, 2), ("wall", 2.2, 1), ("wall_railing", 2.2, 1)]},
    "farm": {"front": [("stone", 1.2, 3), ("wood_mesh", 1.2, 4)], "party": [("wood_mesh", 1.2, 4), ("stone", 1.1, 2)]},
}
PUBLIC = {"school", "kindergarten", "hospital", "college", "university", "clinic", "fire_station", "barracks", "sports_centre"}
INDUSTRY = {"industrial", "warehouse", "factory", "manufacture"}
HOUSE = {"house", "detached", "semidetached_house", "terrace", "residential", "bungalow", "villa", "yes", "cabin"}
# streets the borders keep clear of; the other ways (drives, footways) pass through a border by a gate
STREETS = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential", "living_street", "pedestrian", "road",
           "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link"}


def rnd(*key) -> float:
    """0..1, the same in every run"""
    return zlib.crc32("|".join(map(str, key)).encode()) / 2**32


def pick(options, r: float):
    r *= sum(o[2] for o in options)
    for o in options:
        r -= o[2]
        if r < 0:
            return o[:2]
    return options[-1][:2]


def polygons(g) -> list:
    if g is None or g.is_empty:
        return []
    return [p for p in shapely.get_parts(shapely.get_parts(shapely.make_valid(g))) if p.geom_type == "Polygon"]


def lines(g) -> list:
    """the LineStrings of a geometry, joined where they touch"""
    parts = [p for p in shapely.get_parts(shapely.get_parts(g)) if p.geom_type in ("LineString", "LinearRing") and p.length > 1e-3]
    if len(parts) < 2:
        return [shapely.LineString(p.coords) for p in parts]
    m = linemerge(parts)
    return list(shapely.get_parts(m))


class Near:
    """what lies near a geometry, as one geometry"""

    def __init__(self, geoms, grow: float = 0.0):
        self.g = np.array(list(geoms), dtype=object)
        if grow and len(self.g):
            self.g = shapely.buffer(self.g, grow, quad_segs=2)
        self.tree = shapely.STRtree(self.g)

    def ids(self, g, reach: float = 0.0):
        return self.tree.query(g, predicate="dwithin", distance=reach) if len(self.g) else np.zeros(0, int)

    def union(self, g, reach: float = 0.0):
        i = self.ids(g, reach)
        return shapely.union_all(self.g[i]) if len(i) else shapely.Polygon()


# --- pools -----------------------------------------------------------------------------------------------------------------------
def clean_pools(cadastre: list, osm: list, buildings: Near) -> list[dict]:
    """The basins: the cadastre's, and OSM's where the cadastre has none. rows (geometry, dict with id, ref, access)."""
    out, taken = [], []
    for source, rows in (("cadastre", cadastre), ("osm", osm)):
        seen = Near(taken)
        for g, r in rows:
            for k, p in enumerate(polygons(g)):
                p = shapely.Polygon(p.exterior)
                if len(seen.g) and seen.union(p).intersection(p).area > 0.2 * p.area:
                    continue
                roofs = buildings.union(p, 0.6)
                if roofs.intersection(p).area > 0.5 * p.area:
                    continue                                                     # an indoor pool, or one on a roof
                free = polygons(p.difference(roofs.buffer(0.6, join_style="mitre")).buffer(-0.5, join_style="mitre").buffer(0.5, join_style="mitre")
                                .simplify(0.05)) if not roofs.is_empty else polygons(p.simplify(0.05))
                if not free:
                    continue
                p = shapely.orient_polygons(max(free, key=lambda q: q.area))
                if not POOL_AREA[0] <= p.area <= POOL_AREA[1] or p.buffer(-0.6).is_empty:
                    continue
                out.append({"geom": p, "id": f"{r['id']}" + (f"_{k}" if k else ""), "ref": r.get("ref", ""), "access": r.get("access", ""), "source": source})
        taken = [q["geom"] for q in out]
    # two basins closer than their edge stones allow: the larger one stays
    kept: list[dict] = []
    for q in sorted(out, key=lambda q: -q["geom"].area):
        if not any(q["geom"].distance(o["geom"]) < 2 * COPING + 0.1 for o in kept):
            kept.append(q)
    return kept


def depths(area: float) -> tuple[float, float]:
    return (0.4, 0.5) if area < 10 else (1.0, 1.6) if area < 60 else (1.0, 2.0) if area < 200 else (1.2, 2.2)


def around_pools(pools: list[dict], buildings: Near, plots: Near, streets: Near):
    """Edge stones, terraces and holes; pools whose terraces meet share one ground (one level). -> rows (geometry, part, ground)"""
    copings, areas = [], []
    for q in pools:
        b, a = q["geom"], q["geom"].area
        cope = b.buffer(COPING, join_style="mitre", mitre_limit=2)
        want = b.buffer(COPING + (0.8 if a < 15 else 1.5 if a < 150 else 2.6), join_style="mitre", mitre_limit=2)
        home = plots.union(b.representative_point())
        if not home.is_empty:
            want = want.intersection(home.buffer(-0.4))
        want = want.difference(shapely.union_all([buildings.union(want, 0.1).buffer(0.05), streets.union(want, 0.1)]))
        want = want.buffer(-0.25, join_style="mitre").buffer(0.25, join_style="mitre")           # no slivers
        touching = [p for p in polygons(want) if p.intersects(b)]
        copings.append(cope)
        areas.append(shapely.union_all([cope, *touching]))
    rows, near = [], shapely.STRtree(areas) if areas else None
    group = list(range(len(pools)))

    def root(i):
        while group[i] != i:
            i = group[i]
        return i
    for i, a in enumerate(areas):
        for j in near.query(a, predicate="dwithin", distance=0.1):
            group[root(int(j))] = root(i)
    for i, q in enumerate(pools):
        q["ground"] = root(i)
        rows += [(copings[i].difference(q["geom"]), "coping", root(i)), (q["geom"].buffer(HOLE, join_style="mitre", mitre_limit=2), "hole", root(i))]
    all_cope = {}
    for i in range(len(pools)):
        all_cope.setdefault(root(i), []).append(i)
    for g, members in all_cope.items():
        terrace = shapely.union_all([areas[i] for i in members]).difference(shapely.union_all([copings[i] for i in members]))
        rows += [(p, "terrace", g) for p in polygons(terrace) if p.area > 0.05]
    return rows


def pool_items(pools: list[dict], ground, buildings: Near) -> list[dict]:
    """Ladder, sunloungers and parasols where they fit: on the terrace, clear of each other."""
    terrace = {}
    for g, part, k in ground:
        if part == "terrace":
            terrace.setdefault(k, []).append(g)
    out, used = [], {}
    for q in pools:
        b, a = q["geom"], q["geom"].area
        if a < 10:
            continue
        xy = shapely.get_coordinates(b.exterior)
        edges = sorted(((np.hypot(*(xy[i + 1] - xy[i])), i) for i in range(len(xy) - 1)), reverse=True)

        def spot(length, i, along, outwards, kind):
            d = (xy[i + 1] - xy[i]) / length
            p = xy[i] + d * along + np.array([d[1], -d[0]]) * outwards       # (the ring is counter-clockwise: outside is on the right)
            return {"geom": shapely.Point(p), "kind": kind, "heading": float(np.degrees(np.arctan2(d[1], d[0]))), "pool": q["id"], "ground": q["ground"]}
        n, i = edges[0]
        deep = shapely.get_coordinates(b.minimum_rotated_rectangle)
        q["axis"] = float(np.degrees(np.arctan2(*(deep[1] - deep[0])[::-1] if np.hypot(*(deep[1] - deep[0])) >= np.hypot(*(deep[2] - deep[1]))
                                                else (deep[2] - deep[1])[::-1])))
        if n > 2:
            out.append(spot(n, i, n - 0.7, 0.0, "ladder"))
        floor = shapely.union_all(terrace.get(q["ground"], []))
        if floor.is_empty:
            continue
        busy = used.setdefault(q["ground"], [])
        want = 2 if a < 60 else 4 if a < 150 else 10
        for n, i in edges[:4]:
            s = 1.2
            while s < n - 1.0 and want > 0:
                it = spot(n, i, s, COPING + 0.55, "lounger")
                body = affinity.translate(affinity.rotate(shapely.box(-1.0, -0.36, 1.0, 0.36), it["heading"], origin=(0, 0)), it["geom"].x, it["geom"].y)
                if floor.covers(body) and not any(body.distance(o) < 0.15 for o in busy):
                    shade = affinity.translate(it["geom"], *(-1.15 * (xy[i + 1] - xy[i]) / n))
                    if len(out) > 1 and out[-1]["kind"] == "lounger" and out[-2]["kind"] != "parasol" and out[-1]["geom"].distance(it["geom"]) < 2.4 and buildings.union(shade, 1.5).is_empty:
                        out.append({**it, "geom": shade, "kind": "parasol"})     # between two sunloungers
                    out.append(it)
                    busy.append(body)
                    want -= 1
                    s += 2.3
                else:
                    s += 0.5
    return out


# --- borders of plots ------------------------------------------------------------------------------------------------------------
def use_of(plot, on_it: list[dict], pool: bool) -> str | None:
    """What kind of closed plot this is, or None for one that stays open. on_it: its buildings (area on the plot, type, floors, dwellings, year)."""
    area = plot.area
    if not on_it:
        return "farm" if pool and area > HOUSE_PLOT[1] else "house" if pool else None
    built = sum(b["area"] for b in on_it) / area
    main = max(on_it, key=lambda b: b["area"])
    kind = main["type"]
    if built > 0.85 or area < 60:
        return None
    if kind in INDUSTRY:
        return "industry" if area > 400 else None
    if kind in PUBLIC:
        return "public" if area > 600 else None
    homes = np.nansum([b["dwellings"] for b in on_it[:1]])                       # (of the building: its parts repeat it)
    floors = np.nanmax([b["floors"] for b in on_it] + [0.0])
    if kind == "apartments" or homes > 3 or floors > 3:
        # blocks of flats: gardens of newer ones are closed, the lawns of older estates are open
        return "flats" if pool or (built < 0.6 and area > 500 and main["year"] >= 1985) else None
    if kind in HOUSE:
        if not HOUSE_PLOT[0] <= area <= HOUSE_PLOT[1]:
            return "farm" if pool else None
        return "terrace" if area < 300 else "house"
    return "farm" if pool and area > HOUSE_PLOT[0] else None


def corners(line) -> list:
    """a line cut where it turns by more than 35 degrees"""
    xy = shapely.get_coordinates(line)
    d = np.diff(xy, axis=0)
    a = np.degrees(np.arctan2(d[:, 1], d[:, 0]))
    cut = [0, *(i + 1 for i in range(len(d) - 1) if abs((a[i + 1] - a[i] + 180) % 360 - 180) > 35), len(d)]
    return [shapely.LineString(xy[i:j + 1]) for i, j in zip(cut, cut[1:])]


def gates(run, key, use, drives) -> list[tuple]:
    """Cuts a front run into (line, piece): the gates where a drive crosses it, else near one end."""
    n = run.length
    car = {"flats": 4.0, "industry": 5.0, "public": 4.0}.get(use, CAR_GATE)
    hit = shapely.intersection(run, drives)
    if not hit.is_empty:
        car = min(max(car, hit.length), LANE_GATE)
    need = car + DOOR + 3 * POST
    if n < need + 0.6:
        if n < DOOR + 2 * POST:
            return [(run, "run")]
        a = (n - DOOR) / 2
        cuts = [(0, a, "run"), (a, a + DOOR, "door"), (a + DOOR, n, "run")]
    else:
        at = run.project(hit.centroid) - car / 2 if not hit.is_empty else \
            0.8 if rnd(key, "end") < 0.5 else n - need - 0.4
        a = min(max(at, POST + 0.1), n - need)
        cuts = [(0, a, "run"), (a, a + car, "car_gate"), (a + car, a + car + POST, "run"), (a + car + POST, a + car + POST + DOOR, "door"),
                (a + car + POST + DOOR, n, "run")]
    out = []
    for s, e, piece in cuts:
        if e - s > 0.05:
            g = substring(run, s, e)
            if piece != "run":
                g = shapely.LineString([g.coords[0], g.coords[-1]])              # a gate is straight
            out.append((g, piece))
    return out


def plot_borders(parcels, buildings, pools, streets: Near, drives: Near, mapped: Near, keep_out: Near,
                 lanes: Near | None = None) -> tuple[list[dict], dict]:
    """parcels: [(polygon, ref)]; buildings: [(polygon, dict type, floors, dwellings, year)]. streets, mapped and keep_out are grown already.
    drives: ways to a gate; lanes: service roads and tracks as wide as they are drawn, nothing closes them but the gate of the plot they end in."""
    lanes = lanes or Near([])
    if not parcels:
        return [], {}
    full = np.array([p for p, _ in parcels], dtype=object)
    tree = shapely.STRtree(full)
    houses = Near([b[0] for b in buildings])
    basins = Near([q["geom"] for q in pools])
    stats: dict[str, int] = {}
    closed: dict[int, tuple] = {}
    for i, (p, ref) in enumerate(parcels):
        near = houses.ids(p)
        shares = shapely.area(shapely.intersection(houses.g[near], p)) if len(near) else []
        on_it = [{**buildings[j][1], "area": float(s)} for j, s in zip(near, shares) if s > 4]
        has_pool = bool(len(basins.ids(p)) and basins.union(p).intersection(p).area > 3)
        use = use_of(p, on_it, has_pool)
        if use is None:
            continue
        body = [q for q in polygons(p.difference(streets.union(p))) if q.area > 0.3 * p.area]
        if not body:
            continue
        closed[i] = (shapely.orient_polygons(shapely.Polygon(max(body, key=lambda q: q.area).exterior)), use)
        stats[use] = stats.get(use, 0) + 1
    out = []
    for i, (p, use) in closed.items():
        ref = parcels[i][1]
        ring = shapely.LineString(p.exterior.coords)
        beside = [int(j) for j in tree.query(p, predicate="dwithin", distance=0.3) if j != i]
        others = shapely.union_all([closed[j][0] if j in closed else full[j] for j in beside]).buffer(0.3) if beside else shapely.Polygon()
        done = [closed[j][0] for j in beside if j in closed and j < i]
        lane = lanes.union(p)
        met = [q.length for q in lines(shapely.line_merge(ring.intersection(lane)))]
        passing = len(met) > 1 or sum(met) > LANE_GATE                            # it goes through or along the plot, not just into it
        free = ring.difference(shapely.union_all([houses.union(ring, 0.3).buffer(0.2), mapped.union(ring), keep_out.union(ring),
                                                  *([lane] if passing else [])]))
        front = free.difference(others)
        party = free.intersection(others)
        if done:
            party = party.difference(shapely.union_all(done).buffer(0.32))
        # neighbours of one street look alike: the same people built them
        c = p.centroid
        block = (int(c.x // 140), int(c.y // 140))
        r = rnd(block, use) if rnd(ref, "own") < 0.55 else rnd(ref, use)
        f_style, f_h = pick(STYLES[use]["front"], r)
        p_style, p_h = pick(STYLES[use]["party"], rnd(block, use, "party") if rnd(ref, "own party") < 0.6 else rnd(ref, "party"))
        # the sides that run along a street are the front; those towards open land look like the ones between neighbours
        sides = [s for q in lines(front) for s in corners(q)]
        near = streets.union(p, FRONT)
        away = [max(near.distance(s.interpolate(t, normalized=True)) for t in (0.0, 0.5, 1.0)) if not near.is_empty else np.inf for s in sides]
        fronts = [s for s, d in zip(sides, away) if d <= FRONT and s.length >= MIN_PIECE]
        party = shapely.union_all([party, *[s for s, d in zip(sides, away) if d > FRONT]])
        rest = [q for q in lines(party) if q.length >= MIN_PIECE]
        rows = []
        way_in = drives.union(p) if passing or lane.is_empty else lane
        crossed = shapely.union_all([lane, *[q.buffer(0.05) for q in lines(ring.intersection(drives.union(p))) if q.length < 4]])     # stays open

        def runs(parts):
            return [q for s in parts for q in lines(s.difference(crossed)) if q.length >= MIN_PIECE]
        if fronts:
            entrance = max(fronts, key=lambda s: (s.length > 4.5) + (s.length > 1.8) + 2 * way_in.intersects(s) + min(s.length, 12) / 100)
            rows += [row(g, ref, "front", use, f_style, f_h, piece) for g, piece in gates(facing(entrance, p), ref, use, way_in)]
            rows += [row(facing(q, p), ref, "front", use, f_style, f_h, "run") for q in runs(lines(shapely.union_all([s for s in fronts if s is not entrance])))]
        elif rest:                                                               # away from any street: the side a way comes to, else the longest
            entrance = max(rest, key=lambda s: 1000 * way_in.intersects(s) + s.length)
            rest = [q for q in rest if q is not entrance]
            rows += [row(g, ref, "party", use, p_style, p_h, piece) for g, piece in gates(facing(entrance, p), ref, use, way_in)]
        rows += [row(facing(q, p), ref, "party", use, p_style, p_h, "run") for q in runs(rest)]
        green = shapely.Polygon()                                                # hedges stand just inside, clear of everything and of each other
        busy = shapely.union_all([houses.union(p).buffer(0.45), keep_out.union(p).buffer(0.1), way_in, lane,
                                  *[r["geom"].buffer(1.0) for r in rows if r["piece"] != "run"]])
        for r in [r for r in rows if r["style"].endswith("hedge") and r["piece"] == "run" and r["geom"].length > 1.5]:
            h = r["geom"].offset_curve(0.50, join_style="mitre", mitre_limit=2)
            for g in lines(h.intersection(p.buffer(-0.45)).difference(busy).difference(green)):
                if g.length > 1.0:
                    rows.append(row(facing(g, p), ref, r["side"], use, r["style"], r["height"] - 0.1, "hedge"))
                    green = green.union(g.buffer(0.62, cap_style="flat"))
        out += rows
    return out, stats


def facing(line, plot):
    """with the plot on the left"""
    m = line.interpolate(0.5, normalized=True)
    a, b = line.interpolate(max(line.project(m) - 0.05, 0)), line.interpolate(line.project(m) + 0.05)
    d = np.array([b.x - a.x, b.y - a.y])
    d /= max(np.hypot(*d), 1e-9)
    return line if plot.contains(shapely.Point(m.x - d[1] * 0.1, m.y + d[0] * 0.1)) else line.reverse()


def row(g, ref, side, use, style, height, piece) -> dict:
    kind = "hedge" if piece == "hedge" else "gate" if piece != "run" else "wall" if style in ("wall", "stone", "wall_railing", "wall_hedge", "wall_mesh") else "fence"
    return {"geom": g, "id": f"plot:{ref}", "ref": ref, "side": side, "use": use, "barrier": kind, "style": style, "height": height, "piece": piece,
            "tint": rnd(ref, "tint") if side == "front" else rnd(ref, "tint party")}


# --- the build step ---------------------------------------------------------------------------------------------------------------
def table(db, name, rows, fields: dict, kind, crs):
    write_layer(db, name, [shapely.to_wkb(r["geom"]) for r in rows],
                {k: np.array([r.get(k, "" if t is object else np.nan) for r in rows], dtype=t) for k, t in fields.items()}, kind, crs)


def street_areas(db) -> list:
    """The streets as they are drawn, half a metre wider: the curated ones, or the lines of the map."""
    have = set(pyogrio.list_layers(db)[:, 0])
    out = []
    if "road_segments" in have:
        for g, r in _rows(db, "road_segments", ["highway", "width", "bridge", "tunnel"]):
            if r["highway"] in STREETS and not r["tunnel"] and not r["bridge"]:
                out.append(g.buffer(r["width"] / 2 + 0.5, cap_style="flat"))
        out += [g.buffer(0.5) for g, r in _rows(db, "road_junctions", ["highway", "bridge", "tunnel"]) if r["highway"] in STREETS and not r["tunnel"] and not r["bridge"]]
    else:
        for g, r in _rows(db, "osm_roads", ["highway", "width", "tunnel", "bridge"]):
            if r["highway"] in STREETS and not r["tunnel"] and not r["bridge"]:
                out.append(g.buffer((r["width"] if r["width"] and np.isfinite(r["width"]) else 5.5) / 2 + 0.5, cap_style="flat"))
    return out


def lane_areas(db) -> list:
    """Service roads and tracks as they are drawn, a little wider."""
    curated = "road_segments" in set(pyogrio.list_layers(db)[:, 0])
    joints = [g.buffer(0.25) for g, r in _rows(db, "road_junctions", ["highway", "bridge", "tunnel"])
              if r["highway"] not in STREETS and not r["tunnel"] and not r["bridge"]] if curated else []
    return joints + [g.buffer((r["width"] if r["width"] and np.isfinite(r["width"]) else 3.5) / 2 + 0.25, cap_style="flat")
                     for g, r in _rows(db, "road_segments" if curated else "osm_roads", ["highway", "width", "tunnel", "bridge"])
                     if r["highway"] not in STREETS and not r["tunnel"] and not r["bridge"]]


def run(ws, log) -> dict:
    db = ws.db_path
    if not db.exists():
        return {"skipped": "no database"}
    have = set(pyogrio.list_layers(db)[:, 0])
    drop(db, LAYERS)

    def number(v):
        try:
            return float(v)
        except (TypeError, ValueError):
            return np.nan
    buildings = []
    if "osm_buildings" in have:
        fields = set(pyogrio.read_info(db, layer="osm_buildings")["fields"])
        cols = [c for c in ("building", "levels", "cadastre_dwellings", "cadastre_year", "cadastre_use") if c in fields]
        for g, r in _rows(db, "osm_buildings", cols):
            info = {"type": r.get("building") or "yes", "floors": number(r.get("levels")), "dwellings": number(r.get("cadastre_dwellings")),
                    "year": number(r.get("cadastre_year"))}
            buildings += [(p, info) for p in polygons(g)]
    solid = Near([b[0] for b in buildings])
    parcels = [(p, r["ref"]) for g, r in _rows(db, "parcels", ["ref"]) for p in polygons(g)]
    plots = Near([p for p, _ in parcels])
    streets = Near(street_areas(db))

    cadastre = [(g, {"id": f"cat:{r['id']}", "ref": r["ref"]}) for g, r in _rows(db, "cadastre_pools", ["id", "ref"])]
    mapped = [(g, {"id": r["osm_id"], "access": r["access"]}) for g, r in _rows(db, "osm_pools", ["osm_id", "access"])]
    pools = clean_pools(cadastre, mapped, solid)
    ground = around_pools(pools, solid, plots, streets)
    items = pool_items(pools, ground, solid)
    for q in pools:
        q["area_m2"] = q["geom"].area
        q["depth0"], q["depth1"] = depths(q["area_m2"])
        q["tint"] = rnd(q["id"], "tiles")
        q.setdefault("axis", 0.0)

    ways = [g.buffer(1.2, cap_style="flat") for g, _ in _rows(db, "osm_paths", ["highway"])]
    lanes = lane_areas(db)
    bars = [g.buffer(1.5) for g, _ in _rows(db, "osm_barriers", ["osm_id"])]
    # what no border may stand on: water, pools, railways, tanks, yards, cranes
    wet = [g.buffer(0.5) for g, r in _rows(db, "osm_land", ["grp"]) if r["grp"] == "water"]
    wet += [g.buffer(0.5) for g, _ in _rows(db, "water_bodies", ["id"])]          # rivers as wide as they are drawn
    wet += [g.buffer((r["width"] if np.isfinite(r["width"]) else 1.0) / 2 + 0.5) for g, r in _rows(db, "water_courses", ["width", "draw"]) if r["draw"]]
    wet += [g.buffer(1.5) for n in ("osm_waterways", "osm_railways") for g, _ in _rows(db, n, ["osm_id"])]
    wet += [g.buffer(0.35) for g, part, _ in ground if part == "coping"] + [g.buffer(0.1) for g, part, _ in ground if part != "coping"]
    wet += [g.buffer(0.5) for g, _ in _rows(db, "industry_areas", ["kind"])]
    wet += [g.buffer(0.4) for g, _ in _rows(db, "grounds_areas", ["kind"])]        # courts, playgrounds, building sites
    wet += [g.buffer(r["width"] / 2 + 0.5 if np.isfinite(r["width"]) else 1.0) for g, r in _rows(db, "industry_lines", ["width"])]
    wet += [g.buffer(max([v for v in (r["radius"], r["length"] / 2, r["width"] / 2) if np.isfinite(v)], default=1.0) + 0.5)
            for g, r in _rows(db, "industry_objects", ["radius", "length", "width"])]
    borders, uses = plot_borders(parcels, buildings, pools, streets, Near(ways), Near(bars), Near(wet), Near(lanes))

    text, num = object, float
    if pools:
        table(db, "pools", pools, {"id": text, "ref": text, "access": text, "source": text, "ground": num, "area_m2": num, "depth0": num, "depth1": num,
                                   "axis": num, "tint": num}, "Polygon", ws.crs)
        table(db, "pool_ground", [{"geom": g, "part": part, "ground": k} for g, part, k in ground], {"part": text, "ground": num}, "MultiPolygon", ws.crs)
    if items:
        table(db, "pool_items", items, {"kind": text, "heading": num, "pool": text, "ground": num}, "Point", ws.crs)
    if borders:
        table(db, "plot_borders", borders, {"id": text, "ref": text, "side": text, "use": text, "barrier": text, "style": text, "height": num, "piece": text,
                                            "tint": num}, "LineString", ws.crs)
    if not parcels:
        log("  no plots (no parcels layer): walls and fences only where the map has them")
    km = sum(b["geom"].length for b in borders) / 1000
    log(f"  {len(pools)} pools ({sum(q['source'] == 'cadastre' for q in pools)} from the cadastre), {len(parcels)} plots, {sum(uses.values())} closed: "
        f"{json.dumps(uses)}, {km:.1f} km of borders, {sum(b['piece'] != 'run' for b in borders)} gates")
    return {"pools": len(pools), "pools_cadastre": sum(q["source"] == "cadastre" for q in pools), "parcels": len(parcels), "closed_plots": uses,
            "borders": len(borders), "borders_km": round(km, 2), "pool_items": len(items)}
