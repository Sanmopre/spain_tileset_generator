"""Overture Maps files (fetchers/overture.py) read as OpenStreetMap features, so the build step osm can use them like a
.osm.pbf: read_layer(folder, "multipolygons" | "lines" | "points") -> [(wkb, tags)].

Overture keeps the original tags of land, land use, water and infrastructure (source_tags). Buildings and streets are
rewritten in its own schema and are turned back into the tags the pipeline reads. What Overture drops stays unknown:
lane counts, parking along the kerb, crossings' markings on the way itself."""
from __future__ import annotations

import re
from pathlib import Path

import shapely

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
                   ("roof_shape", "roof:shape"), ("roof_height", "roof:height"), ("facade_material", "building:material")):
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
        flags = {f for r in s.get("road_flags") or [] for f in r.get("values") or []}
        surface = _whole(s.get("road_surface"))
        if surface and surface != "unknown":
            t["surface"] = surface
        width = _whole(s.get("width_rules"))
        if width:
            t["width"] = str(width)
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


def read_layer(folder: Path, layer: str) -> list[tuple]:
    out = []
    want = {"multipolygons": ("Polygon", "MultiPolygon"), "lines": ("LineString",), "points": ("Point",)}[layer]
    if layer == "multipolygons":
        out += _buildings(folder)
    if layer == "lines":
        for s in _rows(folder, "segment"):
            t = segment_tags(s)
            if t:
                out.append((s["geometry"], t))
    for name in ("land_use", "land", "water", "infrastructure"):
        for r in _rows(folder, name):
            if shapely.from_wkb(r["geometry"]).geom_type not in want:
                continue
            tags = {**_source_tags(r), **_name(r)}
            ids = _id_tags(r)
            if layer != "multipolygons":
                oid = osm_id(r)
                ids = {"osm_id": oid[1:] if oid else ids.get("osm_id", "0")}
            out.append((r["geometry"], {**tags, **ids}))
    return out
