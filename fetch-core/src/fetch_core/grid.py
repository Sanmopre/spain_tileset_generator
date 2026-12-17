"""AOI handling and the fixed chunk grid in the workspace CRS (projected, metres)."""
from __future__ import annotations

import math
from dataclasses import dataclass

from pyproj import Transformer
import numpy as np
import shapely
from shapely.geometry import box, mapping, shape
from shapely.ops import unary_union

from . import config


@dataclass(frozen=True, order=True)
class Chunk:
    x0: int  # lower-left easting, multiple of the chunk size
    y0: int  # lower-left northing

    @property
    def id(self) -> str:
        return f"E{self.x0}_N{self.y0}"

    def bounds(self, size: float = config.CHUNK_SIZE_M) -> tuple[float, float, float, float]:
        return (self.x0, self.y0, self.x0 + size, self.y0 + size)

    @staticmethod
    def parse(cid: str) -> "Chunk":
        e, n = cid.split("_")
        return Chunk(int(e[1:]), int(n[1:]))


def _to_work(crs: str):
    return Transformer.from_crs(config.GEO_CRS, crs, always_xy=True)


def _to_geo(crs: str):
    return Transformer.from_crs(crs, config.GEO_CRS, always_xy=True)


def transform(t: Transformer, geom):
    """Reproject a shapely geometry with a pyproj Transformer (always_xy)."""
    return shapely.transform(geom, lambda xy: np.column_stack(t.transform(xy[:, 0], xy[:, 1])))


def read_aoi(geojson: dict):
    """Union of all polygons in a GeoJSON (FeatureCollection, Feature or geometry), WGS84."""
    t = geojson.get("type")
    if t == "FeatureCollection":
        geoms = [shape(f["geometry"]) for f in geojson["features"]]
    elif t == "Feature":
        geoms = [shape(geojson["geometry"])]
    else:
        geoms = [shape(geojson)]
    g = unary_union(geoms)
    if g.is_empty or g.geom_type not in ("Polygon", "MultiPolygon"):
        raise ValueError("AOI must contain at least one polygon")
    return g


def buffer_aoi(aoi_wgs84, buffer_m: float, crs: str):
    """Returns (aoi_work, buffered_work, buffered_wgs84); work = the workspace CRS `crs`."""
    aoi_w = transform(_to_work(crs), aoi_wgs84)
    buf_w = aoi_w.buffer(buffer_m, join_style=2) if buffer_m > 0 else aoi_w
    return aoi_w, buf_w, transform(_to_geo(crs), buf_w)


def chunks_for(geom_work, size: float = config.CHUNK_SIZE_M) -> list[Chunk]:
    minx, miny, maxx, maxy = geom_work.bounds
    x0 = int(math.floor(minx / size) * size)
    y0 = int(math.floor(miny / size) * size)
    out = []
    x = x0
    while x < maxx:
        y = y0
        while y < maxy:
            c = Chunk(int(x), int(y))
            if box(*c.bounds(size)).intersects(geom_work):
                out.append(c)
            y += size
        x += size
    return sorted(out)


def chunks_extent(chunks: list[Chunk], size: float = config.CHUNK_SIZE_M):
    return (
        min(c.x0 for c in chunks),
        min(c.y0 for c in chunks),
        max(c.x0 for c in chunks) + size,
        max(c.y0 for c in chunks) + size,
    )


def to_geo(geom_work, crs: str):
    return transform(_to_geo(crs), geom_work)


def geojson_fc(features: list[tuple[dict, object]]) -> dict:
    return {
        "type": "FeatureCollection",
        "features": [{"type": "Feature", "properties": p, "geometry": mapping(g)} for p, g in features],
    }
