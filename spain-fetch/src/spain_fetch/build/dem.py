"""Elevation: mosaic MDT05 chunks, fill small holes, geoid -> ellipsoid with EGM08-REDNAP."""
from __future__ import annotations

import numpy as np
import rasterio
from rasterio.crs import CRS
from rasterio.fill import fillnodata
from rasterio.warp import Resampling, reproject

from .. import config
from .rasters import workspace_grid, write_array_cog

NODATA = -9999.0


def geoid_undulation(ws, transform, width, height) -> np.ndarray:
    """EGM08-REDNAP undulation N on the DEM grid (bilinear), metres."""
    gpath = ws.p("raw", "geoid", "es_ign_egm08-rednap.tif")
    n = np.full((height, width), np.nan, dtype="float32")
    with rasterio.open(gpath) as g:
        reproject(source=rasterio.band(g, 1), destination=n, dst_transform=transform,
                  dst_crs=config.WORK_CRS, dst_nodata=np.nan, resampling=Resampling.bilinear)
    if np.isnan(n).any():
        raise RuntimeError("geoid grid does not cover the DEM extent")
    return n


def proj_geoid_check(ws, x: float, y: float) -> dict:
    """Independent check: let PROJ apply the same grid through a vgridshift pipeline."""
    from pyproj import Transformer
    gpath = ws.p("raw", "geoid", "es_ign_egm08-rednap.tif").as_posix()
    to_geo = Transformer.from_crs(config.WORK_CRS, "EPSG:4258", always_xy=True)
    lon, lat = to_geo.transform(x, y)
    t = Transformer.from_pipeline(
        f"+proj=pipeline +step +proj=unitconvert +xy_in=deg +xy_out=rad "
        f"+step +proj=vgridshift +grids={gpath} +multiplier=1 "
        f"+step +proj=unitconvert +xy_in=rad +xy_out=deg")
    _, _, h_ell = t.transform(lon, lat, 0.0)
    return {"lon": lon, "lat": lat, "N_proj": float(h_ell)}


def run(ws, log) -> dict:
    files = sorted(ws.p("raw", "mdt").glob("E*_N*.tif"))
    if not files:
        raise RuntimeError("no MDT chunks; run fetch first")
    res = float(ws.manifest["workspace"].get("dem_res_m", config.MDT_RES_M))
    transform, w, h, bounds = workspace_grid(ws, res)
    crs = CRS.from_string(config.WORK_CRS)
    # The service's chunks sit on a grid offset by a fraction of a cell (and are 501x501), so instead
    # of a VRT mosaic each chunk is resampled (bilinear) onto the workspace grid.
    dem = np.full((h, w), np.nan, dtype="float32")
    for f in files:
        with rasterio.open(f) as src:
            tmp = np.full((h, w), np.nan, dtype="float32")
            reproject(source=rasterio.band(src, 1), destination=tmp, src_crs=crs,  # EPSG:3042 == 25830 coords
                      dst_transform=transform, dst_crs=crs, src_nodata=src.nodata, dst_nodata=np.nan,
                      resampling=Resampling.bilinear)
        m = np.isfinite(tmp) & ~np.isfinite(dem)
        dem[m] = tmp[m]
    invalid = ~np.isfinite(dem) | (dem < config.MDT_VALID_RANGE[0]) | (dem > config.MDT_VALID_RANGE[1])
    holes_before = int(invalid.sum())
    dem[invalid] = NODATA
    mask = (~invalid).astype("uint8")
    filled = fillnodata(dem, mask=mask, max_search_distance=40, smoothing_iterations=0)
    still = (filled == NODATA) | ~np.isfinite(filled)
    filled[still] = NODATA
    # Under the sea (norm/sea.gpkg from the coastline) the DEM goes to SEA_FLOOR_M, below the water surface at 0 m:
    # MDT05 over the sea is about 0 m (and noisy), which would poke through or z-fight the water.
    from rasterio.features import rasterize
    from .sea import load_sea
    sea = load_sea(ws)
    sea_px = 0
    if sea:
        mask = rasterize(((g, 1) for g in sea), out_shape=filled.shape, transform=transform, fill=0, dtype="uint8") > 0
        mask &= ~still
        filled[mask] = np.minimum(filled[mask], config.SEA_FLOOR_M)
        sea_px = int(mask.sum())
        log(f"  sea floor at {config.SEA_FLOOR_M} m under {sea_px * res * res / 1e6:.1f} km2")
    log(f"  DEM {w}x{h} @ {res} m, {len(files)} chunks, filled {holes_before - int(still.sum())} px, "
        f"{int(still.sum())} px remain nodata")
    write_array_cog(filled, ws.norm("dem_orthometric.tif"), transform, crs, nodata=NODATA,
                    compress="DEFLATE", predictor=3, overview_resampling="average")

    N = geoid_undulation(ws, transform, w, h)
    ell = np.where(still, NODATA, filled + N).astype("float32")
    write_array_cog(ell, ws.norm("dem_ellipsoidal.tif"), transform, crs, nodata=NODATA,
                    compress="DEFLATE", predictor=3, overview_resampling="average")

    cx, cy = (bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2
    r, c = int((transform.f - cy) / res), int((cx - transform.c) / res)
    check = proj_geoid_check(ws, cx, cy)
    check["N_raster"] = float(N[r, c])
    check["diff_m"] = round(check["N_raster"] - check["N_proj"], 4)
    valid = ell[~still]
    log(f"  geoid N {float(N.min()):.2f}..{float(N.max()):.2f} m; PROJ cross-check diff {check['diff_m']} m")
    return {
        "grid": {"res_m": res, "width": w, "height": h, "bounds": list(bounds)},
        "chunks": len(files),
        "sea_floor_km2": round(sea_px * res * res / 1e6, 3),
        "filled_px": holes_before - int(still.sum()),
        "nodata_px": int(still.sum()),
        "geoid": {"model": config.GEOID_NAME, "N_min": float(N.min()), "N_max": float(N.max()),
                  "N_mean": float(N.mean()), "check": check},
        "source_vertical_datum": config.MDT_VERTICAL_DATUM,
        "ellipsoidal_range_m": [float(valid.min()), float(valid.max())] if valid.size else None,
        "outputs": ["norm/dem_orthometric.tif", "norm/dem_ellipsoidal.tif"],
    }
