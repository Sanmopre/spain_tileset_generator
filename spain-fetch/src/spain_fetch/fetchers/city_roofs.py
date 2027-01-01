"""Roof pieces that a city has measured: an outline for every level of every roof, with its height above sea level. Madrid draws them in its 1:1000
map (layers 03_edificio_p and 07_cota_edificio_a, one zip per district, no questions asked). Written as raw/city_roofs/<city>.gpkg, layer "pieces"
(z: metres above sea level in the middle of the piece; CRS of the workspace), which the build step city_roofs of the core reads."""
from __future__ import annotations

from pathlib import Path

import numpy as np
import pyogrio.raw as R
import shapely

from fetch_core.build.osm import write_layer
from fetch_core.build.rasters import workspace_grid

from .. import config


def number(text) -> float:
    """"586.53" or "586,53"; NaN when it is none"""
    try:
        return float(str(text).strip().replace(",", "."))
    except ValueError:
        return float("nan")


def pieces_of(outlines, marks, heights) -> tuple[list, list[float]]:
    """every outline with the height that is written inside it; outlines without one are left out (the map has one in 99 of 100)"""
    outlines = [p for g in shapely.make_valid(outlines) for p in shapely.get_parts(g) if p.geom_type == "Polygon" and p.area > 0.5]
    heights = np.asarray(heights, float)
    if not outlines or not len(marks):
        return [], []
    tree = shapely.STRtree(outlines)
    i, j = tree.query(marks, predicate="within")
    best: dict[int, float] = {}
    for m, p in zip(i, j):
        if np.isfinite(heights[m]) and 0 < heights[m] < 4000:
            best[p] = max(best.get(p, -1.0), float(heights[m]))
    return [outlines[p] for p in sorted(best)], [best[p] for p in sorted(best)]


def read_district(path: Path, box) -> tuple[list, list[float]]:
    """the pieces of one district inside the box"""
    import zipfile
    names = zipfile.ZipFile(path).namelist()
    at = lambda name: f"/vsizip/{path.as_posix()}/{next(n for n in names if n.endswith(name))}"
    _, _, outlines, _ = R.read(at("03_edificio_p.shp"), bbox=box)
    meta, _, marks, data = R.read(at("07_cota_edificio_a.shp"), bbox=box)
    text = data[list(meta["fields"]).index("TEXTO")]
    return pieces_of(shapely.from_wkb(outlines), shapely.from_wkb(marks), [number(t) for t in text])


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("city_roofs") / "madrid.gpkg"
    box = tuple(float(v) for v in workspace_grid(ws, 5.0)[3])
    here = [(n, name) for n, (name, b) in config.MADRID_MAP_DISTRICTS.items() if b[0] < box[2] and b[2] > box[0] and b[1] < box[3] and b[3] > box[1]]
    if not here:
        return {"none here": 1}
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == list(box) and ws.is_done(dest):
        return {"cached": 1}
    geoms, z = [], []
    try:
        for n, name in here:
            part = dest.with_name(f"{n}.zip")
            try:
                await http.download(config.MADRID_MAP_URL.format(n=n), part)      # (7 to 190 MB; only the roofs that lie here are kept)
                g, h = read_district(part, box)
            finally:
                part.unlink(missing_ok=True)
            geoms += g
            z += h
            log(f"  city_roofs {name}: {len(g)} pieces")
    except Exception as ex:
        ws.record_failure(dest, "city_roofs", None, repr(ex))
        log(f"  city_roofs: FAILED {ex}")
        return {"failed": 1}
    dest.unlink(missing_ok=True)
    write_layer(dest, "pieces", [shapely.to_wkb(g) for g in geoms], {"z": np.array(z, float)}, "Polygon", ws.crs)
    ws.record_file(dest, source="city_roofs", url=config.MADRID_MAP_URL.format(n="<district>"), chunk=None, crs=ws.crs, vintage=str(config.MADRID_MAP_YEAR),
                   extra={"bbox": list(box), "features": len(geoms), "year": config.MADRID_MAP_YEAR, "credit": config.MADRID_MAP_ATTRIBUTION})
    ws.set_vintage("city_roofs", {"source": "Ayuntamiento de Madrid, map 1:1000", "year": config.MADRID_MAP_YEAR, "features": len(geoms)})
    return {"downloaded": 1}
