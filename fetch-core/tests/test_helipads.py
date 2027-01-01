"""Helicopter landing places: which lie on roofs, how high their decks are, what stays free around those on the ground."""
import json
from pathlib import Path

import numpy as np
import pytest
import shapely

from fetch_core.build import helipads as h
from fetch_core.build.osm import write_layer
from fetch_core.build.roadnet import _rows

CRS = "EPSG:25830"


class Ws:
    crs = CRS

    def __init__(self, root): self.db_path = root / "t.gpkg"


@pytest.fixture
def ws(tmp_path, monkeypatch):
    monkeypatch.setattr(h, "platforms", lambda ws: [])
    w = Ws(tmp_path)
    tower = shapely.box(0, 0, 40, 30)
    write_layer(w.db_path, "osm_buildings", [shapely.to_wkb(tower), shapely.to_wkb(shapely.box(100, 0, 140, 40))],
                {"height": np.array([90.0, np.nan]), "levels": np.array([np.nan, 4.0]), "ground_min": np.array([650.0, 640.0])}, "MultiPolygon", CRS)
    pads = [("w1", shapely.Point(12, 15).buffer(9), {"name": "Torre"}), ("w2", shapely.box(200, 0, 220, 20), {"operator": "SUMMA 112", "surface": "asphalt"}),
            ("n3", shapely.Point(300, 300), {"emergency": "landing_site"}), ("n4", shapely.Point(210, 10), {}), ("w5", shapely.box(110, 10, 130, 30), {"location": "surface"}),
            ("w6", shapely.box(400, 0, 404, 4), {})]
    w.on_roofs = h.write_places(w.db_path, pads, [tower, shapely.box(100, 0, 140, 40)], [shapely.box(180, -20, 260, 60)], CRS)
    w.report = h.run(w, lambda s: None)
    w.pads = {r["osm_id"]: (g, r) for g, r in _rows(w.db_path, "helipads")}
    return w


def test_roofs_and_ground(ws):
    assert ws.on_roofs == {"w1"}                                              # w5 says that it lies on the ground
    assert {k: r["place"] for k, (_, r) in ws.pads.items()} == {"w1": "roof", "w2": "ground", "n3": "field", "w5": "ground"}    # n4 is w2 again, w6 too small
    roof = ws.pads["w1"][1]
    assert roof["roof"] == 740 and roof["deck"] == pytest.approx(740 + h.DECK)
    assert roof["inward"] == pytest.approx(90, abs=1)                         # the stairs go down where there is more roof
    assert np.isnan(ws.pads["w2"][1]["deck"])


def test_hospitals_are_lit(ws):
    assert ws.pads["w2"][1]["hospital"] == 1 and ws.pads["w2"][1]["lit"] == 1
    assert ws.pads["n3"][1]["hospital"] == 0 and ws.pads["n3"][1]["lit"] == 0
    assert ws.pads["w1"][1]["hospital"] == 0 and ws.pads["w1"][1]["lit"] == 1


def test_the_ground_around_stays_free(ws):
    areas = [(g, r["drop"].split(",")) for g, r in _rows(ws.db_path, "helipad_areas")]
    assert len(areas) == 3 and all("trees" in d and "buildings" not in d for _, d in areas)
    assert any(g.covers(shapely.box(197, -3, 223, 23).buffer(-1)) for g, _ in areas)
    assert not any(g.intersects(ws.pads["w1"][0]) for g, _ in areas)


def test_outlines():
    circle, half = h.tidy(shapely.Point(5, 5).buffer(10, quad_segs=4), 9, 0)
    assert half == pytest.approx(10, abs=0.3) and len(circle.exterior.coords) > 40
    square, half = h.tidy(shapely.affinity.rotate(shapely.box(0, 0, 20, 20), 30), 9, 0)
    assert half == pytest.approx(10) and len(square.exterior.coords) == 5
    assert abs(h.direction(shapely.affinity.rotate(shapely.box(0, 0, 20, 20), 30))) == pytest.approx(30, abs=0.1)


def test_platforms_of_the_region():
    doc = json.loads((Path(__file__).parents[2] / "regions/es/overrides/platforms/spain.json").read_text(encoding="utf-8"))
    assert all({"id", "name", "lon", "lat", "heading", "length", "width", "deck", "pad"} <= set(p) for p in doc["platforms"])


def test_the_map_has_the_helideck(ws, monkeypatch):
    p = {"id": "a", "name": "A", "heading": 90, "length": 52, "width": 30, "deck": 18, "pad": 11.0, "x": 300, "y": 540}
    monkeypatch.setattr(h, "platforms", lambda ws: [p])
    found = h.run(ws, print)
    assert found["platforms"] == 1 and "field" not in found["helipads"]       # n3 is its helideck
    (g, _), = _rows(ws.db_path, "sea_platforms")
    assert (g.x, g.y) == pytest.approx((300 - 22, 300))


def test_a_deck_over_the_joint_of_two_houses():
    houses = [shapely.box(0, 0, 20, 12), shapely.box(0, 12, 20, 30)]
    assert h.on_roof(shapely.box(2, 4, 18, 20), {}, houses, shapely.STRtree(houses))
    assert not h.on_roof(shapely.box(12, 4, 32, 24), {}, houses, shapely.STRtree(houses))
