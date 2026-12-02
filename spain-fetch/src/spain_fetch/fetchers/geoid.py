"""EGM08-REDNAP geoid grid (orthometric -> ellipsoidal heights), from the PROJ CDN."""
from __future__ import annotations

import rasterio

from .. import config


def opener(path):
    with rasterio.open(path):
        pass


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("geoid") / "es_ign_egm08-rednap.tif"
    if ws.is_done(dest, opener):
        return {"cached": 1}
    await http.download(config.GEOID_URL, dest)
    opener(dest)
    ws.record_file(dest, source="geoid", url=config.GEOID_URL, chunk=None, crs="EPSG:4258",
                   vintage=config.GEOID_NAME)
    ws.set_vintage("geoid", config.GEOID_NAME)
    log("  geoid: ok")
    return {"downloaded": 1}
