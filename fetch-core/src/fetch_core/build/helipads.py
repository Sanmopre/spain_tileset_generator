"""Places where helicopters land, for the tiler's layer helipads.

The step osm keeps the helipads of the map (osm_helipads) and says which lie on a roof; those are no pavement on the ground. This step works
out the rest:

  helipads        the outline of each landing area; place: "roof" (a deck above the roof), "ground" (a slab), "field" (a clearing or a mountain
                  site without pavement) or "sea" (the helideck of a platform); x, y: its middle; half: metres from there to the edge; deck: height of
                  the deck (ellipsoidal; empty on the ground, which the tiler knows better); roof: of what the deck stands on; angle: direction
                  that the H is read in, degrees clockwise from north; hospital, lit: 1 or 0; label: what is written on it
  helipad_areas   the ground around those on land that has to stay free (drop: the layers that leave it empty)
  sea_platforms   oil and gas platforms, which the maps do not have (overrides/platforms/*.json in the region's folder)

Sizes and markings follow EASA CS-HPT-DSN and ICAO Annex 14 II; what the map does not say (lights, height of the deck) is made up."""
from __future__ import annotations

import json
import math
import re

import numpy as np
import shapely
from pyproj import Transformer

from ..classes import parse_length
from ..fetchers.common import aoi_bbox
from ..provider import region_path
from .roadnet import _rows, drop

LAYERS = ("helipads", "helipad_areas", "sea_platforms")
DECK = 2.8                   # m from the highest part of a roof to the deck above it: over its parapet and machines
POINT_HALF = {"roof": 9.0, "ground": 8.0, "field": 9.0}     # m, where the map has only a point
NATURAL = {"grass", "unpaved", "dirt", "ground", "gravel", "earth", "sand", "fine_gravel", "compacted"}
HOSPITAL = re.compile(r"hospital|cl[ií]nic|sanit|m[eé]dic|salud|\bsuma?\b|\b061\b|\b112\b", re.I)
DROP = "trees,crops,furniture,barriers,plots,countryside,power,masts"


def middle(g) -> tuple[float, float, float]:
    """(x, y, half): the middle of the largest circle in a shape, and its radius"""
    line = shapely.maximum_inscribed_circle(g)
    (x, y), *_ = shapely.get_coordinates(line)
    return float(x), float(y), float(line.length)


def on_roof(g, tags: dict, buildings: list, tree) -> bool:
    """Does a helipad lie on a building? The map hardly ever says it (location=roof), so its middle has to be on one that is large enough."""
    where = (tags.get("location") or "").lower()
    if where in ("roof", "rooftop") or (parse_length(tags.get("level")) or 0) >= 1 or (parse_length(tags.get("min_height")) or 0) > 2:
        return True
    if where in ("surface", "ground", "underground"):
        return False
    p = shapely.Point(middle(g)[:2]) if g.area > 0 else g
    for i in tree.query(p, predicate="intersects"):
        if g.area == 0 or shapely.intersection(buildings[i], g).area > 0.6 * g.area:
            return True
    if g.area > 0:                               # over the joint of two houses
        below = [buildings[i] for i in tree.query(g, predicate="intersects")]
        return bool(below) and shapely.intersection(shapely.union_all(below), g).area > 0.8 * g.area
    return False


def write_places(db, pads: list, buildings: list, hospitals: list, crs) -> set:
    """osm_helipads from (id, shape, tags); returns the ids of those on roofs"""
    from .osm import write_layer
    rows, geoms = {k: [] for k in ("osm_id", "ref", "name", "surface", "roof", "hospital", "tags")}, []
    buildings = [shapely.make_valid(b) for b in buildings]
    tree, near = shapely.STRtree(buildings), shapely.STRtree(hospitals)
    # the same one drawn as a point and as an area: the area
    areas = [g for _, g, _ in pads if g.area > 0]
    for oid, g, tags in pads:
        if g.area == 0 and any(a.distance(g) < 15 for a in areas):
            continue
        g = shapely.make_valid(g)
        said = " ".join(tags.get(k) or "" for k in ("name", "operator", "description", "official_name"))
        rows["osm_id"].append(oid)
        rows["ref"].append(tags.get("ref") or tags.get("icao") or "")
        rows["name"].append(tags.get("name") or "")
        rows["surface"].append(tags.get("surface") or "")
        rows["roof"].append(int(on_roof(g, tags, buildings, tree)))
        rows["hospital"].append(int(bool(HOSPITAL.search(said)) or len(near.query(g, predicate="dwithin", distance=40)) > 0))
        rows["tags"].append(json.dumps(tags, ensure_ascii=False, sort_keys=True))
        geoms.append(shapely.to_wkb(g))
    write_layer(db, "osm_helipads", geoms, {k: np.array(v, dtype=int if k in ("roof", "hospital") else object) for k, v in rows.items()}, "Unknown", crs)
    return {o for o, r in zip(rows["osm_id"], rows["roof"]) if r}


def tidy(g, half_if_point: float, angle: float):
    """The outline to build: a mapped circle as a circle, a square as a square, anything else as it is; (shape, half)"""
    if g.area == 0:
        x, y = g.centroid.x, g.centroid.y
        return shapely.affinity.rotate(shapely.box(x - half_if_point, y - half_if_point, x + half_if_point, y + half_if_point), -angle), half_if_point
    if g.geom_type != "Polygon":
        g = max((p for p in shapely.get_parts(g) if p.geom_type == "Polygon"), key=lambda p: p.area)
    g = shapely.Polygon(g.exterior)
    x, y, half = middle(g)
    circle = shapely.minimum_bounding_radius(g)
    if g.area > 0.88 * math.pi * circle ** 2 and len(g.exterior.coords) > 9:
        return shapely.Point(g.centroid.x, g.centroid.y).buffer(math.sqrt(g.area / math.pi), quad_segs=12), math.sqrt(g.area / math.pi)
    box = shapely.minimum_rotated_rectangle(g)
    if box.geom_type == "Polygon" and g.area > 0.93 * box.area:
        return box, half
    return g.simplify(0.15), half


def direction(g) -> float:
    """Which way the H is read: along the side of the outline that is nearest to north"""
    if g.area == 0:
        return 0.0
    c = shapely.get_coordinates(shapely.minimum_rotated_rectangle(g))
    a = math.degrees(math.atan2(c[1][0] - c[0][0], c[1][1] - c[0][1]))
    return round((a + 45) % 90 - 45, 1)


def platforms(ws) -> list[dict]:
    """the platforms at sea inside the area"""
    d, out = region_path("overrides", "platforms"), []
    if not d or not d.is_dir():
        return out
    to = Transformer.from_crs("OGC:CRS84", ws.crs, always_xy=True)
    w, s, e, n = aoi_bbox(ws, 0.0)
    for f in sorted(d.glob("*.json")):
        for p in json.loads(f.read_text(encoding="utf-8"))["platforms"]:
            if w <= p["lon"] <= e and s <= p["lat"] <= n:
                x, y = to.transform(p["lon"], p["lat"])
                out.append({**p, "x": x, "y": y})
    return out


def helideck(p: dict) -> tuple[float, float]:
    """from the middle of a platform to that of its helideck (as in tiler/src/helipads.cpp)"""
    a, d = math.radians(p["heading"]), p["length"] / 2 - 4
    return d * math.sin(a), d * math.cos(a)


def run(ws, log) -> dict:
    from .osm import write_layer
    db = ws.db_path
    drop(db, LAYERS)
    houses, height = [], []
    for g, r in _rows(db, "osm_buildings", ["height", "levels", "ground_min"]):
        h = r["height"] if r["height"] and r["height"] > 0 else r["levels"] * 3.0 + 1.0 if r["levels"] and r["levels"] > 0 else 13.0
        if math.isfinite(r["ground_min"] or math.nan):
            houses.append(shapely.make_valid(g))
            height.append(float(r["ground_min"]) + float(h))
    tree = shapely.STRtree(houses)
    pads = {k: [] for k in ("osm_id", "ref", "name", "place", "surface", "label", "x", "y", "half", "deck", "roof", "angle", "inward", "hospital", "lit")}
    geoms, areas, count = [], [], {}

    def add(g, half, **row):
        geoms.append(shapely.to_wkb(g))
        for k in pads:
            pads[k].append(row.get(k, half if k == "half" else ""))
        count[row["place"]] = count.get(row["place"], 0) + 1

    sea = platforms(ws)
    for g, r in _rows(db, "osm_helipads"):
        at_sea = min((p for p in sea if math.hypot(p["x"] - g.centroid.x, p["y"] - g.centroid.y) < 250), default=None,
                     key=lambda p: math.hypot(p["x"] - g.centroid.x, p["y"] - g.centroid.y))
        if at_sea:                               # the map has the helideck of a platform: that is where it stands
            dx, dy = helideck(at_sea)
            at_sea["x"], at_sea["y"] = g.centroid.x - dx, g.centroid.y - dy
            continue
        tags = json.loads(r["tags"])
        below = [i for i in tree.query(g, predicate="intersects")]
        place = "roof" if r["roof"] and below else "field" if r["surface"] in NATURAL or "landing_site" in (tags.get("emergency") or "") else "ground"
        round_ = g.area == 0 or g.area > 0.9 * math.pi * shapely.minimum_bounding_radius(g) ** 2
        angle = direction(max((houses[i] for i in below), key=lambda b: shapely.intersection(b, g.buffer(1)).area) if place == "roof" and round_ else g) \
            if place == "roof" or not round_ else 0.0          # (a circle is read along the building it lies on)
        shape, half = tidy(g, POINT_HALF[place], angle)
        x, y, inner = middle(shape)
        if inner < 3:                            # (a mistake in the map)
            continue
        roof = max((height[i] for i in below if shapely.intersection(houses[i], shape).area > 4), default=math.nan)
        inward = 180.0                             # which way the rest of the roof is: the stairs go down there
        if place == "roof":
            rest = shapely.difference(shapely.union_all([houses[i] for i in below]), shapely.Point(x, y).buffer(inner))
            if rest.area > 20:
                u, v, _ = middle(max(shapely.get_parts(rest), key=lambda p: p.area))
                inward = math.degrees(math.atan2(u - x, v - y)) % 360
                inward = (round((inward - angle) / 90) * 90 + angle) % 360
        lit = tags.get("lit") == "yes" or tags.get("lit") != "no" and (bool(r["hospital"]) or place == "roof")
        add(shape, round(inner, 2), osm_id=r["osm_id"], ref=r["ref"], name=r["name"], place=place, surface=r["surface"], label="", x=x, y=y, angle=angle, inward=inward,
            deck=roof + DECK if place == "roof" else math.nan, roof=roof if place == "roof" else math.nan, hospital=int(r["hospital"]), lit=int(lit))
        if place != "roof":
            areas.append(shape.buffer(max(3.0, 0.25 * 2 * inner)))      # the safety area
    if sea:
        write_layer(db, "sea_platforms", [shapely.to_wkb(shapely.Point(p["x"], p["y"])) for p in sea],
                    {**{k: np.array([p[k] for p in sea], dtype=object) for k in ("id", "name")},
                     **{k: np.array([p[k] for p in sea], dtype=float) for k in ("heading", "length", "width", "deck", "pad")}}, "Point", ws.crs)
    if geoms:
        write_layer(db, "helipads", geoms, {k: np.array(v, dtype=float if k in ("x", "y", "half", "deck", "roof", "angle", "inward") else int if k in ("hospital", "lit") else object)
                                            for k, v in pads.items()}, "MultiPolygon", ws.crs)
    if areas:
        write_layer(db, "helipad_areas", [shapely.to_wkb(a) for a in areas], {"drop": np.array([DROP] * len(areas), dtype=object)}, "MultiPolygon", ws.crs)
    log(f"  helipads: {', '.join(f'{n} {k}' for k, n in sorted(count.items())) or 'none'}; {len(sea)} platforms at sea")
    return {"helipads": count, "platforms": len(sea)}
