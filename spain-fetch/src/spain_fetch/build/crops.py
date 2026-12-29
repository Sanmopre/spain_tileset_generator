"""Farmland of Spain: which crop grows where (SIOSE AR, and OSM where SIOSE has nothing), given to fetch_core's reader
of the orthophoto (fetch_core/build/crops.py), which finds the trees and rows."""
from __future__ import annotations

import numpy as np
import shapely

from fetch_core.build import crops
from fetch_core.build.rasters import load_layer

# SIOSE AR (CODIIGE) -> crop
CODES = {"210": "arable", "231": "citrus", "232": "fruit", "233": "vineyard", "234": "olive", "235": "fruit",
         "236": "mixed", "250": "mixed", "260": "mixed"}


def fields(ws, log) -> list[crops.Field]:
    out, seen = [], set()
    for p in sorted(ws.p("raw", "siose").glob("E*_N*.gpkg")):
        g, f = load_layer(p, "landcover")
        for i in range(len(g)):
            crop, lid = CODES.get(str(f["codiige"][i])), f["local_id"][i]
            if crop is None or lid in seen:
                continue
            seen.add(lid)
            out.append(crops.Field(g[i], crop, f"siose:{lid}"))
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
    log(f"  fields: {n} of SIOSE AR, {len(out) - n} of OSM")
    return out


def run(ws, log) -> dict:
    return crops.run(ws, log, fields(ws, log))
