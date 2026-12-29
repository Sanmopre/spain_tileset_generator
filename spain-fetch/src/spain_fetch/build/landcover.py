"""Land-cover fusion: SIOSE AR base, OSM overlay, ESA WorldCover gap filler -> norm/landcover.tif.

Paint order (lowest priority first, later layers overwrite):
  WorldCover -> OSM other land polygons -> SIOSE AR -> IGN wetlands (only over bare ground, sand or unknown) ->
  hand-drawn overrides (overrides/landcover/*.geojson, see landcover_overrides.py) -> OSM buildings -> OSM roads
  (buffered) -> water (the sea, and the drawn water_bodies and water_courses of the build step hydro: OSM, IGN and
  satellite water; without that step, OSM water polygons and waterways)
  -> landmark footprints (built-up: no generated trees under a placed model; see landmarks.py)
Processed per chunk (with a 1 px margin for the majority filter) so memory stays flat at province scale.
"""
from __future__ import annotations

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
from rasterio.crs import CRS
from rasterio.features import rasterize
from rasterio.transform import Affine
from rasterio.warp import Resampling, reproject
from rasterio.windows import Window

from .. import config
from fetch_core.classes import ClassMap
from fetch_core.build.rasters import load_layer as _load
from fetch_core.build.rasters import workspace_grid, write_cog

SOURCES = {0: "none", 1: "worldcover", 2: "osm_land", 3: "siose", 4: "osm_building", 5: "osm_road", 6: "water",
           7: "landmark", 8: "override", 9: "ign_wetland"}
WETLAND = 2
WETLAND_OVER = (0, 9, 10)  # IGN wetlands repaint only unknown, bare ground (bare_rock) and sand: tidal mud flats
NCLASSES = 12
WATER = 1


def majority_filter(cls: np.ndarray, nclasses: int = NCLASSES, water: int = WATER) -> np.ndarray:
    """3x3 majority on the interior of `cls` (the 1 px border is context only). Pixels with water
    anywhere in their 3x3 window are never changed, so water edges stay exact."""
    h, w = cls.shape
    counts = np.zeros((nclasses, h - 2, w - 2), dtype=np.uint8)
    for c in range(nclasses):
        m = (cls == c).astype(np.uint8)
        acc = np.zeros((h - 2, w - 2), dtype=np.uint8)
        for dy in range(3):
            for dx in range(3):
                acc += m[dy:dy + h - 2, dx:dx + w - 2]
        counts[c] = acc
    inner = cls[1:-1, 1:-1]
    best = counts.max(axis=0)
    mode = counts.argmax(axis=0).astype(np.uint8)
    own = np.take_along_axis(counts, inner[None].astype(np.intp), axis=0)[0]
    change = (counts[water] == 0) & (best > own)
    return np.where(change, mode, inner).astype(np.uint8)


def collect(ws, cm: ClassMap, log):
    """Returns paint groups [(source_id, geoms, class_ids)] in paint order, plus the vintage per source."""
    db = ws.db_path
    groups = []
    # OSM land polygons (group 'land'), large first so small ones paint on top
    g, f = _load(db, "osm_land")
    if len(g):
        grp = np.asarray(f["grp"])
        land = grp == "land"
        order = np.argsort(-np.asarray(f["area_m2"])[land])
        groups.append((2, g[land][order], np.asarray(f["class_id"])[land][order]))
    # SIOSE AR, deduplicated across chunks by INSPIRE localId
    seen, sg, sc, svint = set(), [], [], set()
    for p in sorted(ws.p("raw", "siose").glob("E*_N*.gpkg")):
        gg, ff = _load(p, "landcover")
        for i in range(len(gg)):
            lid = ff["local_id"][i]
            if lid in seen:
                continue
            seen.add(lid)
            c = cm.prefix_class("siose_codiige_prefix", ff["codiige"][i])
            if c:
                sg.append(gg[i])
                sc.append(c)
                svint.add(str(ff["obs_date"][i])[:4])
    if sg:
        groups.append((3, np.array(sg, dtype=object), np.array(sc)))
    log(f"  SIOSE AR polygons: {len(sg)} (years {sorted(svint)})")
    # IGN wetlands (build step hydro)
    g, f = _load(db, "hydro_wetlands")
    if len(g):
        groups.append((9, g, np.full(len(g), WETLAND)))
    # Buildings
    g, f = _load(db, "osm_buildings")
    if len(g):
        groups.append((4, g, np.full(len(g), 7)))
    # Roads: lines buffered to width + parking/pedestrian areas
    rg, rc = [], []
    curated, f = _load(db, "road_segments")   # build step roadnet; older workspaces only have the lines of the map
    g, f = (curated, f) if len(curated) else _load(db, "osm_roads")
    if len(curated):
        jg, jf = _load(db, "road_junctions")
        if len(jg):
            jg = jg[np.asarray(jf["tunnel"], dtype=object) == ""]
            rg.extend(jg)
            rc.extend([8] * len(jg))
    if len(g):
        if "tunnel" in f:  # tunnels are not on the ground
            keep = np.asarray(f["tunnel"], dtype=object) == ""
            g, f = g[keep], {k: np.asarray(v)[keep] for k, v in f.items()}
        rg.extend(shapely.buffer(g, np.asarray(f["width"], dtype=float) / 2, cap_style="flat"))
        rc.extend([8] * len(g))
    g, f = _load(db, "osm_land")
    if len(g):
        m = np.asarray(f["grp"]) == "road"
        rg.extend(g[m])
        rc.extend(np.asarray(f["class_id"])[m])
    # Airport pavement: runways, stopways and taxiways buffered to width, aprons and helipads
    g, f = _load(db, "osm_aeroways")
    if len(g):
        keep = np.asarray(f["width"], dtype=float) > 0  # stand lead-in lines are painted, not pavement
        rg.extend(shapely.buffer(g[keep], np.asarray(f["width"], dtype=float)[keep] / 2, cap_style="flat"))
        rc.extend([8] * int(keep.sum()))
    g, f = _load(db, "osm_aeroway_areas")
    if len(g):
        keep = np.isin(np.asarray(f["aeroway"], dtype=object), ["apron", "helipad", "runway", "taxiway"])
        rg.extend(g[keep])
        rc.extend([8] * int(keep.sum()))
    if rg:
        groups.append((5, np.array(rg, dtype=object), np.array(rc)))
    # Water: the sea (from the coastline), polygons + buffered waterways
    wg, wc = [], []
    from fetch_core.build.sea import load_sea
    for g in load_sea(ws):
        wg.append(g)
        wc.append(WATER)
    has_fusion = db.exists() and "water_bodies" in {l[0] for l in pyogrio.list_layers(db)}
    if has_fusion:  # build step hydro: OSM + IGN + satellite water, without water that is mostly not there
        for layer, buffered in (("water_bodies", False), ("water_courses", True)):
            g, f = _load(db, layer)
            if len(g):
                m = np.asarray(f["draw"]) == 1
                wg.extend(shapely.buffer(g[m], np.asarray(f["width"], dtype=float)[m] / 2) if buffered else g[m])
                wc.extend([WATER] * int(m.sum()))
    else:
        g, f = _load(db, "osm_land")
        if len(g):
            m = np.asarray(f["grp"]) == "water"
            wg.extend(g[m])
            wc.extend(np.asarray(f["class_id"])[m])
        g, f = _load(db, "osm_waterways")
        if len(g):
            wg.extend(shapely.buffer(g, np.asarray(f["width"], dtype=float) / 2))
            wc.extend([1] * len(g))
    if wg:
        groups.append((6, np.array(wg, dtype=object), np.array(wc)))
    # Landmark footprints that replace trees: built-up
    g, f = _load(db, "landmarks")
    if len(g):
        keep = np.array(["trees" in str(d).split(",") for d in f["drop"]], dtype=bool)
        if keep.any():
            groups.append((7, g[keep], np.full(int(keep.sum()), 7)))
    return groups, sorted(svint)


def write_polygon_table(ws, groups, siose_years):
    """The plan's PostGIS `landcover` table (geom, class_id, source, vintage): SIOSE + OSM land polygons."""
    if not any(sid in (2, 3) for sid, _, _ in groups):  # lowres profile: no SIOSE, no OSM
        return
    osm_v = (ws.manifest["vintages"].get("osm") or {}).get("extract_date")
    geoms, cls, src, vint = [], [], [], []
    for sid, g, c in groups:
        if sid not in (2, 3):
            continue
        geoms.extend(shapely.to_wkb(g))
        cls.extend(int(x) for x in c)
        src.extend([SOURCES[sid]] * len(g))
        vint.extend([(",".join(siose_years) if sid == 3 else osm_v) or ""] * len(g))
    R.write(ws.db_path, geometry=np.array(geoms, dtype=object),
            field_data=[np.array(cls, dtype=np.int32), np.array(src, dtype=object), np.array(vint, dtype=object)],
            fields=["class_id", "source", "vintage"], layer="landcover", driver="GPKG",
            geometry_type="MultiPolygon", crs=config.WORK_CRS, promote_to_multi=True)


def run(ws, log) -> dict:
    RES = float(ws.manifest["workspace"].get("landcover_res_m", config.LANDCOVER_RES_M))
    cm = ClassMap(ws.classes())
    groups, siose_years = collect(ws, cm, log)
    write_polygon_table(ws, groups, siose_years)
    # hand-drawn overrides replace the base sources; buildings, roads (aeroways), water and landmarks paint on top
    from pyproj import Transformer
    from fetch_core.build import landcover_overrides
    to_w = Transformer.from_crs(config.GEO_CRS, config.WORK_CRS, always_xy=True)
    og, oc, ofiles = landcover_overrides.load(to_w.transform, shapely.box(*workspace_grid(ws, RES)[3]),
                                              cm.doc["classes"])
    if og:
        at = next((i for i, (sid, _, _) in enumerate(groups) if sid > 3 and sid != 9), len(groups))  # after SIOSE + wetlands
        groups.insert(at, (8, np.array(og, dtype=object), np.array(oc)))
        log(f"  overrides: {len(og)} polygons from {', '.join(ofiles)}")
    trees = [(sid, shapely.STRtree(g), g, c) for sid, g, c in groups]
    wc_lut = np.zeros(256, dtype=np.uint8)
    for k, v in cm.worldcover.items():
        wc_lut[k] = v
    wc_files = sorted(ws.p("raw", "worldcover").glob("*.tif"))

    transform, W, H, bounds = workspace_grid(ws, RES)
    crs = CRS.from_string(config.WORK_CRS)
    tmp = ws.norm("landcover.tmp.tif")
    class_px = np.zeros(NCLASSES, dtype=np.int64)
    source_px = np.zeros(len(SOURCES), dtype=np.int64)
    prof = dict(driver="GTiff", width=W, height=H, count=1, dtype="uint8", crs=crs, transform=transform,
                tiled=True, blockxsize=512, blockysize=512, compress="DEFLATE", nodata=None, BIGTIFF="IF_SAFER")
    size = int(config.CHUNK_SIZE_M / RES)
    with rasterio.open(tmp, "w", **prof) as dst:
        for ch in ws.chunks:
            x0, y0, x1, y1 = ch.bounds()
            # window with a 1 px margin
            ct = Affine(RES, 0, x0 - RES, 0, -RES, y1 + RES)
            n = size + 2
            cls = np.zeros((n, n), dtype=np.uint8)
            src = np.zeros((n, n), dtype=np.uint8)
            # 1. WorldCover
            for wf in wc_files:
                with rasterio.open(wf) as s:
                    tmpwc = np.zeros((n, n), dtype=np.uint8)
                    reproject(rasterio.band(s, 1), tmpwc, dst_transform=ct, dst_crs=crs,
                              resampling=Resampling.nearest, src_nodata=0, dst_nodata=0)
                m = tmpwc > 0
                cls[m] = wc_lut[tmpwc[m]]
                src[m] = 1
            # 2..6 vector groups
            box = shapely.box(x0 - RES, y0 - RES, x1 + RES, y1 + RES)
            for sid, tree, g, c in trees:
                idx = tree.query(box, predicate="intersects")
                if len(idx) == 0:
                    continue
                idx = np.sort(idx)  # keep the paint order inside the group
                burn = rasterize(((g[i], int(c[i]) + 1) for i in idx), out_shape=(n, n), transform=ct,
                                 fill=0, dtype="uint8")
                m = burn > 0
                if sid == 9:  # wetlands: only where the other sources say bare ground, sand or nothing
                    m &= np.isin(cls, WETLAND_OVER)
                cls[m] = burn[m] - 1
                src[m] = sid
            out = majority_filter(cls)
            srci = src[1:-1, 1:-1]
            class_px += np.bincount(out.ravel(), minlength=NCLASSES)[:NCLASSES]
            source_px += np.bincount(srci.ravel(), minlength=len(SOURCES))[:len(SOURCES)]
            col = int(round((x0 - transform.c) / RES))
            row = int(round((transform.f - y1) / RES))
            dst.write(out, 1, window=Window(col, row, size, size))
    log("  landcover raster -> COG")
    write_cog(tmp, ws.norm("landcover.tif"), compress="DEFLATE", blocksize=512,
              overview_resampling="mode", BIGTIFF="IF_SAFER")
    tmp.unlink(missing_ok=True)

    total = class_px.sum()
    names = {c["id"]: c["name"] for c in cm.doc["classes"]}
    report = {
        "res_m": RES,
        "class_area_km2": {names[i]: round(float(class_px[i]) * RES * RES / 1e6, 4) for i in range(NCLASSES) if class_px[i]},
        "source_share": {SOURCES[i]: round(float(source_px[i] / total), 4) for i in range(len(SOURCES)) if source_px[i]},
        "worldcover_fallback_share": round(float(source_px[1] / total), 4),
        "siose_observation_years": siose_years,
        "priority": ["landmark", "water", "osm_road", "osm_building", "override", "ign_wetland", "siose", "osm_land",
                     "worldcover"],
        **({"overrides": ofiles} if og else {}),
        "outputs": ["norm/landcover.tif"] + ([f"{ws.rel(ws.db_path)}#landcover"] if ws.db_path.exists() else []),
    }
    log(f"  classes: {report['class_area_km2']}")
    log(f"  sources: {report['source_share']}")
    return report
