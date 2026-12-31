"""The land around the area, out to the horizon: heights, colours, water and land cover in three grids, finer near the area.

Free, global and without an account, all read by window from their overviews, so a horizon of 200 km is a few hundred MB of
requests and minutes of time:

  heights     Copernicus DEM GLO-30 (AWS open data), above the geoid EGM2008
  water       its water body mask: 1 ocean, 2 lake, 3 river
  photo       ESA WorldCover's cloud-free Sentinel-2 composite of 2021 (red, green, blue; reflectance x 10,000)
  classes     ESA WorldCover 2021

Every grid is in EPSG:4326: raw/horizon/<n>_<what>.tif, n = 0 (nearest) to 2. The build step horizon fits them to the area.
"""
from __future__ import annotations

import asyncio
import math
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import rasterio
from rasterio.transform import from_origin
from rasterio.enums import Resampling
from rasterio.windows import from_bounds

from .. import config
from .common import aoi_bbox
from .worldcover import tile_names as worldcover_tiles

M_PER_DEG = 111320.0
ENV = {"GDAL_HTTP_USERAGENT": config.USER_AGENT, "GDAL_DISABLE_READDIR_ON_OPEN": "EMPTY_DIR",
       "CPL_VSIL_CURL_ALLOWED_EXTENSIONS": ".tif", "GDAL_HTTP_MAX_RETRY": "6", "GDAL_HTTP_RETRY_DELAY": "1",
       "GDAL_HTTP_MULTIRANGE": "YES", "GDAL_HTTP_MERGE_CONSECUTIVE_RANGES": "YES"}


def level_grids(bbox, reach_m: float) -> list[dict]:
    """The grids: how far past the area each one goes, its cell for photo and classes and the one for heights and water.
    Cells grow with the area, so that no grid passes HORIZON_MAX_PX."""
    w, s, e, n = bbox
    lat = (s + n) / 2
    out = []
    for reach, photo_m, height_m in config.HORIZON_LEVELS:
        reach = min(reach, reach_m)
        dy, dx = reach / M_PER_DEG, reach / (M_PER_DEG * math.cos(math.radians(lat)))
        b = (w - dx, max(-85.0, s - dy), e + dx, min(85.0, n + dy))
        size = max((b[2] - b[0]) * M_PER_DEG * math.cos(math.radians(lat)), (b[3] - b[1]) * M_PER_DEG)
        grids = {}
        for what, res in (("photo", photo_m), ("height", height_m)):
            res = max(res, size / config.HORIZON_MAX_PX)
            px, py = res / (M_PER_DEG * math.cos(math.radians(lat))), res / M_PER_DEG
            grids[what] = {"res_m": round(res, 2), "transform": from_origin(b[0], b[3], px, py),
                           "width": int(math.ceil((b[2] - b[0]) / px)), "height": int(math.ceil((b[3] - b[1]) / py))}
        out.append({"reach_m": reach, "bounds": [round(v, 6) for v in b], **grids})
        if reach >= reach_m:
            break
    return out


def degree_tiles(b) -> list[tuple[int, int]]:
    """South-west corners (lat, lon) of the one-degree tiles that touch the bounds."""
    return [(la, lo) for la in range(math.floor(b[1]), math.ceil(b[3])) for lo in range(math.floor(b[0]), math.ceil(b[2]))]


def _ns(la: int) -> str:
    return f"{'N' if la >= 0 else 'S'}{abs(la):02d}"


def _ew(lo: int) -> str:
    return f"{'E' if lo >= 0 else 'W'}{abs(lo):03d}"


def sources(what: str, bounds) -> list[str]:
    if what == "classes":
        return [config.WORLDCOVER_URL.format(tile=t) for t in worldcover_tiles(bounds)]
    url = {"height": config.COP_DEM_URL, "water": config.COP_WBM_URL, "photo": config.S2_COMPOSITE_URL}[what]
    return [url.format(ns=_ns(la), ew=_ew(lo)) for la, lo in degree_tiles(bounds)]


def _read_into(url: str, out: np.ndarray, grid: dict, resampling: Resampling) -> str:
    """One source tile (in EPSG:4326, as all of them are), resampled onto the part of the grid it covers. Tiles of the open sea do not exist."""
    t = grid["transform"]
    with rasterio.Env(**ENV):
        try:
            src = rasterio.open("/vsicurl/" + url)
        except rasterio.errors.RasterioIOError as ex:
            if any(k in str(ex) for k in ("404", "403", "does not exist", "not recognized")):
                return "none"
            raise
        with src:
            sb = src.bounds
            c0, c1 = max(0, round((sb.left - t.c) / t.a)), min(grid["width"], round((sb.right - t.c) / t.a))
            r0, r1 = max(0, round((t.f - sb.top) / -t.e)), min(grid["height"], round((t.f - sb.bottom) / -t.e))
            if c1 <= c0 or r1 <= r0:
                return "outside"
            # (a plain read of the window, scaled: unlike a warp it lets the other threads work meanwhile)
            win = from_bounds(max(sb.left, t.c + c0 * t.a), max(sb.bottom, t.f + r1 * t.e), min(sb.right, t.c + c1 * t.a),
                              min(sb.top, t.f + r0 * t.e), src.transform)
            part = src.read(list(range(1, out.shape[0] + 1)), window=win, out_shape=(out.shape[0], r1 - r0, c1 - c0), resampling=resampling)
            out[:, r0:r1, c0:c1] = part
    return "read"


def _grid(what: str, level: dict) -> tuple[np.ndarray, dict]:
    g = level["height" if what in ("height", "water") else "photo"]
    bands, dtype, resampling = {"height": (1, "float32", Resampling.average), "water": (1, "uint8", Resampling.mode),
                                "photo": (3, "uint16", Resampling.average), "classes": (1, "uint8", Resampling.mode)}[what]
    out = np.zeros((bands, g["height"], g["width"]), dtype=dtype)
    urls = sources(what, level["bounds"])
    with ThreadPoolExecutor(config.HORIZON_JOBS) as pool:
        got = list(pool.map(lambda u: _read_into(u, out, g, resampling), urls))
    if what == "water":     # no tile: open sea
        t = g["transform"]
        for (la, lo), how in zip(degree_tiles(level["bounds"]), got):
            if how == "none":
                c0, c1 = max(0, round((lo - t.c) / t.a)), max(0, round((lo + 1 - t.c) / t.a))
                r0, r1 = max(0, round((t.f - la - 1) / -t.e)), max(0, round((t.f - la) / -t.e))
                out[0, r0:r1, c0:c1] = 1
    return out, g


def _write(dest, a: np.ndarray, g: dict) -> None:
    part = dest.with_name(dest.name + ".part")
    with rasterio.open(part, "w", driver="GTiff", width=g["width"], height=g["height"], count=a.shape[0], dtype=a.dtype,
                       crs="EPSG:4326", transform=g["transform"], compress="DEFLATE", tiled=True,
                       predictor=3 if a.dtype == np.float32 else 2) as dst:
        dst.write(a)
    part.replace(dest)


async def fetch(ws, http, log) -> dict:
    reach = float(ws.manifest["workspace"].get("horizon_m", config.HORIZON_M))
    if reach <= 0:
        return {"skipped (horizon 0)": 1}
    out = ws.raw("horizon")
    summary: dict[str, int] = {}
    for i, level in enumerate(level_grids(aoi_bbox(ws, 0.0), reach)):
        for what in ("height", "water", "photo", "classes"):
            dest = out / f"{i}_{what}.tif"
            entry = ws.entry(dest)
            if entry and entry.get("bbox") == level["bounds"] and ws.is_done(dest):
                summary["cached"] = summary.get("cached", 0) + 1
                continue
            try:
                a, g = await asyncio.to_thread(_grid, what, level)
                await asyncio.to_thread(_write, dest, a, g)
            except Exception as ex:
                ws.record_failure(dest, "horizon", None, repr(ex))
                log(f"  horizon {i} {what}: FAILED {ex}")
                summary["failed"] = summary.get("failed", 0) + 1
                continue
            ws.record_file(dest, source="horizon", url=sources(what, level["bounds"])[0], chunk=None, crs="EPSG:4326",
                           vintage="Copernicus DEM GLO-30, ESA WorldCover 2021", extra={"bbox": level["bounds"], "res_m": g["res_m"], "reach_m": level["reach_m"]})
            log(f"  horizon {i} {what}: {g['width']}x{g['height']} px of {g['res_m']:g} m, {level['reach_m'] / 1000:g} km out")
            summary["downloaded"] = summary.get("downloaded", 0) + 1
    # the undulation of EGM2008, which the heights are above, on a coarse grid
    dest = out / "egm2008.tif"
    if (out / "0_height.tif").exists():
        level = level_grids(aoi_bbox(ws, 0.0), reach)[-1]
        entry = ws.entry(dest)
        if not (entry and entry.get("bbox") == level["bounds"] and ws.is_done(dest)):
            b = level["bounds"]
            g = {"transform": from_origin(b[0] - 0.1, b[3] + 0.1, 1 / 24, 1 / 24), "width": int((b[2] - b[0] + 0.2) * 24) + 2,
                 "height": int((b[3] - b[1] + 0.2) * 24) + 2}
            a = np.zeros((1, g["height"], g["width"]), dtype="float32")
            try:
                how = await asyncio.to_thread(_read_into, config.EGM2008_URL, a, g, Resampling.bilinear)
                if how != "read":
                    raise ValueError(f"no geoid there ({how})")
                await asyncio.to_thread(_write, dest, a, g)
                ws.record_file(dest, source="horizon", url=config.EGM2008_URL, chunk=None, crs="EPSG:4326", vintage="EGM2008",
                               extra={"bbox": level["bounds"]})
            except Exception as ex:
                ws.record_failure(dest, "horizon", None, repr(ex))
                log(f"  horizon geoid: FAILED {ex}")
                summary["failed"] = summary.get("failed", 0) + 1
    ws.set_vintage("horizon", "Copernicus DEM GLO-30; ESA WorldCover 2021 and its Sentinel-2 composite")
    return summary
