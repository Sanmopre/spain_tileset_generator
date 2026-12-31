"""Forest: canopy height and forest stands -> norm/forest.tif (+ forest_stands in the database).

norm/forest.tif shares the workspace grid at 2 m, three uint8 bands, 255 = no data:
  1 canopy height (m), Meta / WRI global canopy height map v2 (DINOv3, ~1.2 m, CC BY 4.0), read straight from the
    public AWS bucket (cloud-optimised GeoTIFFs, quadkey level-10 tiles in EPSG:3857); the 2 m cell takes the
    tallest sample in it, so crowns keep their height
  2 which species grow there: a number of the manifest's build.forest.species_groups. The species of the stand and their shares
    where the forest map has one (Mapa Forestal de España 1:25.000, MITECO, CC BY 4.0), else what is usual in that region, in towns
    and in the country (native_trees.py)
  3 tree canopy cover of the stand (MFE25 FCCARB, %)

The stands come from the ministry's map service (fetcher mfe). For offline work the province files do too: put those from
https://www.miteco.gob.es/es/cartografia-y-sig/ide/descargas/biodiversidad/mfe.html (zip or extracted shapefile /
geopackage) in data/mfe25 (or SPAIN_MFE_DIR). Without either, band 3 stays empty; without network, band 1 does.
The tiler's trees layer reads the raster when it exists (species groups from the manifest's build.forest.species_groups): trees where the canopy is, at its height, with the species' model
group (conifer or broadleaf) and size.
"""
from __future__ import annotations

import math
import os
from pathlib import Path

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
from pyproj import CRS as PCRS, Transformer
from rasterio.crs import CRS
from rasterio.features import rasterize
from rasterio.transform import Affine
from rasterio.warp import Resampling, reproject
from rasterio.windows import Window

from .. import config
from .native_trees import Palette, native, stand as stand_mix
from fetch_core.build.rasters import workspace_grid, write_cog

RES = 2.0
NODATA = 255
CANOPY_CREDIT = "Canopy height: Meta and World Resources Institute, global canopy height map v2, CC BY 4.0"
MFE_CREDIT = "Forest stands: Mapa Forestal de España 1:25.000 (MFE25), MITECO, CC BY 4.0"
TREE_CLASSES = {"forest", "shrub"}  # land-cover overrides of any other class clear the canopy
CHM_URL = "s3://dataforgood-fb-data/forests/v2/global/dinov3_global_chm_v2_ml3/chm/{qk}.tif"
CHM_LEVEL = 10

# Species groups (band 2), from the MFE25 species code (SP1; the last two digits are the base species).
# id: (name, model group, height range m)
SPECIES_GROUPS = {
    1: ("pine", "conifer", (8, 18)),
    2: ("other_conifer", "conifer", (10, 22)),
    3: ("juniper", "conifer", (3, 7)),
    4: ("evergreen_oak", "broadleaf", (5, 10)),
    5: ("deciduous_oak", "broadleaf", (8, 16)),
    6: ("eucalyptus", "broadleaf", (15, 30)),
    7: ("riparian", "broadleaf", (10, 20)),
    8: ("mediterranean_small", "broadleaf", (3, 7)),
    9: ("palm", "broadleaf", (6, 12)),
    10: ("other_broadleaf", "broadleaf", (6, 14)),
}


def species_group(code) -> int:
    """MFE25 species code (SP1..SP3) -> species group id, 0 for none."""
    try:
        c = int(code)
    except (TypeError, ValueError):
        return 0
    if c <= 0 or c == 10:  # 10: "sin asignar"
        return 0
    b = c % 100
    if 20 <= b <= 29:
        return 1
    if b in (17, 18, 19) or 30 <= b <= 36:
        return 2
    if 37 <= b <= 39:
        return 3
    if b in (45, 46):
        return 4
    if 40 <= b <= 49:
        return 5
    if 60 <= b <= 64:
        return 6
    if 50 <= b <= 59:
        return 7
    if b in (8, 66, 67, 68):
        return 8
    if b == 69:
        return 9
    return 10


def quadkey(tx: int, ty: int, z: int) -> str:
    return "".join(str((1 if tx >> (i - 1) & 1 else 0) + (2 if ty >> (i - 1) & 1 else 0)) for i in range(z, 0, -1))


def quadkeys_for(lon0, lat0, lon1, lat1, z=CHM_LEVEL) -> list[str]:
    def tile(lon, lat):
        x = (lon + 180) / 360
        s = math.sin(math.radians(lat))
        y = 0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)
        n = 2 ** z
        return int(x * n), int(y * n)
    ax, ay = tile(lon0, lat1)
    bx, by = tile(lon1, lat0)
    return [quadkey(x, y, z) for y in range(ay, by + 1) for x in range(ax, bx + 1)]


def mfe_dir() -> Path:
    env = os.environ.get("SPAIN_MFE_DIR")
    return Path(env) if env else Path(__file__).resolve().parents[4] / "data" / "mfe25"


def mfe_sources(d: Path) -> list[str]:
    """Every vector file in the folder, zips read in place."""
    if not d.is_dir():
        return []
    out = []
    for p in sorted(d.rglob("*")):
        s = p.suffix.lower()
        if s in (".shp", ".gpkg"):
            out.append(str(p))
        elif s == ".zip":
            import zipfile
            with zipfile.ZipFile(p) as z:
                for n in z.namelist():
                    if n.lower().endswith((".shp", ".gpkg")):
                        out.append(f"/vsizip/{p.as_posix()}/{n}")
    return out


def _col(names, data, *want):
    up = {n.upper(): i for i, n in enumerate(names)}
    for w in want:
        if w in up:
            return data[up[w]]
    return None


def load_stands(bounds, log, fetched: Path | None = None):
    """MFE25 stands over the workspace bounds (EPSG:25830): geometries, species group, cover, SP1, O1, FORARB, mix of species."""
    geoms, groups, cover, sp, occ, forarb, srcs, mixes = [], [], [], [], [], [], [], []
    box = shapely.box(*bounds)
    for src in [str(fetched)] if fetched is not None and fetched.exists() else mfe_sources(mfe_dir()):
        try:
            for layer in [l[0] for l in pyogrio.list_layers(src)]:
                info = pyogrio.read_info(src, layer=layer)
                fcrs = PCRS.from_user_input(info["crs"]) if info.get("crs") else PCRS.from_user_input(config.WORK_CRS)
                to_f = Transformer.from_crs(config.WORK_CRS, fcrs, always_xy=True)
                to_w = Transformer.from_crs(fcrs, config.WORK_CRS, always_xy=True)
                fb = to_f.transform_bounds(*bounds)
                meta, _, wkb, data = R.read(src, layer=layer, bbox=fb)[:4]
                names = list(meta["fields"])
                if wkb is None or len(wkb) == 0:
                    continue
                c_sp, c_o = _col(names, data, "SP1", "ESP1", "ESPECIE1"), _col(names, data, "O1", "OCUPA1")
                others = [(_col(names, data, f"SP{k}", f"ESP{k}", f"ESPECIE{k}"), _col(names, data, f"O{k}", f"OCUPA{k}")) for k in (1, 2, 3)]
                c_cov, c_for = _col(names, data, "FCCARB"), _col(names, data, "FORARB", "FORARBOL")
                if c_sp is None:
                    log(f"  {src} [{layer}]: no SP1 field, skipped")
                    continue
                g = shapely.from_wkb(wkb)
                g = shapely.transform(g, lambda xy: np.column_stack(to_w.transform(xy[:, 0], xy[:, 1])))
                keep = shapely.intersects(g, box)
                n0 = len(geoms)
                for i in np.flatnonzero(keep):
                    geoms.append(g[i])
                    sp.append(int(c_sp[i]) if c_sp[i] is not None and str(c_sp[i]).strip().lstrip("-").isdigit() else 0)
                    groups.append(species_group(sp[-1]))
                    known = [(a[i], b[i] if b is not None else None) for a, b in others if a is not None]
                    mixes.append(stand_mix([a for a, _ in known], [b for _, b in known]))
                    occ.append(int(c_o[i]) if c_o is not None and c_o[i] is not None and str(c_o[i]).isdigit() else 0)
                    v = c_cov[i] if c_cov is not None else None
                    cover.append(int(min(100, max(0, float(v)))) if v is not None and str(v) not in ("", "nan") else NODATA)
                    forarb.append(int(c_for[i]) if c_for is not None and c_for[i] is not None and str(c_for[i]).isdigit() else 0)
                if len(geoms) > n0:
                    srcs.append(f"{Path(src).name}:{layer}")
        except Exception as e:  # a broken file must not stop the build
            log(f"  {src}: {e}")
    return geoms, np.array(groups, dtype=np.uint8), np.array(cover, dtype=np.uint8), sp, occ, forarb, srcs, mixes


TOWN = {"built_up", "road"}


def usual(ws, transform, size, crs, to_geo, palette, classes) -> np.ndarray:
    """The numbers of the mixes that are usual there, for a chunk without stands: one for its towns (a street and what lies within 30 m), one
    for its country."""
    x, y = transform * (size / 2, size / 2)
    lon, lat = to_geo.transform(x, y)
    height = 300.0
    try:
        with rasterio.open(ws.norm("dem_orthometric.tif")) as d:
            a = d.read(1, window=rasterio.windows.from_bounds(*rasterio.transform.array_bounds(size, size, transform), d.transform), out_shape=(64, 64), boundless=True, fill_value=-9999)
        if (a > -500).any():
            height = float(np.median(a[a > -500]))
    except rasterio.errors.RasterioIOError:
        pass
    numbers = [palette.number(native(lon, lat, height, town), 10) for town in (False, True)]
    out = np.full((size, size), numbers[0], dtype=np.uint8)
    ids = [int(c["id"]) for c in classes if c["name"] in TOWN]
    built = np.zeros((size // 10, size // 10), dtype=np.float32)
    try:
        with rasterio.open(ws.norm("landcover.tif")) as d:
            coarse = np.full((size, size), 0, dtype=np.uint8)
            reproject(rasterio.band(d, 1), coarse, dst_transform=transform, dst_crs=crs, resampling=Resampling.nearest)
        built = np.isin(coarse, ids).reshape(size // 10, 10, size // 10, 10).mean((1, 3)).astype(np.float32)          # (20 m)
    except rasterio.errors.RasterioIOError:
        pass
    p = np.pad(built, 2, mode="edge")
    near = sum(p[2 + i:p.shape[0] - 2 + i, 2 + j:p.shape[1] - 2 + j] for i in range(-2, 3) for j in range(-2, 3)) / 25                    # (100 m)
    town = np.kron(near > 0.3, np.ones((10, 10), dtype=bool))
    out[town] = numbers[1]
    return out


def run(ws, log) -> dict:
    if ws.manifest["workspace"].get("profile") == "lowres":
        log("  lowres workspace (no trees layer): skipped")
        return {"skipped": "lowres profile"}
    transform, W, H, bounds = workspace_grid(ws, RES)
    crs = CRS.from_string(config.WORK_CRS)
    to_geo = Transformer.from_crs(config.WORK_CRS, config.GEO_CRS, always_xy=True)

    # MFE25 stands
    geoms, groups, closed, sp, occ, forarb, srcs, mixes = load_stands(bounds, log, ws.raw("mfe") / "stands.geojson")
    palette = Palette(SPECIES_GROUPS)
    numbers = [palette.number(m, int(g)) if g else 0 for m, g in zip(mixes, groups)]
    if geoms:
        log(f"  MFE25: {len(geoms)} stands from {', '.join(srcs)}")
        if ws.db_path.exists():
            from fetch_core.build.osm import write_layer
            names = [SPECIES_GROUPS.get(int(g), ("", "", ()))[0] for g in groups]
            write_layer(ws.db_path, "forest_stands", [shapely.to_wkb(g) for g in geoms],
                        {"species_code": np.array(sp, dtype=np.int32), "occupation_pct": np.array(occ, dtype=np.int32),
                         "species_group": np.array(names, dtype=object),
                         "canopy_cover_pct": np.where(closed == NODATA, -1, closed.astype(np.int32)),
                         "formation": np.array(forarb, dtype=np.int32)}, "MultiPolygon", ws.crs)
    else:
        log(f"  MFE25: no stand files in {mfe_dir()} (species and cover left empty; see forest.py)")
    tree = shapely.STRtree(np.array(geoms, dtype=object)) if geoms else None
    # the canopy model sees some roofs as crowns: no canopy on mapped buildings
    bgeoms = []
    if ws.db_path.exists() and "osm_buildings" in [l[0] for l in pyogrio.list_layers(ws.db_path)]:
        wkb = R.read(ws.db_path, layer="osm_buildings", columns=[])[2]
        bgeoms = list(shapely.from_wkb(wkb)) if wkb is not None else []
    btree = shapely.STRtree(np.array(bgeoms, dtype=object)) if bgeoms else None
    roof_px = 0
    # hand-drawn land-cover overrides of a class without trees (the cleared sand at CEUS): no canopy there either,
    # or the canopy model's crowns would put back the trees the override took away
    from fetch_core.build import landcover_overrides
    classes = ws.classes()["classes"]
    treeless = {int(c["id"]) for c in classes if c["name"] not in TREE_CLASSES}
    to_w = Transformer.from_crs(config.GEO_CRS, config.WORK_CRS, always_xy=True)
    og, oc, ofiles = landcover_overrides.load(to_w.transform, shapely.box(*bounds), classes)
    ogeoms = [g for g, c in zip(og, oc) if c in treeless]
    otree = shapely.STRtree(np.array(ogeoms, dtype=object)) if ogeoms else None
    override_px = lidar_px = 0
    cover = ws.norm("lidar_cover.tif")
    surveyed = rasterio.open(cover) if cover.exists() else None

    tmp = ws.norm("forest.tmp.tif")
    prof = dict(driver="GTiff", width=W, height=H, count=3, dtype="uint8", crs=crs, transform=transform, tiled=True,
                blockxsize=512, blockysize=512, compress="DEFLATE", nodata=NODATA, BIGTIFF="IF_SAFER")
    size = int(config.CHUNK_SIZE_M / RES)
    missing, used = set(), set()
    canopy_px = covered_px = stand_px = 0
    count_px = np.zeros(256, dtype=np.int64)
    with rasterio.Env(AWS_NO_SIGN_REQUEST="YES", GDAL_DISABLE_READDIR_ON_OPEN="EMPTY_DIR",
                      CPL_VSIL_CURL_ALLOWED_EXTENSIONS=".tif", GDAL_HTTP_MAX_RETRY="4", GDAL_HTTP_RETRY_DELAY="2"), \
            rasterio.open(tmp, "w", **prof) as dst:
        for ch in ws.chunks:
            x0, y0, x1, y1 = ch.bounds()
            ct = Affine(RES, 0, x0, 0, -RES, y1)
            chm = np.full((size, size), NODATA, dtype=np.uint8)
            lon0, lat0, lon1, lat1 = to_geo.transform_bounds(x0, y0, x1, y1)
            for qk in quadkeys_for(lon0, lat0, lon1, lat1):
                if qk in missing:
                    continue
                try:
                    with rasterio.open(CHM_URL.format(qk=qk)) as s:
                        part = np.full((size, size), NODATA, dtype=np.uint8)
                        reproject(rasterio.band(s, 1), part, dst_transform=ct, dst_crs=crs, resampling=Resampling.max,
                                  src_nodata=s.nodata if s.nodata is not None else None, dst_nodata=NODATA)
                    used.add(qk)
                    m = part != NODATA
                    chm[m] = np.where(chm[m] == NODATA, part[m], np.maximum(chm[m], part[m]))
                except rasterio.errors.RasterioIOError:
                    missing.add(qk)  # sea, or not published
            if btree is not None:
                idx = btree.query(shapely.box(x0, y0, x1, y1), predicate="intersects")
                if len(idx):
                    roof = rasterize(((bgeoms[i], 1) for i in idx), out_shape=(size, size), transform=ct, fill=0,
                                     dtype="uint8").astype(bool) & (chm != NODATA) & (chm > 0)
                    roof_px += int(roof.sum())
                    chm[roof] = 0
            if otree is not None:
                idx = otree.query(shapely.box(x0, y0, x1, y1), predicate="intersects")
                if len(idx):
                    clear = rasterize(((ogeoms[i], 1) for i in idx), out_shape=(size, size), transform=ct, fill=0,
                                      dtype="uint8").astype(bool) & (chm != NODATA) & (chm > 0)
                    override_px += int(clear.sum())
                    chm[clear] = 0
            if surveyed is not None:                       # lidar: every crown is a tree of osm_trees there, none is scattered
                known = np.zeros((size, size), dtype=np.uint8)
                reproject(rasterio.band(surveyed, 1), known, dst_transform=ct, dst_crs=crs, resampling=Resampling.nearest)
                lidar_px += int(known.sum())
                chm[known > 0] = 0
            sg = usual(ws, ct, size, crs, to_geo, palette, classes)
            stands = np.zeros((size, size), dtype=np.uint8)
            cv = np.full((size, size), NODATA, dtype=np.uint8)
            if tree is not None:
                idx = tree.query(shapely.box(x0, y0, x1, y1), predicate="intersects")
                if len(idx):
                    idx = np.sort(idx)
                    stands = rasterize(((geoms[i], int(numbers[i])) for i in idx), out_shape=(size, size), transform=ct,
                                       fill=0, dtype="uint8")
                    sg = np.where(stands > 0, stands, sg)
                    cv = rasterize(((geoms[i], int(closed[i])) for i in idx), out_shape=(size, size), transform=ct,
                                   fill=NODATA, dtype="uint8")
            canopy_px += int((chm != NODATA).sum())
            covered_px += int(((chm != NODATA) & (chm >= 3)).sum())
            stand_px += int((cv != NODATA).sum())
            count_px += np.bincount(sg.ravel(), minlength=256)
            col = int(round((x0 - transform.c) / RES))
            row = int(round((transform.f - y1) / RES))
            for b, a in ((1, chm), (2, sg), (3, cv)):
                dst.write(a, b, window=Window(col, row, size, size))
    if surveyed is not None:
        surveyed.close()
    log("  forest raster -> COG")
    write_cog(tmp, ws.norm("forest.tif"), compress="DEFLATE", blocksize=512, overview_resampling="nearest",
              BIGTIFF="IF_SAFER")
    tmp.unlink(missing_ok=True)
    km2 = RES * RES / 1e6
    report = {
        "res_m": RES,
        "bands": ["canopy_height_m", "species_group", "canopy_cover_pct"],
        "species_groups": {str(k): v for k, v in palette.entries.items()},
        "canopy_source": "Meta / WRI global canopy height v2 (CC BY 4.0)" if used else None,
        "canopy_tiles": sorted(used),
        "canopy_km2": round(canopy_px * km2, 3),
        "canopy_over_3m_km2": round(covered_px * km2, 3),
        "canopy_on_buildings_removed_km2": round(roof_px * km2, 3),
        "canopy_from_lidar_trees_km2": round(lidar_px * km2, 3),
        "canopy_on_overrides_removed_km2": round(override_px * km2, 3), "overrides": ofiles,
        "mfe25_files": srcs,
        "mfe25_stands": len(geoms),
        "mfe25_km2": round(stand_px * km2, 3),
        "species_group_km2": {v["name"]: round(float(count_px[k]) * km2, 3) for k, v in palette.entries.items() if count_px[k]},
        "outputs": ["norm/forest.tif"] + ([f"{ws.rel(ws.db_path)}#forest_stands"] if geoms else []),
        # short credits the tiler puts on the trees layer, for the sources this raster was made from
        "credits": [c for c, on in ((CANOPY_CREDIT, bool(used)), (MFE_CREDIT, bool(geoms))) if on],
    }
    att = ws.manifest.setdefault("attribution", [])  # ATTRIBUTION.txt and the root tileset take it from here
    for line, on in ((config.CANOPY_ATTRIBUTION, bool(used)), (config.MFE_ATTRIBUTION, bool(geoms))):
        if on and line not in att:
            att.append(line)
    log(f"  canopy: {report['canopy_over_3m_km2']} km2 over 3 m ({len(used)} tiles); "
        f"species: {report['species_group_km2'] or 'none'}")
    return report
