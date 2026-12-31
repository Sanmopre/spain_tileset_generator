import math
from types import SimpleNamespace

import numpy as np
import rasterio
import shapely
from fetch_core.build import refinery
from fetch_core.build.industry import Plan, berths, over_ships, rect
from fetch_core.build.ships import SLIM, Harbour, Seen, _search, fill, make, moor, reach, superstructure

BASIN = shapely.box(0, 0, 800, 600)
NOTHING = shapely.Polygon()


def hull(s, grow=0.0):
    return rect(s["x"], s["y"], s["heading"], s["length"] + grow, s["beam"] + grow)


def sound(ships, water, solid=NOTHING):
    for i, s in enumerate(ships):
        low, high = SLIM[s["design"]]
        assert low - 0.01 <= s["length"] / s["beam"] <= high + 0.01, s
        assert water.contains(hull(s)) and not solid.intersects(hull(s)), s
        for t in ships[:i]:
            assert not hull(s).intersects(hull(t)), (s, t)


def photo(ships, size=(600, 800)):
    """dark water with ripples and light hulls, 1 m per pixel, north up"""
    rng = np.random.default_rng(1)
    im = np.stack([np.full(size, v, np.float32) for v in (28, 45, 60)]) + rng.normal(0, 5, size)
    tr = rasterio.Affine(1, 0, 0, 0, -1, size[0])
    y, x = np.mgrid[0:size[0], 0:size[1]]
    x, y = x + 0.5, size[0] - y - 0.5
    for cx, cy, length, beam, heading, colour in ships:
        a = math.radians(heading)
        s, t = (x - cx) * math.sin(a) + (y - cy) * math.cos(a), (x - cx) * math.cos(a) - (y - cy) * math.sin(a)
        half = beam / 2 * np.clip((length / 2 - s) / (0.2 * length), 0, 1)        # pointed at the bow
        m = (abs(s) < length / 2) & (abs(t) < half)
        im[:, m] = np.array(colour, np.float32)[:, None] + rng.normal(0, 22, m.sum())
    return im, tr


def test_ships_are_found_in_a_photo():
    want = [(200, 300, 180, 29, 40, (150, 60, 50)), (560, 200, 90, 15, 250, (190, 190, 190))]
    im, tr = photo(want)
    seen = sorted(_search(im, tr, BASIN.buffer(-1), False), key=lambda s: s.x)
    assert len(seen) == 2
    for s, (x, y, length, beam, heading, _) in zip(seen, want):
        assert math.hypot(s.x - x, s.y - y) < 8 and abs(s.length - length) < 16 and abs(s.beam - beam) < 6
        assert abs((s.heading - heading + 180) % 360 - 180) < 5         # and the bow is at the right end
    assert _search(photo([])[0], tr, BASIN.buffer(-1), False) == []     # water alone has none


def test_ships_find_room():
    pier = shapely.box(380, 0, 400, 400)
    water = BASIN.difference(pier)
    seen = [Seen(368, 200, 190, 28, 0, np.array([90.0, 90, 90]), 30, 0.1), Seen(415, 200, 150, 25, 180, np.array([90.0, 90, 90]), 30, 0.1),
            Seen(420, 230, 60, 12, 0, np.array([90.0, 90, 90]), 30, 0.1), Seen(700, 100, 120, 20, 90, np.array([150.0, 60, 50]), 30, 0.1)]
    ships = make(seen, water, pier, BASIN, Harbour())
    sound(ships, water, pier)
    assert len(ships) == 3                                              # the third lies in the second
    first, second, third = sorted(ships, key=lambda s: s["x"])
    assert first["side"] == 1 and second["side"] == 1 and third["side"] == 0
    assert 0.3 <= first["gap"] < 6 and third["design"] == "tanker" and all(s["sea"] == 1 for s in ships)


def test_a_row_of_boats():
    row = Seen(300, 300, 100, 26, 90, np.array([170.0, 170, 170]), 50, 0.4, False, True)
    ships = make([row], BASIN, NOTHING, NOTHING, Harbour())
    sound(ships, BASIN)
    assert sum(s["design"] == "pontoon" for s in ships) == 1 and len(ships) > 30 and all(s["sea"] == 0 for s in ships)


def test_berths_without_a_photo():
    quay = shapely.LineString([(0, 0), (800, 0)])
    yard = shapely.box(0, -300, 800, 0)
    water = BASIN
    found = berths(quay.buffer(40), water, [quay], 40.0)
    pontoon = shapely.LineString([(600, 599), (600, 480)])
    ships = make(None, water.difference(pontoon.buffer(1.2)), pontoon.buffer(1.2), BASIN, Harbour(containers=yard), found, [(pontoon, 2.4)], [shapely.box(500, 450, 700, 600)])
    sound(ships, water)
    assert any(s["design"] == "container" for s in ships) and any(s["design"] == "yacht" for s in ships) and all(s["estimated"] for s in ships)
    assert make(None, water, NOTHING, BASIN, Harbour()) == []


def test_the_oil_jetty_has_tankers():
    works, jetty = shapely.box(0, -100, 300, 0), shapely.LineString([(100, -10), (100, 400), (300, 400)]).buffer(5)
    white = lambda x, y, heading: Seen(x, y, 240, 36, heading, np.array([190.0, 190, 190]), 30, 0.6)
    seen = [white(230, 430, 90), white(600, 300, 90)]
    ships = {round(s["x"], -2): s["design"] for s in make(seen, BASIN.difference(jetty), jetty, BASIN, Harbour(oil=works))}
    assert ships[200] in ("tanker", "gas") and ships[600] != "cruise"
    assert make(seen[:1], BASIN.difference(jetty), jetty, BASIN, Harbour())[0]["design"] == "cruise"


def test_cranes_spare_the_bridge():
    ship = {"design": "container", "x": 30.0, "y": 0.0, "length": 200.0, "beam": 30.0, "heading": 0.0}
    house = superstructure(ship)[0]
    plan = Plan()
    for y in (shapely.centroid(house).y, 60.0, 400.0):
        plan.add("crane", "ship_to_shore", 0.0, y, heading=90.0, length=30.0, pose=0.0)
    over_ships(plan, [ship])
    assert [o["pose"] for o in plan.objects] == [80.0, 0.0, 80.0] and plan.objects[1]["radius"] > 30


def shape_of(o):
    if o["design"] == "cooling_cells":
        return rect(o["x"], o["y"], o["heading"], o["length"], 10.5)
    if o["kind"] != "process":
        return shapely.Point(o["x"], o["y"]).buffer(5)
    return rect(o["x"], o["y"], o["heading"] + 90, 24 if o["design"] == "cat_cracker" else 12, 15).buffer(-0.05)


def test_units_of_a_refinery(tmp_path):
    ws = SimpleNamespace(norm=lambda n: tmp_path / n)                    # without a photo: on the freest ground
    works = shapely.box(0, 0, 900, 700)
    streets = [shapely.LineString([(0, y), (900, y)]) for y in (0, 230, 460, 700)] + [shapely.LineString([(450, 0), (450, 700)])]
    tank = shapely.Point(200, 100).buffer(40)
    taken = shapely.union_all([tank, *[s.buffer(5) for s in streets]])
    plan = Plan()
    refinery.place(plan, ws, [(works, "w1", True)], taken, streets)
    kinds = {o["design"] for o in plan.objects}
    assert {"column", "furnace", "exchangers", "cooling_cells", "flare", "chimney"} <= kinds and sum(o["design"] == "cat_cracker" for o in plan.objects) == 1
    shapes = [shape_of(o) for o in plan.objects] + [shapely.LineString(p).buffer(m["width"] / 2 - 0.05, cap_style="flat") for p, m in plan.lines]
    tree = shapely.STRtree(shapes)
    a, b = tree.query(shapes, predicate="intersects")
    assert all(i == j for i, j in zip(a, b))                             # nothing in anything else, nor on a street or a tank
    for s in shapes:
        assert works.contains(s) and not taken.intersects(s)
    flare = next(o for o in plan.objects if o["design"] == "flare")
    assert min(math.hypot(flare["x"] - o["x"], flare["y"] - o["y"]) for o in plan.objects if o["kind"] == "process") > 40


def test_moor_drops_what_has_no_room():
    assert moor([{"design": "bulk", "x": 5.0, "y": 5.0, "length": 200.0, "beam": 30.0, "heading": 0.0}], shapely.box(0, 0, 50, 50), NOTHING) == []


def test_fill_leaves_piers_alone():
    pier = shapely.LineString([(100, 0), (100, 300)])
    out = fill([], [(pier, 10.0)], [], BASIN.difference(pier.buffer(5)), Harbour(oil=shapely.box(0, -100, 300, 0)))
    assert out and all(abs(s["x"] - 100) > 5 + s["beam"] / 2 for s in out)


def test_boats_along_a_mapped_jetty(tmp_path):
    import rasterio
    from types import SimpleNamespace
    from fetch_core.build.ships import busy
    im = np.full((3, 400, 800), 60, np.uint8)                                  # 0.25 m
    for k in range(12):
        im[:, 206:236, 100 + 13 * k:108 + 13 * k] = 230                          # boats south of the first jetty
    im[:, 206:236, 500:700] = 170                                              # sand south of the second
    with rasterio.open(tmp_path / "ortho.tif", "w", driver="GTiff", width=800, height=400, count=3, dtype="uint8", transform=rasterio.Affine(0.25, 0, 0, 0, -0.25, 100)) as d:
        d.write(im)
    ws = SimpleNamespace(norm=lambda name: tmp_path / name)
    jetties = [(shapely.LineString([(25, 50), (64, 50)]), 2.0), (shapely.LineString([(125, 50), (174, 50)]), 2.0)]
    assert busy(ws, jetties) == jetties[:1]


def test_no_ships_on_a_reservoir():
    # sunlight on the waves, rocks on the shore: they look like ships and boats
    seen = [Seen(300, 300, 108, 18, 0, np.array([190.0, 190, 190]), 60, 0.5), Seen(500, 300, 28, 9, 45, np.array([170.0, 160, 150]), 30, 0.2),
            Seen(100, 500, 60, 20, 0, np.array([190.0, 190, 190]), 60, 0.5, False, True)] + [Seen(600 + 8 * k, 100, 9, 3, 0, np.array([200.0, 200, 200]), 30, 0.5, True) for k in range(6)]
    closed = reach(BASIN, NOTHING)
    assert closed.is_empty and len(make(seen, BASIN, NOTHING, NOTHING, Harbour())) > 6
    assert make(seen, BASIN, NOTHING, NOTHING, Harbour(), open_water=closed) == []
    marina = shapely.box(590, 80, 660, 120)                                                   # small boats stay in a marina
    boats = make(seen, BASIN, NOTHING, NOTHING, Harbour(boats=marina), open_water=closed)
    assert len(boats) == 6 and all(s["length"] < 25 for s in boats)
    quay = berths(shapely.LineString([(0, 0), (800, 0)]).buffer(40), BASIN, [shapely.LineString([(0, 0), (800, 0)])], 40.0)
    assert make(None, BASIN, NOTHING, NOTHING, Harbour(), quay) != [] and all(s["length"] < 25 for s in make(None, BASIN, NOTHING, NOTHING, Harbour(), quay, open_water=closed))


def test_where_ships_can_come_to():
    sea, dock, pond = shapely.box(0, 0, 500, 500), shapely.box(600, 100, 900, 400), shapely.box(1000, 100, 1300, 400)
    wide, ditch = shapely.box(500, 200, 600, 240), shapely.box(900, 200, 1000, 206)
    water = shapely.union_all([sea, wide, dock, ditch, pond])
    there = lambda w, x, y: w.intersects(shapely.Point(x, y))
    open_water = reach(water, sea)
    assert water.covers(open_water) and there(open_water, 750, 250) and there(open_water, 602, 102) and not there(open_water, 1150, 250)
    port = [shapely.box(1000, 60, 1300, 100)]                                                  # a river port, and the same at a reservoir
    assert there(reach(water, sea, port), 1150, 250) and not there(reach(water, sea, port, lambda p: 850.0), 1150, 250)
