import numpy as np
from rasterio.transform import Affine
from shapely.geometry import LineString, Point, box

from fetch_core.build.grounds import Clear, courts, levels, make
from fetch_core.build.osm import ground_kind

NONE = Clear([])
CLAY = lambda g: (0.55, 0.28, 0.18)


def plan(features, solids=(), **more):
    return make(features, Clear(list(solids)), NONE, CLAY, **more)


def test_only_grounds_in_use_and_in_the_open_count():
    assert ground_kind({"leisure": "pitch", "sport": "tennis"}) == "pitch"
    assert ground_kind({"leisure": "pitch", "sport": "bullfighting"}) == "bullring"
    assert ground_kind({"leisure": "pitch", "location": "roof"}) is None
    assert ground_kind({"leisure": "pitch", "building": "yes"}) is None
    assert ground_kind({"landuse": "construction"}) == "site"
    assert ground_kind({"landuse": "residential"}) is None


def test_a_field_with_three_tennis_courts_is_split_into_them():
    rows = courts("tennis", (0, 0), 36.0, 3 * 17.5, 0.0)     # 36 m north to south, three courts side by side
    assert len(rows) == 3
    assert {r["heading"] for r in rows} == {0.0} and {round(r["length"], 1) for r in rows} == {23.8}
    assert sorted(round(r["x"], 1) for r in rows) == [-17.5, 0.0, 17.5]


def test_a_football_pitch_is_drawn_once_with_its_things_beside_it():
    ground = box(0, 0, 66, 104)
    p = plan([(ground, "w1", "pitch", {"leisure": "pitch", "sport": "soccer"}), (box(0.5, 0, 66, 104), "r1", "pitch", {"leisure": "pitch", "sport": "soccer"})])
    kinds = [o["kind"] for o in p.objects]
    assert kinds.count("court") == 1 and "light_mast" in kinds
    court = next(o for o in p.objects if o["kind"] == "court")
    assert court["length"] > court["width"] and abs(court["heading"] % 180) < 1
    line = box(court["x"] - court["width"] / 2, court["y"] - court["length"] / 2, court["x"] + court["width"] / 2, court["y"] + court["length"] / 2)
    assert ground.buffer(0.01).contains(line)
    for o in p.objects:                                      # nothing stands on the pitch
        assert o["kind"] == "court" or not line.contains(Point(o["x"], o["y"]))
    assert p.objects == plan([(ground, "w1", "pitch", {"leisure": "pitch", "sport": "soccer"}), (box(0.5, 0, 66, 104), "r1", "pitch", {"leisure": "pitch", "sport": "soccer"})]).objects


def test_no_court_inside_a_building():
    ground = box(0, 0, 40, 20)
    assert not plan([(ground, "w1", "pitch", {"leisure": "pitch", "sport": "tennis"})], solids=[box(-5, -5, 45, 25)]).objects


def test_a_building_site_keeps_its_things_on_its_own_ground_and_off_the_houses():
    ground, house = box(0, 0, 90, 70), box(60, 40, 85, 65)
    p = plan([(ground, "w9", "site", {"landuse": "construction"})], solids=[house], roads=[LineString([(-20, -6), (110, -6)])])
    assert any(o["kind"] == "crane" for o in p.objects)
    for o in p.objects:
        assert ground.buffer(0.5).contains(Point(o["x"], o["y"])) and not house.contains(Point(o["x"], o["y"])), o["kind"]


def test_courts_side_by_side_share_one_level():
    y, x = np.mgrid[0:60, 0:90]
    dem = 100 + 0.02 * x.astype(float)
    a, b, far = {"flat": 1}, {"flat": 1}, {"flat": 1}
    rows = levels([(box(10, -50, 30, -10), a), (box(31, -50, 50, -10), b), (box(70, -50, 85, -10), far), (box(0, 0, 1, 1), {})],
                  dem, Affine(1, 0, 0, 0, -1, 0))
    assert a["level"] == b["level"] and 100.3 < a["level"] < 100.9
    assert far["level"] > a["level"] + 0.5 and len(rows) == 2
