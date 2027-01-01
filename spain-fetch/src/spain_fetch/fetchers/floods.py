"""How deep the rivers flood the land once in 10, 100 and 500 years (IGN / SNCZI, INSPIRE natural risk zones): depth in metres on a
25 m grid, from the OGC API - Coverages that also has the elevation model. One GeoTIFF per return period over the whole area."""
from __future__ import annotations

import numpy as np
import rasterio
from fetch_core.grid import chunks_extent
from rasterio.transform import from_origin

from .. import config

NODATA = -9999.0
BLOCK_M = 20_000.0      # of one request


def blocks(x0: float, y0: float, x1: float, y1: float, side: float = BLOCK_M) -> list[tuple[float, float, float, float]]:
    return [(x, y, min(x + side, x1), min(y + side, y1)) for y in np.arange(y0, y1, side) for x in np.arange(x0, x1, side)]


async def fetch(ws, http, log) -> dict:
    out = ws.raw("floods")
    x0, y0, x1, y1 = extent = chunks_extent(ws.chunks)
    px = config.FLOOD_RES_M
    w, h = int(round((x1 - x0) / px)), int(round((y1 - y0) / px))
    summary: dict[str, int] = {}
    for years in config.FLOOD_YEARS:
        dest = out / f"depth_{years}.tif"
        entry = ws.entry(dest)
        if entry and entry.get("extent") == list(extent) and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            continue
        depth = np.full((h, w), NODATA, "float32")
        url = config.FLOOD_COVERAGE_URL.format(years=years)
        try:
            for i, (a, b, c, d) in enumerate(blocks(*extent)):
                part = out / f"depth_{years}_{i}.part.tif"
                await http.download(f"{url}?subset=x({a:.0f}:{c:.0f}),y({b:.0f}:{d:.0f})&f=GTiff", part, expect_content_type="tiff")
                with rasterio.open(part) as ds:
                    got = ds.read(1)
                    # (the answer's cells lie on the service's own grid, up to half a cell off: the nearest cell)
                    row = int(round((y1 - ds.bounds.top) / px))
                    col = int(round((ds.bounds.left - x0) / px))
                part.unlink()
                r0, c0 = max(row, 0), max(col, 0)
                piece = got[r0 - row:h - row, c0 - col:w - col]
                depth[r0:r0 + piece.shape[0], c0:c0 + piece.shape[1]] = np.where((piece > 0) & (piece < 100), piece, NODATA)
        except Exception as ex:
            ws.record_failure(dest, "floods", None, repr(ex))
            log(f"  floods, {years} years: FAILED {ex!r}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        with rasterio.open(dest, "w", driver="GTiff", width=w, height=h, count=1, dtype="float32", crs=ws.crs, nodata=NODATA,
                           transform=from_origin(x0, y1, px, px), compress="DEFLATE") as dst:
            dst.write(depth, 1)
        wet = depth > 0
        ws.record_file(dest, source="floods", url=url, chunk=None, crs=ws.crs, vintage="SNCZI, current release",
                       extra={"extent": list(extent), "wet": round(float(wet.mean()), 4)})
        log(f"  floods, {years} years: {wet.mean() * 100:.1f} % of the area"
            + (f", {float(np.median(depth[wet])):.1f} m deep in the middle" if wet.any() else ""))
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    ws.set_vintage("floods", "SNCZI flood hazard, return periods " + ", ".join(map(str, config.FLOOD_YEARS)))
    return summary
