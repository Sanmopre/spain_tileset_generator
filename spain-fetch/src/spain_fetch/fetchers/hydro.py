"""IGN hydrography (INSPIRE HY-P: the BTN25 water network) from the IGN OGC API Features, one file per collection.

Collections (config.HYDRO_COLLECTIONS): standingwater (lakes, reservoirs, ponds: name, type, permanence and the
water level `elevacion`), watercourse (centre lines: permanence, width class), wetland (marshes) and damorweir (dams
and weirs: crest height `z_coron`). The whole buffered AOI is one request per collection (a few hundred features for
100 km2), paged with the API's `next` links, saved as GeoJSON in WGS84 as served. The build step `hydro` fuses them
with OSM.
"""
from __future__ import annotations

import json

from shapely.geometry import shape

from fetch_core.fetchers.common import aoi_bbox  # noqa: F401  (used below)

from .. import config


def next_link(doc: dict) -> str | None:
    return next((l["href"] for l in doc.get("links", []) if l.get("rel") == "next" and l.get("href")), None)


async def fetch_collection(http, collection: str, bbox: list[float], url: str = config.HYDRO_API_URL,
                           page_size: int = config.HYDRO_PAGE) -> list[dict]:
    """All features of an OGC API collection inside the box (also used by the fetcher sigpac)."""
    url = url.format(collection=collection)
    params = {"f": "json", "bbox": ",".join(str(v) for v in bbox), "limit": str(page_size)}
    feats: list[dict] = []
    seen: set[str] = set()
    while url:
        doc = json.loads(await http.get_bytes(url, params))
        if doc.get("type") != "FeatureCollection":
            raise ValueError(f"{collection}: not a FeatureCollection: {str(doc)[:300]}")
        page = doc.get("features", [])
        for f in page:
            fid = str(f.get("id", "")) or json.dumps(f.get("properties", {}), sort_keys=True)
            if fid not in seen:  # page boundaries can repeat a feature
                seen.add(fid)
                feats.append(f)
        url, params = next_link(doc), None  # the next link carries the query
        if not page:
            break
    return feats


async def fetch(ws, http, log) -> dict:
    out = ws.raw("hydro")
    bbox = aoi_bbox(ws)
    summary: dict[str, int] = {}
    counts: dict[str, int] = {}
    for coll in config.HYDRO_COLLECTIONS:
        dest = out / f"{coll}.geojson"
        entry = ws.entry(dest)
        if entry and entry.get("bbox") == bbox and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            counts[coll] = entry.get("features", 0)
            continue
        try:
            feats = await fetch_collection(http, coll, bbox)
            part = dest.with_name(dest.name + ".part")
            part.write_text(json.dumps({"type": "FeatureCollection", "bbox": bbox, "features": feats},
                                       ensure_ascii=False), encoding="utf-8")
            part.replace(dest)
        except Exception as ex:
            ws.record_failure(dest, "hydro", None, repr(ex))
            log(f"  hydro {coll}: FAILED {ex}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        dates = sorted({str(f.get("properties", {}).get("fecha_alta") or "")[:4] for f in feats} - {""})
        ws.record_file(dest, source="hydro", url=config.HYDRO_API_URL.format(collection=coll), chunk=None,
                       crs="OGC:CRS84", vintage=",".join(dates) or None,
                       extra={"bbox": bbox, "features": len(feats), "collection": coll})
        counts[coll] = len(feats)
        log(f"  hydro {coll}: {len(feats)} features")
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    ws.set_vintage("hydro", {"source": "IGN Hidrografía (INSPIRE HY-P), OGC API Features", "features": counts})
    return summary
