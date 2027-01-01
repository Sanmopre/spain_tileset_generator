"""The water's surface when the rivers flood (fetcher floods), as a client draws it: norm/flood/flood.json with one file of numbers
beside it. tools/pipeline.py puts the folder into the tileset (docs/guide/water.md).

The service says how deep the water is on a 25 m grid of its own elevation model. What a client needs is the height of the surface:
ground + depth, smoothed (a flood's surface is smooth, the ground under it is not) and carried a little past the edge, so that the
ground itself draws the shore. Beyond that the surface lies under the ground: what the map calls dry stays dry, behind a dyke too.

levels.bin (zlib, little-endian float32, row by row from the north): for each cell the ellipsoidal heights of the 10, 100 and 500 year
surfaces. flow.png: which way the 100 year flood runs and how fast (red east, green north, 128 = still, 127 steps = 4 m/s)."""
from __future__ import annotations

import json
import shutil
import zlib

import numpy as np
import rasterio
from fetch_core.build.plane import plane_grid
from PIL import Image
from rasterio.warp import Resampling, reproject
from scipy import ndimage

from .. import config

SMOOTH_M = 45.0         # of the surface
PAST_EDGE = 1           # cells that the surface goes on beyond the map's edge
UNDER_M = 4.0           # how far under the ground the surface lies where it is dry
CELL_M = 20.0
FASTEST = 4.0           # m/s in flow.png
ROUGHNESS = 0.05        # Manning's n of fields and riverside woods


def surface(ground: np.ndarray, depth: np.ndarray, sigma: float) -> np.ndarray:
    """Height of the flood's surface; NaN where it is dry. ground, depth: same grid, NaN = not known or dry. sigma: cells."""
    wet = np.isfinite(depth) & np.isfinite(ground)
    if not wet.any():
        return np.full(ground.shape, np.nan, "float32")
    level = np.where(wet, ground + np.nan_to_num(depth), 0.0)
    # deep water says more about the surface than its edge, where the two elevation models differ
    weight = np.where(wet, np.clip(np.nan_to_num(depth), 0.05, 2.0), 0.0)
    total = ndimage.gaussian_filter(weight, sigma, truncate=3.0)
    smooth = np.divide(ndimage.gaussian_filter(level * weight, sigma, truncate=3.0), total, out=np.zeros_like(level), where=total > 1e-6)
    near = ndimage.binary_dilation(wet, np.ones((3, 3), bool), iterations=PAST_EDGE) & (total > 1e-6)
    return np.where(near, smooth, np.nan).astype("float32")


def flow(level: np.ndarray, depth: np.ndarray, cell: float) -> tuple[np.ndarray, np.ndarray]:
    """Speed (m/s) towards east and north of the water, down the smoothed surface (Manning)."""
    wet = np.isfinite(level)
    if not wet.any():
        return np.zeros(level.shape, "float32"), np.zeros(level.shape, "float32")
    fill = ndimage.distance_transform_edt(~wet, return_distances=False, return_indices=True)
    wide = ndimage.gaussian_filter(np.where(wet, level, 0.0)[tuple(fill)], 6.0)
    south, east = np.gradient(wide, cell)
    slope = np.hypot(south, east)
    deep = np.clip(np.nan_to_num(depth), 0.0, 6.0)
    speed = np.minimum(deep ** (2 / 3) * np.sqrt(slope) / ROUGHNESS, FASTEST)
    scale = np.divide(speed, slope, out=np.zeros_like(speed), where=slope > 1e-7) * wet
    return (-east * scale).astype("float32"), (south * scale).astype("float32")


def run(ws, log) -> dict:
    out = ws.norm("flood")
    files = [ws.p("raw", "floods", f"depth_{y}.tif") for y in config.FLOOD_YEARS]
    shutil.rmtree(out, ignore_errors=True)
    if not all(f.exists() for f in files):
        log("  no flood maps (fetch --only floods)")
        return {"wet_km2": []}
    with rasterio.open(files[0]) as ds:
        shape, transform, crs, px = ds.shape, ds.transform, ds.crs, ds.res[0]
    ground = np.full(shape, np.nan, "float32")
    with rasterio.open(ws.norm("dem_ellipsoidal.tif")) as dem:
        reproject(rasterio.band(dem, 1), ground, dst_transform=transform, dst_crs=crs, dst_nodata=np.nan, resampling=Resampling.average)
    levels, depths = [], []
    for f in files:
        with rasterio.open(f) as ds:
            d = ds.read(1)
        depths.append(np.where(d > 0, d, np.nan))
        levels.append(surface(ground, depths[-1], SMOOTH_M / px))
    wet = [round(float(np.isfinite(d).sum()) * px * px / 1e6, 3) for d in depths]
    if wet[-1] == 0:
        log("  the flood maps are dry here")
        return {"wet_km2": wet}
    for i in (1, 2):    # a rarer flood is never lower
        levels[i] = np.fmax(levels[i], levels[i - 1])
    plane = plane_grid(ws, CELL_M, margin_m=0.0, most=2048)
    dry = ground - UNDER_M
    bands = []
    for level in levels:
        # outwards it falls under the ground within a cell, so that the shore is where the ground rises over it
        whole = np.where(np.isfinite(level), level, dry).astype("float32")
        band = np.full((plane.height, plane.width), np.nan, "float32")
        reproject(whole, band, src_transform=transform, src_crs=crs, src_nodata=np.nan, dst_transform=plane.transform, dst_crs=plane.crs,
                  dst_nodata=np.nan, resampling=Resampling.bilinear)
        bands.append(np.where(np.isfinite(band), band, -1000.0))
    u, v = flow(levels[1], depths[1], px)
    picture = np.full((plane.height, plane.width, 3), 128, "uint8")
    for c, part in enumerate((u, v)):
        band = np.zeros((plane.height, plane.width), "float32")
        reproject(ndimage.gaussian_filter(part, 1.0), band, src_transform=transform, src_crs=crs, dst_transform=plane.transform, dst_crs=plane.crs,
                  resampling=Resampling.bilinear)
        picture[..., c] = np.clip(np.round(128 + band / FASTEST * 127), 1, 255)
    out.mkdir()
    (out / "levels.bin").write_bytes(zlib.compress(np.stack(bands, axis=-1).astype("<f4").tobytes(), 6))
    Image.fromarray(picture).save(out / "flow.png", optimize=True)
    (out / "flood.json").write_text(json.dumps({
        "version": 1, "about": "Height of the water (ellipsoidal m) when the rivers flood; under the ground where it is dry. East is right, "
        "north is up, in the plane that touches the Earth in the middle.",
        "years": list(config.FLOOD_YEARS), "levels": "levels.bin", "size": [plane.width, plane.height], "flow": "flow.png", "fastest": FASTEST,
        "middle": plane.middle, "size_m": plane.size_m, "wet_km2": wet, "attribution": config.FLOOD_ATTRIBUTION}, indent=1), encoding="utf-8")
    if config.FLOOD_ATTRIBUTION not in ws.manifest["attribution"]:
        ws.manifest["attribution"].append(config.FLOOD_ATTRIBUTION)
    log("  flooded: " + ", ".join(f"{a} km2 once in {y} years" for a, y in zip(wet, config.FLOOD_YEARS)))
    return {"wet_km2": wet, "size": [plane.width, plane.height], "outputs": ["norm/flood/flood.json"]}
