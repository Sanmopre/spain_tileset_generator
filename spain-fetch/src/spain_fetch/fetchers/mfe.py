"""The stands of the national forest map (MITECO, the 1:25.000 map brought up to 2021 as "foto fija"), one file for the buffered AOI: up to three
species with their shares, cover and mean height. The build step `forest` uses it. The province files of the ministry's page need a person
behind a captcha; this map service of the same ministry does not."""
from __future__ import annotations

import json

from fetch_core.fetchers.common import aoi_bbox

from .. import config

# the fields of the service -> those of the province files, which the build step knows
FIELDS = {"id_sp1": "SP1", "nm_o1": "O1", "id_sp2": "SP2", "nm_o2": "O2", "id_sp3": "SP3", "nm_o3": "O3", "nm_fccarb": "FCCARB", "id_forarb": "FORARB", "nm_hmmat": "HMMAT"}


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("mfe") / "stands.geojson"
    bbox = aoi_bbox(ws)
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and ws.is_done(dest):
        return {"cached": 1}
    kept, start = [], 0
    try:
        while True:
            doc = json.loads(await http.get_bytes(config.MFE_WFS_URL, {
                "service": "WFS", "version": "2.0.0", "request": "GetFeature", "typeNames": config.MFE_TYPENAME, "outputFormat": "application/json",
                "srsName": "EPSG:4326", "bbox": ",".join(map(str, bbox)) + ",EPSG:4326", "sortBy": "id_ff21", "count": config.MFE_PAGE, "startIndex": start}))
            page = doc["features"]
            kept += [{"type": "Feature", "geometry": f["geometry"], "properties": {"id": f["properties"]["id_ff21"], **{v: f["properties"].get(k) for k, v in FIELDS.items()}}}
                     for f in page if f.get("geometry") and f["properties"].get("id_sp1")]       # (0: no trees)
            start += len(page)
            if len(page) < config.MFE_PAGE:
                break
    except Exception as ex:
        ws.record_failure(dest, "mfe", None, repr(ex))
        log(f"  mfe: FAILED {ex}")
        return {"failed": 1}
    part = dest.with_name(dest.name + ".part")
    part.write_text(json.dumps({"type": "FeatureCollection", "bbox": bbox, "features": kept}), encoding="utf-8")
    part.replace(dest)
    ws.record_file(dest, source="mfe", url=config.MFE_WFS_URL, chunk=None, crs="OGC:CRS84", vintage="2021", extra={"bbox": bbox, "features": len(kept)})
    ws.set_vintage("mfe", {"source": "Mapa Forestal de España, foto fija 2021, WFS", "features": len(kept)})
    log(f"  mfe: {len(kept)} forest stands")
    return {"downloaded": 1}
