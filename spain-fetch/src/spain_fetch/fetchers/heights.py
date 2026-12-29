"""Heights that the IGN measured from the air (PNOA-LiDAR), as grids: the ground at 2 m, what buildings and plants rise above it at 2.5 m.

Two WCS services without a login or a limit per person. One file per chunk and layer in raw/lidar_grids; the build step lidar reads them.
The services give floats only as ArcGrid text (their GeoTIFF is rounded to whole metres), so the text is turned into a small GeoTIFF."""
from __future__ import annotations

import numpy as np
import rasterio
from rasterio.transform import Affine

from .. import config
from fetch_core.fetchers.common import run_all


def parse(body: bytes) -> tuple[np.ndarray, Affine]:
    """the grid of an ArcGrid answer (multipart: the text stands between two headers)"""
    text = body.decode("latin-1")
    at = text.find("ncols")
    if at < 0:
        raise ValueError(f"no grid in the answer: {text[:200]!r}")
    lines = text[at:].split("\n")
    head = {}
    while lines and lines[0][:1].isalpha():
        k, v = lines.pop(0).split()
        head[k.lower()] = float(v)
    w, h, cell = int(head["ncols"]), int(head["nrows"]), head["cellsize"]
    values = " ".join(lines).split(None, w * h)[:w * h]
    if len(values) < w * h:
        raise ValueError(f"the grid is cut off: {len(values)} of {w * h} values")
    a = np.array(values, dtype="float32").reshape(h, w)
    if "nodata_value" in head:
        a[a == np.float32(head["nodata_value"])] = np.nan
    return a, Affine(cell, 0, head["xllcorner"], 0, -cell, head["yllcorner"] + h * cell)


def opener(path):
    with rasterio.open(path):
        pass


async def fetch(ws, http, log) -> dict:
    out = ws.raw("lidar_grids")

    async def job(item) -> str:
        chunk, (layer, (url, coverage, res, (low, high))) = item
        dest = out / f"{layer}_{chunk.id}.tif"
        if ws.is_done(dest, opener):
            return "cached"
        x0, y0, x1, y1 = chunk.bounds()
        n = round((x1 - x0) / res)
        ask = (f"{url}?SERVICE=WCS&VERSION=2.0.1&REQUEST=GetCoverage&COVERAGEID={coverage}&FORMAT=application/asc"
               f"&SUBSET=x({x0:.0f},{x1:.0f})&SUBSET=y({y0:.0f},{y1:.0f})&SCALESIZE=x({n}),y({n})")
        try:
            a, tr = parse(await http.get_bytes(ask))
            if a.shape != (n, n) or abs(tr.a - res) > .01 or abs(tr.c - x0) > res or abs(tr.f - y1) > res:
                raise ValueError(f"unexpected grid {a.shape}, cell {tr.a}, corner {tr.c}, {tr.f}")
            a[(a < low) | (a > high)] = np.nan
            if np.isnan(a).all():
                raise ValueError("no heights: out of coverage")
            tmp = dest.with_suffix(".part.tif")
            dest.parent.mkdir(parents=True, exist_ok=True)
            with rasterio.open(tmp, "w", driver="GTiff", width=n, height=n, count=1, dtype="float32", crs=config.WORK_CRS,
                               transform=Affine(res, 0, x0, 0, -res, y1), nodata=float("nan"), compress="DEFLATE", predictor=3, tiled=True) as ds:
                ds.write(a, 1)
            tmp.replace(dest)
        except Exception as e:  # recorded, the chunk keeps the heights of the map
            ws.record_failure(dest, "lidar_grids", chunk.id, repr(e))
            log(f"  lidar_grids {dest.stem}: FAILED {e!r}")
            return "failed"
        ws.record_file(dest, source="lidar_grids", url=ask, chunk=chunk.id, crs=config.WORK_CRS, vintage=config.LIDAR_GRID_VINTAGE,
                       extra={"res_m": res, "coverage": coverage})
        log(f"  lidar_grids {dest.stem}: ok")
        return "downloaded"

    summary = await run_all([(c, l) for c in ws.chunks for l in config.LIDAR_GRIDS.items()], job)
    ws.set_vintage("lidar_grids", {"product": config.LIDAR_GRID_VINTAGE})
    return summary
