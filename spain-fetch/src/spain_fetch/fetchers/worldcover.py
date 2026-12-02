"""ESA WorldCover 2021: windowed reads of the 3x3 degree COG tiles that touch the AOI."""
from __future__ import annotations

import asyncio
import json
import math

import rasterio
from rasterio.windows import from_bounds
from shapely.geometry import shape

from .. import config


def tile_names(bounds) -> list[str]:
    w, s, e, n = bounds
    names = []
    for lat in range(int(math.floor(s / 3) * 3), int(math.floor(n / 3) * 3) + 1, 3):
        for lon in range(int(math.floor(w / 3) * 3), int(math.floor(e / 3) * 3) + 1, 3):
            ns = f"N{lat:02d}" if lat >= 0 else f"S{-lat:02d}"
            ew = f"E{lon:03d}" if lon >= 0 else f"W{-lon:03d}"
            names.append(ns + ew)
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
                    crs=src.crs, transform=src.window_transform(win), compress="DEFLATE", nodata=0)
        part = dest.with_name(dest.name + ".part")
        with rasterio.open(part, "w", **prof) as dst:
            dst.write(data, 1)
        part.replace(dest)
        return {"window_bounds": list(b)}


async def fetch(ws, http, log) -> dict:
    out = ws.raw("worldcover")
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    buffered = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    m = 0.01
    w, s, e, n = buffered.bounds
    want = (w - m, s - m, e + m, n + m)
    summary: dict[str, int] = {}
    for name in tile_names(want):
        dest = out / f"{name}.tif"
        entry = ws.entry(dest)
        if entry and ws.is_done(dest):
            have = entry.get("window_bounds")
            tb = (int(name[4:7]) * (-1 if name[3] == "W" else 1), int(name[1:3]) * (-1 if name[0] == "S" else 1))
            clipped = (max(want[0], tb[0]), max(want[1], tb[1]), min(want[2], tb[0] + 3), min(want[3], tb[1] + 3))
            if have and have[0] <= clipped[0] + 1e-9 and have[1] <= clipped[1] + 1e-9 \
                    and have[2] >= clipped[2] - 1e-9 and have[3] >= clipped[3] - 1e-9:
                summary["cached"] = summary.get("cached", 0) + 1
                continue
        url = config.WORLDCOVER_URL.format(tile=name)
        try:
            extra = await asyncio.to_thread(_read_window, url, want, dest)
        except Exception as ex:
            ws.record_failure(dest, "worldcover", None, repr(ex))
            log(f"  worldcover {name}: FAILED {ex}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        ws.record_file(dest, source="worldcover", url=url, chunk=None, crs="EPSG:4326",
                       vintage="ESA WorldCover 2021 v200", extra={"tile": name, **extra})
        log(f"  worldcover {name}: ok")
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    ws.set_vintage("worldcover", "2021 (v200)")
    return summary
