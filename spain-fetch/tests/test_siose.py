"""SIOSE AR from the map service, when the WFS is down."""
import asyncio
import json

import shapely
from shapely.geometry import box, mapping

from spain_fetch.build import crops
from spain_fetch.fetchers import siose


def feature(name, code, geom):
    return {"id": f"siose_ar2017.{name}", "geometry": mapping(geom), "properties": {"id_polygon": name, "codiige": code, "fecha_observacion": "2015-06-01T00:00:00Z"}}


def test_parse_info_leaves_other_layers_out():
    data = json.dumps({"features": [feature("a", 234, box(0, 0, 10, 10)), {"id": "corine.1", "geometry": mapping(box(0, 0, 1, 1)), "properties": {"code": 1}}]})
    rows = siose.parse_info(data.encode())
    assert [(r["local_id"], r["codiige"], r["obs_date"]) for r in rows] == [("a", "234", "2015-06-01")]


class MapService:
    """Answers with the polygons within 100 m of the middle of the box, as the real one does."""

    def __init__(self, polygons):
        self.polygons, self.requests = polygons, 0

    async def get_bytes(self, url, params):
        self.requests += 1
        x0, y0, x1, y1 = map(float, params["BBOX"].split(","))
        p = shapely.Point((x0 + x1) / 2, (y0 + y1) / 2)
        return json.dumps({"features": [feature(n, 210, g) for n, g in self.polygons.items() if g.distance(p) < 100]}).encode()


def test_by_points_finds_every_polygon_with_few_requests():
    polygons = {f"{i}_{j}": box(i * 50, j * 50, i * 50 + 50, j * 50 + 50) for i in range(20) for j in range(20) if (i, j) != (7, 7)}
    http = MapService(polygons)
    found = asyncio.run(siose.by_points(http, (0, 0, 1000, 1000)))
    assert {f["local_id"] for f in found} == set(polygons)
    assert http.requests < 150          # (and it does not ask for ever where nothing is mapped)


def test_crop_codes():
    assert crops.CODES["234"] == "olive" and crops.CODES["233"] == "vineyard" and crops.CODES["210"] == "arable"
