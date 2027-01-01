"""The plane that touches the Earth in the middle of a workspace, metres to the east and the north: the grid of the pictures that lie beside
a tileset (sea/, flood/). A client places them with the middle and the side lengths alone."""
from __future__ import annotations

import math
from typing import NamedTuple

from pyproj import Transformer
from rasterio.crs import CRS
from rasterio.transform import Affine, from_origin

from ..grid import chunks_extent


class Plane(NamedTuple):
    crs: CRS
    transform: Affine
    width: int
    height: int
    middle: list[float]     # lon, lat
    size_m: list[float]     # east-west, north-south


def plane_grid(ws, cell_m: float, margin_m: float = 0.0, most: int = 4096) -> Plane:
    """Covers the workspace and `margin_m` around it with cells of `cell_m`, or larger ones when that were more than `most` along a side."""
    x0, y0, x1, y1 = chunks_extent(ws.chunks)
    lon, lat = Transformer.from_crs(ws.crs, "EPSG:4326", always_xy=True).transform((x0 + x1) / 2, (y0 + y1) / 2)
    crs = CRS.from_proj4(f"+proj=aeqd +lat_0={lat:.8f} +lon_0={lon:.8f} +datum=WGS84 +units=m +no_defs")
    xs, ys = Transformer.from_crs(ws.crs, crs, always_xy=True).transform([x0, x1, x0, x1], [y0, y0, y1, y1])
    half_w, half_h = max(map(abs, xs)) + margin_m, max(map(abs, ys)) + margin_m
    cell = max(cell_m, 2 * max(half_w, half_h) / most)
    w, h = math.ceil(2 * half_w / cell), math.ceil(2 * half_h / cell)
    return Plane(crs, from_origin(-w * cell / 2, h * cell / 2, cell, cell), w, h, [round(lon, 8), round(lat, 8)], [w * cell, h * cell])
