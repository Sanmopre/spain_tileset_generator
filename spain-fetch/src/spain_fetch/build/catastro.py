"""Catastro + OSM buildings -> osm_buildings (one row per Catastro building part, plus the OSM buildings it lacks).

Inputs: raw/catastro/<municipality>.zip (fetchers/catastro.py) and the OSM buildings of the osm step, which this step
keeps as osm_buildings_osm (so it can run again; the osm step recreates the database and with it that copy).

Combination:
* Catastro gives the geometry and the heights: the building parts (each with its own footprint and floors above
  ground) of a building with the same floor count are dissolved into one row, so a 6-floor block with a 2-floor wing
  becomes two prisms, however many cadastral subdivisions it has. Parts with no floor above ground (basements,
  underground car parks) are left out; more than 60 floors is a data error and counts as unknown.
* An OSM building at least half covered by Catastro footprints is replaced; it hands over to the Catastro building it
  overlaps most: its name, its building type when that says more than "yes" / "residential" (church, school,
  stadium...), its tagged height when the Catastro building is a single part (towers, churches: floors say little),
  its levels where Catastro has no floor count, and its roof shape for a single part.
* OSM buildings Catastro does not have (new buildings, Navarra and the Basque Country, structures that are not
  cadastral buildings) stay as they are. Catastro buildings OSM does not have are added.
* Type from the Catastro use when OSM gives none: residential -> apartments (more than one dwelling) or house,
  agriculture -> farm_auxiliary, industrial -> industrial, office, retail, public services -> public.

It also hands on what the build step plots needs: cadastre_pools (the open-air pools of the zips' otherconstruction file) and
parcels (the plots, raw/parcels/<municipality>.zip).

Extra fields: source (osm, catastro, catastro+osm), osm_ref (the OSM building merged in), cadastre_ref (cadastral
reference), cadastre_use, cadastre_year, cadastre_dwellings, cadastre_units, cadastre_condition, floors_below.
"""
from __future__ import annotations

import re
from pathlib import Path
from zipfile import ZipFile

import numpy as np
import pyogrio
import pyogrio.raw as R
import shapely
from pyproj import CRS as PCRS, Transformer

from .. import config
from fetch_core.build.osm import write_layer
from fetch_core.build.rasters import workspace_grid
from fetch_core.build.roadnet import drop

MAX_FLOORS = 60
COVER = 0.5
GENERIC_OSM = {"", "yes", "residential", "building"}
USE_TYPE = {"1_residential": "residential", "2_agriculture": "farm_auxiliary", "3_industrial": "industrial",
            "4_1_office": "office", "4_2_retail": "retail", "4_3_publicServices": "public"}
LOOKS = ("roof_material", "roof_colour", "material", "colour")      # what the map says about the looks of the whole building
OUT_TEXT = ("osm_id", "building", "name", "roof_shape", *LOOKS, "source", "osm_ref", "cadastre_ref", "cadastre_use", "cadastre_condition")


def cat_type(use: str, dwellings) -> str:
    t = USE_TYPE.get(use or "", "yes")
    if t == "residential":
        try:
            return "apartments" if int(dwellings) > 1 else "house"
        except (TypeError, ValueError):
            return "residential"
    return t


def year_of(v) -> float:
    m = re.match(r"(\d{4})", str(v or ""))
    return float(m.group(1)) if m and 1000 < int(m.group(1)) < 2100 else np.nan


def _num(v) -> float:
    try:
        f = float(v)
        return f if np.isfinite(f) else np.nan
    except (TypeError, ValueError):
        return np.nan


def _col(meta, data, name):
    f = list(meta["fields"])
    return data[f.index(name)] if name in f else np.full(len(data[0]) if data else 0, None, dtype=object)


def read_gml(zip_path: Path, kind: str, bounds):
    """(geometries, meta, columns) of the zip's <kind>.gml inside `bounds` (EPSG:25830), reprojected to it; None without any."""
    n = next((n for n in ZipFile(zip_path).namelist() if n.lower().endswith(f".{kind}.gml")), None)
    if n is None:
        return None
    src = f"/vsizip/{zip_path.as_posix()}/{n}"
    info = pyogrio.read_info(src)
    fcrs = PCRS.from_user_input(info["crs"]) if info.get("crs") else PCRS.from_user_input("EPSG:25830")
    to_f = Transformer.from_crs(config.WORK_CRS, fcrs, always_xy=True)
    to_w = Transformer.from_crs(fcrs, config.WORK_CRS, always_xy=True)
    meta, _, wkb, data = R.read(src, bbox=to_f.transform_bounds(*bounds))[:4]
    if wkb is None or len(wkb) == 0:
        return None
    g = shapely.from_wkb(wkb)
    if not fcrs.equals(PCRS.from_user_input(config.WORK_CRS)):
        g = shapely.transform(g, lambda xy: np.column_stack(to_w.transform(xy[:, 0], xy[:, 1])))
    return shapely.make_valid(g), meta, data


def read_pools(zip_path: Path, bounds) -> list[dict]:
    """The open-air pools of a municipality's buildings zip: polygon, localId (<cadastral reference>_PI.<n>), reference."""
    got = read_gml(zip_path, "otherconstruction", bounds)
    if got is None:
        return []
    g, meta, data = got
    nature, lid = _col(meta, data, "constructionNature"), _col(meta, data, "localId")
    return [{"geom": p, "id": str(lid[i]), "ref": str(lid[i]).split("_")[0]} for i in range(len(g))
            if ("pool" in str(nature[i] or "").lower() or (not nature[i] and "_PI." in str(lid[i]))) and (p := polygons_only(g[i])) is not None]


def read_parcels(zip_path: Path, bounds) -> list[dict]:
    """The plots of a municipality's parcels zip: polygon, cadastral reference (14 characters)."""
    got = read_gml(zip_path, "cadastralparcel", bounds)
    if got is None:
        return []
    g, meta, data = got
    ref, lid = _col(meta, data, "nationalCadastralReference"), _col(meta, data, "localId")
    return [{"geom": p, "ref": str(ref[i] or lid[i])} for i in range(len(g)) if (p := polygons_only(g[i])) is not None]


def write_plots(ws, db, pools: list[dict], parcels: list[dict]) -> None:
    """cadastre_pools and parcels for the build step plots (left out when there are none)."""
    drop(db, ("cadastre_pools", "parcels"))
    for layer, rows, fields in (("cadastre_pools", pools, ("id", "ref")), ("parcels", parcels, ("ref",))):
        if rows:
            write_layer(db, layer, [shapely.to_wkb(r["geom"]) for r in rows], {k: np.array([r[k] for r in rows], dtype=object) for k in fields},
                        "MultiPolygon", ws.crs)


def read_town(zip_path: Path, bounds) -> tuple[dict, dict]:
    """Buildings and parts of one municipality zip inside `bounds` (EPSG:25830), reprojected to EPSG:25830."""
    b, p = (read_gml(zip_path, kind, bounds) for kind in ("building", "buildingpart"))
    blds = {}
    if b is not None:
        g, meta, data = b
        ref = _col(meta, data, "reference")
        lid = _col(meta, data, "localId")
        for i in range(len(g)):
            r = str(ref[i] if ref[i] is not None else lid[i])
            blds[r] = {"geom": g[i], "use": str(_col(meta, data, "currentUse")[i] or ""),
                       "dwellings": _num(_col(meta, data, "numberOfDwellings")[i]),
                       "units": _num(_col(meta, data, "numberOfBuildingUnits")[i]),
                       "condition": str(_col(meta, data, "conditionOfConstruction")[i] or ""),
                       "year": year_of(_col(meta, data, "beginning")[i]),
                       "floors": _num(_col(meta, data, "numberOfFloorsAboveGround")[i])}
    parts = {"ref": [], "id": [], "geom": [], "above": [], "below": []}
    if p is not None:
        g, meta, data = p
        lid = _col(meta, data, "localId")
        above, below = _col(meta, data, "numberOfFloorsAboveGround"), _col(meta, data, "numberOfFloorsBelowGround")
        for i in range(len(g)):
            pid = str(lid[i])
            parts["ref"].append(pid.split("_part")[0])
            parts["id"].append(pid)
            parts["geom"].append(g[i])
            parts["above"].append(_num(above[i]))
            parts["below"].append(_num(below[i]))
    return blds, parts


def polygons_only(g):
    """The polygonal part of a geometry (make_valid can return collections), as a MultiPolygon or None."""
    if g is None or g.is_empty:
        return None
    if g.geom_type in ("Polygon", "MultiPolygon"):
        return g
    polys = [x for x in shapely.get_parts(g) if x.geom_type in ("Polygon", "MultiPolygon")]
    return shapely.union_all(polys) if polys else None


def merge(osm: dict, blds: dict, parts: dict, log=print) -> tuple[list, dict, dict]:
    """osm: {"geom": [...], <field>: [...]} -> (geoms, columns, stats). Pure function (tests)."""
    refs = list(blds)
    cgeom = np.array([polygons_only(blds[r]["geom"]) for r in refs], dtype=object)
    okc = np.array([g is not None for g in cgeom], dtype=bool)
    ogeom = np.array([polygons_only(shapely.make_valid(g)) if g is not None else None for g in osm["geom"]], dtype=object)
    n_osm = len(ogeom)
    replaced = np.zeros(n_osm, dtype=bool)
    best_for_cat: dict[int, tuple[float, int]] = {}
    if n_osm and okc.any():
        cidx = np.flatnonzero(okc)
        tree = shapely.STRtree(cgeom[cidx])
        valid_o = np.flatnonzero([g is not None for g in ogeom])
        oi, cj = tree.query(ogeom[valid_o], predicate="intersects")
        oi, cj = valid_o[oi], cidx[cj]
        inter = shapely.area(shapely.intersection(ogeom[oi], cgeom[cj]))
        oarea = shapely.area(ogeom[oi])
        covered = np.zeros(n_osm)
        np.add.at(covered, oi, inter / np.maximum(oarea, 1e-9))
        replaced = covered >= COVER
        for o, c, a in zip(oi, cj, inter):
            if replaced[o] and a > best_for_cat.get(c, (0.0, -1))[0]:
                best_for_cat[c] = (float(a), int(o))
    ref_index = {r: i for i, r in enumerate(refs)}

    cols = {k: [] for k in ("osm_id", "building", "name", "height", "levels", "min_height", "roof_shape", "area_m2",
                            "source", "osm_ref", "cadastre_ref", "cadastre_use", "cadastre_year", "cadastre_dwellings", "cadastre_units",
                            "cadastre_condition", "floors_below", "roof_height", *LOOKS)}
    geoms = []
    stats = {"catastro_parts": 0, "underground_parts_skipped": 0, "floor_errors": 0, "catastro_buildings_added": 0,
             "osm_merged": int(replaced.sum()), "osm_kept": int((~replaced).sum())}

    def add_row(g, **kv):
        geoms.append(g)
        for k in cols:
            cols[k].append(kv.get(k, "" if k in OUT_TEXT else np.nan))

    # parts grouped by building
    by_ref: dict[str, list[int]] = {}
    for i, r in enumerate(parts["ref"]):
        by_ref.setdefault(r, []).append(i)
    above_parts = {r: [i for i in ix if (parts["above"][i] or 0) > 0] for r, ix in by_ref.items()}
    for r in refs:
        b = blds[r]
        c = ref_index[r]
        o = best_for_cat.get(c, (0.0, -1))[1]
        oget = (lambda k: osm[k][o] if o >= 0 and k in osm else None)
        otype = str(oget("building") or "")
        btype = otype if otype not in GENERIC_OSM else cat_type(b["use"], b["dwellings"])
        common = dict(building=btype, name=str(oget("name") or ""), source="catastro+osm" if o >= 0 else "catastro",
                      osm_ref=str(oget("osm_id") or ""), cadastre_ref=r, cadastre_use=b["use"], cadastre_year=b["year"],
                      cadastre_dwellings=b["dwellings"], cadastre_units=b["units"], cadastre_condition=b["condition"], **{k: str(oget(k) or "") for k in LOOKS})
        if o < 0:
            stats["catastro_buildings_added"] += 1
        ps = above_parts.get(r)
        if ps is None and r in by_ref:  # parts exist but all are underground
            stats["underground_parts_skipped"] += len(by_ref[r])
            continue
        osm_h, osm_lv = _num(oget("height")), _num(oget("levels"))
        if not ps:  # no parts: the building outline, floors from the building if given
            g = polygons_only(b["geom"])
            if g is None:
                continue
            lv = b["floors"] if np.isfinite(b["floors"]) and 0 < b["floors"] <= MAX_FLOORS else osm_lv
            add_row(g, osm_id=f"cat:{r}", levels=lv, height=osm_h, roof_shape=str(oget("roof_shape") or ""),
                    roof_height=_num(oget("roof_height")), area_m2=g.area, floors_below=np.nan, **common)
            stats["catastro_parts"] += 1
            continue
        stats["underground_parts_skipped"] += len(by_ref[r]) - len(ps)
        # parts of a building with the same floor count are one volume (cadastral subdivisions): dissolved
        groups: dict[float, list[int]] = {}
        for i in ps:
            lv = parts["above"][i]
            if lv > MAX_FLOORS:
                stats["floor_errors"] += 1
                lv = np.nan
            groups.setdefault(lv, []).append(i)
        single = len(groups) == 1
        for lv, ix in groups.items():
            g = polygons_only(parts["geom"][ix[0]]) if len(ix) == 1 else polygons_only(
                shapely.make_valid(shapely.union_all([parts["geom"][i] for i in ix], grid_size=0.01)))
            if g is None:
                continue
            if not np.isfinite(lv) and single:
                lv = osm_lv
            below = np.nanmax([parts["below"][i] for i in ix]) if any(np.isfinite(parts["below"][i]) for i in ix) else np.nan
            add_row(g, osm_id=f"cat:{parts['id'][ix[0]]}", levels=lv, height=osm_h if single else np.nan,
                    roof_shape=str(oget("roof_shape") or "") if single else "",
                    roof_height=_num(oget("roof_height")) if single else np.nan, area_m2=g.area,
                    floors_below=below, **common)
            stats["catastro_parts"] += len(ix)
            stats["catastro_volumes"] = stats.get("catastro_volumes", 0) + 1
    # OSM buildings that Catastro does not cover
    for o in np.flatnonzero(~replaced):
        if ogeom[o] is None:
            continue
        add_row(ogeom[o], **{k: osm[k][o] for k in ("osm_id", "building", "name", "height", "levels", "min_height",
                                                     "roof_shape", "area_m2", "roof_height", *LOOKS) if k in osm}, source="osm")
    return geoms, cols, stats


def run(ws, log) -> dict:
    db = ws.db_path
    layers = {l[0] for l in pyogrio.list_layers(db)} if db.exists() else set()
    if "osm_buildings" not in layers:
        log("  no osm_buildings (run build osm first, or a low-res workspace): skipped")
        return {"skipped": "no osm_buildings"}
    zips = sorted(ws.raw("catastro").glob("*.zip"))
    # the pure OSM buildings: copied once after each osm step, read from the copy afterwards
    src_layer = "osm_buildings_osm" if "osm_buildings_osm" in layers else "osm_buildings"
    meta, _, wkb, data = R.read(db, layer=src_layer)
    fields = [f for f in meta["fields"]]
    if src_layer == "osm_buildings":
        R.write(db, geometry=wkb, field_data=data, fields=fields, layer="osm_buildings_osm", driver="GPKG",
                geometry_type="MultiPolygon", crs=config.WORK_CRS, promote_to_multi=True)
    osm = {f: data[i] for i, f in enumerate(fields) if f not in ("ground_min", "ground_max", "ground_mean")}
    osm["geom"] = list(shapely.from_wkb(wkb)) if wkb is not None else []
    bounds = workspace_grid(ws, 5.0)[3]
    pools = [p for z in zips for p in read_pools(z, bounds)]
    parcels = [p for z in sorted(ws.raw("parcels").glob("*.zip")) for p in read_parcels(z, bounds)]
    write_plots(ws, db, pools, parcels)
    if pools or parcels:
        log(f"  {len(pools)} pools, {len(parcels)} plots in the workspace")
    if not zips:
        log("  no Catastro files (spain-fetch fetch --only catastro): osm_buildings left as OSM")
        return {"skipped": "no raw/catastro/*.zip"}

    blds, parts = {}, {"ref": [], "id": [], "geom": [], "above": [], "below": []}
    for z in zips:
        b, p = read_town(z, bounds)
        blds.update(b)
        for k in parts:
            parts[k] += p[k]
        log(f"  {z.name}: {len(b)} buildings, {len(p['id'])} parts in the workspace")
    geoms, cols, stats = merge(osm, blds, parts, log)
    out = {k: np.array(v, dtype=object if k in OUT_TEXT else float) for k, v in cols.items()}
    R.write(db, geometry=np.array([shapely.to_wkb(g) for g in geoms], dtype=object), field_data=list(out.values()),
            fields=list(out.keys()), layer="osm_buildings", driver="GPKG", geometry_type="MultiPolygon",
            crs=config.WORK_CRS, promote_to_multi=True)
    lv = np.asarray(out["levels"], float)
    hv = np.asarray(out["height"], float)
    stats.update({"municipalities": [z.stem for z in zips], "catastro_buildings": len(blds),
                  "rows": len(geoms), "rows_with_height": int(np.sum(np.isfinite(lv) | np.isfinite(hv))),
                  "osm_buildings": len(osm["geom"]), "pools": len(pools), "parcels": len(parcels),
                  "outputs": [f"{ws.rel(db)}#osm_buildings", f"{ws.rel(db)}#osm_buildings_osm"]})
    log(f"  {stats['catastro_buildings']} Catastro buildings, {stats['catastro_parts']} parts -> "
        f"{stats.get('catastro_volumes', 0)} volumes "
        f"({stats['catastro_buildings_added']} not in OSM); {stats['osm_merged']} OSM buildings merged, "
        f"{stats['osm_kept']} kept; {stats['rows_with_height']} of {stats['rows']} with floors or height")
    return stats
