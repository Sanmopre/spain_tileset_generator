"""Towns and woods around the area: buildings of Overture Maps and the global canopy height map, as far as `around_m` past the area.

  raw/around/building.parquet   footprints with height, floors, class and roof shape, in EPSG:4326 (the area's own ones too)
  raw/around/canopy.tif         canopy height (m, 255: not known), EPSG:3857, cells of a few metres

Both are read by window from public buckets, without an account: about 100 MB and a minute or two for 25 km. The build step around puts
them on the ground of the horizon.
"""
from __future__ import annotations

import asyncio
import math
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import rasterio
from rasterio.enums import Resampling
from rasterio.transform import from_origin
from rasterio.windows import from_bounds

from .. import config
from ..canopy import CANOPY_CREDIT, CHM_ENV, CHM_URL, quadkeys_for
from . import overture
from .common import aoi_bbox

M_PER_DEG = 111320.0
COLUMNS = ["id", "geometry", "height", "num_floors", "class", "subtype", "roof_shape", "is_underground", "names"]
MERC_R = 6378137.0


def reach_m(ws) -> float:
    """how far towns and woods go: never farther than the horizon"""
    w = ws.manifest["workspace"]
    return min(float(w.get("around_m", config.AROUND_M)), float(w.get("horizon_m", config.HORIZON_M)))


def bounds(ws, reach: float) -> list[float]:
    w, s, e, n = aoi_bbox(ws, 0.0)
    dy, dx = reach / M_PER_DEG, reach / (M_PER_DEG * math.cos(math.radians((s + n) / 2)))
    return [round(v, 6) for v in (w - dx, s - dy, e + dx, n + dy)]


def mercator(lon: float, lat: float) -> tuple[float, float]:
    return MERC_R * math.radians(lon), MERC_R * math.log(math.tan(math.pi / 4 + math.radians(lat) / 2))


def read_buildings(b, dest) -> tuple[int, str]:
    import pyarrow.compute as pc
    import pyarrow.dataset as ds
    import pyarrow.parquet as pq
    fs = overture._filesystem()
    release = overture.latest_release(fs)
    d = ds.dataset(f"{config.OVERTURE_BUCKET}/release/{release}/theme={overture.TYPES['building']}/", filesystem=fs, format="parquet")
    f = pc.field
    t = d.to_table(columns=COLUMNS, filter=(f("bbox", "xmin") <= b[2]) & (f("bbox", "xmax") >= b[0]) & (f("bbox", "ymin") <= b[3]) & (f("bbox", "ymax") >= b[1]))
    part = dest.with_name(dest.name + ".part")
    pq.write_table(t, part)
    part.replace(dest)
    return t.num_rows, release


def read_canopy(b, dest) -> tuple[int, int]:
    """the heights within b -> how many tiles there were, and how many of them the map does not have (the sea)"""
    x0, y0 = mercator(b[0], b[1])
    x1, y1 = mercator(b[2], b[3])
    step = 4 * 2 * math.pi * MERC_R / 2 ** 10 / 32768       # every fourth cell of the map, which has a smaller picture of itself at that size
    w, h = int(math.ceil((x1 - x0) / step)), int(math.ceil((y1 - y0) / step))
    out, t = np.full((h, w), 255, dtype="uint8"), from_origin(x0, y1, step, step)

    def one(qk: str) -> bool:
        with rasterio.Env(**CHM_ENV):
            try:
                src = rasterio.open(CHM_URL.format(qk=qk))
            except rasterio.errors.RasterioIOError as ex:
                if any(k in str(ex) for k in ("404", "403", "does not exist", "not recognized", "AccessDenied")):
                    return False
                raise
            with src:
                sb = src.bounds
                c0, c1 = max(0, round((sb.left - t.c) / step)), min(w, round((sb.right - t.c) / step))
                r0, r1 = max(0, round((t.f - sb.top) / step)), min(h, round((t.f - sb.bottom) / step))
                if c1 > c0 and r1 > r0:
                    win = from_bounds(t.c + c0 * step, t.f - r1 * step, t.c + c1 * step, t.f - r0 * step, src.transform)
                    out[r0:r1, c0:c1] = src.read(1, window=win, out_shape=(r1 - r0, c1 - c0), resampling=Resampling.nearest, boundless=False)
        return True

    keys = quadkeys_for(*b)
    with ThreadPoolExecutor(config.HORIZON_JOBS) as pool:
        got = list(pool.map(one, keys))
    part = dest.with_name(dest.name + ".part")
    with rasterio.open(part, "w", driver="GTiff", width=w, height=h, count=1, dtype="uint8", crs="EPSG:3857", transform=t, nodata=255,
                       compress="DEFLATE", tiled=True) as dst:
        dst.write(out, 1)
    part.replace(dest)
    return len(keys), got.count(False)


async def fetch(ws, http, log) -> dict:
    reach = reach_m(ws)
    if reach <= 0:
        return {"skipped (around 0)": 1}
    b, out, summary = bounds(ws, reach), ws.raw("around"), {}

    async def get(name, read, source, vintage, say):
        dest = out / name
        entry = ws.entry(dest)
        if entry and entry.get("bbox") == b and ws.is_done(dest):
            summary["cached"] = summary.get("cached", 0) + 1
            return
        try:
            got = await asyncio.to_thread(read, b, dest)
        except Exception as ex:
            ws.record_failure(dest, "around", None, repr(ex))
            log(f"  around {name}: FAILED {ex}")
            summary["failed"] = summary.get("failed", 0) + 1
            return
        ws.record_file(dest, source="around", url=source, chunk=None, crs=None, vintage=vintage(got), extra={"bbox": b, "reach_m": reach})
        log(f"  around {name}: {say(got)}")
        summary["downloaded"] = summary.get("downloaded", 0) + 1

    await asyncio.gather(
        get("building.parquet", read_buildings, f"s3://{config.OVERTURE_BUCKET}/", lambda g: f"Overture Maps {g[1]}", lambda g: f"{g[0]} buildings within {reach / 1000:g} km"),
        get("canopy.tif", read_canopy, CHM_URL, lambda g: CANOPY_CREDIT, lambda g: f"{g[0]} tiles of the canopy map ({g[1]} empty)"))
    return summary
