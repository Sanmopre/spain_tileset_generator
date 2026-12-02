"""Ground heights for features: sample dem_ellipsoidal.tif under each building footprint (min/max/mean)."""
from __future__ import annotations

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
from rasterio.features import geometry_mask
from rasterio.windows import Window

from .. import config

NODATA = -9999.0


def bilinear(dem, transform, xs, ys):
    col = (xs - transform.c) / transform.a - 0.5
    row = (ys - transform.f) / transform.e - 0.5
    c0 = np.clip(np.floor(col).astype(int), 0, dem.shape[1] - 2)
    r0 = np.clip(np.floor(row).astype(int), 0, dem.shape[0] - 2)
    fc = np.clip(col - c0, 0, 1)
    fr = np.clip(row - r0, 0, 1)
    v00, v01 = dem[r0, c0], dem[r0, c0 + 1]
    v10, v11 = dem[r0 + 1, c0], dem[r0 + 1, c0 + 1]
    out = (v00 * (1 - fc) + v01 * fc) * (1 - fr) + (v10 * (1 - fc) + v11 * fc) * fr
    bad = (v00 == NODATA) | (v01 == NODATA) | (v10 == NODATA) | (v11 == NODATA)
    return np.where(bad, np.nan, out)


def footprint_stats(dem, transform, g) -> tuple[float, float, float]:
    minx, miny, maxx, maxy = g.bounds
    res = transform.a
    c0 = max(int(np.floor((minx - transform.c) / res)) - 1, 0)
    r0 = max(int(np.floor((transform.f - maxy) / res)) - 1, 0)
    c1 = min(int(np.ceil((maxx - transform.c) / res)) + 1, dem.shape[1])
    r1 = min(int(np.ceil((transform.f - miny) / res)) + 1, dem.shape[0])
    vals = []
    if c1 > c0 and r1 > r0:
        win = Window(c0, r0, c1 - c0, r1 - r0)
        wt = rasterio.windows.transform(win, transform)
        sub = dem[r0:r1, c0:c1]
        inside = ~geometry_mask([g], out_shape=sub.shape, transform=wt, all_touched=False)
        v = sub[inside]
        vals.append(v[v != NODATA])
    # vertices too, so small footprints (< 1 DEM cell) still get exact samples
    coords = shapely.get_coordinates(g)
    vv = bilinear(dem, transform, coords[:, 0], coords[:, 1])
    vals.append(vv[np.isfinite(vv)])
    allv = np.concatenate(vals) if vals else np.array([])
    if allv.size == 0:
        return np.nan, np.nan, np.nan
    return float(allv.min()), float(allv.max()), float(allv.mean())


def run(ws, log) -> dict:
    db = ws.db_path
    if "osm_buildings" not in {l[0] for l in pyogrio.list_layers(db)}:
        raise RuntimeError("no osm_buildings layer; run build osm first")
    with rasterio.open(ws.norm("dem_ellipsoidal.tif")) as ds:
        dem = ds.read(1)
        transform = ds.transform
    meta, _, geoms, data = R.read(db, layer="osm_buildings")
    fields = list(meta["fields"])
    cols = {f: data[i] for i, f in enumerate(fields) if f not in ("ground_min", "ground_max", "ground_mean")}
    gs = shapely.from_wkb(geoms)
    st = np.array([footprint_stats(dem, transform, g) for g in gs]) if len(gs) else np.zeros((0, 3))
    cols["ground_min"] = st[:, 0]
    cols["ground_max"] = st[:, 1]
    cols["ground_mean"] = st[:, 2]
    R.write(db, geometry=geoms, field_data=list(cols.values()), fields=list(cols.keys()), layer="osm_buildings",
            driver="GPKG", geometry_type="MultiPolygon", crs=config.WORK_CRS, promote_to_multi=True)
    missing = int(np.isnan(st[:, 0]).sum()) if len(st) else 0
    log(f"  ground heights for {len(gs)} buildings ({missing} without DEM)")
    return {"buildings": len(gs), "without_dem": missing, "dem": "norm/dem_ellipsoidal.tif",
            "fields": ["ground_min", "ground_max", "ground_mean"]}
