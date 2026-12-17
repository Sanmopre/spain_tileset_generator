"""Aeroway overrides: airports that OSM lacks or maps wrongly, drawn by hand and merged into the OSM layers.

One GeoJSON file (WGS84) per airport in overrides/aeroways/ of the fetcher's region folder (FETCH_AEROWAY_OVERRIDES
names another folder). Features carry OSM aeroway tags as properties, exactly what the osm step reads from OSM:

    LineString  aeroway=runway | stopway | taxiway | taxilane | parking_position, ref, width, surface, name, runway
    Polygon     aeroway=apron | helipad | ..., ref, name, surface
    Point       aeroway=threshold | holding_position | navigationaid | windsock, ref, holding_position:type,
                navigationaid, light:colour

A Polygon with "role": "replace" clears the OSM aeroways whose representative point lies inside it, so the file
also wins once OSM maps the airport (no doubled runways). Files whose features are all outside the workspace are
ignored. Override features get osm_id "override:<file>:<index>".
"""
from __future__ import annotations

import json
import os
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import shape

from ..provider import region_path


def overrides_dir() -> Path | None:
    env = os.environ.get("FETCH_AEROWAY_OVERRIDES")
    return Path(env) if env else region_path("overrides", "aeroways")


def load(to_work, area) -> list[tuple[str, dict, object]]:
    """(file stem, properties, geometry in the work CRS) of every override feature that touches `area`."""
    d = overrides_dir()
    out = []
    for f in sorted(d.glob("*.geojson")) if d.exists() else []:
        fc = json.loads(f.read_text(encoding="utf-8"))
        feats = []
        for ft in fc.get("features", []):
            g = shapely.transform(shape(ft["geometry"]), lambda xy: np.column_stack(to_work(xy[:, 0], xy[:, 1])))
            feats.append((f.stem, dict(ft.get("properties") or {}), g))
        if any(g.intersects(area) for _, _, g in feats):
            out.extend(feats)
    return out


def apply(feats, layers: dict, log) -> dict:
    """Clears replaced OSM features from the aeroway columns and appends the overrides.

    layers: {"lines": (geoms, cols), "areas": (geoms, cols), "points": (geoms, cols)}, geoms as WKB, cols the
    column lists the osm step writes; widths default like OSM's (AEROWAY_LINES)."""
    from .osm import AEROWAY_LINES
    if not feats:
        return {}
    replace = shapely.union_all([g for _, p, g in feats if p.get("role") == "replace"])
    removed = 0
    if not replace.is_empty:
        shapely.prepare(replace)
        for geoms, cols in layers.values():
            keep = [not replace.contains(shapely.from_wkb(w).representative_point()) for w in geoms]
            removed += keep.count(False)
            geoms[:] = [w for w, k in zip(geoms, keep) if k]
            for k in cols:
                cols[k][:] = [v for v, kk in zip(cols[k], keep) if kk]
    added = {"lines": 0, "areas": 0, "points": 0}
    for i, (stem, p, g) in enumerate(feats):
        if p.get("role") == "replace":
            continue
        aero = p.get("aeroway", "")
        oid = f"override:{stem}:{i}"
        if g.geom_type == "LineString":
            if aero not in AEROWAY_LINES:
                raise ValueError(f"{stem}.geojson feature {i}: line aeroway {aero!r} not one of {sorted(AEROWAY_LINES)}")
            geoms, cols = layers["lines"]
            w = p.get("width")
            row = {"osm_id": oid, "aeroway": aero, "ref": p.get("ref", ""), "name": p.get("name", ""),
                   "surface": p.get("surface", ""), "runway": p.get("runway", ""),
                   "width": float(w) if w else AEROWAY_LINES[aero]}
            key = "lines"
        elif g.geom_type in ("Polygon", "MultiPolygon"):
            geoms, cols = layers["areas"]
            row = {"osm_id": oid, "aeroway": aero, "ref": p.get("ref", ""), "name": p.get("name", ""),
                   "surface": p.get("surface", "")}
            key = "areas"
        elif g.geom_type == "Point":
            geoms, cols = layers["points"]
            tags = {k: v for k, v in p.items() if k != "role"}
            row = {"osm_id": oid, "aeroway": aero, "ref": p.get("ref", ""),
                   "kind": p.get("navigationaid") or p.get("holding_position:type") or "",
                   "colour": p.get("light:colour") or p.get("colour") or "",
                   "tags": json.dumps(tags, ensure_ascii=False, sort_keys=True)}
            key = "points"
        else:
            raise ValueError(f"{stem}.geojson feature {i}: unsupported geometry {g.geom_type}")
        geoms.append(shapely.to_wkb(g))
        for k in cols:
            cols[k].append(row.get(k, ""))
        added[key] += 1
    files = sorted({s for s, _, _ in feats})
    log(f"  aeroway overrides {', '.join(files)}: {removed} OSM aeroway features replaced, added {added}")
    return {"files": files, "replaced_osm": removed, "added": added}
