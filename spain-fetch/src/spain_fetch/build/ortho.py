"""Imagery: mosaic PNOA chunks into one RGB COG with overviews, same extent as the DEM."""
from __future__ import annotations

import rasterio
from rasterio.crs import CRS

from .. import config
from .rasters import build_vrt, workspace_grid, write_cog


def run(ws, log) -> dict:
    files = sorted(ws.p("raw", "pnoa").glob("E*_N*.tif"))
    if not files:
        raise RuntimeError("no PNOA chunks; run fetch first")
    with rasterio.open(files[0]) as f0:
        res = f0.res[0]
    transform, w, h, bounds = workspace_grid(ws, res)
    crs = CRS.from_string(config.WORK_CRS)
    vrt = build_vrt(files, ws.norm("ortho.vrt"), transform, w, h, crs.to_wkt(), "uint8", 3,
                    color_interp=["Red", "Green", "Blue"])
    log(f"  ortho {w}x{h} @ {res} m from {len(files)} chunks -> COG (JPEG, overviews)")
    write_cog(vrt, ws.norm("ortho.tif"), compress="JPEG", quality=88, blocksize=512,
              overview_resampling="average", BIGTIFF="IF_SAFER", num_threads="ALL_CPUS")
    with rasterio.open(ws.norm("ortho.tif")) as o:
        ovr = o.overviews(1)
    return {"grid": {"res_m": res, "width": w, "height": h, "bounds": list(bounds)}, "chunks": len(files),
            "overviews": ovr, "outputs": ["norm/ortho.tif"]}
