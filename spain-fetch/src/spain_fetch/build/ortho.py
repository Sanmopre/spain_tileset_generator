"""Imagery: mosaic PNOA chunks into one RGB COG with overviews, same extent as the DEM.

The PNOA WMS answers pure white where it has no imagery, which is the sea next to the coast (chunks that are all
white are rejected by the fetcher, but coastal chunks keep their white part). Over the sea (norm/sea.gpkg, grown by
SEA_MARGIN_M so the coastline's few metres of mismatch are covered) white pixels are repainted SEA_RGB, in copies of
those chunks under norm/pnoa_sea/; the raw chunks stay as downloaded.
"""
from __future__ import annotations

import numpy as np
import rasterio
import shapely
from rasterio.crs import CRS
from rasterio.features import rasterize

from .. import config
from fetch_core.build.rasters import build_vrt, workspace_grid, write_cog
from fetch_core.build.sea import load_sea

SEA_MARGIN_M = 15.0
WHITE = 245


def patch_sea(ws, files, log) -> tuple[list, int]:
    sea = load_sea(ws)
    if not sea:
        return files, 0
    grown = shapely.union_all([g.buffer(SEA_MARGIN_M) for g in sea])
    tree = shapely.STRtree(list(shapely.get_parts(grown)))
    outdir = ws.norm("pnoa_sea")
    outdir.mkdir(exist_ok=True)
    out, patched = [], 0
    for f in files:
        with rasterio.open(f) as ds:
            b = ds.bounds
            box = shapely.box(b.left, b.bottom, b.right, b.top)
            hits = tree.query(box, predicate="intersects")
            if len(hits) == 0:
                out.append(f)
                continue
            img = ds.read()
            profile = ds.profile
            mask = rasterize(((tree.geometries[i], 1) for i in hits), out_shape=(ds.height, ds.width),
                             transform=ds.transform, fill=0, dtype="uint8") > 0
        mask &= (img >= WHITE).all(axis=0)
        if not mask.any():
            out.append(f)
            continue
        for band, v in enumerate(config.SEA_RGB):
            img[band][mask] = v
        dest = outdir / f.name
        with rasterio.open(dest, "w", **profile) as dst:
            dst.write(img)
        out.append(dest)
        patched += 1
    log(f"  sea: repainted the white 'no coverage' pixels of {patched} coastal chunks")
    return out, patched


def run(ws, log) -> dict:
    files = sorted(ws.p("raw", "pnoa").glob("E*_N*.tif"))
    if not files:
        raise RuntimeError("no PNOA chunks; run fetch first")
    with rasterio.open(files[0]) as f0:
        res = f0.res[0]
    files, patched = patch_sea(ws, files, log)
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
            "sea_patched_chunks": patched, "overviews": ovr, "outputs": ["norm/ortho.tif"]}
