"""Overture Maps files (fetchers/overture.py) read as OpenStreetMap features, so the build step osm can use them like a
.osm.pbf: read_layer(folder, "multipolygons" | "lines" | "points") -> [(wkb, tags)].

Overture keeps the original tags of land, land use, water and infrastructure (source_tags). Buildings and streets are
rewritten in its own schema and are turned back into the tags the pipeline reads. What Overture drops stays unknown:
lane counts, parking along the kerb, crossings' markings on the way itself, and that a street is a roundabout (the build step
roadnet recognises those by their shape)."""
from __future__ import annotations

import re
from pathlib import Path

import shapely
import shapely.ops

RAIL = {"standard_gauge": "rail", "narrow_gauge": "narrow_gauge", "subway": "subway", "light_rail": "light_rail",
        "tram": "tram", "monorail": "monorail", "funicular": "funicular"}
# a building without a class: its subtype as an OSM building=* value
SUBTYPE = {"residential": "residential", "commercial": "commercial", "civic": "public", "religious": "church",
           "education": "school", "outbuilding": "shed", "industrial": "industrial", "agricultural": "farm_auxiliary",
           "transportation": "transportation", "medical": "hospital", "entertainment": "yes", "military": "yes", "service": "service"}
PART_COVER = 0.6      # building parts replace the outline when they cover this share of it


def available(folder: Path) -> bool:
    return (folder / "building.parquet").exists() and (folder / "segment.parquet").exists()


def _rows(folder: Path, name: str) -> list[dict]:
    p = folder / f"{name}.parquet"
    if not p.exists():
        return []
    import pyarrow.parquet as pq
    return pq.read_table(p).to_pylist()


def osm_id(row: dict) -> str | None:
    """'w1234@5' in the sources -> 'w1234' (None: not from OpenStreetMap)."""
    for s in row.get("sources") or []:
        m = re.match(r"([nwr]\d+)(@|$)", s.get("record_id") or "")
        if s.get("dataset") == "OpenStreetMap" and m:
            return m.group(1)
    return None


def _id_tags(row: dict) -> dict:
    """The id the way GDAL's OSM driver gives it: osm_way_id for closed ways, osm_id otherwise."""
    oid = osm_id(row)
    if oid is None:
        return {"osm_id": "ov" + str(row["id"]).replace("-", "")[:16]}
    return {"osm_way_id": oid[1:]} if oid[0] == "w" else {"osm_id": oid[1:]}


def _name(row: dict) -> dict:
    n = (row.get("names") or {}).get("primary")
    return {"name": n} if n else {}


def _source_tags(row: dict) -> dict:
    t = row.get("source_tags") or []
    return {str(k): str(v) for k, v in (t.items() if isinstance(t, dict) else t)}


def _building_tags(row: dict, cls: str) -> dict:
    t = {"building": cls}
    for k, tag in (("height", "height"), ("num_floors", "building:levels"), ("min_height", "min_height"),
                   ("roof_shape", "roof:shape"), ("roof_height", "roof:height"), ("facade_material", "building:material"),
                   ("roof_material", "roof:material"), ("roof_color", "roof:colour"), ("facade_color", "building:colour")):
        if row.get(k) is not None:
            t[tag] = str(row[k])
    if row.get("min_floor"):
        t["building:min_level"] = str(row["min_floor"])
    return t


def _buildings(folder: Path) -> list[tuple]:
    parts: dict[str, list[dict]] = {}
    for p in _rows(folder, "building_part"):
        if not p.get("is_underground"):
            parts.setdefault(p["building_id"], []).append(p)
    out = []
    for b in _rows(folder, "building"):
        if b.get("is_underground"):
            continue
        cls = b.get("class") or SUBTYPE.get(b.get("subtype") or "", "yes")
        group = {"overture:building": osm_id(b) or str(b["id"])}
        base = {**_id_tags(b), **_name(b), **group}
        ps = parts.get(b["id"], [])
        if ps:
            # parts carry the heights: they replace the outline where they fill it, the rest keeps the outline's own tags
            outline = shapely.make_valid(shapely.from_wkb(b["geometry"]))
            union = shapely.union_all([shapely.make_valid(shapely.from_wkb(p["geometry"])) for p in ps])
            if outline.area > 0 and union.intersection(outline).area >= PART_COVER * outline.area:
                for p in ps:
                    tags = _building_tags(p, cls)
                    for k in ("roof:shape",):
                        if k not in tags and len(ps) == 1 and b.get("roof_shape"):
                            tags[k] = b["roof_shape"]
                    out.append((p["geometry"], {**_name(b), **group, **_id_tags(p), **tags}))
                continue
        out.append((b["geometry"], {**base, **_building_tags(b, cls)}))
    return out


def _whole(rules) -> str | None:
    """The value of a rule list that holds for most of the segment."""
    best = None
    for r in rules or []:
        lo, hi = r.get("between") or (0.0, 1.0)
        if r.get("value") is not None and (best is None or hi - lo > best[0]):
            best = (hi - lo, r["value"])
    return None if best is None else best[1]


def segment_tags(s: dict) -> dict | None:
    if s.get("subtype") == "rail":
        t = {"railway": RAIL.get(s.get("class") or "", "rail")}
        flags = {f for r in s.get("rail_flags") or [] for f in r.get("values") or []}
    elif s.get("subtype") == "road":
        cls = s.get("class") or "unknown"
        t = {"highway": "service" if cls == "unknown" else cls}
        sub = s.get("subclass") or _whole(s.get("subclass_rules"))
        if sub == "link":
            t["highway"] += "_link"
        elif sub in ("sidewalk", "crosswalk"):
            t["footway"] = {"sidewalk": "sidewalk", "crosswalk": "crossing"}[sub]
        elif sub in ("driveway", "alley", "parking_aisle"):
            t["service"] = sub
        routes = [r for r in s.get("routes") or [] if r.get("ref")]
        if routes:
            t["ref"] = ";".join(dict.fromkeys(r["ref"] for r in routes))
        flags = {f for r in s.get("road_flags") or [] for f in r.get("values") or []}
        surface = _whole(s.get("road_surface"))
        if surface and surface != "unknown":
            t["surface"] = surface
        width = _whole(s.get("width_rules"))
        if width:
            t["width"] = str(width)
        if "is_under_construction" in flags:
            t["highway"], t["construction"] = "construction", t["highway"]
        speed = _whole([{**r, "value": (r.get("max_speed") or {}).get("value")} for r in s.get("speed_limits") or [] if not r.get("when")])
        if speed:
            mph = any((r.get("max_speed") or {}).get("unit") == "mph" for r in s["speed_limits"])
            t["maxspeed"] = f"{speed}{' mph' if mph else ''}"
        for r in s.get("access_restrictions") or []:
            w = r.get("when") or {}
            mode, known, use = (set(w.get(k) or ()) for k in ("mode", "recognized", "using"))
            if w.get("during") or w.get("heading") or w.get("vehicle") or not mode <= {"motor_vehicle", "vehicle", "car"}:
                continue
            if r.get("access_type") == "denied" and not known and not use:
                t.setdefault("motor_vehicle", "no")
            elif r.get("access_type") == "allowed" and "as_private" in known:
                t["motor_vehicle"] = "private"
            elif r.get("access_type") == "allowed" and "at_destination" in use and t.get("motor_vehicle") != "private":
                t["motor_vehicle"] = "destination"
        for r in s.get("access_restrictions") or []:
            w = r.get("when") or {}
            if r.get("access_type") == "denied" and w.get("heading") == "backward" and not any(
                    w.get(k) for k in ("during", "using", "recognized", "mode", "vehicle")):
                t["oneway"] = "yes"
    else:
        return None
    if "is_bridge" in flags:
        t["bridge"] = "yes"
    if "is_tunnel" in flags:
        t["tunnel"] = "yes"
    level = _whole(s.get("level_rules"))
    if level:
        t["layer"] = str(level)
    oid = osm_id(s)
    t["osm_id"] = oid[1:] if oid else "ov" + str(s["id"]).replace("-", "")[:16]
    return {**t, **_name(s)}


def _pieces(s: dict) -> list[tuple]:
    """A segment that is a bridge or a tunnel only for some of its length, cut there: [(geometry, segment)]"""
    key = "road_flags" if s.get("subtype") == "road" else "rail_flags"
    rules = [r for r in s.get(key) or [] if {"is_bridge", "is_tunnel"} & set(r.get("values") or [])]
    levels = [r for r in s.get("level_rules") or [] if r.get("value")]
    cuts = sorted({round(c, 6) for r in rules + levels for c in r.get("between") or []} - {0.0, 1.0})
    if not cuts:
        return [(s["geometry"], s)]
    line = shapely.from_wkb(s["geometry"])
    out = []
    for i, (a, b) in enumerate(zip([0.0, *cuts], [*cuts, 1.0])):
        g = shapely.ops.substring(line, a, b, normalized=True)
        if g.geom_type != "LineString" or g.length == 0:
            continue
        here = lambda rs: [{**r, "between": None} for r in rs or [] if not r.get("between") or r["between"][0] <= (a + b) / 2 <= r["between"][1]]
        out.append((shapely.to_wkb(g), {**s, key: here(s.get(key)), "level_rules": here(s.get("level_rules")), "piece": i}))
    return out


# what Overture's own schema for streets has no place for; the file "infrastructure" repeats bridges and the like with all their tags
MORE = re.compile(r"(lanes|turn:lanes|bus:lanes|psv:lanes|parking|junction|maxspeed|width|cycleway|lane_markings)(:|$)")


def signposts(rows) -> dict[str, dict]:
    """What the signs say that lead to a street: {id of the segment: {destination, destination:ref, junction:ref}} as OpenStreetMap writes it on the street
    behind the sign (Overture keeps it on the one in front)."""
    out: dict[str, dict] = {}
    for r in rows:
        for d in r.get("destinations") or []:
            t = out.setdefault(d.get("to_segment_id"), {})
            for label in d.get("labels") or []:
                key = {"street": "destination", "unknown": "destination", "country": "destination", "route_ref": "destination:ref", "toward_route_ref": "destination:ref:to"}.get(label.get("type") or "unknown")
                if key and label.get("value") and label["value"] not in t.get(key, "").split(";"):
                    t[key] = ";".join(filter(None, (t.get(key), label["value"])))
    return out


def read_layer(folder: Path, layer: str) -> list[tuple]:
    out = []
    streets: dict[str, list] = {}              # id -> tags of its pieces
    want = {"multipolygons": ("Polygon", "MultiPolygon"), "lines": ("LineString",), "points": ("Point",)}[layer]
    if layer == "multipolygons":
        out += _buildings(folder)
    if layer == "lines":
        rows = _rows(folder, "segment")
        signs = signposts(rows)
        for row in rows:
            for g, s in _pieces(row):
                t = segment_tags(s)
                if t:
                    t.update({k: v for k, v in signs.get(row["id"], {}).items() if k not in t})
                    out.append((g, t))
                    if "highway" in t or "railway" in t:
                        streets.setdefault(t["osm_id"], []).append(t)
    for name in ("land_use", "land", "water", "infrastructure"):
        for r in _rows(folder, name):
            if shapely.from_wkb(r["geometry"]).geom_type not in want:
                continue
            tags = {**_source_tags(r), **_name(r)}
            ids = _id_tags(r)
            if layer != "multipolygons":
                oid = osm_id(r)
                ids = {"osm_id": oid[1:] if oid else ids.get("osm_id", "0")}
            if layer == "lines" and ids["osm_id"] in streets and ("highway" in tags or "railway" in tags):
                for t in streets[ids["osm_id"]]:            # the same street a second time
                    t.update({k: v for k, v in tags.items() if MORE.match(k) and k not in t})
                continue
            out.append((r["geometry"], {**tags, **ids}))
    return out


def restrictions(folder: Path) -> list[tuple]:
    """Forbidden turns: [((x, y) just before, (x, y) of the junction, (x, y) just after, "no")], WGS84"""
    rows = {r["id"]: r for r in _rows(folder, "segment") if r.get("subtype") == "road"}
    out = []

    def beside(row, connector, back):
        """the junction and the point of the street next to it, before (back) or after it in the direction of the line"""
        at = next((c["at"] for c in row.get("connectors") or [] if c["connector_id"] == connector), None)
        if at is None:
            return None
        line = shapely.from_wkb(row["geometry"])
        xy = shapely.get_coordinates(line)
        p = shapely.get_coordinates(line.interpolate(at, normalized=True))[0]
        k = int(((xy - p) ** 2).sum(axis=1).argmin())
        n = k - 1 if back else k + 1
        return (tuple(xy[k]), tuple(xy[n])) if 0 <= n < len(xy) else None
    for r in rows.values():
        for ban in r.get("prohibited_transitions") or []:
            seq = ban.get("sequence") or []
            w = ban.get("when") or {}
            if len(seq) != 1 or seq[0]["segment_id"] not in rows or any(w.get(k) for k in ("during", "using", "recognized", "vehicle")):
                continue
            a = beside(r, seq[0]["connector_id"], w.get("heading") != "backward")
            b = beside(rows[seq[0]["segment_id"]], seq[0]["connector_id"], ban.get("final_heading") == "backward")
            if a and b:
                out.append((a[1], a[0], b[1], "no"))
    return out
