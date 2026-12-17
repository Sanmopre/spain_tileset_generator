"""Land-cover overrides: areas whose land cover is known better than the land-cover sources say, drawn by hand.

GeoJSON files (WGS84) in overrides/landcover/ of the fetcher's region folder (FETCH_LANDCOVER_OVERRIDES names
another folder). Each Polygon / MultiPolygon feature carries the class it paints, by name or id from classes.yaml:

    {"type": "Feature", "properties": {"class": "sand", "note": "cleared runway strip"}, "geometry": {...}}

They paint last, over every other source, so they also decide what the tiler scatters there: a class without
trees (sand, grass, bare_rock, ...) clears the generated trees, forest adds them. OSM natural=tree points are not
touched. Features outside the workspace are ignored.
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
    env = os.environ.get("FETCH_LANDCOVER_OVERRIDES")
    return Path(env) if env else region_path("overrides", "landcover")


def class_id(value, names: dict[str, int], valid: set[int], where: str) -> int:
    if isinstance(value, str) and value in names:
        return names[value]
    if isinstance(value, (int, float)) and int(value) in valid:
        return int(value)
    if isinstance(value, str) and value.isdigit() and int(value) in valid:
        return int(value)
    raise ValueError(f"{where}: class {value!r} is not a land-cover class ({', '.join(sorted(names))})")


def load(to_work, area, classes: list[dict]) -> tuple[list, list[int], list[str]]:
    """(geometries in the work CRS, class ids, file stems used) of the override polygons touching `area`."""
    names = {c["name"]: int(c["id"]) for c in classes}
    valid = set(names.values())
    d = overrides_dir()
    geoms, ids, files = [], [], []
    for f in sorted(d.glob("*.geojson")) if d.exists() else []:
        fc = json.loads(f.read_text(encoding="utf-8"))
        used = False
        for i, ft in enumerate(fc.get("features", [])):
            g = shape(ft["geometry"])
            if g.geom_type not in ("Polygon", "MultiPolygon"):
                raise ValueError(f"{f.name} feature {i}: {g.geom_type}, land-cover overrides are polygons")
            c = class_id((ft.get("properties") or {}).get("class"), names, valid, f"{f.name} feature {i}")
            g = shapely.transform(g, lambda xy: np.column_stack(to_work(xy[:, 0], xy[:, 1])))
            if not g.intersects(area):
                continue
            geoms.append(g)
            ids.append(c)
            used = True
        if used:
            files.append(f.stem)
    return geoms, ids, files
