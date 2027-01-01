"""OSM -> workspace GeoPackage (stands in for osm2pgsql + PostGIS, see journal).

Reads the Geofabrik regional .osm.pbf with GDAL's OSM driver, keeps whole features that intersect
the buffered AOI (like `osmium extract -p`), and writes only what the tiler needs, in the workspace CRS.
"""
from __future__ import annotations

import json
import re

import numpy as np
import pyogrio
import pyogrio.raw as R
import shapely
from pyproj import Transformer
from shapely.geometry import shape

from .. import config
from . import overture
from ..classes import ClassMap, parse_length
from ..grid import transform

TAG_RE = re.compile(r'"((?:[^"\\]|\\.)*)"=>"((?:[^"\\]|\\.)*)"')


def parse_other_tags(s) -> dict:
    if not s:
        return {}
    return {k.replace('\\"', '"'): v.replace('\\"', '"') for k, v in TAG_RE.findall(s)}


def read_layer(pbf, layer, bbox):
    meta, _, geoms, data = R.read(pbf, layer=layer, bbox=bbox)
    fields = list(meta["fields"])
    other = fields.index("other_tags") if "other_tags" in fields else None
    rows = []
    for i in range(len(geoms)):
        if geoms[i] is None:
            continue
        tags = {}
        for j, f in enumerate(fields):
            v = data[j][i]
            if j != other and v is not None and v != "":
                tags[f] = str(v)
        if other is not None:
            tags.update(parse_other_tags(data[other][i]))
        rows.append((geoms[i], tags))
    return rows


def write_layer(path, layer, geoms, cols: dict, geometry_type, crs: str):
    fields = list(cols.keys())
    data = [np.asarray(v) for v in cols.values()]
    R.write(path, geometry=np.array(geoms, dtype=object), field_data=data, fields=fields, layer=layer,
            driver="GPKG", geometry_type=geometry_type, crs=crs, promote_to_multi=geometry_type.startswith("Multi"))


# Street furniture and road-side objects kept as points: key -> accepted values ("*": any value).
FURNITURE = {
    "highway": {"street_lamp", "bus_stop", "give_way", "stop", "traffic_signals", "crossing", "speed_camera",
                "milestone"},
    "amenity": {"bench", "waste_basket", "recycling", "drinking_water", "fountain", "post_box", "letter_box",
                "telephone", "bicycle_parking", "shelter", "waste_disposal", "vending_machine", "clock", "charging_station", "atm"},
    "leisure": {"picnic_table"},
    "tourism": {"information", "picnic_site"},
    "barrier": {"gate", "lift_gate", "swing_gate", "bollard", "kissing_gate", "turnstile", "block"},
    "power": {"pole", "tower"},
    "man_made": {"street_cabinet", "utility_pole", "flagpole", "surveillance", "water_tap"},
    "emergency": {"fire_hydrant", "defibrillator", "phone"},
    "advertising": {"column", "billboard", "board"},
    "traffic_sign": {"*"},
}


def furniture_kind(tags: dict):
    """'key=value' of the first furniture tag of a node, or None."""
    for k, values in FURNITURE.items():
        v = tags.get(k)
        if v and ("*" in values or v in values):
            return f"{k}={v}" if "*" not in values else k
    return None


# Airports (OSM aeroway=*): lines (runways, stopways, taxiways, stand lead-in lines), areas (aprons, helipads, the
# aerodrome) and points (thresholds, holding positions, lights, windsocks, gates). Full widths in metres when not tagged.
AEROWAY_LINES = {"runway": 45.0, "stopway": 45.0, "taxiway": 23.0, "taxilane": 15.0, "parking_position": 0.0}
AEROWAY_AREAS = {"apron", "helipad", "aerodrome", "runway", "taxiway"}
AEROWAY_POINTS = {"threshold", "holding_position", "navigationaid", "windsock", "parking_position", "papi", "gate"}


# Power lines (OSM power=line / minor_line, and overhead power=cable) and the supports they hang from. Towers and poles
# that carry a mapped line go to osm_power_supports (the tiler's power layer draws them with the line); the others
# stay street furniture.
POWER_LINES = {"line", "minor_line", "cable"}
POWER_SUPPORTS = {"tower", "pole", "portal", "terminal"}


def parse_voltage(v) -> float:
    """OSM voltage=* ('400000', '220000;66000', '15 kV') -> the highest, in volts; NaN when absent or unparsable."""
    best = np.nan
    for part in str(v or "").replace(",", ";").split(";"):
        part = part.strip().lower()
        scale = 1.0
        if part.endswith("kv"):
            part, scale = part[:-2].strip(), 1000.0
        elif part.endswith("v"):
            part = part[:-1].strip()
        try:
            x = float(part) * scale
        except ValueError:
            continue
        if x > 0 and not (x <= best):
            best = x
    return best


def power_line_row(tags: dict):
    """Fields of an overhead power line, or None (not a power line, or underground / underwater)."""
    kind = tags.get("power")
    if kind not in POWER_LINES:
        return None
    location = tags.get("location", "")
    if kind == "cable" and location not in ("overhead", "outdoor"):
        return None  # power=cable is underground unless tagged otherwise
    if location in ("underground", "underwater", "indoor") or tags.get("tunnel", "no") != "no":
        return None
    return {"power": kind, "voltage": parse_voltage(tags.get("voltage")),
            "cables": _f(parse_length(tags.get("cables"))), "circuits": _f(parse_length(tags.get("circuits"))),
            "wires": tags.get("wires") or "", "name": tags.get("name") or "", "operator": tags.get("operator") or "",
            "line": tags.get("line") or ""}


# Railways drawn by the tiler's rail layer (abandoned, razed, proposed and construction are not). Metro lines are
# underground unless they are on a bridge or tagged above ground.
RAILWAYS = {"rail", "light_rail", "narrow_gauge", "tram", "subway", "monorail", "funicular", "preserved"}


def railway_row(tags: dict):
    """Fields of a railway track, or None (not a drawn railway, or a metro line underground)."""
    kind = tags.get("railway")
    if kind not in RAILWAYS:
        return None
    bridge = "" if tags.get("bridge", "no") == "no" else tags["bridge"]
    tunnel = "" if tags.get("tunnel", "no") == "no" else tags["tunnel"]
    if kind == "subway" and not bridge and tags.get("location") not in ("overground", "overhead", "surface"):
        return None
    if tags.get("location") == "underground" and not tunnel:
        tunnel = "yes"
    gauge = parse_length(str(tags.get("gauge") or "").split(";")[0])
    return {"railway": kind, "name": tags.get("name") or "", "usage": tags.get("usage") or "",
            "service": tags.get("service") or "", "gauge": _f(gauge), "electrified": tags.get("electrified") or "",
            "voltage": parse_voltage(tags.get("voltage")), "tracks": _f(parse_length(tags.get("tracks"))),
            "bridge": bridge, "tunnel": tunnel, "layer": _int_or_nan(tags.get("layer"))}


# Walls, fences and hedges (OSM barrier=*): default heights in metres when not tagged.
BARRIERS = {"wall": 1.8, "fence": 1.5, "hedge": 1.4, "retaining_wall": 1.5, "city_wall": 6.0, "guard_rail": 0.75,
            "jersey_barrier": 0.8}


def barrier_row(tags: dict):
    kind = tags.get("barrier")
    if kind not in BARRIERS or transport_kind(tags) == "noise_barrier":
        return None
    h = parse_length(tags.get("height"))
    return {"barrier": kind, "height": float(h) if h and 0.2 <= h <= 25 else BARRIERS[kind],
            "material": tags.get("material") or tags.get("wall") or "", "fence_type": tags.get("fence_type") or "",
            "name": tags.get("name") or ""}


# Energy: power plants and generators (solar fields, wind turbines) and substations, areas and points.
ENERGY = {"plant", "generator", "substation"}


def energy_row(tags: dict):
    kind = tags.get("power")
    if kind not in ENERGY:
        return None
    source = tags.get("plant:source") or tags.get("generator:source") or ""
    return {"power": kind, "source": source.split(";")[0],
            "method": tags.get("plant:method") or tags.get("generator:method") or "",
            "substation": tags.get("substation") or "", "voltage": parse_voltage(tags.get("voltage")),
            "height": _f(parse_length(tags.get("height"))),
            "rotor_diameter": _f(parse_length(tags.get("rotor:diameter"))),
            "name": tags.get("name") or "", "operator": tags.get("operator") or ""}


# Masts, towers and chimneys drawn by the tiler's masts layer. Of the towers, those for communication (tower:type) and
# those without a type; the others (observation, lighting, cooling, bell towers...) look too different.
MASTS = {"mast", "tower", "communications_tower", "chimney", "water_tower"}


def mast_row(tags: dict):
    kind = tags.get("man_made")
    if tags.get("building", "no") != "no" and kind in ("tower", "mast"):
        return None         # (a building with a mast on it; of the others the building goes: step forms)
    if kind not in MASTS:
        return None
    if kind in ("tower", "mast") and tags.get("tower:type", "communication") not in ("communication", "radio", "radar"):
        return None
    return {"kind": kind, "height": _f(parse_length(tags.get("height"))),
            "construction": tags.get("tower:construction") or tags.get("mast:construction") or "",
            "name": tags.get("name") or "", "operator": tags.get("operator") or ""}


# Ports and industry: tanks, silos, cranes, conveyors, pipelines above ground. The build step industry (build/industry.py)
# decides what each one looks like and the tiler's industry layer draws it.
INDUSTRY = {("man_made", "storage_tank"): "storage_tank", ("building", "storage_tank"): "storage_tank",
            ("man_made", "silo"): "silo", ("building", "silo"): "silo", ("man_made", "gasometer"): "gasometer",
            ("man_made", "crane"): "crane", ("man_made", "goods_conveyor"): "conveyor", ("man_made", "pipeline"): "pipeline",
            ("tower:type", "cooling"): "cooling_tower", ("building", "cooling_tower"): "cooling_tower",
            ("tower:type", "lighting"): "light_mast", ("man_made", "flare"): "flare", ("amenity", "ferry_terminal"): "ferry_terminal"}
ABANDONED = ("abandoned", "demolished", "removed", "razed")


def industry_kind(tags: dict):
    """What a feature is in a port or a works, or None. Pipelines only where they are said to run above the ground."""
    kind = next((w for (k, v), w in INDUSTRY.items() if tags.get(k) == v), None)
    location = tags.get("location", "")
    if kind is None or location in ("underground", "underwater", "indoor", "roof") or any(tags.get(k) == "yes" for k in ABANDONED):
        return None
    if kind == "pipeline" and (location not in ("overground", "overhead") or tags.get("tunnel", "no") != "no"):
        return None
    return kind


# What railways and motorways have besides tracks and lanes. The build steps stations and motorway decide what stands where, and the
# tiler's layers of the same names draw it.
TRANSPORT = {("railway", "platform"): "platform", ("railway", "platform_edge"): None, ("railway", "station"): "station", ("railway", "halt"): "station",
             ("public_transport", "station"): "station", ("landuse", "railway"): "railway_land", ("railway", "signal"): "signal", ("railway", "buffer_stop"): "buffer_stop",
             ("barrier", "toll_booth"): "toll_booth", ("highway", "motorway_junction"): "motorway_junction", ("amenity", "fuel"): "fuel",
             ("wall", "noise_barrier"): "noise_barrier", ("barrier", "noise_barrier"): "noise_barrier"}
RAIL_STATIONS = ("train", "light_rail", "railway")      # what makes a public_transport=station one of the railway


def transport_kind(tags: dict):
    """What a feature is for a railway or a motorway, or None: also for all that lies below ground."""
    kind = next((w for (k, v), w in TRANSPORT.items() if tags.get(k) == v), None)
    if tags.get("public_transport") == "platform" and any(tags.get(k) == "yes" for k in RAIL_STATIONS):
        kind = "platform"
    if kind is None or tags.get("location") in ("underground", "indoor") or tags.get("tunnel", "no") != "no" or any(tags.get(k) == "yes" for k in ABANDONED):
        return None
    if kind in ("platform", "station") and (tags.get("station") == "subway" or tags.get("subway") == "yes" and tags.get("train") != "yes"
                                            or (_int_or_nan(tags.get("layer")) < 0 and tags.get("covered") != "no") or tags.get("indoor", "no") not in ("no", "area")):
        return None
    if kind == "station" and tags.get("public_transport") == "station" and tags.get("railway") not in ("station", "halt") and not any(tags.get(k) == "yes" for k in RAIL_STATIONS):
        return None                 # (a bus station)
    return kind


# Sports grounds, playgrounds, golf, camping and building sites: the build step grounds decides what stands on them.
GROUNDS = {("leisure", "pitch"): "pitch", ("leisure", "track"): "track", ("leisure", "playground"): "playground",
           ("leisure", "fitness_station"): "gym", ("leisure", "golf_course"): "golf_course", ("golf", "green"): "golf_green",
           ("golf", "fairway"): "golf_fairway", ("golf", "tee"): "golf_tee", ("golf", "bunker"): "golf_bunker", ("golf", "hole"): "golf_hole",
           ("tourism", "camp_site"): "camp", ("tourism", "caravan_site"): "camp", ("tourism", "camp_pitch"): "camp_pitch",
           ("building", "bullring"): "bullring", ("leisure", "bullring"): "bullring", ("leisure", "stadium"): "stadium",
           ("landuse", "construction"): "site", ("building", "construction"): "frame"}


def ground_kind(tags: dict):
    """What a feature is for the layers sports and sites, or None: in the open air and in use."""
    kind = next((w for (k, v), w in GROUNDS.items() if tags.get(k) == v), None)
    if kind is None and tags.get("playground") not in (None, "", "no", "yes"):
        kind = "play_item"
    if kind is None or tags.get("location") in ("underground", "indoor", "roof", "rooftop") or tags.get("indoor", "no") not in ("no", "") \
            or any(tags.get(k) == "yes" for k in ABANDONED) or (kind not in ("site", "frame") and tags.get("building", "no") not in ("no", "bullring")):
        return None
    if kind == "bullring" or (kind in ("pitch", "stadium") and tags.get("sport") in ("bullfighting", "bull_fighting")):
        return "bullring"
    return kind


# The working countryside (build/countryside.py puts machines, heaps, fences and birds there).
RURAL = {("landuse", "farmyard"): "farmyard", ("landuse", "quarry"): "quarry", ("man_made", "cutline"): "cutline", ("cutline", "firebreak"): "cutline",
         ("landuse", "meadow"): "pasture", ("natural", "grassland"): "pasture", ("landuse", "animal_keeping"): "pasture",
         ("man_made", "water_well"): "well", ("amenity", "watering_place"): "trough", ("man_made", "beehive"): "beehives", ("landuse", "apiary"): "beehives",
         ("place", "square"): "square",
         # places with things of their own (build/places.py)
         ("landuse", "cemetery"): "cemetery", ("amenity", "grave_yard"): "cemetery", ("natural", "beach"): "beach", ("landuse", "salt_pond"): "salt_pond",
         ("industrial", "salt_ponds"): "salt_works", ("landuse", "landfill"): "landfill", ("man_made", "windmill"): "windmill", ("historic", "windmill"): "windmill",
         ("aerialway", "pylon"): "lift_pylon", ("aerialway", "station"): "lift_station"}
LIFTS = {"cable_car", "gondola", "mixed_lift", "chair_lift", "drag_lift", "t-bar", "j-bar", "platter", "rope_tow"}   # aerialway=


def rural_kind(tags: dict):
    if any(tags.get(k) == "yes" for k in (*ABANDONED, "disused")) or tags.get("location") in ("underground", "indoor"):
        return None
    if tags.get("aerialway") in LIFTS:
        return "lift"
    return next((w for (k, v), w in RURAL.items() if tags.get(k) == v), None)


# Dams, weirs, piers, breakwaters, groynes and quays: lines and areas, drawn by the tiler's waterworks layer.
WATERWORKS = {("waterway", "dam"): "dam", ("man_made", "dam"): "dam", ("waterway", "weir"): "weir",
              ("man_made", "pier"): "pier", ("waterway", "pontoon"): "pier", ("man_made", "breakwater"): "breakwater",
              ("man_made", "groyne"): "groyne", ("man_made", "quay"): "quay"}


def waterworks_row(tags: dict):
    """Fields of a dam, weir, pier, breakwater, groyne or quay, or None. Heights and levels stay NaN when not tagged."""
    kind = next((w for (k, v), w in WATERWORKS.items() if tags.get(k) == v), None)
    if kind is None or tags.get("location") in ("underground", "underwater"):
        return None
    h, w = parse_length(tags.get("height")), parse_length(tags.get("width") or tags.get("est_width"))
    return {"kind": kind, "name": tags.get("name") or "", "height": float(h) if h and 0 < h <= 300 else np.nan,
            "width": float(w) if w and 0.3 <= w <= 200 else np.nan, "crest_m": _f(parse_length(tags.get("ele"))),
            "material": (tags.get("material") or "").split(";")[0], "surface": tags.get("surface") or "",
            "dam_type": (tags.get("dam:type") or "").split(";")[0],
            "floating": "yes" if tags.get("floating") == "yes" or tags.get("waterway") == "pontoon" else "",
            "highway": tags.get("highway") or "", "lit": tags.get("lit") or ""}


def intermittent(tags: dict) -> str:
    """"yes" when OSM says the water is not always there (intermittent=yes, seasonal=yes or a month list), else ""."""
    if tags.get("intermittent") == "yes" or tags.get("water") == "intermittent":
        return "yes"
    seasonal = tags.get("seasonal")
    return "yes" if seasonal and seasonal != "no" else ""


SAME_TREE = 4.0   # m between a tree of the map and the one that the city counted


def counted_trees(ws, geoms: list, cols: dict, log) -> tuple[list, dict]:
    """The trees that a city has counted one by one (raw/city_trees/*.geojson: points in WGS84 with species, height, ref) join those of the
    map, with `counted` = 1; where both have a tree, the city's stays."""
    files = sorted(ws.p("raw", "city_trees").glob("*.geojson"))
    if not files:
        return geoms, cols
    to = Transformer.from_crs("OGC:CRS84", ws.crs, always_xy=True)
    rows, credits = [], ws.manifest.setdefault("attribution", [])
    for f in files:
        doc = json.loads(f.read_text(encoding="utf-8"))
        rows += doc["features"]
        if doc["features"] and doc.get("credit") and doc["credit"] not in credits:
            credits.append(doc["credit"])
    if not rows:
        return geoms, cols
    xy = np.array([r["geometry"]["coordinates"][:2] for r in rows], float)
    points = shapely.points(*to.transform(xy[:, 0], xy[:, 1]))
    old = shapely.from_wkb(np.array(geoms, dtype=object)) if geoms else np.empty(0, object)
    twice = set(shapely.STRtree(points).query(old, predicate="dwithin", distance=SAME_TREE)[0].tolist()) if len(old) else set()
    stay = [i for i in range(len(geoms)) if i not in twice]
    out = {k: [v[i] for i in stay] for k, v in cols.items()}
    for r in rows:
        p = r["properties"]
        out["osm_id"].append(str(p.get("ref") or ""))
        out["leaf_type"].append("")
        out["species"].append(p.get("species") or "")
        out["height"].append(_f(p.get("height")))
        out["counted"].append(1.0)
    log(f"  {len(rows)} trees counted by the city, {len(stay)} more on the map ({len(twice)} on both)")
    return [geoms[i] for i in stay] + [shapely.to_wkb(p) for p in points], out


# m: as near as this, an object of the map is one that the city has listed
SAME_OBJECT = {"highway=street_lamp": 25.0, "traffic_sign": 40.0, "highway=stop": 40.0, "highway=give_way": 40.0, "highway=traffic_signals": 30.0}


def listed_objects(ws, geoms: list, cols: dict, log) -> tuple[list, dict]:
    """The lamps, signs, benches... that a city has listed (raw/city_objects/*.geojson: points in WGS84 with kind, tags, ref) join those of the
    map. Column `listed`: "city" for them, and "twice" for an object of the map that is one of theirs: it is not drawn, but the streets still
    learn from it where a junction has lights or a stop sign."""
    cols = {**cols, "listed": [""] * len(geoms)}
    rows, credits = [], ws.manifest.setdefault("attribution", [])
    for f in sorted(ws.p("raw", "city_objects").glob("*.geojson")):
        doc = json.loads(f.read_text(encoding="utf-8"))
        rows += doc["features"]
        if doc["features"] and doc.get("credit") and doc["credit"] not in credits:
            credits.append(doc["credit"])
    if not rows:
        return geoms, cols
    to = Transformer.from_crs("OGC:CRS84", ws.crs, always_xy=True)
    xy = np.array([r["geometry"]["coordinates"][:2] for r in rows], float)
    points = shapely.points(*to.transform(xy[:, 0], xy[:, 1]))
    kinds = np.array([r["properties"]["kind"] for r in rows], object)
    old = shapely.from_wkb(np.array(geoms, dtype=object)) if geoms else np.empty(0, object)
    mine = np.array([{"highway=stop": "traffic_sign", "highway=give_way": "traffic_sign"}.get(k, k) for k in cols["kind"]], object)
    for k in set(kinds):
        here = np.flatnonzero(mine == k)
        if len(here):
            near = shapely.STRtree(points[kinds == k]).query(old[here], predicate="dwithin", distance=SAME_OBJECT.get(k, 12.0))[0]
            for i in here[np.unique(near)]:
                cols["listed"][i] = "twice"
    for r in rows:
        p = r["properties"]
        for c, v in {"osm_id": str(p.get("ref") or ""), "kind": p["kind"], "name": "", "tags": json.dumps(p.get("tags") or {}, ensure_ascii=False, sort_keys=True), "listed": "city"}.items():
            cols[c].append(v)
    log(f"  {len(rows)} street objects listed by the city; {cols['listed'].count('twice')} of the map are among them")
    return geoms + [shapely.to_wkb(p) for p in points], cols


def turn_restrictions(pbf, log) -> list:
    """Forbidden and only allowed turns (relations type=restriction) as [((x, y) just before the junction, (x, y) of it, (x, y) just
    after, "no" or "only")], WGS84. GDAL gives relations without the roles of their members, so this reads the file with osmium."""
    try:
        import osmium
    except ImportError:
        log("  turn restrictions left out: pip install osmium")
        return []
    rules = []
    for r in osmium.FileProcessor(str(pbf), osmium.osm.RELATION).with_filter(osmium.filter.KeyFilter("restriction", "restriction:motorcar", "restriction:motor_vehicle")):
        t = dict(r.tags)
        kind = t.get("restriction") or t.get("restriction:motorcar") or t.get("restriction:motor_vehicle") or ""
        part = {}
        for m in r.members:
            part.setdefault(m.role, []).append((m.type, m.ref))
        via = part.get("via", [])
        if kind.partition("_")[0] in ("no", "only") and len(via) == 1 and via[0][0] == "n" and "motorcar" not in t.get("except", ""):
            rules += [(a[1], via[0][1], b[1], kind.partition("_")[0]) for a in part.get("from", []) for b in part.get("to", []) if a[0] == b[0] == "w"]
    if not rules:
        return []
    want = {w for a, _, b, _ in rules for w in (a, b)}
    ways = {}
    for w in osmium.FileProcessor(str(pbf), osmium.osm.NODE | osmium.osm.WAY).with_locations().with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)) \
            .with_filter(osmium.filter.IdFilter(want)):
        ways[w.id] = [(n.ref, n.lon, n.lat) for n in w.nodes if n.location.valid()]

    def beside(way, node):
        w = ways.get(way, [])
        k = next((i for i, n in enumerate(w) if n[0] == node), None)
        if k is None or len(w) < 2 or 0 < k < len(w) - 1:
            return None                          # (a way that goes on past the junction does not say from which side)
        return w[k][1:], w[1 if k == 0 else k - 1][1:]
    out = []
    for a, via, b, kind in rules:
        p, q = beside(a, via), beside(b, via)
        if p and q:
            out.append((p[1], p[0], q[1], kind))
    return out


# highway=* values kept in osm_paths
PATHS = {"footway", "path", "steps", "cycleway", "bridleway", "corridor"}


def tags_json(tags: dict) -> str:
    """Every tag of a feature, for readers that need more than the columns (the detailed districts)."""
    return json.dumps({k: v for k, v in tags.items() if k not in ("osm_id", "osm_way_id")}, ensure_ascii=False, sort_keys=True)


def _vkey(x, y):
    return (round(float(x), 2), round(float(y), 2))


def _f(v):
    return np.nan if v is None else float(v)


def _int_or_nan(v):
    """OSM layer=* ('-1', '2', '1;2') -> float, NaN when absent or unparsable."""
    try:
        return float(int(str(v).split(";")[0].strip())) if v not in (None, "") else np.nan
    except ValueError:
        return np.nan


def run(ws, log) -> dict:
    from . import forms     # (it writes its tables with write_layer above)
    pbfs = sorted(ws.p("raw", "osm").glob("*.osm.pbf"))
    folder = ws.p("raw", "overture")
    if pbfs:
        pbf = pbfs[-1]
        source, read = pbf.name, lambda layer: read_layer(pbf, layer, bbox)
        turns = lambda: turn_restrictions(pbf, log)
    elif overture.available(folder):
        source, read = "Overture Maps", lambda layer: overture.read_layer(folder, layer)
        turns = lambda: overture.restrictions(folder)
        credits = ws.manifest.setdefault("attribution", [])
        if config.OVERTURE_ATTRIBUTION not in credits:
            credits.append(config.OVERTURE_ATTRIBUTION)
    else:
        raise RuntimeError("no OSM extract; run fetch first (or fetch --only overture)")
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buf_geo = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    to_w = Transformer.from_crs(config.GEO_CRS, ws.crs, always_xy=True)
    buf_w = transform(to_w, buf_geo)
    shapely.prepare(buf_w)
    bbox = buf_geo.bounds
    cm = ClassMap(ws.classes())
    pyogrio.set_gdal_config_options({"OSM_MAX_TMPFILE_SIZE": "2000", "OGR_INTERLEAVED_READING": None})

    def project(wkb):
        g = shapely.from_wkb(wkb)
        g = shapely.transform(g, lambda xy: np.column_stack(to_w.transform(xy[:, 0], xy[:, 1])))
        return g if g.intersects(buf_w) else None

    db = ws.db_path
    db.parent.mkdir(exist_ok=True)
    if db.exists():
        db.unlink()

    # ---- polygons: buildings, land polygons, water polygons ----------------------------------
    log(f"  reading multipolygons from {source} (bbox {', '.join(f'{v:.3f}' for v in bbox)})")
    b_geom, b = [], {k: [] for k in ("osm_id", "building", "name", "height", "levels", "min_height",
                                     "roof_shape", "area_m2", "part_of", "roof_height", "roof_material", "roof_colour",
                                     "material", "colour")}
    l_geom, l = [], {k: [] for k in ("osm_id", "class_id", "grp", "tag", "name", "area_m2", "intermittent", "tags")}
    a_geom, a = [], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface")}
    pads, hospitals = [], []                        # helipads (shape, tags), for the build step helipads
    gh_geom, gh = [], {k: [] for k in ("osm_id", "kind", "name", "height", "area_m2")}
    en_geom, en = [], {k: [] for k in ("osm_id", "power", "source", "method", "substation", "voltage", "height",
                                       "rotor_diameter", "name", "operator", "area_m2")}
    sp_geom, sp = [], {k: [] for k in ("osm_id", "name", "access")}
    ba_geom, ba = [], {k: [] for k in ("osm_id", "barrier", "height", "material", "fence_type", "name")}
    ww_fields = ("osm_id", "kind", "name", "height", "width", "crest_m", "material", "surface", "dam_type", "floating",
                 "highway", "lit")
    wl_geom, wl = [], {k: [] for k in ww_fields}
    wa_geom, wa = [], {k: [] for k in ww_fields}

    def add_waterworks(geoms, cols, g, oid, row):
        geoms.append(shapely.to_wkb(g))
        cols["osm_id"].append(oid)
        for k, v in row.items():
            cols[k].append(v)

    industry = {t: ([], {k: [] for k in ("osm_id", "kind", "tags")}) for t in ("MultiPolygon", "LineString", "Point")}

    def add_industry(table, g, oid, kind, tags):
        geoms, cols = industry[table]
        geoms.append(shapely.to_wkb(g))
        cols["osm_id"].append(oid)
        cols["kind"].append(kind)
        cols["tags"].append(tags_json(tags))

    transport = {t: ([], {k: [] for k in ("osm_id", "kind", "name", "tags")}) for t in ("MultiPolygon", "LineString", "Point")}

    def add_transport(table, g, oid, kind, tags):
        geoms, cols = transport[table]
        geoms.append(shapely.to_wkb(g))
        for k, v in (("osm_id", oid), ("kind", kind), ("name", tags.get("name") or ""), ("tags", tags_json(tags))):
            cols[k].append(v)

    grounds = {t: ([], {k: [] for k in ("osm_id", "kind", "tags")}) for t in ("MultiPolygon", "LineString", "Point")}

    def add_ground(table, g, oid, kind, tags):
        geoms, cols = grounds[table]
        geoms.append(shapely.to_wkb(g))
        cols["osm_id"].append(oid)
        cols["kind"].append(kind)
        cols["tags"].append(tags_json(tags))

    rural = {t: ([], {k: [] for k in ("osm_id", "kind", "tags")}) for t in ("MultiPolygon", "LineString", "Point")}

    def add_rural(table, g, oid, kind, tags):
        geoms, cols = rural[table]
        geoms.append(shapely.to_wkb(g))
        for k, v in {"osm_id": oid, "kind": kind, "tags": tags_json(tags)}.items():
            cols[k].append(v)

    ma_geom, ma = [], {k: [] for k in ("osm_id", "kind", "height", "construction", "name", "operator")}

    def add_mast(g, oid, row):
        ma_geom.append(shapely.to_wkb(g))
        ma["osm_id"].append(oid)
        for k, v in row.items():
            ma[k].append(v)

    to_geom, to = [], {k: [] for k in forms.TOWER_FIELDS}

    def add_energy(g, oid, row):
        en_geom.append(shapely.to_wkb(g))
        en["osm_id"].append(oid)
        for k, v in row.items():
            en[k].append(v)
        en["area_m2"].append(g.area)

    def add_barrier(g, oid, row):
        ba_geom.append(shapely.to_wkb(g))
        ba["osm_id"].append(oid)
        for k, v in row.items():
            ba[k].append(v)

    polygons = read("multipolygons")
    element = lambda t: f"r{t['osm_id']}" if t.get("osm_id") else f"w{t.get('osm_way_id')}"
    # dams that are also tagged building=*: drawn as dams only (Overture lists them once more, as a building)
    dam_ids = {element(t) for _, t in polygons if (waterworks_row(t) or {}).get("kind") in ("dam", "weir")}
    for wkb, tags in polygons:
        g = project(wkb)
        if g is None or g.is_empty:
            continue
        if not g.is_valid:
            g = shapely.make_valid(g)
            g = shapely.MultiPolygon([p for p in getattr(g, "geoms", [g]) if p.geom_type == "Polygon"]) \
                if g.geom_type != "Polygon" else g
            if g.is_empty:
                continue
        # OSM ids are prefixed with their element type: n<node>, w<way>, r<relation>
        oid = element(tags)
        wrow = waterworks_row(tags)
        if wrow:
            add_waterworks(wa_geom, wa, g, oid, wrow)
        if oid in dam_ids and tags.get("building"):
            continue
        erow = energy_row(tags)
        if erow:
            add_energy(g, oid, erow)
        mrow = mast_row(tags)
        if mrow:
            add_mast(shapely.centroid(g), oid, mrow)
        if trow := forms.tower_row(tags):
            to_geom.append(shapely.to_wkb(g))
            for k, v in {"osm_id": oid, **trow}.items():
                to[k].append(v)
        if ikind := industry_kind(tags):  # (one that is a building too stays one: the tiler draws only the tank)
            add_industry("MultiPolygon", g, oid, ikind, tags)
        if tkind := transport_kind(tags):
            add_transport("MultiPolygon", g, oid, tkind, tags)
        if gkind := ground_kind(tags):
            add_ground("MultiPolygon", g, oid, gkind, tags)
        if (kind := rural_kind(tags)) and (not tags.get("building") or kind in ("windmill", "lift_station")):
            add_rural("MultiPolygon", g, oid, kind, tags)
        brow = barrier_row(tags)
        if brow:  # a closed wall / hedge mapped as an area: its outline
            add_barrier(shapely.boundary(g), oid, brow)
        if tags.get("building") == "greenhouse" or tags.get("landuse") == "greenhouse_horticulture":
            gh_geom.append(shapely.to_wkb(g))
            gh["osm_id"].append(oid)
            gh["kind"].append("building" if tags.get("building") == "greenhouse" else "landuse")
            gh["name"].append(tags.get("name") or "")
            gh["height"].append(_f(parse_length(tags.get("height"))))
            gh["area_m2"].append(g.area)
            if tags.get("building") == "greenhouse":
                continue  # drawn by the greenhouses layer, not as a building
        aero = tags.get("aeroway") or tags.get("area:aeroway")
        if tags.get("amenity") == "hospital" or tags.get("healthcare") == "hospital" or tags.get("building") == "hospital":
            hospitals.append(g)
        if aero == "helipad":
            pads.append((oid, g, tags))
        if aero in AEROWAY_AREAS:
            a_geom.append(shapely.to_wkb(g))
            a["osm_id"].append(oid)
            a["aeroway"].append(aero)
            a["ref"].append(tags.get("ref") or "")
            a["name"].append(tags.get("name") or "")
            a["surface"].append(tags.get("surface") or "")
        if tags.get("building") and tags.get("building") != "no":
            levels = parse_length(tags.get("building:levels"))
            b_geom.append(shapely.to_wkb(g))
            b["osm_id"].append(oid)
            b["building"].append(tags.get("building"))
            b["name"].append(tags.get("name") or "")
            b["height"].append(_f(parse_length(tags.get("height"))))
            b["levels"].append(_f(levels))
            b["min_height"].append(_f(parse_length(tags.get("min_height"))))
            b["roof_shape"].append(tags.get("roof:shape") or "")
            b["roof_height"].append(_f(parse_length(tags.get("roof:height"))))
            b["roof_material"].append(tags.get("roof:material") or "")
            b["roof_colour"].append(tags.get("roof:colour") or "")
            b["material"].append(tags.get("building:material") or "")
            b["colour"].append(tags.get("building:colour") or "")
            b["area_m2"].append(g.area)
            b["part_of"].append(tags.get("overture:building") or "")  # rows with the same value are parts of one building
            continue
        if tags.get("leisure") == "swimming_pool" and tags.get("location") not in ("indoor", "roof", "rooftop") and tags.get("indoor", "no") == "no":
            sp_geom.append(shapely.to_wkb(g))
            for k, v in {"osm_id": oid, "name": tags.get("name") or "", "access": tags.get("access") or ""}.items():
                sp[k].append(v)
        m = cm.osm_polygon_class(tags)
        if m:
            cls, grp = m
            key = next((f"{k}={tags[k]}" for k in ("natural", "landuse", "water", "waterway", "amenity",
                                                    "leisure", "highway", "area:highway") if k in tags), "")
            l_geom.append(shapely.to_wkb(g))
            l["osm_id"].append(oid)
            l["class_id"].append(cls)
            l["grp"].append(grp)
            l["tag"].append(key)
            l["name"].append(tags.get("name") or "")
            l["area_m2"].append(g.area)
            l["intermittent"].append(intermittent(tags))
            l["tags"].append(tags_json(tags))
    write_layer(db, "osm_buildings", b_geom,
                {k: np.array(v, dtype=object if k in ("osm_id", "building", "name", "roof_shape", "part_of", "roof_material",
                                                       "roof_colour", "material", "colour") else float)
                 for k, v in b.items()}, "MultiPolygon", ws.crs)
    write_layer(db, "osm_land", l_geom,
                {k: np.array(v, dtype=object if k in ("osm_id", "grp", "tag", "name", "intermittent", "tags") else
                             (np.int32 if k == "class_id" else float)) for k, v in l.items()}, "MultiPolygon", ws.crs)

    # ---- lines: roads, waterways ------------------------------------------------------------------
    log("  reading lines")
    r_geom, r = [], {k: [] for k in ("osm_id", "highway", "name", "width", "lanes", "surface", "bridge", "tunnel", "layer",
                                    "oneway", "tags")}
    # ways that are not drawn as roads (footways, steps, cycleways...): where people walk, for the detailed districts
    p_geom, pt = [], {k: [] for k in ("osm_id", "highway", "name", "tags")}
    w_geom, wv = [], {k: [] for k in ("osm_id", "waterway", "name", "width", "intermittent")}
    ae_geom, ae = [], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface", "runway", "width")}
    pw_geom, pw = [], {k: [] for k in ("osm_id", "power", "voltage", "cables", "circuits", "wires", "name", "operator", "line")}
    power_vertices = set()  # line vertices (workspace CRS, cm): the nodes that can be supports
    rl_geom, rl = [], {k: [] for k in ("osm_id", "railway", "name", "usage", "service", "gauge", "electrified", "voltage",
                                       "tracks", "bridge", "tunnel", "layer")}
    for wkb, tags in read("lines"):
        g = project(wkb)
        if g is None:
            continue
        oid = f"w{tags.get('osm_id')}"
        wrow = waterworks_row(tags) if g.geom_type == "LineString" else None
        if wrow:  # (goes on: the way can be a road or a footway too)
            # GDAL keeps closed ways without area=yes as lines: man_made and waterway are not among its area keys
            poly = shapely.make_valid(shapely.Polygon(g.coords)) if g.is_closed and len(g.coords) >= 4 \
                and tags.get("area") != "no" else None
            parts = [p for p in shapely.get_parts(poly) if p.geom_type in ("Polygon", "MultiPolygon")] if poly else []
            if parts:
                add_waterworks(wa_geom, wa, shapely.union_all(parts), oid, wrow)
            else:
                add_waterworks(wl_geom, wl, g, oid, wrow)
        if g.geom_type == "LineString" and (gkind := ground_kind(tags)):
            add_ground("LineString", g, oid, gkind, tags)
            continue
        ikind = industry_kind(tags) if g.geom_type == "LineString" else None
        if ikind in ("pipeline", "conveyor"):
            add_industry("LineString", g, oid, ikind, tags)
            continue
        if ikind:  # a closed way that GDAL keeps as a line, or a crane as the line of its rails or its bridge
            poly = shapely.make_valid(shapely.Polygon(g.coords)) if g.is_closed and len(g.coords) >= 4 else None
            if poly is not None and poly.geom_type in ("Polygon", "MultiPolygon"):
                add_industry("MultiPolygon", poly, oid, ikind, tags)
            else:
                add_industry("LineString", g, oid, ikind, tags)
            continue
        if g.geom_type == "LineString" and (kind := rural_kind(tags)) in ("cutline", "lift"):
            add_rural("LineString", g, oid, kind, tags)
        tkind = transport_kind(tags) if g.geom_type == "LineString" and not tags.get("highway") else None
        if tkind:
            poly = shapely.make_valid(shapely.Polygon(g.coords)) if g.is_closed and len(g.coords) >= 4 and tkind != "noise_barrier" else None
            if poly is not None and poly.geom_type in ("Polygon", "MultiPolygon"):
                add_transport("MultiPolygon", poly, oid, tkind, tags)
            else:
                add_transport("LineString", g, oid, tkind, tags)
            continue
        brow = barrier_row(tags)
        if brow and g.geom_type == "LineString":
            add_barrier(g, oid, brow)
            continue
        erow = energy_row(tags)
        if erow and g.geom_type == "LineString" and g.is_closed and len(g.coords) >= 4:
            # plants and substations GDAL keeps as closed lines (power=* is not one of its area keys)
            poly = shapely.make_valid(shapely.Polygon(g.coords))
            parts = [p for p in getattr(poly, "geoms", [poly]) if p.geom_type in ("Polygon", "MultiPolygon")]
            if parts:
                add_energy(shapely.union_all(parts), oid, erow)
            continue
        rrow = railway_row(tags) if g.geom_type == "LineString" else None
        if rrow:
            rl_geom.append(shapely.to_wkb(g))
            rl["osm_id"].append(oid)
            for k, v in rrow.items():
                rl[k].append(v)
            continue
        prow = power_line_row(tags) if g.geom_type == "LineString" else None
        if prow:
            pw_geom.append(shapely.to_wkb(g))
            pw["osm_id"].append(f"w{tags.get('osm_id')}")
            for k, v in prow.items():
                pw[k].append(v)
            power_vertices.update(_vkey(x, y) for x, y in g.coords)
            continue
        if tags.get("aeroway") in AEROWAY_LINES and g.geom_type == "LineString":
            kind = tags["aeroway"]
            w = parse_length(tags.get("width"))
            ae_geom.append(shapely.to_wkb(g))
            ae["osm_id"].append(f"w{tags.get('osm_id')}")
            ae["aeroway"].append(kind)
            ae["ref"].append(tags.get("ref") or "")
            ae["name"].append(tags.get("name") or "")
            ae["surface"].append(tags.get("surface") or "")
            ae["runway"].append(tags.get("runway") or "")  # e.g. displaced_threshold
            ae["width"].append(float(w) if w and 3 <= w <= 150 else AEROWAY_LINES[kind])
            continue
        if tags.get("highway"):
            width = cm.road_width(tags.get("highway"), tags)
            if width is None:
                if tags["highway"] in PATHS and g.geom_type == "LineString":
                    p_geom.append(shapely.to_wkb(g))
                    pt["osm_id"].append(f"w{tags.get('osm_id')}")
                    pt["highway"].append(tags["highway"])
                    pt["name"].append(tags.get("name") or "")
                    pt["tags"].append(tags_json(tags))
                continue
            r_geom.append(shapely.to_wkb(g))
            r["osm_id"].append(f"w{tags.get('osm_id')}")
            r["highway"].append(tags["highway"])
            r["name"].append(tags.get("name") or "")
            r["width"].append(width)
            r["lanes"].append(_f(parse_length(tags.get("lanes"))))
            r["surface"].append(tags.get("surface") or "")
            # bridge/tunnel: "yes" or the OSM kind (viaduct, culvert, building_passage, ...); "" when absent or "no"
            r["bridge"].append("" if tags.get("bridge", "no") == "no" else tags["bridge"])
            r["tunnel"].append("" if tags.get("tunnel", "no") == "no" else tags["tunnel"])
            r["layer"].append(_int_or_nan(tags.get("layer")))
            r["oneway"].append(tags.get("oneway") or "")
            r["tags"].append(tags_json(tags))
        elif tags.get("waterway"):
            width = cm.waterway_width(tags.get("waterway"), tags)
            if width is None or tags.get("tunnel") in ("yes", "culvert"):
                continue
            w_geom.append(shapely.to_wkb(g))
            wv["osm_id"].append(f"w{tags.get('osm_id')}")
            wv["waterway"].append(tags["waterway"])
            wv["name"].append(tags.get("name") or "")
            wv["width"].append(width)
            wv["intermittent"].append(intermittent(tags))
    write_layer(db, "osm_roads", r_geom, {k: np.array(v, dtype=object if k in ("osm_id", "highway", "name", "surface", "bridge", "tunnel", "oneway", "tags") else float)
                                          for k, v in r.items()}, "LineString", ws.crs)
    write_layer(db, "osm_paths", p_geom, {k: np.array(v, dtype=object) for k, v in pt.items()}, "LineString", ws.crs)
    write_layer(db, "osm_railways", rl_geom,
                {k: np.array(v, dtype=float if k in ("gauge", "voltage", "tracks", "layer") else object)
                 for k, v in rl.items()}, "LineString", ws.crs)
    write_layer(db, "osm_power_lines", pw_geom,
                {k: np.array(v, dtype=float if k in ("voltage", "cables", "circuits") else object) for k, v in pw.items()},
                "LineString", ws.crs)
    write_layer(db, "osm_waterways", w_geom, {k: np.array(v, dtype=object if k != "width" else float)
                                              for k, v in wv.items()}, "LineString", ws.crs)

    log("  reading turn restrictions")
    tr = [(g, kind) for *p, kind in turns() if (g := project(shapely.to_wkb(shapely.LineString(p)))) is not None]
    write_layer(db, "osm_turn_restrictions", [shapely.to_wkb(g) for g, _ in tr], {"kind": np.array([k for _, k in tr], dtype=object)},
                "LineString", ws.crs)

    # ---- points: trees -------------------------------------------------------------------------------
    log("  reading points")
    t_geom, t = [], {k: [] for k in ("osm_id", "leaf_type", "species", "height")}
    f_geom, fv = [], {k: [] for k in ("osm_id", "kind", "name", "tags")}
    ap_geom, ap = [], {k: [] for k in ("osm_id", "aeroway", "ref", "kind", "colour", "tags")}
    ps_geom, ps = [], {k: [] for k in ("osm_id", "power", "height", "design", "structure", "material", "tags")}
    ep_geom, ep = [], {k: [] for k in ("osm_id", "power", "source", "method", "substation", "voltage", "height",
                                       "rotor_diameter", "name", "operator", "hub_height")}
    ep_tags = []
    for wkb, tags in read("points"):
        erow = energy_row(tags)
        if erow:
            g = project(wkb)
            if g is not None:
                ep_geom.append(shapely.to_wkb(g))
                ep["osm_id"].append(f"n{tags.get('osm_id')}")
                for k, v in erow.items():
                    ep[k].append(v)
                ep["hub_height"].append(_f(parse_length(tags.get("hub_height") or tags.get("height:hub"))))
                ep_tags.append(tags)
            continue
        if gkind := ground_kind(tags):
            g = project(wkb)
            if g is not None:
                add_ground("Point", g, f"n{tags.get('osm_id')}", gkind, tags)
            continue
        ikind = industry_kind(tags)
        if ikind:
            g = project(wkb)
            if g is not None:
                add_industry("Point", g, f"n{tags.get('osm_id')}", ikind, tags)
            continue
        if tkind := transport_kind(tags):
            g = project(wkb)
            if g is not None:
                add_transport("Point", g, f"n{tags.get('osm_id')}", tkind, tags)
            continue
        mrow = mast_row(tags)
        if mrow:
            g = project(wkb)
            if g is not None:
                add_mast(g, f"n{tags.get('osm_id')}", mrow)
            continue
        if tags.get("power") in POWER_SUPPORTS and power_vertices:
            g = project(wkb)
            if g is not None and _vkey(g.x, g.y) in power_vertices:
                ps_geom.append(shapely.to_wkb(g))
                ps["osm_id"].append(f"n{tags.get('osm_id')}")
                ps["power"].append(tags["power"])
                ps["height"].append(_f(parse_length(tags.get("height"))))
                ps["design"].append(tags.get("design") or "")
                ps["structure"].append(tags.get("structure") or "")
                ps["material"].append(tags.get("material") or "")
                ps["tags"].append(json.dumps({k: v for k, v in tags.items() if k != "osm_id"}, ensure_ascii=False,
                                             sort_keys=True))
                continue
        if kind := rural_kind(tags):
            g = project(wkb)
            if g is not None:
                add_rural("Point", g, f"n{tags.get('osm_id')}", kind, tags)
        aero = tags.get("aeroway")
        if aero == "helipad" and (g := project(wkb)) is not None:
            pads.append((f"n{tags.get('osm_id')}", g, tags))
        if aero in AEROWAY_POINTS:
            g = project(wkb)
            if g is not None:
                ap_geom.append(shapely.to_wkb(g))
                ap["osm_id"].append(f"n{tags.get('osm_id')}")
                ap["aeroway"].append(aero)
                ap["ref"].append(tags.get("ref") or "")
                # navigationaid=rwc/rwe/txc/als/papi..., holding_position:type=runway/ILS/intermediate
                ap["kind"].append(tags.get("navigationaid") or tags.get("holding_position:type") or "")
                ap["colour"].append(tags.get("light:colour") or tags.get("colour") or "")
                ap["tags"].append(json.dumps({k: v for k, v in tags.items() if k != "osm_id"}, ensure_ascii=False,
                                             sort_keys=True))
            continue
        kind = furniture_kind(tags)
        if kind:
            g = project(wkb)
            if g is not None:
                f_geom.append(shapely.to_wkb(g))
                fv["osm_id"].append(f"n{tags.get('osm_id')}")
                fv["kind"].append(kind)
                fv["name"].append(tags.get("name") or "")
                fv["tags"].append(json.dumps({k: v for k, v in tags.items() if k != "osm_id"}, ensure_ascii=False,
                                             sort_keys=True))
        if tags.get("natural") != "tree":
            continue
        g = project(wkb)
        if g is None:
            continue
        t_geom.append(shapely.to_wkb(g))
        t["osm_id"].append(f"n{tags.get('osm_id')}")
        t["leaf_type"].append(tags.get("leaf_type") or "")
        t["species"].append(tags.get("species") or tags.get("genus") or "")
        t["height"].append(_f(parse_length(tags.get("height"))))
    t["counted"] = [0.0] * len(t_geom)
    t_geom, t = counted_trees(ws, t_geom, t, log)
    write_layer(db, "osm_trees", t_geom, {k: np.array(v, dtype=float if k in ("height", "counted") else object)
                                          for k, v in t.items()}, "Point", ws.crs)

    write_layer(db, "osm_power_supports", ps_geom,
                {k: np.array(v, dtype=float if k == "height" else object) for k, v in ps.items()}, "Point", ws.crs)
    f_geom, fv = listed_objects(ws, f_geom, fv, log)
    write_layer(db, "osm_street_furniture", f_geom, {k: np.array(v, dtype=object) for k, v in fv.items()}, "Point", ws.crs)
    from . import helipads
    on_roofs = helipads.write_places(db, pads, [shapely.from_wkb(w) for w in b_geom], hospitals, ws.crs)
    flat = [i for i, o in enumerate(a["osm_id"]) if not (a["aeroway"][i] == "helipad" and o in on_roofs)]      # (the ground is not paved and levelled under those)
    a_geom, a = [a_geom[i] for i in flat], {k: [v[i] for i in flat] for k, v in a.items()}
    # Airports drawn by hand (overrides/aeroways/*.geojson) replace and add to OSM's aeroways
    from . import aeroway_overrides
    over = aeroway_overrides.apply(aeroway_overrides.load(to_w.transform, buf_w),
                                   {"lines": (ae_geom, ae), "areas": (a_geom, a), "points": (ap_geom, ap)}, log)
    write_layer(db, "osm_aeroways", ae_geom, {k: np.array(v, dtype=object if k != "width" else float)
                                              for k, v in ae.items()}, "LineString", ws.crs)
    write_layer(db, "osm_aeroway_areas", a_geom, {k: np.array(v, dtype=object) for k, v in a.items()}, "MultiPolygon", ws.crs)
    write_layer(db, "osm_aeroway_points", ap_geom, {k: np.array(v, dtype=object) for k, v in ap.items()}, "Point", ws.crs)
    num = ("voltage", "height", "rotor_diameter", "area_m2", "hub_height")
    write_layer(db, "osm_energy", en_geom, {k: np.array(v, dtype=float if k in num else object) for k, v in en.items()},
                "MultiPolygon", ws.crs)
    from . import turbines
    wind = [i for i, s in enumerate(ep["source"]) if s == "wind"]
    if wind:
        sizes = {k: [ep[k][i] for i in wind] for k in ("rotor_diameter", "hub_height", "height")}
        found = turbines.complete([shapely.from_wkb(ep_geom[i]) for i in wind], [ep_tags[i] for i in wind], sizes["rotor_diameter"], sizes["hub_height"], sizes["height"])
        for k in ("rotor_diameter", "hub_height"):
            for i, v in zip(wind, sizes[k]):
                ep[k][i] = v
        log(f"  {len(wind)} wind turbines; for {found} the size comes from the model, the rated power or the turbine beside them")
    write_layer(db, "osm_energy_points", ep_geom,
                {k: np.array(v, dtype=float if k in num else object) for k, v in ep.items()}, "Point", ws.crs)
    write_layer(db, "osm_masts", ma_geom, {k: np.array(v, dtype=float if k == "height" else object) for k, v in ma.items()},
                "Point", ws.crs)
    write_layer(db, "osm_towers", to_geom, {k: np.array(v, dtype=float if k in ("height", "roof_height") else object) for k, v in to.items()},
                "MultiPolygon", ws.crs)
    write_layer(db, "osm_greenhouses", gh_geom,
                {k: np.array(v, dtype=float if k in ("height", "area_m2") else object) for k, v in gh.items()},
                "MultiPolygon", ws.crs)
    write_layer(db, "osm_pools", sp_geom, {k: np.array(v, dtype=object) for k, v in sp.items()}, "MultiPolygon", ws.crs)
    write_layer(db, "osm_barriers", ba_geom,
                {k: np.array(v, dtype=float if k == "height" else object) for k, v in ba.items()}, "MultiLineString", ws.crs)
    for gtype, layer in (("MultiPolygon", "osm_industry_areas"), ("LineString", "osm_industry_lines"), ("Point", "osm_industry_points")):
        geoms, cols = industry[gtype]
        write_layer(db, layer, geoms, {k: np.array(v, dtype=object) for k, v in cols.items()}, gtype, ws.crs)
    for gtype, layer in (("MultiPolygon", "osm_transport_areas"), ("LineString", "osm_transport_lines"), ("Point", "osm_transport_points")):
        geoms, cols = transport[gtype]
        write_layer(db, layer, geoms, {k: np.array(v, dtype=object) for k, v in cols.items()}, gtype, ws.crs)
    for gtype, layer in (("MultiPolygon", "osm_grounds_areas"), ("LineString", "osm_grounds_lines"), ("Point", "osm_grounds_points")):
        geoms, cols = grounds[gtype]
        write_layer(db, layer, geoms, {k: np.array(v, dtype=object) for k, v in cols.items()}, gtype, ws.crs)
    for gtype, layer in (("MultiPolygon", "osm_rural_areas"), ("LineString", "osm_rural_lines"), ("Point", "osm_rural_points")):
        geoms, cols = rural[gtype]
        write_layer(db, layer, geoms, {k: np.array(v, dtype=object) for k, v in cols.items()}, gtype, ws.crs)
    for layer, geoms, cols, gtype in (("osm_waterworks", wl_geom, wl, "LineString"),
                                      ("osm_waterworks_areas", wa_geom, wa, "MultiPolygon")):
        write_layer(db, layer, geoms, {k: np.array(v, dtype=float if k in ("height", "width", "crest_m") else object)
                                       for k, v in cols.items()}, gtype, ws.crs)

    counts = {"buildings": len(b_geom), "land_polygons": len(l_geom), "roads": len(r_geom),
              "waterways": len(w_geom), "trees": len(t_geom),
              "street_furniture": len(f_geom), "aeroway_lines": len(ae_geom), "aeroway_areas": len(a_geom),
              "aeroway_points": len(ap_geom), "power_lines": len(pw_geom), "power_supports": len(ps_geom),
              "turn_restrictions": len(tr), "railways": len(rl_geom), "barriers": len(ba_geom), "pools": len(sp_geom), "greenhouses": len(gh_geom),
              "energy_areas": len(en_geom), "energy_points": len(ep_geom), "masts": len(ma_geom), "towers": len(to_geom),
              "waterworks": len(wl_geom) + len(wa_geom),
              "industry": sum(len(g) for g, _ in industry.values()), "transport": sum(len(g) for g, _ in transport.values()),
              "grounds": sum(len(g) for g, _ in grounds.values()),
              "rural": sum(len(g) for g, _ in rural.values())}
    log(f"  OSM -> {db.name}: {counts}")
    return {"pbf": source, "database": ws.rel(db), "counts": counts, **({"aeroway_overrides": over} if over else {})}
