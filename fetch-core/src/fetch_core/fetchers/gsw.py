"""JRC Global Surface Water 1984-2021 (v1.4) occurrence: windowed reads of the 10x10 degree tiles over the AOI.

Occurrence is the share (0-100 %) of the valid Landsat observations of 1984-2021 that saw water; 255 is no data.
The tiles are tiled GeoTIFFs, so only the window over the AOI is read (like WorldCover). Tiles are named after their
north-west corner: 10W_50N covers 10-0 W, 40-50 N.
"""
from __future__ import annotations

import asyncio
import math

import rasterio
from rasterio.windows import from_bounds

from .. import config
from .common import aoi_bbox


def tile_names(bounds) -> list[str]:
    w, s, e, n = bounds
    names = []
    for top in range(int(math.floor(s / 10) * 10) + 10, int(math.floor(n / 10) * 10) + 11, 10):
        for left in range(int(math.floor(w / 10) * 10), int(math.floor(e / 10) * 10) + 1, 10):
            ew = f"{abs(left)}{'W' if left < 0 else 'E'}"
            ns = f"{abs(top)}{'N' if top > 0 else 'S'}"
            names.append(f"{ew}_{ns}")
    return names


def _read_window(url: str, bounds, dest) -> dict:
    env = {"GDAL_HTTP_USERAGENT": config.USER_AGENT, "GDAL_DISABLE_READDIR_ON_OPEN": "EMPTY_DIR",
           "CPL_VSIL_CURL_ALLOWED_EXTENSIONS": ".tif"}
    with rasterio.Env(**env), rasterio.open("/vsicurl/" + url) as src:
        tb = src.bounds
        b = (max(bounds[0], tb.left), max(bounds[1], tb.bottom), min(bounds[2], tb.right), min(bounds[3], tb.top))
        win = from_bounds(*b, transform=src.transform).round_offsets().round_lengths()
        data = src.read(1, window=win)
        prof = dict(driver="GTiff", width=data.shape[1], height=data.shape[0], count=1, dtype="uint8",
                    crs=src.crs, transform=src.window_transform(win), compress="DEFLATE", nodata=255)
        part = dest.with_name(dest.name + ".part")
        with rasterio.open(part, "w", **prof) as dst:
            dst.write(data, 1)
        part.replace(dest)
        return {"window_bounds": list(b)}


async def fetch(ws, http, log) -> dict:
    out = ws.raw("gsw")
    want = aoi_bbox(ws)
    summary: dict[str, int] = {}
    for name in tile_names(want):
        dest = out / f"occurrence_{name}.tif"
        entry = ws.entry(dest)
        if entry and entry.get("bbox") == want and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            continue
        url = config.GSW_URL.format(tile=name)
        try:
            extra = await asyncio.to_thread(_read_window, url, want, dest)
        except Exception as ex:
            ws.record_failure(dest, "gsw", None, repr(ex))
            log(f"  gsw {name}: FAILED {ex}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        ws.record_file(dest, source="gsw", url=url, chunk=None, crs="EPSG:4326",
                       vintage="JRC GSW 1984-2021 v1.4", extra={"tile": name, "bbox": want, **extra})
        log(f"  gsw {name}: ok")
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    ws.set_vintage("gsw", "1984-2021 (v1.4, occurrence)")
    return summary
