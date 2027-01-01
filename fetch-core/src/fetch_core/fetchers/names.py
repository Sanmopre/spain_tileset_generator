"""Names: the addresses (street, number, postcode) and the towns, districts and neighbourhoods of an area, from Overture Maps. Its addresses
are the official ones of each country, gathered by OpenAddresses; its divisions come from OpenStreetMap and geoBoundaries. Read by
bounding box, like the source overture (needs pyarrow: pip install fetch-core[overture]). The build step names makes a directory of them."""
from __future__ import annotations

import asyncio

from .. import config
from . import overture
from .common import aoi_bbox

TYPES = {"address": "addresses/type=address", "division_area": "divisions/type=division_area"}


async def fetch(ws, http, log, force: bool = False) -> dict:
    out, bbox = ws.raw("names"), aoi_bbox(ws, margin=0.002)
    todo = [(k, out / f"{k}.parquet") for k in TYPES]
    todo = [(k, d) for k, d in todo if force or not ((e := ws.entry(d)) and ws.is_done(d) and e.get("bbox") == bbox)]
    if not todo:
        return {"cached": len(TYPES)}
    fs = await asyncio.to_thread(overture._filesystem)
    release = await asyncio.to_thread(overture.latest_release, fs)
    for kind, dest in todo:
        rows = await asyncio.to_thread(overture._read, fs, release, kind, bbox, dest, TYPES[kind])
        ws.record_file(dest, source="names", url=f"s3://{config.OVERTURE_BUCKET}/release/{release}/theme={TYPES[kind]}/", chunk=None, crs="EPSG:4326",
                       vintage=f"Overture Maps {release}", extra={"bbox": bbox, "rows": rows})
        log(f"  names {kind}: {rows} rows")
    ws.set_vintage("names", release)
    return {"downloaded": len(todo), "release": release}
