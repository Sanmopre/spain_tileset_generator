"""PNOA orthophoto chunks from the IGN WMS pnoa-ma (GetMap, split under the max image size)."""
from __future__ import annotations

import math
import warnings

import numpy as np
import rasterio
from rasterio.io import MemoryFile
from rasterio.transform import from_bounds

from .. import config
from fetch_core.fetchers.common import run_all


def opener(path):
    with rasterio.open(path) as ds:
        if ds.count != 3:
            raise ValueError("not RGB")


def is_blank(rgb: np.ndarray) -> bool:
    """All-white or all-black (or nearly uniform) usually means out of coverage."""
    m, s = float(rgb.mean()), float(rgb.std())
    return s < 2.0 and (m > 250 or m < 5)


def _getmap_params(bbox, w, h) -> dict:
    return {
        "SERVICE": "WMS", "VERSION": "1.3.0", "REQUEST": "GetMap",
        "LAYERS": config.PNOA_LAYER, "STYLES": "", "CRS": config.WORK_CRS,
        "BBOX": ",".join(f"{v:.3f}" for v in bbox), "WIDTH": str(w), "HEIGHT": str(h),
        "FORMAT": "image/jpeg",
    }


async def flight_date(http, chunk) -> dict | None:
    """GetFeatureInfo on the mosaic-element layer at the chunk centre: flight date + resolution."""
    x0, y0, x1, y1 = chunk.bounds()
    params = {
        "SERVICE": "WMS", "VERSION": "1.3.0", "REQUEST": "GetFeatureInfo",
        "LAYERS": config.PNOA_INFO_LAYER, "QUERY_LAYERS": config.PNOA_INFO_LAYER, "STYLES": "",
        "CRS": config.WORK_CRS, "BBOX": f"{x0},{y0},{x1},{y1}", "WIDTH": "256", "HEIGHT": "256",
        "I": "128", "J": "128", "INFO_FORMAT": "application/json",
    }
    try:
        import json
        js = json.loads(await http.get_bytes(config.PNOA_WMS_URL, params))
        props = js["features"][0]["properties"]
        return {"date": props.get("Fecha"), "resolution_m": props.get("Resolucion")}
    except Exception:
        return None


async def fetch(ws, http, log, res_m: float | None = None) -> dict:
    res = res_m or ws.manifest["workspace"].get("pnoa_res_m", config.PNOA_DEFAULT_RES_M)
    out = ws.raw("pnoa")
    size = config.CHUNK_SIZE_M
    px = int(round(size / res))
    n = math.ceil(px / config.PNOA_MAX_PX)        # sub-tiles per axis
    sub_px = math.ceil(px / n)
    vintages: dict[str, int] = {}

    async def job(chunk) -> str:
        dest = out / f"{chunk.id}.tif"
        e = ws.entry(dest)
        if e and e.get("res_m") == res and ws.is_done(dest, opener):
            if not e.get("flight"):  # an earlier GetFeatureInfo failed: try again (cheap)
                e["flight"] = await flight_date(http, chunk)
                if e["flight"]:
                    e["vintage"] = f"PNOA flight {e['flight']['date']}"
            if e.get("flight"):
                d = e["flight"].get("date")
                vintages[d] = vintages.get(d, 0) + 1
            return "cached"
        x0, y0, _, _ = chunk.bounds()
        mosaic = np.zeros((3, n * sub_px, n * sub_px), dtype=np.uint8)
        step = sub_px * res
        requests = 0

        async def getmap(bbox, w: int, h: int, depth: int = 0) -> np.ndarray:
            """One GetMap of w x h px; if the server keeps failing (502/504 on heavy areas), split into 2x2.
            The halves may differ by a pixel (odd sizes: the right / bottom parts take the extra one), so the
            parts are not always square: the pixel size stays exactly `res` either way."""
            nonlocal requests
            try:
                data = await http.get_bytes(config.PNOA_WMS_URL, _getmap_params(bbox, w, h),
                                            attempts=3 if max(w, h) > 256 else None)
                requests += 1
                if data[:2] != b"\xff\xd8":
                    raise ValueError(f"not a JPEG: {data[:200]!r}")
                with warnings.catch_warnings():
                    warnings.simplefilter("ignore")
                    with MemoryFile(data) as mf, mf.open() as ds:
                        img = ds.read()[:3]
                if img.shape[1:] != (h, w):
                    raise ValueError(f"unexpected image size {img.shape[2]}x{img.shape[1]}, want {w}x{h}")
                return img
            except Exception:
                if max(w, h) <= 256 or depth >= 3:
                    raise
                log(f"  pnoa {chunk.id}: GetMap {w}x{h}px failed, splitting into 2x2")
                hw, hh = w // 2, h // 2
                bx0, by0, bx1, by1 = bbox
                mx, my = bx0 + hw * res, by1 - hh * res
                img = np.zeros((3, h, w), dtype=np.uint8)
                # (bbox, top row, left col, width, height)
                parts = [((bx0, my, mx, by1), 0, 0, hw, hh), ((mx, my, bx1, by1), 0, hw, w - hw, hh),
                         ((bx0, by0, mx, my), hh, 0, hw, h - hh), ((mx, by0, bx1, my), hh, hw, w - hw, h - hh)]
                for bb, r0, c0, pw, ph in parts:
                    img[:, r0:r0 + ph, c0:c0 + pw] = await getmap(bb, pw, ph, depth + 1)
                return img

        try:
            for j in range(n):          # rows, from the top
                for i in range(n):
                    bx0 = x0 + i * step
                    by1 = y0 + size - j * step
                    bbox = (bx0, by1 - step, bx0 + step, by1)
                    mosaic[:, j * sub_px:(j + 1) * sub_px, i * sub_px:(i + 1) * sub_px] = await getmap(bbox, sub_px, sub_px)
            mosaic = mosaic[:, :px, :px]
            if is_blank(mosaic):
                raise ValueError("blank image: out of PNOA coverage")
            part = dest.with_name(dest.name + ".part")
            profile = dict(driver="GTiff", width=px, height=px, count=3, dtype="uint8",
                           crs=config.WORK_CRS, transform=from_bounds(x0, y0, x0 + size, y0 + size, px, px),
                           tiled=True, blockxsize=512, blockysize=512, compress="JPEG",
                           photometric="YCBCR", jpeg_quality=90)
            with rasterio.open(part, "w", **profile) as dst:
                dst.write(mosaic)
            part.replace(dest)
        except Exception as ex:
            ws.record_failure(dest, "pnoa", chunk.id, repr(ex))
            log(f"  pnoa {chunk.id}: FAILED {ex}")
            return "failed"
        flight = await flight_date(http, chunk)
        if flight and flight.get("date"):
            vintages[flight["date"]] = vintages.get(flight["date"], 0) + 1
        ws.record_file(dest, source="pnoa", url=f"{config.PNOA_WMS_URL} GetMap {config.PNOA_LAYER} ({n}x{n} sub-tiles)",
                       chunk=chunk.id, crs=config.WORK_CRS,
                       vintage=f"PNOA flight {flight['date']}" if flight else None,
                       extra={"res_m": res, "flight": flight, "requests": requests})
        log(f"  pnoa {chunk.id}: ok ({requests} requests, flight {flight and flight.get('date')})")
        return "downloaded"

    summary = await run_all(ws.chunks, job)
    ws.manifest["workspace"]["pnoa_res_m"] = res
    ws.set_vintage("pnoa", {"flights": vintages, "res_m": res})
    return summary
