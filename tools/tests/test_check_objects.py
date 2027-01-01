"""The report of false objects (tools/check_objects.py), on a tile of the query layer that is written here.   pytest tools/tests/test_check_objects.py"""
import json
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
import pyproj
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
co = pytest.importorskip("check_objects")

LON, LAT = -3.7116, 40.4067
SURFACES = [{"material": "terrain", "class": 0}, {"material": "water", "class": 1}, {"material": "brick", "class": 2}, {"material": "steel", "class": 3}, {"material": "asphalt", "class": 0}]


def box(x0, y0, z0, x1, y1, z1):
    """the 12 triangles of a block"""
    p = np.array([(x, y, z) for z in (z0, z1) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))], float)
    quads = [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    return p[[i for a, b, c, d in quads for i in (a, b, c, a, c, d)]].reshape(-1, 3, 3)


def write_tile(path, things, plants=()):
    """things: (triangles, surface, name or "")"""
    names = sorted({n for *_, n in things if n})
    tri = np.concatenate([t for t, _, _ in things])
    v = tri.reshape(-1, 3)
    lo, span = v.min(0), np.maximum(v.max(0) - v.min(0), 1e-3)
    d = struct.pack("<10I", 1, len(v), len(tri), 0, len(plants), 0, len(names), 0, 4, 0)

    def put(a):
        nonlocal d
        d += b"\0" * (-len(d) % 8) + a.tobytes()
    put(np.array([LON, LAT, 600.0]))
    put(np.concatenate([lo, span / 65535]).astype("<f4"))
    put(np.round((v - lo) / (span / 65535)).astype("<u2"))
    put(np.arange(len(v), dtype="<u4"))
    put(np.concatenate([np.full(len(t), s, "u1") for t, s, _ in things]))
    put(np.concatenate([np.full(len(t), names.index(n) if n else co.NO_NAME, "<u2") for t, _, n in things]))
    put(np.empty(0, "u1"))
    put(np.array([(x, y, z, 2, h, 2, 0.3, 0) for x, y, z, h in plants], dtype="<f4,<f4,<f4,<f4,<f4,<f4,<f4,<u4"))
    put(np.empty(0, "u1"))
    put(np.empty(0, "u1"))
    put(np.frombuffer(b"".join(n.encode() + b"\0" for n in names), "u1"))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"IRQ1" + struct.pack("<I", len(d)) + zlib.compress(d))


class Flat:
    def at(self, x, y):
        return np.full(np.shape(x), 600.0)


class Measured:
    """`houses` (x0, y0, x1, y1, height) in metres around the middle were there when the survey flew"""
    files = {"buildings": [1]}

    def __init__(self, middle, houses):
        self.middle, self.houses = middle, houses

    def touches(self, box):
        return True

    def read(self, what, box, cell):
        out = np.zeros((round((box[3] - box[1]) / cell), round((box[2] - box[0]) / cell)))
        x = box[0] + (np.arange(out.shape[1]) + .5) * cell - self.middle[0]
        y = box[3] - (np.arange(out.shape[0]) + .5) * cell - self.middle[1]
        for a, b, c, d, h in self.houses:
            out[np.ix_((y > b) & (y < d), (x > a) & (x < c))] = h
        return out


def check(tmp_path, tiles, houses=()):
    crs = pyproj.CRS(25830)
    c = co.Check.__new__(co.Check)
    c.out = tmp_path
    c.index = {"level": 15, "surfaces": SURFACES, "tiles": [[i, 0] for i in range(len(tiles))]}
    for i, t in enumerate(tiles):
        write_tile(tmp_path / "query" / "15" / str(i) / "0.bin", *t)
    (tmp_path / "aoi.geojson").write_text(json.dumps({"features": [{"geometry": {"type": "Polygon", "coordinates": [[[LON - .01, LAT - .01], [LON + .01, LAT - .01], [LON + .01, LAT + .01], [LON - .01, LAT + .01], [LON - .01, LAT - .01]]]}}]}))
    c.ws = type("W", (), {"crs": crs, "p": lambda self, *a: tmp_path.joinpath(*a)})()
    c.cls = np.array([s["class"] for s in SURFACES] + [255])
    c.paved = np.array([False, False, False, False, True, False])
    c.ground, c.cloud, c.lidar = Flat(), None, None
    c.grids = Measured(pyproj.Transformer.from_crs(4326, crs, always_xy=True).transform(LON, LAT), houses)
    c.db, c.layers, c.known = None, set(), {"w1": {"name": "Casa", "building": "house"}}
    c.back = pyproj.Transformer.from_crs(crs, 4326, always_xy=True)
    c.found, c.parts, c.covered, c.seen = [], [], [], {"buildings": 0, "objects": 0, "trees": 0, "buildings_measured": 0}
    return c.run(1)


HOUSE = (box(0, 0, 0, 20, 20, 10), 2, "w1")


def test_a_house_on_the_ground_is_right(tmp_path):
    doc = check(tmp_path, [([HOUSE],)], [(0, 0, 20, 20, 10)])
    assert doc["counts"] == {} and doc["looked_at"]["buildings"] == doc["looked_at"]["buildings_measured"] == 1
    assert "Nothing found" in co.readable(doc, "x")


def test_what_nothing_holds_floats(tmp_path):
    chain = [(box(40, 0, 0, 41, 1, 5), 3, ""), (box(40.9, 0, 4, 50, 1, 5), 3, "")]           # an arm on a pole
    road = [(box(60, 0, 0, 62, 2, 6), 4, ""), (box(60, 2.1, 6, 62, 2.4, 7), 3, "")]          # a railing on a bridge
    doc = check(tmp_path, [([HOUSE, *chain, *road, (box(80, 0, 3, 82, 2, 5), 3, ""), (box(90, 0, 3, 90.2, .2, 3.2), 3, "")],)], [(0, 0, 20, 20, 10)])
    assert doc["counts"] == {"floats": 1} and "begins 3.0 m over the ground" in doc["features"][0]["properties"]["text"]


def test_overlaps_trees_and_water(tmp_path):
    flat = (box(95, -5, 0.5, 125, 25, 0.6), 1, "")
    doc = check(tmp_path, [([HOUSE, (box(10, 0, 0, 30, 20, 8), 2, "w2"), (box(100, 0, 0, 120, 20, 9), 2, "w3"), flat], [(15, 5, 0, 8), (60, 60, 0, 8)])])
    found = {f["properties"]["kind"]: f["properties"] for f in doc["features"]}
    assert doc["counts"]["overlaps"] == 1 and found["overlaps"]["area_m2"] == pytest.approx(200, abs=25)
    assert found["in_water"]["ref"] == "w3" and doc["counts"]["in_water"] == 1
    assert doc["counts"]["tree_in_building"] == 1


def test_against_the_measured_heights(tmp_path):
    houses = [(0, 0, 20, 20, 25), (100, 0, 120, 20, 4), (40, 40, 60, 60, 12)]
    doc = check(tmp_path, [([HOUSE, (box(100, 0, 0, 120, 20, 15), 2, "w2"), (box(0, 100, 0, 20, 120, 9), 2, "w3")],)], houses)
    found = {f["properties"]["kind"]: f["properties"] for f in doc["features"]}
    assert set(found) == {"too_low", "too_high", "not_measured", "missing"}
    assert found["too_low"]["name"] == "Casa" and found["too_low"]["measured_m"] == 25 and found["too_high"]["ref"] == "w2" and found["not_measured"]["ref"] == "w3"
    lon, lat = next(f["geometry"]["coordinates"] for f in doc["features"] if f["properties"]["kind"] == "missing")
    assert abs((lat - LAT) * 111320 - 50) < 9 and found["missing"]["measured_m"] == 12


def test_a_building_of_the_next_tile_is_not_missing(tmp_path):
    here, there = [(box(0, 60, 0, 90, 70, 9), 2, "w5")], [(box(40, 40, 0, 60, 60, 12), 2, "w4")]
    houses = [(0, 60, 90, 70, 9), (40, 40, 60, 60, 12), (100, 30, 112, 60, 9)]
    wide = (box(-20, 20, 0, 120, 90, 0.01), 0, "")
    doc = check(tmp_path, [([*here, wide],), ([*there, wide],)], houses)
    assert doc["counts"] == {"missing": 1}          # the one that is in no tile, and once though both reach over it
