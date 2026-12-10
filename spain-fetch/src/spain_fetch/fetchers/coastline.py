"""OSM coastline (natural=coastline ways) for the AOI, from the Overpass API.

OSM has no sea polygons: the sea is the area on the right of the coastline ways (land on the left). The build step
`sea` closes these lines against the workspace box into sea polygons. Overpass is used instead of the Geofabrik
extract so that low-resolution workspaces (which download no OSM extract) and areas across a border (no single
Geofabrik region) get the coastline too: it is a small download (tens of KB per 100 km of coast).
"""
from __future__ import annotations

import json

import shapely
from pyproj import Transformer
from shapely.geometry import shape

from .. import config
from ..grid import chunks_extent


async def fetch(ws, http, log) -> dict:
    out = ws.raw("coastline")
    dest = out / "coastline.json"
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buffered = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    # The sea step closes the coastline against the chunk extent (EPSG:25830), which is rotated against lon/lat far
    # from the zone's central meridian (about 3 degrees in Catalonia): take the bbox of the whole extent in lon/lat,
    # not only of the buffered AOI, or the ways crossing the extent's far corners are missing and the coast stops
    # short of the border.
    x0, y0, x1, y1 = chunks_extent(ws.chunks)
    ring = shapely.segmentize(shapely.box(x0, y0, x1, y1).exterior, 500.0)
    to_ll = Transformer.from_crs(config.WORK_CRS, "EPSG:4326", always_xy=True)
    lon, lat = to_ll.transform(*zip(*ring.coords))
    m = 0.02  # degrees of margin, so the ways reach past the extent
    w, s, e, n = buffered.bounds
    w, s, e, n = min(w, min(lon)), min(s, min(lat)), max(e, max(lon)), max(n, max(lat))
    bbox = [round(v, 5) for v in (s - m, w - m, n + m, e + m)]
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and ws.is_done(dest):
        return {"cached": 1}
    query = (f"[out:json][timeout:{config.OVERPASS_TIMEOUT_S}];"
             f'way["natural"="coastline"]({bbox[0]},{bbox[1]},{bbox[2]},{bbox[3]});out geom;')
    try:
        data = await http.get_bytes(config.OVERPASS_URL, {"data": query})
        doc = json.loads(data)
        ways = [el for el in doc.get("elements", []) if el.get("type") == "way" and el.get("geometry")]
        part = dest.with_name(dest.name + ".part")
        part.write_text(json.dumps({"bbox_swne": bbox, "osm_base": doc.get("osm3s", {}).get("timestamp_osm_base"),
                                    "ways": [{"id": w_["id"], "coords": [[p["lon"], p["lat"]] for p in w_["geometry"]]}
                                             for w_ in ways]}), encoding="utf-8")
        part.replace(dest)
    except Exception as ex:
        ws.record_failure(dest, "coastline", None, repr(ex))
        log(f"  coastline: FAILED {ex}")
        return {"failed": 1}
    ws.record_file(dest, source="coastline", url=config.OVERPASS_URL, chunk=None, crs="EPSG:4326",
                   vintage=doc.get("osm3s", {}).get("timestamp_osm_base"),
                   extra={"bbox": bbox, "ways": len(ways)})
    log(f"  coastline: {len(ways)} ways")
    return {"downloaded": 1}
