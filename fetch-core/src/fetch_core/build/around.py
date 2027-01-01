"""Towns and woods around the area (fetcher around), on the ground of the build step horizon: norm/around is a small workspace of its own,
which the tiler's layers horizon_towns, horizon_trees and horizon_woods read like any other:

  aoi.geojson                  "buffered": the ring from the area's edge to `around_m`; "near": that to AROUND_TREES_M
  db/ws_around.gpkg            osm_buildings, without those of the area
  norm/dem_ellipsoidal.tif     the horizon's heights, AROUND_DEM_M
  norm/landcover.tif           its land cover
  norm/forest.tif              canopy height and which species grow there (as build step forest), AROUND_CANOPY_M

Heights of buildings: as mapped, else of the mapped floors, else those of the neighbours; the tiler guesses the rest by the profile.
"""
from __future__ import annotations

import json
import shutil

import numpy as np
import rasterio
import shapely
from pyproj import Transformer
from rasterio.features import rasterize
from rasterio.transform import from_origin
from rasterio.warp import Resampling, reproject
from scipy import ndimage
from scipy.spatial import cKDTree
from shapely.geometry import mapping, shape

from .. import config
from ..canopy import CANOPY_CREDIT
from ..fetchers.around import reach_m
from ..workspace import Workspace
from .heights import bilinear
from .osm import write_layer
from .overture import SUBTYPE

NODATA = 255
SUNK_M = 1.2            # how far walls reach into the ground: it is coarse out there
NEIGHBOURS_M = 150.0    # buildings without floors take those of the ones around
MIN_AREA_M2 = 12.0


def ring(ws, reach: float):
    """the area's outline grown by `reach`, without the area: lon/lat, and in the workspace's CRS"""
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    own = shape(next(f for f in aoi["features"] if f["properties"].get("role") == "buffered")["geometry"])
    to_w, to_geo = (Transformer.from_crs(a, b, always_xy=True) for a, b in ((config.GEO_CRS, ws.crs), (ws.crs, config.GEO_CRS)))
    turn = lambda g, t: shapely.transform(g, lambda xy: np.column_stack(t.transform(xy[:, 0], xy[:, 1])))
    own_w = turn(shapely.segmentize(own, 0.002), to_w)
    grown = own_w.buffer(reach, quad_segs=32)
    # (the inner edge is the area's own outline, point by point)
    return shapely.Polygon(turn(grown, to_geo).exterior, [p.exterior for p in shapely.get_parts(own)]), grown.difference(own_w), own_w


def floors_of_neighbours(xy: np.ndarray, floors: np.ndarray, area: np.ndarray) -> np.ndarray:
    """floors (NaN: not known) -> the median of the known ones of a similar size nearby, where there are at least three"""
    out, known = floors.copy(), np.isfinite(floors)
    if known.sum() < 3 or known.all():
        return out
    tree = cKDTree(xy[known])
    d, i = tree.query(xy[~known], k=min(9, int(known.sum())), distance_upper_bound=NEIGHBOURS_M)
    near = np.isfinite(d)
    idx = np.where(near, i, 0)
    alike = near & (np.abs(np.log(area[known][idx] / area[~known][:, None])) < np.log(2.5))
    f = np.where(alike, floors[known][idx], np.nan)
    enough = alike.sum(1) >= 3
    got = np.full(len(f), np.nan)
    if enough.any():
        got[enough] = np.nanmedian(f[enough], axis=1)
    out[~known] = got
    return out


def buildings(ws, sub, ring_w, own_w, dem, transform, log) -> tuple[int, np.ndarray]:
    import pyarrow.parquet as pq
    t = pq.read_table(ws.p("raw", "around", "building.parquet"))
    col = {k: t.column(k).to_pylist() for k in t.column_names if k != "geometry"}
    to_w = Transformer.from_crs(config.GEO_CRS, ws.crs, always_xy=True)
    g = shapely.transform(shapely.from_wkb(np.array(t.column("geometry").to_pylist(), dtype=object)), lambda xy: np.column_stack(to_w.transform(xy[:, 0], xy[:, 1])))
    shapely.prepare(own_w)
    shapely.prepare(ring_w)
    area = shapely.area(g)
    middle = shapely.centroid(g)
    keep = (area >= MIN_AREA_M2) & shapely.contains(ring_w, middle) & ~shapely.intersects(own_w, g) & ~np.array([bool(v) for v in col["is_underground"]], dtype=bool)
    bad = keep & ~shapely.is_valid(g)
    if bad.any():
        g[bad] = shapely.buffer(g[bad], 0)
    k = np.nonzero(keep & ~shapely.is_empty(g) & np.isin(shapely.get_type_id(g), (3, 6)))[0]     # (Polygon, MultiPolygon)
    g, area, xy = g[k], area[k], shapely.get_coordinates(middle)[k] if len(k) else np.zeros((0, 2))
    number = lambda name: np.array([np.nan if col[name][i] is None else float(col[name][i]) for i in k], dtype=float)
    height, floors = number("height"), number("num_floors")
    height[~((height > 1.5) & (height < 400))] = np.nan
    floors[~((floors >= 1) & (floors < 100))] = np.nan
    measured = int(np.isfinite(height).sum())
    tall = np.where(np.isfinite(height), np.maximum(np.rint((height - 1) / 3), 1), floors)
    guess = floors_of_neighbours(xy, tall, area)
    # the lowest ground under the walls
    ground = bilinear(dem, transform, xy[:, 0], xy[:, 1])
    pts, who = shapely.get_coordinates(g, return_index=True)
    if len(pts):
        edge = np.nan_to_num(bilinear(dem, transform, pts[:, 0], pts[:, 1]), nan=1e9)
        low = np.full(len(g), 1e9)
        np.minimum.at(low, who, edge)
        ground = np.where(low < 1e8, np.minimum(low, ground), ground)
    roof = np.array([col["roof_shape"][i] or "" for i in k], dtype=object)
    kind = np.array([col["class"][i] or SUBTYPE.get(col["subtype"][i] or "", "yes") for i in k], dtype=object)
    text = lambda f: np.array([f(i) for i in k], dtype=object)
    parts, whose = shapely.get_parts(g, return_index=True)
    write_layer(sub.db_path, "osm_buildings", shapely.to_wkb(shapely.multipolygons(parts, indices=whose) if len(g) else g), {
        "osm_id": text(lambda i: "ov" + str(col["id"][i]).replace("-", "")[:16]), "building": kind,
        "name": text(lambda i: (col["names"][i] or {}).get("primary") or ""), "source": text(lambda i: "overture"),
        "height": np.where(np.isfinite(height), height + SUNK_M, np.nan), "levels": guess, "roof_shape": roof, "area_m2": area,
        "ground_min": ground - SUNK_M, "ground_max": ground, "ground_mean": ground}, "MultiPolygon", ws.crs)
    log(f"  {len(g)} buildings around the area: height mapped for {measured}, floors for {int(np.isfinite(tall).sum()) - measured}, "
        f"taken from the neighbours for {int(np.isfinite(guess).sum() - np.isfinite(tall).sum())}")
    return len(g), g


def levels_on_grid(ws, what: str, grid, dtype, resampling, fill) -> np.ndarray:
    """a raster of the horizon on a grid of the workspace's CRS, the finest level that is there"""
    out = np.full((grid["height"], grid["width"]), fill, dtype=dtype)
    n = 0
    while ws.norm(f"horizon/{n}_{what}.tif").exists():
        n += 1
    for i in range(n - 1, -1, -1):
        with rasterio.open(ws.norm(f"horizon/{i}_{what}.tif")) as s:
            part = np.full(out.shape, np.nan if dtype == "float32" else 255, dtype=dtype)
            reproject(rasterio.band(s, 1), part, dst_transform=grid["transform"], dst_crs=ws.crs, src_nodata=None, dst_nodata=np.nan if dtype == "float32" else 255,
                      resampling=resampling)
            there = np.isfinite(part) if dtype == "float32" else part != 255
            out[there] = part[there]
    return out


def write(path, a: np.ndarray, grid, crs, nodata) -> None:
    a = a if a.ndim == 3 else a[None]
    path.parent.mkdir(parents=True, exist_ok=True)
    with rasterio.open(path, "w", driver="GTiff", width=grid["width"], height=grid["height"], count=a.shape[0], dtype=a.dtype, crs=crs, transform=grid["transform"],
                       nodata=nodata, compress="DEFLATE", tiled=True, blockxsize=256, blockysize=256, predictor=3 if a.dtype == np.float32 else 1) as dst:
        dst.write(a)


def grid_of(b, res: float) -> dict:
    x0, y0, x1, y1 = (np.floor(b[0] / 60) * 60, np.floor(b[1] / 60) * 60, np.ceil(b[2] / 60) * 60, np.ceil(b[3] / 60) * 60)
    return {"transform": from_origin(x0, y1, res, res), "width": int(round((x1 - x0) / res)), "height": int(round((y1 - y0) / res))}


def run(ws, log, species=None) -> dict:
    """species(lon, lat, height above the sea) -> a number per cell and the entries of species_groups; without it the tiler takes a mix of its own"""
    root, raw = ws.norm("around"), ws.p("raw", "around")
    shutil.rmtree(root, ignore_errors=True)
    reach = reach_m(ws)
    if reach <= 0 or not ws.norm("horizon/0_height.tif").exists() or not (raw / "building.parquet").exists() or not (raw / "canopy.tif").exists():
        log("  nothing around the area: no horizon, or nothing downloaded")
        return {"buildings": 0, "outputs": []}
    ring_geo, ring_w, own_w = ring(ws, reach)
    near_geo, _, _ = ring(ws, min(reach, config.AROUND_TREES_M))
    sub = Workspace(root)
    (root / "db").mkdir(parents=True)
    (root / "aoi.geojson").write_text(json.dumps({"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"role": role}, "geometry": mapping(g)} for role, g in (("original", ring_geo), ("buffered", ring_geo), ("near", near_geo))]}), encoding="utf-8")
    shutil.copy(ws.p("classes.json"), root / "classes.json")

    b = ring_w.bounds
    grid = grid_of((b[0] - 120, b[1] - 120, b[2] + 120, b[3] + 120), config.AROUND_DEM_M)
    dem = levels_on_grid(ws, "height", grid, "float32", Resampling.bilinear, -9999.0)
    write(root / "norm" / "dem_ellipsoidal.tif", dem, grid, ws.crs, -9999.0)
    count, footprints = buildings(ws, sub, ring_w, own_w, dem, grid["transform"], log)

    cells = grid_of(b, config.AROUND_CANOPY_M)
    shape2 = (cells["height"], cells["width"])
    classes = levels_on_grid(ws, "classes", cells, "uint8", Resampling.nearest, 0)
    write(root / "norm" / "landcover.tif", classes, cells, ws.crs, 255)
    water = levels_on_grid(ws, "water", cells, "uint8", Resampling.nearest, 0)
    canopy = np.full(shape2, NODATA, dtype="uint8")
    with rasterio.open(raw / "canopy.tif") as s:
        reproject(rasterio.band(s, 1), canopy, dst_transform=cells["transform"], dst_crs=ws.crs, src_nodata=NODATA, dst_nodata=NODATA, resampling=Resampling.max)
    # the map sees some roofs as crowns, and boats and reflections on water
    roofs = rasterize(((g, 1) for g in footprints), out_shape=shape2, transform=cells["transform"], fill=0, dtype="uint8", all_touched=True).astype(bool) if count else np.zeros(shape2, bool)
    canopy[(roofs | (water > 0)) & (canopy != NODATA)] = 0
    canopy[canopy > 45] = NODATA
    kinds, groups = np.zeros(shape2, dtype="uint8"), {}
    if species is not None:
        step = 50                                                   # (a climate does not change within 300 m)
        rows, cols = np.arange(step // 2, shape2[0] + step, step), np.arange(step // 2, shape2[1] + step, step)
        xs, ys = np.meshgrid(cells["transform"].c + (cols + .5) * config.AROUND_CANOPY_M, cells["transform"].f - (rows + .5) * config.AROUND_CANOPY_M)
        lon, lat = Transformer.from_crs(ws.crs, config.GEO_CRS, always_xy=True).transform(xs, ys)
        high = bilinear(dem, grid["transform"], xs.ravel(), ys.ravel()).reshape(xs.shape) - 50
        # in a town where a good part of the ground is roofs
        built = ndimage.uniform_filter(roofs.astype("float32"), 50)[np.minimum(rows, shape2[0] - 1)][:, np.minimum(cols, shape2[1] - 1)] > .06
        number, groups = species(lon, lat, np.nan_to_num(high, nan=500.0), built)
        kinds = np.repeat(np.repeat(number.astype("uint8"), step, 0), step, 1)[:shape2[0], :shape2[1]]
    write(root / "norm" / "forest.tif", np.stack([canopy, kinds, np.full(shape2, NODATA, dtype="uint8")]), cells, ws.crs, NODATA)

    m = ws.manifest
    sub._manifest = {"schema_version": m["schema_version"], "generator": m.get("generator", ""), "chunks": [], "files": {}, "failures": {},
                     "workspace": {"name": "around", "crs": ws.crs, "region": m["workspace"].get("region", {})}, "vintages": {}, "attribution": [],
                     "build": {"forest": {"species_groups": groups, "credits": [CANOPY_CREDIT]}}}
    sub.save()
    att = m.setdefault("attribution", [])
    att += [a for a in (config.OVERTURE_ATTRIBUTION, CANOPY_CREDIT) if a not in att]
    wood = canopy[(canopy != NODATA)] >= 3
    log(f"  trees of 3 m and more on {float(wood.mean()) if wood.size else 0:.0%} of the ground")
    return {"buildings": count, "reach_m": reach, "outputs": [f"norm/around/{f}" for f in ("manifest.json", "db/ws_around.gpkg", "norm/dem_ellipsoidal.tif", "norm/landcover.tif", "norm/forest.tif")]}
