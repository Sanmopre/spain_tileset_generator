"""MDT05 elevation chunks from the IGN OGC API - Coverages."""
from __future__ import annotations

import numpy as np
import rasterio

from .. import config
from fetch_core.fetchers.common import run_all


def validate(path, expected_px: int) -> None:
    with rasterio.open(path) as ds:
        # The service tags chunks EPSG:3042 (ETRS89 / UTM 30N, northing-first axis order): same
        # projection and coordinates as EPSG:25830, so both are accepted.
        if ds.crs is None or ds.crs.to_epsg() not in (25830, 3042):
            raise ValueError(f"unexpected CRS {ds.crs}")
        if abs(ds.width - expected_px) > 2 or abs(ds.height - expected_px) > 2:
            raise ValueError(f"unexpected size {ds.width}x{ds.height}, want ~{expected_px}")
        a = ds.read(1, masked=True)
        nod = float(np.ma.getmaskarray(a).mean())
        if nod > config.MDT_MAX_NODATA_SHARE:
            raise ValueError(f"nodata share {nod:.2%}: out of coverage")
        lo, hi = float(a.min()), float(a.max())
        vmin, vmax = config.MDT_VALID_RANGE
        if lo < vmin or hi > vmax:
            raise ValueError(f"values out of range [{lo}, {hi}]")


def opener(path):
    with rasterio.open(path):
        pass


async def fetch(ws, http, log) -> dict:
    out = ws.raw("mdt")
    res = float(ws.manifest["workspace"].get("dem_res_m", config.MDT_RES_M))
    product, vintage = config.MDT_PRODUCTS[res], config.MDT_VINTAGES[res]
    base = config.MDT_COVERAGE_URL.format(res=int(res))
    expected = int(config.CHUNK_SIZE_M / res)

    async def job(chunk) -> str:
        dest = out / f"{chunk.id}.tif"
        e = ws.entry(dest)
        if e and e.get("res_m", config.MDT_RES_M) == res and ws.is_done(dest, opener):
            return "cached"
        x0, y0, x1, y1 = chunk.bounds()
        url = f"{base}?subset=x({x0:.0f}:{x1:.0f}),y({y0:.0f}:{y1:.0f})&f={config.MDT_FORMAT}"
        try:
            await http.download(url, dest, expect_content_type="tiff")
            validate(dest, expected)
        except Exception as e:  # recorded, the chunk stays "missing"
            ws.record_failure(dest, "mdt", chunk.id, repr(e))
            log(f"  mdt {chunk.id}: FAILED {e}")
            if dest.exists():
                dest.unlink()
            return "failed"
        ws.record_file(dest, source="mdt", url=url, chunk=chunk.id, crs=config.WORK_CRS,
                       vintage=vintage,
                       extra={"vertical_datum": config.MDT_VERTICAL_DATUM, "res_m": res, "product": product})
        log(f"  mdt {chunk.id}: ok")
        return "downloaded"

    summary = await run_all(ws.chunks, job)
    ws.set_vintage("mdt", {"product": vintage, "res_m": res, "vertical_datum": config.MDT_VERTICAL_DATUM})
    return summary
