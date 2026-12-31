"""Farmland of Spain: which crop grows where, given to fetch_core's reader of the orthophoto (fetch_core/build/crops.py),
which finds the trees and rows. The crop declared by the farmer (SIGPAC) counts most, then SIOSE AR, then OSM."""
from __future__ import annotations

import json

import numpy as np
import shapely
from pyproj import Transformer

from fetch_core.build import crops
from fetch_core.build.rasters import load_layer

from .. import config

# SIOSE AR (CODIIGE) -> crop
CODES = {"210": "arable", "231": "citrus", "232": "fruit", "233": "vineyard", "234": "olive", "235": "fruit",
         "236": "mixed", "250": "mixed", "260": "mixed"}

# SIGPAC (cod_producto) -> crop, species of arable land. What is not here (pasture, forest, vegetables, flowers) is left to SIOSE
_DECLARED = {
    ("olive", ""): [101],
    ("vineyard", ""): [102, 103, 221, 333],
    ("citrus", ""): [204, 205, 206, 207, 208, 209, 210, 351, 356],
    ("fruit", ""): [104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 123, 124, 125, 201, 202, 211, 213, 214, 217, 218,
                    343, 344, 345, 437, 501, 506],
    ("mixed", ""): [120, 348, 349, 353],
    ("arable", "wheat"): [1, 2, 3, 6, 13, 14, 241, 242, 243, 305, 307, 325],   # with rye, triticale and their mixtures
    ("arable", "barley"): [5, 8, 244, 298, 299, 306, 450],                      # with oats
    ("arable", "maize"): [4, 7, 326, 328, 585],                                 # with sorghum
    ("arable", "sunflower"): [33],
    ("arable", "alfalfa"): [40, 41, 50, 51, 52, 53, 60, 67, 76, 77, 82, 590],   # low and leafy: clover, vetch, peas, beet
    ("arable", ""): [20, 21, 23, 24, 34, 35, 36, 81, 88, 99, 350],
}
DECLARED = {code: v for v, codes in _DECLARED.items() for code in codes}


def _area(g):
    """only the polygons of a geometry, without the splinters that a cut leaves"""
    g = shapely.make_valid(g).buffer(-1.5, join_style="mitre").buffer(1.5, join_style="mitre")
    return shapely.MultiPolygon([p for p in getattr(g, "geoms", [g]) if p.geom_type == "Polygon" and p.area > 100])


def declared(ws):
    """(area in the workspace's CRS, properties, id) of every declared plot"""
    p = ws.p("raw", "sigpac") / "declared_crops.geojson"
    if not p.exists():
        return
    to = Transformer.from_crs("OGC:CRS84", ws.crs, always_xy=True)
    for f in json.loads(p.read_text(encoding="utf-8"))["features"]:
        g = shapely.make_valid(shapely.transform(shapely.geometry.shape(f["geometry"]), lambda a: np.column_stack(to.transform(a[:, 0], a[:, 1]))))
        if g.area > 100:
            yield g, f["properties"], f["id"]


def declared_fields(ws) -> list[crops.Field]:
    return [crops.Field(g, DECLARED[p["crop"]][0], f"sigpac:{i}", DECLARED[p["crop"]][1]) for g, p, i in declared(ws) if p["crop"] in DECLARED]


def fields(ws, log) -> list[crops.Field]:
    out = declared_fields(ws)
    named = len(out)
    known = shapely.STRtree(np.array([a.geom for a in out], dtype=object)) if out else None
    seen = set()
    for p in sorted(ws.p("raw", "siose").glob("E*_N*.gpkg")):
        g, f = load_layer(p, "landcover")
        for i in range(len(g)):
            crop, lid = CODES.get(str(f["codiige"][i])), f["local_id"][i]
            if crop is None or lid in seen:
                continue
            seen.add(lid)
            area = g[i]
            idx = known.query(area, predicate="intersects") if known is not None else []
            if len(idx):                 # what nobody declared
                area = _area(shapely.make_valid(area).difference(shapely.union_all([out[k].geom for k in idx])))
                if area.is_empty:
                    continue
            out.append(crops.Field(area, crop, f"siose:{lid}"))
    n = len(out)
    taken = shapely.STRtree(np.array([a.geom for a in out], dtype=object)) if out else None
    for o in crops.osm_fields(ws):       # only where SIOSE maps no farmland
        if taken is not None:
            idx = taken.query(o.geom, predicate="intersects")
            if len(idx):
                rest = shapely.make_valid(o.geom).difference(shapely.union_all([shapely.make_valid(out[i].geom) for i in idx]))
                if rest.area < 0.5 * o.geom.area:
                    continue
                o.geom = rest
        out.append(o)
    log(f"  fields: {named} declared (SIGPAC), {n - named} of SIOSE AR, {len(out) - n} of OSM")
    return out


def run(ws, log) -> dict:
    found = fields(ws, log)
    att = ws.manifest.setdefault("attribution", [])    # ATTRIBUTION.txt and the root tileset take it from here
    if any(f.ref.startswith("sigpac:") for f in found) and config.SIGPAC_ATTRIBUTION not in att:
        att.append(config.SIGPAC_ATTRIBUTION)
    return crops.run(ws, log, found)
