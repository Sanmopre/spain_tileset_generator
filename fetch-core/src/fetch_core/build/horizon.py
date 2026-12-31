"""The land around the area (fetcher horizon), fitted to the area: norm/horizon/<n>_{height,photo,water,classes}.tif, in EPSG:4326.

  height    ellipsoidal metres; under the sea a flat floor SEA_DEPTH_M below its surface, lakes and rivers at their surface
  photo     8-bit red, green, blue, in the tone of the area's own orthophoto
  water     0 land, 1 sea, 2 lake, 3 river
  classes   the workspace's land-cover classes

and norm/horizon/geoid.tif, the undulation: the area's own geoid, EGM2008 beyond it.

Where the two meet, the horizon takes the area's ground and colours and lets go of them over some distance: the satellite
heights are those of roofs and tree tops, and the satellite's light is another. The tone is fitted on the land that both
photos show. The tiler's layers horizon and horizon_water draw it.
"""
from __future__ import annotations

import math
import shutil

import numpy as np
import rasterio
from rasterio.warp import Resampling, reproject
from scipy import ndimage

from .. import config
from ..classes import ClassMap

SEA_DEPTH_M = 8.0
HEIGHT_BLEND_M = 900.0      # the area's ground fades out over this distance ...
PHOTO_BLEND_M = 2500.0      # ... and what is left of the difference in colour over this one
TONE_BLEND_M = 40_000.0     # the area's tone gives way to the usual one
# The usual tone: photo = a + b * reflectance ^ (1 / 2.2), per channel; the mean of what fit_tone finds around Benalmádena and El Atazar.
GAMMA = 1 / 2.2
TONE = np.array([[-81.0, 552.0], [-85.0, 584.0], [-43.0, 518.0]])
M_PER_DEG = 111320.0


def fit_tone(refl: np.ndarray, photo: np.ndarray, usual: np.ndarray = TONE) -> np.ndarray:
    """(a, b) per channel that turns reflectance (3, n) into the orthophoto's values (3, n). Few or uniform pixels pull it
    towards the usual tone."""
    out = usual.copy()
    n = refl.shape[1]
    if n < 500:
        return out
    x = np.clip(refl, 0, 1) ** GAMMA
    for c in range(3):
        mx, my = float(x[c].mean()), float(photo[c].mean())
        # matching of mean and spread (a least-squares line would flatten the picture: the two photos do not match pixel by pixel)
        b = float(photo[c].std()) / max(float(x[c].std()), 1e-4)
        b = min(max(b, 0.6 * usual[c, 1]), 1.35 * usual[c, 1])
        w = n / (n + 20_000.0)
        out[c, 1] = w * b + (1 - w) * usual[c, 1]
        out[c, 0] = my - out[c, 1] * mx
    return out


def spread(diff: np.ndarray, known: np.ndarray, cell_m: tuple[float, float], reach_m: float, smooth_m: float) -> np.ndarray:
    """The difference `diff`, known at `known`, carried past its edge: that of the nearest known cell, smoothed, fading out
    over `reach_m`. diff: (bands, h, w)."""
    dist, (iy, ix) = ndimage.distance_transform_edt(~known, sampling=cell_m, return_indices=True)
    fade = np.exp(-(dist / (0.6 * reach_m)) ** 2)
    near = dist < 2.5 * reach_m
    sigma = (smooth_m / cell_m[0], smooth_m / cell_m[1])
    out = np.zeros_like(diff)
    for b in range(diff.shape[0]):
        d = np.where(near, diff[b][iy, ix], 0.0)
        # further out it varies less from place to place
        soft = ndimage.gaussian_filter(d, sigma, mode="nearest")
        wide = ndimage.gaussian_filter(d, (4 * sigma[0], 4 * sigma[1]), mode="nearest")
        k = np.clip(dist / reach_m, 0, 1)
        out[b] = np.where(known, diff[b], ((1 - k) * soft + k * wide) * fade)
    return out


def _on_grid(src_path, grid, bands: int) -> np.ndarray:
    """A raster of the workspace, averaged onto a horizon grid; NaN where it has nothing."""
    out = np.full((bands, grid["height"], grid["width"]), np.nan, dtype="float32")
    with rasterio.open(src_path) as s:
        for b in range(bands):
            reproject(rasterio.band(s, b + 1), out[b], dst_transform=grid["transform"], dst_crs=grid["crs"],
                      src_nodata=s.nodata, dst_nodata=np.nan, resampling=Resampling.average)
    return out


def undulation(raw, own) -> tuple[np.ndarray, dict]:
    """EGM2008 on the horizon's coarse grid, with the workspace's own geoid where it has one, joined over half a degree."""
    with rasterio.open(raw / "egm2008.tif") as s:
        far, prof = s.read(1), s.profile
    if own.exists():
        near = np.full(far.shape, np.nan, dtype="float32")
        with rasterio.open(own) as s:
            reproject(rasterio.band(s, 1), near, dst_transform=prof["transform"], dst_crs="EPSG:4326", src_crs=s.crs or "EPSG:4326",
                      src_nodata=s.nodata, dst_nodata=np.nan, resampling=Resampling.bilinear)
        ok = np.isfinite(near)
        if ok.any():
            inside = ndimage.distance_transform_edt(np.pad(ok, 1, mode="edge")) [1:-1, 1:-1] if not ok.all() else np.full(ok.shape, 1e6)
            w = np.clip(inside * prof["transform"].a / 0.5, 0, 1) * ok
            far = np.where(ok, w * np.nan_to_num(near) + (1 - w) * far, far)
    return far.astype("float32"), prof


def _write(path, a: np.ndarray, like: dict) -> None:
    prof = {**like, "driver": "GTiff", "count": a.shape[0], "dtype": a.dtype, "compress": "DEFLATE", "tiled": True,
            "blockxsize": 256, "blockysize": 256, "predictor": 3 if a.dtype == np.float32 else 2, "nodata": None}
    part = path.with_name(path.name + ".part")
    with rasterio.open(part, "w", **prof) as dst:
        dst.write(a)
    part.replace(path)


def run(ws, log) -> dict:
    raw, out = ws.p("raw", "horizon"), ws.norm("horizon")
    shutil.rmtree(out, ignore_errors=True)
    n = 0
    while all((raw / f"{n}_{w}.tif").exists() for w in ("height", "water", "photo", "classes")):
        n += 1
    if n == 0 or not (raw / "egm2008.tif").exists():
        log("  no horizon downloaded: none drawn")
        return {"levels": 0, "outputs": []}
    out.mkdir(parents=True)
    geoid, gprof = undulation(raw, ws.norm("geoid.tif"))
    _write(out / "geoid.tif", geoid[None], gprof)
    cm = ClassMap(ws.classes())
    lut = np.zeros(256, dtype="uint8")
    for k, v in cm.worldcover.items():
        lut[k] = v
    water_class = next((c["id"] for c in cm.classes.values() if c["name"] == "water"), 0)
    tone, report = None, {"levels": n, "outputs": ["norm/horizon/geoid.tif"]}
    for i in range(n):
        with rasterio.open(raw / f"{i}_height.tif") as s:
            height, hprof, htr = s.read(1), s.profile, s.transform
        with rasterio.open(raw / f"{i}_water.tif") as s:
            wbm = s.read(1)
        with rasterio.open(raw / f"{i}_photo.tif") as s:
            refl, pprof, ptr = s.read(), s.profile, s.transform
        with rasterio.open(raw / f"{i}_classes.tif") as s:
            wc = s.read(1)
        cos = math.cos(math.radians(htr.f + htr.e * height.shape[0] / 2))
        hcell = (-htr.e * M_PER_DEG, htr.a * M_PER_DEG * cos)
        pcell = (-ptr.e * M_PER_DEG, ptr.a * M_PER_DEG * cos)
        N = np.zeros_like(height)
        reproject(geoid, N, src_transform=gprof["transform"], src_crs="EPSG:4326", dst_transform=htr, dst_crs="EPSG:4326",
                  resampling=Resampling.bilinear)
        # -- ground
        sea = wbm == 1
        height = height + N
        own = _on_grid(ws.norm("dem_ellipsoidal.tif"), hprof, 1)[0]
        known = np.isfinite(own) & ~sea
        if known.any():
            height = height + spread(np.where(known, own - height, 0.0)[None], known, hcell, HEIGHT_BLEND_M, 60.0)[0]
        height = np.where(sea, N - SEA_DEPTH_M, height).astype("float32")
        water = np.where(sea, 1, np.where(wbm >= 2, wbm, 0)).astype("uint8")
        # -- colours
        sea_px = np.zeros(refl.shape[1:], dtype="uint8")
        reproject(water, sea_px, src_transform=htr, src_crs="EPSG:4326", dst_transform=ptr, dst_crs="EPSG:4326", resampling=Resampling.nearest)
        r = refl.astype("float32") / 10000.0
        empty = refl.max(axis=0) == 0
        own = _on_grid(ws.norm("ortho.tif"), pprof, 3)
        with rasterio.open(ws.norm("dem_ellipsoidal.tif")) as s:     # (the photo has no "nothing here": the ground's grid has)
            have = np.full(refl.shape[1:], np.nan, dtype="float32")
            reproject(rasterio.band(s, 1), have, dst_transform=ptr, dst_crs="EPSG:4326", src_nodata=s.nodata, dst_nodata=np.nan, resampling=Resampling.average)
        known = np.isfinite(own).all(axis=0) & np.isfinite(have)
        fit = known & ~empty & (sea_px == 0)
        if i == 0:
            tone = fit_tone(r[:, fit], own[:, fit])
            report["tone"] = [[round(float(v), 1) for v in t] for t in tone]
            report["fitted_on_px"] = int(fit.sum())
        far = np.clip(ndimage.distance_transform_edt(~known, sampling=pcell) / TONE_BLEND_M, 0, 1) if known.any() else np.ones(known.shape)
        far = far * far * (3 - 2 * far)
        x = np.clip(r, 0, 1) ** GAMMA
        rgb = np.stack([(1 - far) * (tone[c, 0] + tone[c, 1] * x[c]) + far * (TONE[c, 0] + TONE[c, 1] * x[c]) for c in range(3)])
        if empty.any():     # the open sea, and small gaps
            for c in range(3):
                rgb[c][empty] = config.SEA_RGB[c]
        rgb = np.clip(rgb, 0, 255)
        if fit.any():
            rgb = rgb + spread(np.where(fit, own - rgb, 0.0).astype("float32"), fit, pcell, PHOTO_BLEND_M, 150.0)
        rgb = np.clip(np.rint(rgb), 0, 255).astype("uint8")
        classes = lut[wc]
        classes[(classes == 0) & (sea_px > 0)] = water_class
        for what, a, prof in (("height", height[None], hprof), ("water", water[None], hprof), ("photo", rgb, pprof), ("classes", classes[None], pprof)):
            _write(out / f"{i}_{what}.tif", a, prof)
            report["outputs"].append(f"norm/horizon/{i}_{what}.tif")
        log(f"  {i}: ground {height.shape[1]}x{height.shape[0]} of {hcell[0]:.0f} m, photo {rgb.shape[2]}x{rgb.shape[1]} of {pcell[0]:.0f} m, "
            f"{float(sea.mean()):.0%} sea, {float(height.max()):.0f} m at most")
    m = ws.manifest
    report["reach_m"] = max(e.get("reach_m", 0) for k, e in m.get("files", {}).items() if "horizon/" in k)
    att = m.setdefault("attribution", [])
    att += [a for a in config.HORIZON_ATTRIBUTION if a not in att]
    return report
