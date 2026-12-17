"""EMODnet Digital Bathymetry (DTM) mean depth over the AOI, from the EMODnet WCS (GeoTIFF, EPSG:4326, ~115 m).

Values are metres, negative below sea level (EMODnet's vertical reference is LAT where available, else MSL).
Only the sea uses it (build step dem: the sea floor under norm/sea.gpkg), so an AOI whose coastline download found
no coast is skipped.
"""
from __future__ import annotations

import json

import rasterio

from .. import config
from .common import aoi_bbox


def no_coast(ws) -> bool:
    p = ws.p("raw", "coastline", "coastline.json")
    if not p.exists():
        return False  # unknown: fetch anyway
    try:
        return not json.loads(p.read_text(encoding="utf-8")).get("ways")
    except ValueError:
        return False


async def fetch(ws, http, log) -> dict:
    out = ws.raw("bathymetry")
    dest = out / "emodnet.tif"
    if no_coast(ws):
        log("  bathymetry: no coastline in the AOI, skipped")
        return {"skipped (no coast)": 1}
    w, s, e, n = aoi_bbox(ws, margin=0.03)
    bbox = [w, s, e, n]
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and ws.is_done(dest):
        return {"cached": 1}
    params = [("SERVICE", "WCS"), ("VERSION", "2.0.1"), ("REQUEST", "GetCoverage"),
              ("COVERAGEID", config.BATHY_COVERAGE), ("SUBSET", f"Long({w},{e})"), ("SUBSET", f"Lat({s},{n})"),
              ("FORMAT", "image/tiff")]
    try:
        await http.download(config.BATHY_WCS_URL, dest, params=params, expect_content_type="image/tiff")
        with rasterio.open(dest) as src:  # a broken or empty answer fails here, not in the build
            band = src.read(1)
            extra = {"bbox": bbox, "shape": list(band.shape), "min_m": float(band.min()), "max_m": float(band.max())}
    except Exception as ex:
        dest.unlink(missing_ok=True)
        ws.record_failure(dest, "bathymetry", None, repr(ex))
        log(f"  bathymetry: FAILED {ex}")
        return {"failed": 1}
    ws.record_file(dest, source="bathymetry", url=f"{config.BATHY_WCS_URL} {config.BATHY_COVERAGE}", chunk=None,
                   crs="EPSG:4326", vintage="EMODnet DTM (current release)", extra=extra)
    ws.set_vintage("bathymetry", f"EMODnet Digital Bathymetry, coverage {config.BATHY_COVERAGE}")
    log(f"  bathymetry: {extra['shape'][1]}x{extra['shape'][0]} px, {extra['min_m']:.1f}..{extra['max_m']:.1f} m")
    return {"downloaded": 1}
