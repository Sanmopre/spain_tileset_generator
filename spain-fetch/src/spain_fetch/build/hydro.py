"""Water fusion: OSM water + IGN hydrography + JRC Global Surface Water (+ WorldCover) -> one set of water features.

Writes four layers to the workspace database, read by the landcover step and the tiler's water layer:

* water_bodies (standing water). Every OSM water polygon (osm_land, group water), enriched by the IGN body it
  overlaps (HYDRO_MATCH_SHARE of the smaller one): IGN name when OSM has none, IGN type (reservoir, lake...), IGN
  permanence and IGN's water level (`elevacion`, m above REDNAP: the reservoir's mapped level, often above the DEM's
  LiDAR-time level), and the crest height of a dam touching it. Then the IGN bodies OSM does not have (less than
  HYDRO_NEW_SHARE of them is OSM water already), minus the OSM water. Then unmapped water seen by satellites: pixels
  that JRC Global Surface Water saw as water at least GSW_GAP_MIN_PCT % of the time (1984-2021) *and* that ESA
  WorldCover 2021 classes as water, away from every mapped body, in pieces of at least GSW_GAP_MIN_M2 (salt pans,
  marsh lagoons, quarry lakes). Every body gets its mean GSW occurrence when it covers GSW_MIN_PX pixels.
  `draw` = 0 for water that is mostly not there: OSM intermittent / seasonal, or IGN sporadic / seasonal, unless GSW
  saw it as water at least GSW_DRAW_MIN_PCT % of the time.
* water_courses (flowing water). Every OSM waterway, with a permanence: the OSM tags (intermittent=yes,
  seasonal=*), else the IGN watercourses along it (seasonal when most of its length runs along IGN seasonal ones).
  Then the IGN permanent natural watercourses with no OSM water within IGN_COURSE_MATCH_M, and no OSM waterway of the
  same name within IGN_COURSE_NAME_MATCH_M (pieces of at least
  IGN_COURSE_MIN_M), as waterway=river (the tiler's default kinds are river and canal) IGN_COURSE_WIDTH_M wide,
  turned to run downhill. `draw` = 0 for intermittent and
  seasonal courses.
  A river that is only a line, with no water area along it, gets its real width where it is wide enough to see: the
  WorldCover water along it (measured_river) becomes a water body of kind river. Narrower ones stay a line.
* norm/water.tif: how high the surface of every river stands along its course, and the beds of rivers, lakes and reservoirs
  (fetch_core/build/waterbed.py). water_bodies.river = 1 marks the pieces of rivers, whose surface follows it.
* hydro_wetlands: IGN wetlands (marshes). The landcover step paints them as wetland where the other sources say
  bare ground, sand or nothing.
* hydro_dams: IGN dams and weirs with their crest height.

Without IGN, GSW or WorldCover files the step still runs: OSM alone gives the same water as before, with the
OSM permanence tags.
"""
from __future__ import annotations

import json

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
import shapely.geometry
from pyproj import Transformer
from rasterio.features import geometry_mask, shapes
from rasterio.warp import Resampling, reproject
from rasterio.windows import from_bounds

from .. import config
from fetch_core.build import waterbed
from fetch_core.build.rasters import workspace_grid, write_array_cog

PERSISTENCE = {"permanente": "permanent", "estacional": "seasonal", "esporádico": "sporadic",
               "esporadico": "sporadic", "intermitente": "intermittent"}
NOT_ALWAYS = {"intermittent", "seasonal", "sporadic"}
KIND = {"embalse": "reservoir", "lago": "lake", "laguna": "lake", "balsa": "pond", "charca": "pond"}
WC_WATER = 80  # ESA WorldCover "permanent water bodies"


def persistence(value) -> str:
    return PERSISTENCE.get(str(value or "").strip().lower(), "")


def _num(v) -> float:
    try:
        x = float(v)
    except (TypeError, ValueError):
        return float("nan")
    return x if np.isfinite(x) else float("nan")


def _polys(g):
    """Polygonal parts of a geometry (make_valid can return collections)."""
    if g is None or g.is_empty:
        return None
    if not g.is_valid:
        g = shapely.make_valid(g)
    parts = [p for p in shapely.get_parts(g) if p.geom_type == "Polygon" and not p.is_empty]
    if not parts:
        return None
    return parts[0] if len(parts) == 1 else shapely.MultiPolygon(parts)


def _read(db, layer):
    if not db.exists() or layer not in {l[0] for l in pyogrio.list_layers(db)}:
        return np.array([], dtype=object), {}
    meta, _, geoms, data = R.read(db, layer=layer)
    return shapely.from_wkb(geoms), {f: np.asarray(data[i]) for i, f in enumerate(meta["fields"])}


def load_ign(ws, collection: str, to_w) -> list[tuple]:
    """IGN features of one collection as (geometry in EPSG:25830, properties)."""
    p = ws.p("raw", "hydro", f"{collection}.geojson")
    if not p.exists():
        return []
    out = []
    for f in json.loads(p.read_text(encoding="utf-8")).get("features", []):
        if not f.get("geometry"):
            continue
        g = shapely.geometry.shape(f["geometry"])
        g = shapely.transform(g, lambda xy: np.column_stack(to_w(xy[:, 0], xy[:, 1])))
        if not g.is_empty:
            out.append((g, f.get("properties") or {}))
    return out


class Occurrence:
    """JRC GSW occurrence (0-100 %, 255 no data) of the workspace, in its EPSG:4326 tiles."""

    def __init__(self, ws):
        self.tiles = []
        for p in sorted(ws.p("raw", "gsw").glob("occurrence_*.tif")):
            with rasterio.open(p) as s:
                self.tiles.append((s.read(1), s.transform, s.bounds))
        self.to_geo = Transformer.from_crs(config.WORK_CRS, config.GEO_CRS, always_xy=True).transform

    def __bool__(self):
        return bool(self.tiles)

    def stats(self, g) -> tuple[float, int]:
        """Mean occurrence (%) of the GSW pixels whose centres are inside g (EPSG:25830), and their count."""
        gg = shapely.transform(g, lambda xy: np.column_stack(self.to_geo(xy[:, 0], xy[:, 1])))
        w, s, e, n = gg.bounds
        total, count = 0.0, 0
        for arr, tr, b in self.tiles:
            if e < b.left or w > b.right or n < b.bottom or s > b.top:
                continue
            win = from_bounds(max(w, b.left), max(s, b.bottom), min(e, b.right), min(n, b.top), transform=tr)
            win = win.round_offsets(op="floor").round_lengths(op="ceil")
            r0, c0 = max(0, int(win.row_off)), max(0, int(win.col_off))
            r1, c1 = min(arr.shape[0], r0 + int(win.height) + 1), min(arr.shape[1], c0 + int(win.width) + 1)
            if r1 <= r0 or c1 <= c0:
                continue
            sub = arr[r0:r1, c0:c1]
            inside = ~geometry_mask([gg], sub.shape, tr @ rasterio.Affine.translation(c0, r0))
            v = sub[inside & (sub <= 100)]
            total += float(v.sum())
            count += int(v.size)
        return (total / count if count else float("nan")), count


def gap_water(ws, known, extent, to_w, log):
    """Polygons (EPSG:25830) of water seen by GSW and WorldCover 2021 that no mapped body covers."""
    wc_files = sorted(ws.p("raw", "worldcover").glob("*.tif"))
    gsw_files = sorted(ws.p("raw", "gsw").glob("occurrence_*.tif"))
    if not wc_files or not gsw_files:
        return []
    pieces = []
    for wf in wc_files:
        with rasterio.open(wf) as s:
            wc, wtr, wcrs = s.read(1), s.transform, s.crs
        occ = np.full(wc.shape, 255, dtype=np.uint8)
        for gf in gsw_files:
            with rasterio.open(gf) as g:
                tmp = np.full(wc.shape, 255, dtype=np.uint8)
                reproject(rasterio.band(g, 1), tmp, dst_transform=wtr, dst_crs=wcrs, src_nodata=255, dst_nodata=255,
                          resampling=Resampling.nearest)
            m = tmp != 255
            occ[m] = tmp[m]
        mask = ((wc == WC_WATER) & (occ >= config.GSW_GAP_MIN_PCT) & (occ <= 100)).astype(np.uint8)
        if not mask.any():
            continue
        for geom, v in shapes(mask, mask=mask > 0, transform=wtr):
            if v == 1:
                g = shapely.geometry.shape(geom)
                pieces.append(shapely.transform(g, lambda xy: np.column_stack(to_w(xy[:, 0], xy[:, 1]))))
    if not pieces:
        return []
    seen = shapely.union_all(pieces).intersection(extent)
    new = seen.difference(known.buffer(10)) if known is not None and not known.is_empty else seen
    # open by 5 m: drops one-pixel necks and slivers along mapped shores
    new = new.buffer(-5).buffer(5)
    out = [p for p in shapely.get_parts(new) if p.geom_type == "Polygon" and p.area >= config.GSW_GAP_MIN_M2]
    log(f"  GSW + WorldCover water: {seen.area / 1e6:.2f} km2, unmapped {len(out)} pieces, "
        f"{sum(p.area for p in out) / 1e6:.3f} km2")
    return out


def without_shore(gaps: list, sea, near: float = 40.0) -> list:
    """Without what satellites call water beside the sea: a beach between the tides, which has its own look (build step shore)."""
    return gaps if sea is None else [g for g in gaps if g.distance(sea) > near]


def worldcover_water(ws, transform, shape):
    """WorldCover's water on a grid of the workspace (boolean), or None without WorldCover."""
    files = sorted(ws.p("raw", "worldcover").glob("*.tif"))
    out = np.zeros(shape, dtype=np.uint8)
    for f in files:
        with rasterio.open(f) as s:
            tmp = np.zeros(shape, dtype=np.uint8)
            reproject(rasterio.band(s, 1), tmp, dst_transform=transform, dst_crs=config.WORK_CRS, resampling=Resampling.nearest)
        out[tmp > 0] = tmp[tmp > 0]
    return out == WC_WATER if files else None


def wide_rivers(lines, fields, covered, water, transform, extent, log):
    """Bodies for the rivers among `lines` (OSM waterways) that no mapped water area covers but the satellites see."""
    out = []
    for i, g in enumerate(lines):
        if str(fields["waterway"][i]) != "river" or str(fields.get("intermittent", [""] * len(lines))[i] or "") == "yes":
            continue
        rest = g.intersection(extent)
        if covered is not None:
            rest = rest.difference(covered)
        for part in shapely.get_parts(shapely.line_merge(rest) if rest.geom_type == "MultiLineString" else rest):
            if part.geom_type != "LineString" or part.length < 100:
                continue
            area = waterbed.measured_river(part, water, transform)
            area = None if area is None else _polys(area.difference(covered) if covered is not None else area)
            if area is None or area.area < 1000:
                continue
            covered = area if covered is None else covered.union(area)
            out.append({"geom": area, "id": f"{fields['osm_id'][i]}:wide{len(out)}", "source": "osm+worldcover",
                        "name": str(fields["name"][i] or ""), "kind": "river", "persistence": "", "mapped_level": float("nan"),
                        "ign_id": "", "river": True})
    log(f"  rivers mapped as a line and measured from WorldCover: {len(out)} pieces, {sum(r['geom'].area for r in out) / 1e6:.3f} km2")
    return out


def name_key(name) -> str:
    """A name for comparing OSM and IGN: lower case, no accents, single spaces."""
    import unicodedata
    s = unicodedata.normalize("NFKD", str(name or "")).encode("ascii", "ignore").decode().lower()
    return " ".join(s.split())


def orient_downhill(line, dem, transform):
    """The line reversed when its start is lower than its end on the DEM (the water layer flows from the start)."""
    def h(x, y):
        c, r = ~transform @ (x, y)
        r, c = int(r), int(c)
        if 0 <= r < dem.shape[0] and 0 <= c < dem.shape[1]:
            v = float(dem[r, c])
            return v if v > -9000 else float("nan")
        return float("nan")
    (x0, y0), (x1, y1) = line.coords[0], line.coords[-1]
    a, b = h(x0, y0), h(x1, y1)
    return shapely.reverse(line) if np.isfinite(a) and np.isfinite(b) and a < b else line


def course_persistence(osm_lines, ign_lines, ign_pers) -> list[str]:
    """Permanence of each OSM line from the IGN lines along it: "seasonal" or "permanent" when that kind of IGN line
    runs within IGN_COURSE_MATCH_M of at least 60 % of it, else ""."""
    out = []
    if not len(ign_lines):
        return [""] * len(osm_lines)
    zones = {}
    for kind in ("seasonal", "permanent"):
        sel = [g for g, p in zip(ign_lines, ign_pers) if p == kind]
        zones[kind] = shapely.union_all(sel).buffer(config.IGN_COURSE_MATCH_M) if sel else None
    for line in osm_lines:
        best = ""
        if line.length > 0:
            for kind in ("seasonal", "permanent"):
                z = zones[kind]
                if z is not None and line.intersection(z).length >= 0.6 * line.length:
                    best = kind
                    break
        out.append(best)
    return out


def run(ws, log) -> dict:
    db = ws.db_path
    if not db.exists():
        raise RuntimeError("no workspace database; run the osm step first")
    to_w = Transformer.from_crs(config.GEO_CRS, config.WORK_CRS, always_xy=True).transform
    res = float(ws.manifest["workspace"].get("dem_res_m", config.MDT_RES_M))
    extent = shapely.box(*workspace_grid(ws, res)[3])
    from fetch_core.build.sea import load_sea
    sea_parts = load_sea(ws)
    sea = shapely.union_all(sea_parts) if sea_parts else None
    occ = Occurrence(ws)

    # ---- inputs -------------------------------------------------------------------------------------------------
    lg, lf = _read(db, "osm_land")
    is_w = (lf["grp"] == "water") if len(lg) else np.array([], dtype=bool)
    osm_g = list(lg[is_w]) if len(lg) else []
    osm_f = {k: v[is_w] for k, v in lf.items()} if len(lg) else {}
    ign_sw = [(g, p) for g, p in load_ign(ws, "standingwater", to_w) if g.intersects(extent)]
    ign_wc = [(g, p) for g, p in load_ign(ws, "watercourse", to_w) if g.intersects(extent)]
    ign_wet = [(g, p) for g, p in load_ign(ws, "wetland", to_w) if g.intersects(extent)]
    ign_dam = [(g, p) for g, p in load_ign(ws, "damorweir", to_w) if g.intersects(extent)]
    ign_sw = [(_polys(g), p) for g, p in ign_sw]
    ign_sw = [(g, p) for g, p in ign_sw if g is not None]
    log(f"  OSM water polygons {len(osm_g)}; IGN: {len(ign_sw)} standing, {len(ign_wc)} watercourses, "
        f"{len(ign_wet)} wetlands, {len(ign_dam)} dams; GSW tiles {len(occ.tiles)}")

    # ---- standing water --------------------------------------------------------------------------------------------
    rows = []  # dicts with geom + fields
    ign_tree = shapely.STRtree([g for g, _ in ign_sw]) if ign_sw else None
    ign_used = np.zeros(len(ign_sw), dtype=bool)
    osm_ints = osm_f.get("intermittent", [""] * len(osm_g))
    osm_tags = osm_f.get("tags", ["{}"] * len(osm_g))
    wg_osm, wf_osm = _read(db, "osm_waterways")
    river_lines = [g for g, w in zip(wg_osm, wf_osm.get("waterway", [])) if w in ("river", "canal")]
    for i, g in enumerate(osm_g):
        osm_int = str(osm_ints[i] or "") == "yes"
        row = {"geom": g, "id": str(osm_f["osm_id"][i]), "source": "osm", "name": str(osm_f["name"][i] or ""),
               "kind": str(osm_f["tag"][i] or ""), "persistence": "intermittent" if osm_int else "",
               "mapped_level": float("nan"), "ign_id": "",
               "river": waterbed.is_river(json.loads(osm_tags[i] or "{}"), g, river_lines)}
        if ign_tree is not None:
            best, best_a = None, 0.0
            for j in ign_tree.query(g, predicate="intersects"):
                a = g.intersection(ign_sw[j][0]).area
                if a > best_a:
                    best, best_a = j, a
            if best is not None and best_a >= config.HYDRO_MATCH_SHARE * min(g.area, ign_sw[best][0].area):
                p = ign_sw[best][1]
                ign_used[best] = True
                row["source"] = "osm+ign"
                row["ign_id"] = str(p.get("hydroid_localid") or "")
                row["name"] = row["name"] or str(p.get("nombre") or "")
                if not row["river"]:
                    row["kind"] = KIND.get(str(p.get("tipo_aestd") or "").lower(), row["kind"])
                if not osm_int:
                    row["persistence"] = persistence(p.get("persistd"))
                if not row["river"]:
                    row["mapped_level"] = _num(p.get("elevacion"))
        if row["river"]:
            row["kind"] = "river"
        rows.append(row)
    osm_union = shapely.union_all(osm_g) if osm_g else None
    added_ign = 0
    for j, (g, p) in enumerate(ign_sw):
        if ign_used[j]:
            continue
        covered = g.intersection(osm_union).area if osm_union is not None else 0.0
        if covered >= config.HYDRO_NEW_SHARE * g.area:
            continue
        rest = g.difference(osm_union) if osm_union is not None and covered > 0 else g
        if sea is not None:
            rest = rest.difference(sea)
        rest = _polys(rest.intersection(extent))
        if rest is None or rest.area < 20:
            continue
        rows.append({"geom": rest, "id": "ign:" + str(p.get("hydroid_localid") or j), "source": "ign",
                     "name": str(p.get("nombre") or ""), "kind": KIND.get(str(p.get("tipo_aestd") or "").lower(), "water"),
                     "persistence": persistence(p.get("persistd")), "mapped_level": _num(p.get("elevacion")),
                     "ign_id": str(p.get("hydroid_localid") or "")})
        added_ign += 1
    # rivers with their real width, where only the line is mapped
    grid, gw, gh, _ = workspace_grid(ws, res)
    seen_water = worldcover_water(ws, grid, (gh, gw)) if len(wg_osm) else None
    if seen_water is not None:
        covered = [r["geom"] for r in rows] + ([sea] if sea is not None else [])
        rows.extend(wide_rivers(wg_osm, wf_osm, shapely.union_all(covered) if covered else None, seen_water, grid, extent, log))
    # satellite water nobody mapped
    known = [r["geom"] for r in rows]
    if len(wg_osm):
        known.extend(shapely.buffer(wg_osm, np.asarray(wf_osm["width"], dtype=float) / 2))
    if sea is not None:
        known.append(sea)
    gaps = gap_water(ws, shapely.union_all(known) if known else None, extent, to_w, log)
    gaps = without_shore(gaps, sea)
    for k, g in enumerate(gaps):
        rows.append({"geom": g, "id": f"gsw:{k}", "source": "gsw", "name": "", "kind": "water",
                     "persistence": "", "mapped_level": float("nan"), "ign_id": ""})
    # dams: the highest crest touching each body
    dam_rows = []
    for k, (g, p) in enumerate(ign_dam):
        dam_rows.append({"geom": g, "id": "ign:" + str(p.get("hydroid_localid") or k), "name": str(p.get("nombre") or ""),
                         "crest_m": _num(p.get("z_coron")), "material": str(p.get("materiald") or ""),
                         "kind": str(p.get("tipo_presad") or "")})
    dam_tree = shapely.STRtree([d["geom"] for d in dam_rows]) if dam_rows else None
    # per body: dam crest, GSW occurrence, draw
    for r in rows:
        r["dam_crest"] = float("nan")
        if dam_tree is not None:
            crests = [dam_rows[k]["crest_m"] for k in dam_tree.query(r["geom"].buffer(30), predicate="intersects")]
            crests = [c for c in crests if np.isfinite(c)]
            if crests:
                r["dam_crest"] = max(crests)
        pct, npx = occ.stats(r["geom"]) if occ else (float("nan"), 0)
        r["occurrence_pct"] = round(pct, 1) if npx >= config.GSW_MIN_PX else float("nan")
        r["gsw_px"] = npx
        r["draw"] = 1
        if r["persistence"] in NOT_ALWAYS:
            wet = np.isfinite(r["occurrence_pct"]) and r["occurrence_pct"] >= config.GSW_DRAW_MIN_PCT
            r["draw"] = 1 if wet else 0
        r["area_m2"] = r["geom"].area

    # ---- flowing water ----------------------------------------------------------------------------------------------
    courses = []
    ign_lines = []
    for g, p in ign_wc:
        for part in shapely.get_parts(g):
            if part.geom_type == "LineString":
                ign_lines.append((part, p))
    osm_pers = course_persistence(list(wg_osm), [g for g, _ in ign_lines],
                                  [persistence(p.get("persistd")) for _, p in ign_lines])
    wg_ints = wf_osm.get("intermittent", [""] * len(wg_osm))
    for i, g in enumerate(wg_osm):
        osm_int = str(wg_ints[i] or "") == "yes"
        pers = "intermittent" if osm_int else osm_pers[i]
        courses.append({"geom": g, "id": str(wf_osm["osm_id"][i]), "source": "osm", "waterway": str(wf_osm["waterway"][i]),
                        "name": str(wf_osm["name"][i] or ""), "width": float(wf_osm["width"][i]), "persistence": pers,
                        "draw": 0 if pers in NOT_ALWAYS else 1})
    mapped = list(shapely.buffer(wg_osm, np.asarray(wf_osm["width"], dtype=float) / 2)) if len(wg_osm) else []
    mapped += [r["geom"] for r in rows]
    mapped_zone = shapely.union_all(mapped).buffer(config.IGN_COURSE_MATCH_M) if mapped else None
    if sea is not None:
        mapped_zone = sea if mapped_zone is None else mapped_zone.union(sea)
    named_zones: dict[str, object] = {}  # OSM waterways by name, for IGN lines of the same river further away
    for i, g in enumerate(wg_osm):
        k = name_key(wf_osm["name"][i])
        if k:
            named_zones.setdefault(k, []).append(g)
    named_zones = {k: shapely.union_all(v).buffer(config.IGN_COURSE_NAME_MATCH_M) for k, v in named_zones.items()}
    dem = None
    dem_path = ws.norm("dem_orthometric.tif")
    if dem_path.exists():
        with rasterio.open(dem_path) as s:
            dem, dtr = s.read(1), s.transform
    added_courses = 0
    for k, (g, p) in enumerate(ign_lines):
        if persistence(p.get("persistd")) != "permanent" or str(p.get("tipo_cursod") or "") != "Curso natural":
            continue  # canals are often covered; seasonal beds are dry most of the year
        rest = g.difference(mapped_zone) if mapped_zone is not None else g
        same_name = named_zones.get(name_key(p.get("nombre")))
        if same_name is not None:
            rest = rest.difference(same_name)
        rest = rest.intersection(extent)
        for n, part in enumerate(shapely.get_parts(shapely.line_merge(rest) if rest.geom_type == "MultiLineString" else rest)):
            if part.geom_type != "LineString" or part.length < config.IGN_COURSE_MIN_M:
                continue
            if dem is not None:
                part = orient_downhill(part, dem, dtr)
            name = str(p.get("nombre") or "")
            courses.append({"geom": part, "id": f"ign:{p.get('hydroid_localid') or k}:{n}", "source": "ign",
                            "waterway": "river", "name": name,  # permanent, 5-20 m: drawn like OSM rivers
                            "width": config.IGN_COURSE_WIDTH_M, "persistence": "permanent", "draw": 1})
            added_courses += 1

    # ---- surfaces and beds -------------------------------------------------------------------------------------------
    for r in rows:
        r["river"] = bool(r.get("river"))
    bed_report = {}
    water_path = ws.norm(waterbed.FILE)
    water_path.unlink(missing_ok=True)       # never one that belongs to other water
    if dem is not None and rows:
        ground = np.where(dem > -9000, dem, np.nan).astype(float)
        if sea_parts:        # the DEM there is the sea floor already, not the water's surface
            ground[geometry_mask(sea_parts, ground.shape, dtr, invert=True)] = np.nan
        works = {"dam": [d["geom"] for d in dam_rows], "weir": []}
        for layer in ("osm_waterworks", "osm_waterworks_areas"):
            for g, k in zip(*(lambda gs, f: (gs, f.get("kind", [])))(*_read(db, layer))):
                if k in works:
                    works[k].append(g)
        bands, bed_report = waterbed.build(rows, works["dam"], works["weir"], ground, dtr, config.WORK_CRS,
                                           ws.p("raw", "bathymetry", "inland"), log)
        write_array_cog(bands, water_path, dtr, config.WORK_CRS, nodata=waterbed.NODATA, compress="DEFLATE", predictor=3,
                        overview_resampling="average")
    for r in rows:
        r.setdefault("depth_max", float("nan"))
        r.setdefault("depth_source", "")

    # ---- write ----------------------------------------------------------------------------------------------------
    def write(layer, items, fields, gtype):
        if not items:  # an empty layer, so readers find it (and a stale one is replaced)
            R.write(db, geometry=np.array([], dtype=object),
                    field_data=[np.array([], dtype=dt) for dt in fields.values()],
                    fields=list(fields), layer=layer, driver="GPKG", geometry_type=gtype, crs=config.WORK_CRS)
            return
        data = []
        for f, dt in fields.items():
            data.append(np.array([it[f] for it in items], dtype=dt))
        R.write(db, geometry=np.array(shapely.to_wkb([it["geom"] for it in items]), dtype=object), field_data=data,
                fields=list(fields), layer=layer, driver="GPKG", geometry_type=gtype, crs=config.WORK_CRS,
                promote_to_multi=gtype.startswith("Multi"))

    write("water_bodies", rows, {"id": object, "source": object, "name": object, "kind": object, "persistence": object,
                                 "mapped_level": float, "dam_crest": float, "occurrence_pct": float, "gsw_px": np.int32,
                                 "draw": np.int32, "area_m2": float, "ign_id": object, "river": np.int32,
                                 "depth_max": float, "depth_source": object}, "MultiPolygon")
    write("water_courses", courses, {"id": object, "source": object, "waterway": object, "name": object,
                                     "width": float, "persistence": object, "draw": np.int32}, "LineString")
    wet_rows = []
    for k, (g, p) in enumerate(ign_wet):
        g = _polys(g.intersection(extent))
        if g is not None:
            wet_rows.append({"geom": g, "id": "ign:" + str(p.get("hydroid_localid") or k), "name": str(p.get("nombre") or ""),
                             "area_m2": g.area})
    write("hydro_wetlands", wet_rows, {"id": object, "name": object, "area_m2": float}, "MultiPolygon")
    write("hydro_dams", dam_rows, {"id": object, "name": object, "crest_m": float, "material": object, "kind": object},
          "Unknown")

    used_ign = bool(ign_sw or ign_wc or ign_wet or ign_dam)
    used_gsw = bool(occ)
    att = ws.manifest.setdefault("attribution", [])  # ATTRIBUTION.txt and the root tileset take it from here
    for line, on in ((config.HYDRO_ATTRIBUTION, used_ign), (config.GSW_ATTRIBUTION, used_gsw)):
        if on and line not in att:
            att.append(line)

    def count(items, key):
        out: dict[str, int] = {}
        for it in items:
            out[str(it[key]) or "-"] = out.get(str(it[key]) or "-", 0) + 1
        return out

    drawn = [r for r in rows if r["draw"]]
    report = {
        "bodies": len(rows), "bodies_drawn": len(drawn),
        "bodies_by_source": count(rows, "source"),
        "bodies_not_drawn": count([r for r in rows if not r["draw"]], "persistence"),
        "water_km2": {s: round(sum(r["area_m2"] for r in drawn if r["source"] == s) / 1e6, 4)
                      for s in sorted({r["source"] for r in drawn})},
        "ign_bodies_added": added_ign, "gsw_bodies_added": len(gaps),
        "mapped_levels": sum(1 for r in rows if np.isfinite(r["mapped_level"])),
        "courses": len(courses), "courses_drawn": sum(c["draw"] for c in courses),
        "courses_by_persistence": count(courses, "persistence"),
        "ign_courses_added": added_courses,
        "ign_courses_added_km": round(sum(c["geom"].length for c in courses if c["source"] == "ign") / 1e3, 2),
        "wetlands": len(wet_rows), "wetland_km2": round(sum(w["area_m2"] for w in wet_rows) / 1e6, 3),
        "dams": len(dam_rows),
        "surfaces": bed_report,
        "outputs": [f"{ws.rel(db)}#{l}" for l in ("water_bodies", "water_courses", "hydro_wetlands", "hydro_dams")]
                   + ([ws.rel(water_path)] if water_path.exists() else []),
    }
    log(f"  bodies {len(rows)} ({report['bodies_by_source']}), drawn {len(drawn)}; "
        f"courses {len(courses)} ({report['courses_by_persistence']}), drawn {report['courses_drawn']}; "
        f"IGN courses added {added_courses} ({report['ign_courses_added_km']} km); wetlands {len(wet_rows)}; dams {len(dam_rows)}")
    return report
