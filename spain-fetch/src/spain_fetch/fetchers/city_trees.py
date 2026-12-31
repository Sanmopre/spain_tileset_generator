"""The trees that a city has counted one by one: place, species, height, girth. Madrid publishes its 800,000 trees of streets and parks every year.
Written as raw/city_trees/<city>.geojson (longitude, latitude; species, height, girth_cm, ref), which the build step osm of the core reads."""
from __future__ import annotations

import csv
import json
import math

from pyproj import Transformer

from fetch_core.fetchers.common import aoi_bbox

from .. import config


def number(text: str) -> float:
    """"0,5", "18" or "446828.300"; NaN when there is none"""
    try:
        return float((text or "").strip().replace(",", "."))
    except ValueError:
        return math.nan


def species(name: str) -> str:
    """"PRUNUS CERASIFERA  SUBSP. PISSARDII" -> "Prunus cerasifera subsp. pissardii"; "" for a tree that nobody named"""
    name = " ".join((name or "").split()).capitalize()
    return "" if name.lower().startswith(("sin ", "no ", "desconocid", "alineac", "marra")) else name


def madrid(path, bbox) -> list[dict]:
    """the trees of the city's table (columns ASSETNUM, X and Y in UTM 30, ESPECIE, PERIMETRO in cm, ALTURA_TOTAL in m) inside the box"""
    to = Transformer.from_crs("EPSG:25830", "OGC:CRS84", always_xy=True)
    back = Transformer.from_crs("OGC:CRS84", "EPSG:25830", always_xy=True)
    x0, y0, x1, y1 = back.transform_bounds(*bbox)
    out = []
    with open(path, encoding="utf-8-sig", newline="") as f:
        for r in csv.DictReader(f, delimiter=";"):
            x, y = number(r["X"]), number(r["Y"])
            if not (x0 <= x <= x1 and y0 <= y <= y1):
                continue
            h, girth = number(r["ALTURA_TOTAL"]), number(r["PERIMETRO"])
            lon, lat = to.transform(x, y)
            out.append({"type": "Feature", "geometry": {"type": "Point", "coordinates": [round(lon, 7), round(lat, 7)]},
                        "properties": {"ref": f"madrid:{r['ASSETNUM']}", "species": species(r["ESPECIE"]), "height": h if 0.3 <= h <= 60 else None,
                                       "girth_cm": girth if 1 <= girth <= 900 else None}})
    return out


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("city_trees") / "madrid.geojson"
    bbox = aoi_bbox(ws, 0.001)
    w, s, e, n = config.MADRID_BOUNDS
    if bbox[2] < w or bbox[0] > e or bbox[3] < s or bbox[1] > n:
        return {"none here": 1}
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and ws.is_done(dest):
        return {"cached": 1}
    table = dest.with_name("madrid.csv")
    try:
        await http.download(config.MADRID_TREES_URL, table)       # (75 MB for the whole city; only what lies here is kept)
        trees = madrid(table, bbox)
    except Exception as ex:
        ws.record_failure(dest, "city_trees", None, repr(ex))
        log(f"  city_trees: FAILED {ex}")
        return {"failed": 1}
    finally:
        table.unlink(missing_ok=True)
    part = dest.with_name(dest.name + ".part")
    part.write_text(json.dumps({"type": "FeatureCollection", "credit": config.MADRID_TREES_ATTRIBUTION, "features": trees}, ensure_ascii=False), encoding="utf-8")
    part.replace(dest)
    ws.record_file(dest, source="city_trees", url=config.MADRID_TREES_URL, chunk=None, crs="OGC:CRS84", vintage="2026", extra={"bbox": bbox, "features": len(trees)})
    ws.set_vintage("city_trees", {"source": "Ayuntamiento de Madrid, trees of streets and parks", "features": len(trees)})
    log(f"  city_trees: {len(trees)} trees counted by the city of Madrid")
    return {"downloaded": 1}
