"""Roof pieces that a city has measured -> osm_buildings with the real levels of every roof.

Reads raw/city_roofs/*.gpkg (layer "pieces": one outline per level of a roof, z in metres above sea level in the middle of it; the year of the survey
is in the manifest), which a country's fetcher writes. A building of the map that the pieces cover becomes one row per level: setbacks, lift houses,
wings and courtyards are where they are. Such rows share part_of, carry the height above the ground under them (height_source "city"), roof_z and
street_z, and keep the name, use and year of the building. Without such files the step does nothing.

Left as the map has them: buildings younger than the survey, those that the pieces cover only partly, and those whose mapped height says that
something else stands there now. The step keeps the buildings as they were in osm_buildings_whole, so that it can run again.
"""
from __future__ import annotations

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely

from .lidar import levels_for, street_level
from .osm import write_layer

SOURCE = "city"
LOWEST = 2.3          # metres above the ground: less is a yard, a ramp or a pool, not a roof
SAME = 0.35           # metres: neighbouring pieces of one building this close in height are one level
COVERED = 0.6         # share of a building that the pieces have to cover
MINE = 0.5            # share of a piece that has to lie on a building of the map
OTHER = 9.0           # metres between the mapped and the measured height of a building that is no longer the same
TEXT = ("osm_id", "part_of", "height_source")


def read_pieces(ws) -> tuple[np.ndarray, np.ndarray, np.ndarray, list[str]]:
    """outlines, heights, years of the survey, credits"""
    gs, zs, ys, credits = [], [], [], []
    for f in sorted(ws.p("raw", "city_roofs").glob("*.gpkg")):
        _, _, wkb, data = R.read(f, layer="pieces", columns=["z"])
        e = ws.entry(f) or {}
        gs.append(shapely.from_wkb(wkb))
        zs.append(np.asarray(data[0], float))
        ys.append(np.full(len(wkb), float(e.get("year") or 0)))
        credits += [e["credit"]] if e.get("credit") else []
    if not gs:
        return np.empty(0, object), np.empty(0), np.empty(0), []
    return np.concatenate(gs), np.concatenate(zs), np.concatenate(ys), credits


def group_keys(cols, n) -> list[str]:
    """what the rows of one building have in common"""
    get = lambda k, i: str(cols[k][i]) if k in cols and cols[k][i] not in (None, "") and cols[k][i] == cols[k][i] else ""
    return [get("cadastre_ref", i) or get("part_of", i) or get("osm_id", i) or f"#{i}" for i in range(n)]


def levels_of(outlines, heights) -> list[tuple]:
    """pieces of one building -> (polygon, height) per level: neighbours of the same height are one"""
    order = np.argsort(heights, kind="stable")
    groups: list[list[int]] = []
    for i in order:
        if groups and heights[i] - heights[groups[-1][0]] <= SAME:
            groups[-1].append(int(i))
        else:
            groups.append([int(i)])
    out = []
    for g in groups:
        whole = shapely.union_all([outlines[i] for i in g], grid_size=0.01) if len(g) > 1 else outlines[g[0]]
        for p in shapely.get_parts(whole):
            if p.geom_type == "Polygon" and p.area > 1.5:
                mine = [i for i in g if shapely.intersects(outlines[i], p)] or g
                w = np.array([outlines[i].area for i in mine])
                out.append((p, float((w * heights[mine]).sum() / w.sum())))
    return out


def divide(buildings, keys, years, mapped, outlines, heights, above, surveys) -> tuple[dict[str, list[tuple]], dict]:
    """-> {key: [(polygon, height, row that it takes its attributes from)]} of the buildings that the pieces replace, and why the others stay.
    above: height of every piece over the ground; mapped: height of every row of the map over the ground (NaN: unknown)"""
    stats = {"buildings_divided": 0, "younger_than_the_survey": 0, "covered_only_partly": 0, "changed_since": 0, "pieces_without_a_building": 0}
    roof = np.flatnonzero(above >= LOWEST)
    tree = shapely.STRtree(buildings)
    i, j = tree.query(outlines[roof], predicate="intersects")
    share = shapely.area(shapely.intersection(outlines[roof][i], buildings[j]))
    of: dict[int, dict[str, float]] = {}
    row: dict[tuple, tuple] = {}
    for a, b, s in zip(i, j, share):
        k = keys[b]
        of.setdefault(int(a), {}).setdefault(k, 0.0)
        of[int(a)][k] += float(s)
        if s > row.get((int(a), k), (0.0, -1))[0]:
            row[int(a), k] = (float(s), int(b))
    mine: dict[str, list[int]] = {}
    for a, by in of.items():
        k = max(by, key=lambda q: by[q])
        if by[k] >= MINE * outlines[roof[a]].area:
            mine.setdefault(k, []).append(a)
    stats["pieces_without_a_building"] = len(roof) - sum(map(len, mine.values()))
    rows: dict[str, list[int]] = {}
    for b, k in enumerate(keys):
        rows.setdefault(k, []).append(b)
    ground = outlines[above < LOWEST]
    yards = shapely.STRtree(ground)
    out = {}
    for k, parts in mine.items():
        whole = shapely.union_all(buildings[rows[k]], grid_size=0.01)
        idx = roof[parts]
        if np.nanmax(years[rows[k]], initial=0) > surveys[idx].max() > 0:
            stats["younger_than_the_survey"] += 1
            continue
        size = shapely.area(outlines[idx])
        # (yards are no part of the roof, and some maps draw over them: what lies on a low piece is not missing)
        low = float(shapely.area(shapely.intersection(ground[yards.query(whole, predicate="intersects")], whole)).sum())
        if shapely.area(shapely.intersection(whole, shapely.union_all(outlines[idx], grid_size=0.01))) < COVERED * max(whole.area - low, 1.0):
            stats["covered_only_partly"] += 1
            continue
        known = mapped[rows[k]]
        ok = np.isfinite(known)
        if ok.any():
            a = shapely.area(buildings[rows[k]])[ok]
            was, now = float((a * known[ok]).sum() / a.sum()), float((size * above[idx]).sum() / size.sum())
            if abs(was - now) > OTHER and not 0.55 < now / max(was, 1) < 1.8:
                stats["changed_since"] += 1
                continue
        lv = levels_of(outlines[idx], heights[idx])
        at = shapely.STRtree(outlines[idx])
        out[k] = [(p, z, row[parts[int(at.nearest(p.representative_point()))], k][1]) for p, z in lv]
        stats["buildings_divided"] += 1
    return out, stats


def ground_under(ws, geoms) -> tuple[np.ndarray, np.ndarray]:
    """metres above sea level: the mean ground under every outline, and the street in front of it"""
    from .heights import bilinear
    with rasterio.open(ws.norm("dem_orthometric.tif")) as ds:
        dem, tr = ds.read(1), ds.transform
    mean, street = np.full(len(geoms), np.nan), np.full(len(geoms), np.nan)
    for i, g in enumerate(geoms):
        x0, y0, x1, y1 = g.bounds
        step = max(1.0, min(4.0, max(x1 - x0, y1 - y0) / 12))
        x, y = (v.ravel() for v in np.meshgrid(np.arange(x0 - 5, x1 + 5.1, step), np.arange(y0 - 5, y1 + 5.1, step)))
        z = bilinear(dem, tr, x, y)
        inside = shapely.contains_xy(g, x, y) & np.isfinite(z)
        if not inside.any():
            c = shapely.get_coordinates(g)
            z2 = bilinear(dem, tr, c[:, 0], c[:, 1])
            mean[i] = np.nanmean(z2) if np.isfinite(z2).any() else np.nan
        else:
            mean[i] = z[inside].mean()
        ring = z[~shapely.contains_xy(g, x, y) & np.isfinite(z)]
        street[i] = street_level(ring)[0] if ring.size else mean[i]
    return mean, street


def run(ws, log) -> dict:
    outlines, heights, surveys, credits = read_pieces(ws)
    db = ws.db_path
    layers = {l[0] for l in pyogrio.list_layers(db)} if db.exists() else set()
    if not len(outlines) or "osm_buildings" not in layers:
        log("  no roofs measured by a city here: skipped")
        return {"skipped": "no raw/city_roofs/*.gpkg"}
    src = "osm_buildings"
    fields = list(pyogrio.read_info(db, layer=src)["fields"])
    if "whole_id" in fields:                    # an earlier run divided them: start from the buildings as they were
        src = "osm_buildings_whole"
        fields = list(pyogrio.read_info(db, layer=src)["fields"])
    meta, _, wkb, data = R.read(db, layer=src)
    if src == "osm_buildings":
        R.write(db, geometry=wkb, field_data=data, fields=fields, layer="osm_buildings_whole", driver="GPKG", geometry_type="MultiPolygon", crs=ws.crs,
                promote_to_multi=True)
    cols = {f: data[i] for i, f in enumerate(fields)}
    g = shapely.make_valid(shapely.from_wkb(wkb))
    n = len(g)
    keys = group_keys(cols, n)
    numbers = lambda k: np.asarray(cols[k], float) if k in cols else np.full(n, np.nan)
    mapped = np.where(np.isfinite(numbers("height")), numbers("height"), 3 * numbers("levels") + 1)
    ground, _ = ground_under(ws, outlines)
    out, stats = divide(g, keys, numbers("cadastre_year"), mapped, outlines, heights, heights - ground, surveys)
    gone = np.array([k in out for k in keys], bool)
    rows = [(k, q, *p) for k in sorted(out) for q, p in enumerate(out[k])]
    mean, street = ground_under(ws, [r[2] for r in rows])
    new = {k: list(np.asarray(v, dtype=object)[~gone]) for k, v in cols.items()}
    for k in ("part_of", "height_source"):
        new.setdefault(k, [""] * int((~gone).sum()))
    for k in ("height", "levels", "roof_z", "street_z"):
        new.setdefault(k, [np.nan] * int((~gone).sum()))
    new["whole_id"] = [""] * int((~gone).sum())
    geoms = list(g[~gone])
    for r, (k, q, p, z, b) in enumerate(rows):
        geoms.append(p)
        h = max(z - mean[r], LOWEST)
        values = {c: cols[c][b] for c in cols}
        values.update(osm_id=f"{cols['osm_id'][b]}/r{q}", part_of=k, height=round(h, 2), roof_z=round(z, 2), street_z=round(float(street[r]), 2),
                      levels=levels_for(max(z - street[r], 2.5), numbers("levels")[b]), height_source=SOURCE, area_m2=p.area, whole_id=str(cols["osm_id"][b]))
        for c in new:
            new[c].append(values.get(c, np.nan))
    data = []
    for c, v in new.items():
        text = c in TEXT or c == "whole_id" or (c in cols and cols[c].dtype == object)
        data.append(np.array(["" if x is None or x != x else str(x) for x in v], object) if text else np.array(v, float))
    write_layer(db, "osm_buildings", [shapely.to_wkb(p) for p in geoms], dict(zip(new, data)), "MultiPolygon", ws.crs)
    for c in credits:
        if c not in ws.manifest.setdefault("attribution", []):
            ws.manifest["attribution"].append(c)
    stats.update(buildings=len(set(keys)), pieces=len(outlines), levels=len(rows), rows=len(geoms), outputs=[f"{ws.rel(db)}#osm_buildings", f"{ws.rel(db)}#osm_buildings_whole"])
    log(f"  {stats['buildings_divided']} of {stats['buildings']} buildings with the measured levels of their roofs ({len(rows)}); left: "
        f"{stats['younger_than_the_survey']} younger, {stats['covered_only_partly']} covered only partly, {stats['changed_since']} changed since")
    return stats
