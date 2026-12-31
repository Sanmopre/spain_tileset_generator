"""The crops that farmers declared for the current year (SIGPAC "cultivo declarado", FEGA), one file for the buffered AOI.

Each polygon has the code of its crop (`parc_producto`: 101 olives, 102 vines, 5 barley...). Only the crop and
whether it is irrigated are kept: the service also gives the number of the farmer's file, which nobody needs here. The build steps `crops`
and `countryside` use it."""
from __future__ import annotations

import json

from fetch_core.fetchers.common import aoi_bbox

from .. import config
from .hydro import fetch_collection


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("sigpac") / "declared_crops.geojson"
    bbox = aoi_bbox(ws)
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and entry.get("irrigation") and ws.is_done(dest):
        return {"cached": 1}
    try:
        feats = await fetch_collection(http, "cultivo_declarado", bbox, config.SIGPAC_API_URL, config.SIGPAC_PAGE)
    except Exception as ex:
        ws.record_failure(dest, "sigpac", None, repr(ex))
        log(f"  sigpac: FAILED {ex}")
        return {"failed": 1}
    kept = [{"type": "Feature", "id": f.get("id"), "properties": {"crop": f["properties"].get("parc_producto"),
                                                                       "irrigated": f["properties"].get("parc_sistexp") == "R"},
             "geometry": f["geometry"]} for f in feats if f.get("geometry")]
    part = dest.with_name(dest.name + ".part")
    part.write_text(json.dumps({"type": "FeatureCollection", "bbox": bbox, "features": kept}), encoding="utf-8")
    part.replace(dest)
    ws.record_file(dest, source="sigpac", url=config.SIGPAC_API_URL.format(collection="cultivo_declarado"), chunk=None,
                   crs="OGC:CRS84", vintage=None, extra={"bbox": bbox, "features": len(kept), "irrigation": True})
    ws.set_vintage("sigpac", {"source": "SIGPAC cultivo declarado, OGC API Features", "features": len(kept)})
    log(f"  sigpac: {len(kept)} declared crops")
    return {"downloaded": 1}
