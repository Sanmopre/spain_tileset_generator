"""Greenness of every month (NDVI, 10 m) from Sentinel-2, for the seasons of the ground in a client.

The scenes are the public Cloud Optimized GeoTIFFs of the AWS open data bucket `sentinel-cogs` (Element 84's copy of
the Copernicus level 2A products): no account, no key. For each month of S2_YEARS the clearest scenes over the area are
taken, their clouds and shadows cut out with the scene classification, and the middle value kept. The result is one
picture per month in a plane that touches the Earth in the middle of the area (metres to the east and the north), which is
how a client lays it over the ground: raw/sentinel2/ndvi_01.tif ... ndvi_12.tif, NDVI * 200 + 20 (0: not seen).
"""
from __future__ import annotations

import asyncio
import json
import math
import re
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import rasterio
from rasterio.enums import Resampling
from rasterio.transform import from_origin
from rasterio.vrt import WarpedVRT
from rasterio.warp import transform_bounds

from .. import config
from .common import aoi_bbox

SCENES = 4               # clearest scenes of a month, all years together
MAX_PX = 2048            # of a picture's side: larger areas get coarser pixels
GROUND = (4, 5, 6, 7)    # scene classes that show the ground: plants, soil, water, unclassified
ENV = {"GDAL_HTTP_USERAGENT": config.USER_AGENT, "GDAL_DISABLE_READDIR_ON_OPEN": "EMPTY_DIR",
       "CPL_VSIL_CURL_ALLOWED_EXTENSIONS": ".tif", "GDAL_HTTP_MAX_RETRY": "4", "GDAL_HTTP_RETRY_DELAY": "1"}


def mgrs_square(lon: float, lat: float) -> tuple[int, str, str]:
    """(UTM zone, latitude band, 100 km square) of a place: the names of the scenes' tiles."""
    zone = int((lon + 180) // 6) % 60 + 1
    if 56 <= lat < 64 and 3 <= lon < 12:
        zone = 32        # south-west Norway
    band = "CDEFGHJKLMNPQRSTUVWX"[min(max(int((lat + 80) // 8), 0), 19)]
    from pyproj import Transformer
    e, n = Transformer.from_crs(4326, (32600 if lat >= 0 else 32700) + zone, always_xy=True).transform(lon, lat)
    column = ("ABCDEFGH", "JKLMNPQR", "STUVWXYZ")[(zone - 1) % 3][int(e // 100000) - 1]
    row = "ABCDEFGHJKLMNPQRSTUV"[(int(n // 100000) + (5 if zone % 2 == 0 else 0)) % 20]
    return zone, band, column + row


def squares(bounds) -> list[tuple[int, str, str]]:
    w, s, e, n = bounds
    nx = max(2, int((e - w) * 111 * math.cos(math.radians((s + n) / 2)) / 40) + 2)
    ny = max(2, int((n - s) * 111 / 40) + 2)
    return sorted({mgrs_square(w + (e - w) * i / (nx - 1), s + (n - s) * j / (ny - 1)) for i in range(nx) for j in range(ny)})


def area_grid(bounds) -> tuple[str, object, int, list[float], list[float]]:
    """(CRS, transform, pixels of a side, [lon, lat] of the middle, [east-west, north-south] metres): square pixels."""
    w, s, e, n = bounds
    lon, lat = (w + e) / 2, (s + n) / 2
    crs = f"+proj=aeqd +lat_0={lat:.8f} +lon_0={lon:.8f} +ellps=GRS80 +units=m +no_defs"
    x0, y0, x1, y1 = transform_bounds("EPSG:4326", crs, *bounds, densify_pts=21)
    half = max(-x0, x1, -y0, y1)
    px = max(10.0, 2 * half / MAX_PX)
    size = int(math.ceil(2 * half / px))
    side = size * px
    return crs, from_origin(-side / 2, side / 2, px, px), size, [lon, lat], [side, side]


def read_scene(base: str, offset: float, grid) -> np.ndarray:
    """NDVI of a scene on the grid, NaN where clouds, shadows or nothing are."""
    crs, transform, size = grid[:3]
    level = int(math.log2(transform.a / 10.0)) - 1 if transform.a >= 20.0 else None
    bands = []
    for name, how in (("B04", Resampling.bilinear), ("B08", Resampling.bilinear), ("SCL", Resampling.nearest)):
        lv = level if name != "SCL" or level is None else (level - 1 if level > 0 else None)
        with rasterio.Env(**ENV), rasterio.open(f"/vsicurl/{base}/{name}.tif", **({} if lv is None else {"overview_level": min(lv, 3)})) as src, \
                WarpedVRT(src, crs=crs, transform=transform, width=size, height=size, resampling=how, nodata=0) as v:
            bands.append(v.read(1).astype("float32"))
    red, nir, what = bands
    seen = (red > 0) & (nir > 0) & np.isin(what, GROUND)
    red, nir = np.maximum(red + offset, 1), np.maximum(nir + offset, 1)
    return np.where(seen, (nir - red) / (nir + red), np.nan)


def pack(ndvi: np.ndarray) -> np.ndarray:
    return np.where(np.isfinite(ndvi), np.clip(np.nan_to_num(ndvi) * 200 + 20, 1, 255), 0).astype("uint8")


async def _scenes(http, square, year: int, month: int) -> list[tuple[float, str, float]]:
    """[(cloud cover %, address, what to add to a value)] of a tile in a month."""
    zone, band, name = square
    folder = f"sentinel-s2-l2a-cogs/{zone}/{band}/{name}/{year}/{month}/"
    listing = (await http.get_bytes(f"{config.S2_URL}/?list-type=2&delimiter=/&prefix={folder}")).decode()
    found = []
    for scene in sorted(set(re.findall(r"<Prefix>" + re.escape(folder) + r"([^/<]+)/</Prefix>", listing))):
        base = f"{config.S2_URL}/{folder}{scene}"
        try:
            about = json.loads(await http.get_bytes(f"{base}/{scene}.json"))["properties"]
        except Exception:
            continue     # a few scenes have no description
        empty = float(about.get("s2:nodata_pixel_percentage", 0))
        old = float(about.get("s2:processing_baseline", "0") or 0) < 4
        found.append((float(about.get("eo:cloud_cover", 100)) + empty, base,
                      0.0 if old or about.get("earthsearch:boa_offset_applied", False) else -1000.0))
    return found


async def fetch(ws, http, log) -> dict:
    out = ws.raw("sentinel2")
    want = aoi_bbox(ws)
    grid = area_grid(want)
    crs, transform, size, middle, side = grid
    summary: dict[str, int] = {}
    pool = ThreadPoolExecutor(6)
    loop = asyncio.get_running_loop()
    for month in range(1, 13):
        dest = out / f"ndvi_{month:02d}.tif"
        entry = ws.entry(dest)
        if entry and entry.get("bbox") == list(want) and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            continue
        try:
            layers, used = [], []
            for square in squares(want):
                found = [x for part in await asyncio.gather(*(_scenes(http, square, y, month) for y in config.S2_YEARS)) for x in part]
                best = sorted(found)[:SCENES]
                layers += await asyncio.gather(*(loop.run_in_executor(pool, read_scene, base, add, grid) for _, base, add in best))
                used += [base.rsplit("/", 1)[1] for _, base, _ in best]
            if not layers:
                raise RuntimeError("no scenes")
            with np.errstate(all="ignore"):
                import warnings
                with warnings.catch_warnings():
                    warnings.simplefilter("ignore", RuntimeWarning)      # nowhere clear: stays NaN
                    ndvi = np.nanmedian(np.stack(layers), axis=0)
        except Exception as ex:
            ws.record_failure(dest, "sentinel2", None, repr(ex))
            log(f"  sentinel2 {month:02d}: FAILED {ex!r}")
            summary["failed"] = summary.get("failed", 0) + 1
            continue
        part = dest.with_name(dest.name + ".part")
        with rasterio.open(part, "w", driver="GTiff", width=size, height=size, count=1, dtype="uint8", crs=crs, transform=transform,
                           compress="DEFLATE", nodata=0) as dst:
            dst.write(pack(ndvi), 1)
        part.replace(dest)
        ws.record_file(dest, source="sentinel2", url=config.S2_URL, chunk=None, crs=crs, vintage=f"Sentinel-2 L2A, month {month} of {config.S2_YEARS[0]}-{config.S2_YEARS[-1]}",
                       extra={"bbox": list(want), "scenes": used, "middle": middle, "size_m": side})
        log(f"  sentinel2 {month:02d}: {len(used)} scenes, {np.isfinite(ndvi).mean() * 100:.0f} % seen, NDVI {np.nanmedian(ndvi):.2f}")
        summary["downloaded"] = summary.get("downloaded", 0) + 1
    pool.shutdown()
    ws.set_vintage("sentinel2", f"{config.S2_YEARS[0]}-{config.S2_YEARS[-1]} (L2A, monthly)")
    return summary
