"""Sea polygons from the OSM coastline: norm/sea.gpkg (layer "sea", in the workspace CRS).

OSM draws the sea only as `natural=coastline` ways, with the land on their left and the water on their right.
The coastline is cut to the workspace's chunk extent and noded with the extent's border; every face of that
arrangement is then sea or land, decided by which side of the coastline it lies on (each coastline segment on the
face's border votes). Faces that touch no coastline cannot occur unless the extent has no coastline at all, and
then there is no sea.

The dem, ortho and landcover steps read this file (sea floor under the water surface, the orthophoto's "no coverage" white
repainted, land-cover class water) and the tiler's water layer draws the sea with the water material.
"""
from __future__ import annotations

import json

import numpy as np
import pyogrio.raw as R
import shapely
from pyproj import Transformer

from .. import config
from ..grid import chunks_extent

LAYER = "sea"


def sea_path(ws):
    return ws.norm("sea.gpkg")


def load_sea(ws):
    """Sea polygons (shapely, workspace CRS) or an empty list."""
    p = sea_path(ws)
    if not p.exists():
        return []
    _, _, geoms, _ = R.read(p, layer=LAYER)
    return list(shapely.from_wkb(geoms))


def sea_polygons(lines_xy, box) -> list:
    """Sea faces of `box` (shapely Polygon) cut by coastline polylines (lists of (x, y), land on the left)."""
    lines = [shapely.LineString(c) for c in lines_xy if len(c) >= 2]
    if not lines:
        return []
    noded = shapely.union_all(lines + [box.boundary])  # nodes the coastline with itself and with the border
    faces = [f for f in shapely.get_parts(shapely.polygonize(shapely.get_parts(noded))) if box.covers(f.representative_point())]
    segs, dirs = [], []
    for c in lines_xy:
        for a, b in zip(c[:-1], c[1:]):
            if a != b:
                segs.append(shapely.LineString([a, b]))
                dirs.append((b[0] - a[0], b[1] - a[1]))
    tree = shapely.STRtree(segs)
    sea = []
    for f in faces:
        border = f.boundary
        vote = 0
        for i in tree.query(f, predicate="intersects"):
            mid = segs[i].interpolate(0.5, normalized=True)
            if border.distance(mid) > 0.01:  # the segment crosses or touches the face but is not its border
                continue
            dx, dy = dirs[i]
            ln = (dx * dx + dy * dy) ** 0.5
            right = shapely.Point(mid.x + 0.05 * dy / ln, mid.y - 0.05 * dx / ln)  # water side
            vote += 1 if f.contains(right) else -1
        if vote > 0:
            sea.append(f)
    return sea


def run(ws, log) -> dict:
    src = ws.p("raw", "coastline", "coastline.json")
    out = sea_path(ws)
    if out.exists():
        out.unlink()
    if not src.exists():
        log("  no coastline download (raw/coastline/coastline.json): no sea")
        return {"sea_km2": 0.0, "outputs": []}
    doc = json.loads(src.read_text(encoding="utf-8"))
    to_w = Transformer.from_crs("EPSG:4326", ws.crs, always_xy=True)
    lines = []
    for w in doc["ways"]:
        xs, ys = to_w.transform([p[0] for p in w["coords"]], [p[1] for p in w["coords"]])
        lines.append(list(zip(xs, ys)))
    x0, y0, x1, y1 = chunks_extent(ws.chunks)
    box = shapely.box(x0, y0, x1, y1)
    # Every open end of the coastline must lie outside the box, or the coast cannot split it into land and sea
    # faces and the whole box would be voted sea.
    merged_coast = shapely.line_merge(shapely.union_all([shapely.LineString(c) for c in lines if len(c) >= 2]))
    inner = box.buffer(-1.0)
    dangling = [e for g in shapely.get_parts(merged_coast) if not g.is_closed
                for e in (g.coords[0], g.coords[-1]) if inner.contains(shapely.Point(e))]
    if dangling:
        raise RuntimeError(f"coastline ends inside the workspace at {len(dangling)} point(s), e.g. "
                           f"({dangling[0][0]:.0f}, {dangling[0][1]:.0f}): the coastline download does not cover "
                           "the chunk extent; re-run fetch (coastline)")
    sea = sea_polygons(lines, box)
    if not sea:
        log(f"  {len(lines)} coastline ways, no sea inside the workspace")
        return {"sea_km2": 0.0, "coastline_ways": len(lines), "outputs": []}
    merged = shapely.union_all(sea)
    parts = [p for p in shapely.get_parts(merged) if p.area > 1.0]
    area = float(sum(p.area for p in parts))
    R.write(out, geometry=np.array(shapely.to_wkb(parts), dtype=object),
            field_data=[np.array([p.area for p in parts], dtype=float)], fields=["area_m2"], layer=LAYER,
            driver="GPKG", geometry_type="MultiPolygon", crs=ws.crs, promote_to_multi=True)
    log(f"  {len(lines)} coastline ways -> {len(parts)} sea polygons, {area / 1e6:.1f} km2 "
        f"({area / box.area:.0%} of the workspace)")
    return {"sea_km2": round(area / 1e6, 3), "coastline_ways": len(lines), "polygons": len(parts),
            "osm_base": doc.get("osm_base"), "outputs": [ws.rel(out)]}
