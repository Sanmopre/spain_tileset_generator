"""OSM regional extract from Geofabrik, chosen with index-v1.json (at most one download per day)."""
from __future__ import annotations

import json
import time

from shapely.geometry import shape

from .. import config


def _young(path, max_age_s=config.GEOFABRIK_MIN_AGE_S) -> bool:
    return path.exists() and (time.time() - path.stat().st_mtime) < max_age_s


def choose_region(index: dict, aoi_wgs84) -> dict:
    best = None
    for f in index["features"]:
        if not f.get("geometry") or "pbf" not in f["properties"].get("urls", {}):
            continue
        g = shape(f["geometry"])
        if g.contains(aoi_wgs84):
            if best is None or g.area < best[0]:
                best = (g.area, f["properties"])
    if best is None:
        raise ValueError("no Geofabrik region contains the AOI")
    return best[1]


async def fetch(ws, http, log, force: bool = False) -> dict:
    out = ws.raw("osm")
    idx_path = out / "geofabrik-index-v1.json"
    if force or not _young(idx_path):
        await http.download(config.GEOFABRIK_INDEX_URL, idx_path)
        log("  osm: refreshed Geofabrik index")
    index = json.loads(idx_path.read_text(encoding="utf-8"))
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buffered = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    region = choose_region(index, buffered)
    url = region["urls"]["pbf"]
    dest = out / f"{region['id']}-latest.osm.pbf"
    if not force and _young(dest) and ws.is_done(dest):
        log(f"  osm: {dest.name} is less than a day old, reusing")
        return {"cached": 1}
    if dest.exists() and ws.entry(dest) and not force:
        # Older than a day: refresh only if the server copy changed.
        r = await http.client.head(url)
        lm = r.headers.get("last-modified")
        if lm and lm == ws.entry(dest).get("last_modified"):
            dest.touch()
            log(f"  osm: {dest.name} unchanged on server ({lm})")
            return {"cached": 1}
    log(f"  osm: downloading {url}")
    await http.download(url, dest)
    r = await http.client.head(url)
    lm = r.headers.get("last-modified")
    ws.record_file(dest, source="osm", url=url, chunk=None, crs="EPSG:4326",
                   vintage=f"Geofabrik extract {lm}",
                   extra={"region": region["id"], "last_modified": lm})
    ws.set_vintage("osm", {"region": region["id"], "extract_date": lm})
    return {"downloaded": 1}
