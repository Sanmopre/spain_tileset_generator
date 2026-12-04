"""OSM -> workspace GeoPackage (stands in for osm2pgsql + PostGIS, see journal).

Reads the Geofabrik regional .osm.pbf with GDAL's OSM driver, keeps whole features that intersect
the buffered AOI (like `osmium extract -p`), and writes only what the tiler needs, in EPSG:25830.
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


def write_layer(path, layer, geoms, cols: dict, geometry_type):
    fields = list(cols.keys())
    data = [np.asarray(v) for v in cols.values()]
    R.write(path, geometry=np.array(geoms, dtype=object), field_data=data, fields=fields, layer=layer,
            driver="GPKG", geometry_type=geometry_type, crs=config.WORK_CRS, promote_to_multi=geometry_type.startswith("Multi"))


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
# aerodrome) and points (thresholds, holding positions, lights, windsocks). Full widths in metres when not tagged.
AEROWAY_LINES = {"runway": 45.0, "stopway": 45.0, "taxiway": 23.0, "taxilane": 15.0, "parking_position": 0.0}
AEROWAY_AREAS = {"apron", "helipad", "aerodrome", "runway", "taxiway"}
AEROWAY_POINTS = {"threshold", "holding_position", "navigationaid", "windsock", "parking_position", "papi"}


def _f(v):
    return np.nan if v is None else float(v)


def _int_or_nan(v):
    """OSM layer=* ('-1', '2', '1;2') -> float, NaN when absent or unparsable."""
    try:
        return float(int(str(v).split(";")[0].strip())) if v not in (None, "") else np.nan
    except ValueError:
        return np.nan


def run(ws, log) -> dict:
    pbfs = sorted(ws.p("raw", "osm").glob("*.osm.pbf"))
    if not pbfs:
        raise RuntimeError("no OSM extract; run fetch first")
    pbf = pbfs[-1]
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buf_geo = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    to_w = Transformer.from_crs(config.GEO_CRS, config.WORK_CRS, always_xy=True)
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
    log(f"  reading multipolygons from {pbf.name} (bbox {', '.join(f'{v:.3f}' for v in bbox)})")
    b_geom, b = [], {k: [] for k in ("osm_id", "building", "name", "height", "levels", "min_height",
                                     "roof_shape", "area_m2")}
    l_geom, l = [], {k: [] for k in ("osm_id", "class_id", "grp", "tag", "name", "area_m2")}
    a_geom, a = [], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface")}
    for wkb, tags in read_layer(pbf, "multipolygons", bbox):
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
        oid = f"r{tags['osm_id']}" if tags.get("osm_id") else f"w{tags.get('osm_way_id')}"
        aero = tags.get("aeroway") or tags.get("area:aeroway")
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
            b["area_m2"].append(g.area)
            continue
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
    write_layer(db, "osm_buildings", b_geom,
                {k: np.array(v, dtype=object if k in ("osm_id", "building", "name", "roof_shape") else float)
                 for k, v in b.items()}, "MultiPolygon")
    write_layer(db, "osm_aeroway_areas", a_geom, {k: np.array(v, dtype=object) for k, v in a.items()}, "MultiPolygon")
    write_layer(db, "osm_land", l_geom,
                {k: np.array(v, dtype=object if k in ("osm_id", "grp", "tag", "name") else
                             (np.int32 if k == "class_id" else float)) for k, v in l.items()}, "MultiPolygon")

    # ---- lines: roads, waterways ------------------------------------------------------------------
    log("  reading lines")
    r_geom, r = [], {k: [] for k in ("osm_id", "highway", "name", "width", "lanes", "surface", "bridge", "tunnel", "layer",
                                    "oneway")}
    w_geom, wv = [], {k: [] for k in ("osm_id", "waterway", "name", "width")}
    ae_geom, ae = [], {k: [] for k in ("osm_id", "aeroway", "ref", "name", "surface", "runway", "width")}
    for wkb, tags in read_layer(pbf, "lines", bbox):
        g = project(wkb)
        if g is None:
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
        elif tags.get("waterway"):
            width = cm.waterway_width(tags.get("waterway"), tags)
            if width is None or tags.get("tunnel") in ("yes", "culvert"):
                continue
            w_geom.append(shapely.to_wkb(g))
            wv["osm_id"].append(f"w{tags.get('osm_id')}")
            wv["waterway"].append(tags["waterway"])
            wv["name"].append(tags.get("name") or "")
            wv["width"].append(width)
    write_layer(db, "osm_roads", r_geom, {k: np.array(v, dtype=object if k in ("osm_id", "highway", "name", "surface", "bridge", "tunnel", "oneway") else float)
                                          for k, v in r.items()}, "LineString")
    write_layer(db, "osm_aeroways", ae_geom, {k: np.array(v, dtype=object if k != "width" else float)
                                              for k, v in ae.items()}, "LineString")
    write_layer(db, "osm_waterways", w_geom, {k: np.array(v, dtype=object if k != "width" else float)
                                              for k, v in wv.items()}, "LineString")

    # ---- points: trees -------------------------------------------------------------------------------
    log("  reading points")
    t_geom, t = [], {k: [] for k in ("osm_id", "leaf_type", "species", "height")}
    f_geom, fv = [], {k: [] for k in ("osm_id", "kind", "name", "tags")}
    ap_geom, ap = [], {k: [] for k in ("osm_id", "aeroway", "ref", "kind", "colour", "tags")}
    for wkb, tags in read_layer(pbf, "points", bbox):
        aero = tags.get("aeroway")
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
    write_layer(db, "osm_trees", t_geom, {k: np.array(v, dtype=object if k != "height" else float)
                                          for k, v in t.items()}, "Point")

    write_layer(db, "osm_street_furniture", f_geom, {k: np.array(v, dtype=object) for k, v in fv.items()}, "Point")
    write_layer(db, "osm_aeroway_points", ap_geom, {k: np.array(v, dtype=object) for k, v in ap.items()}, "Point")

    counts = {"buildings": len(b_geom), "land_polygons": len(l_geom), "roads": len(r_geom),
              "waterways": len(w_geom), "trees": len(t_geom),
              "street_furniture": len(f_geom), "aeroway_lines": len(ae_geom), "aeroway_areas": len(a_geom),
              "aeroway_points": len(ap_geom)}
    log(f"  OSM -> {db.name}: {counts}")
    return {"pbf": pbf.name, "database": ws.rel(db), "counts": counts}
