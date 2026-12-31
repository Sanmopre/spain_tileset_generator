import json
import math

import numpy as np
import pytest
import shapely
from fetch_core.build.osm import transport_kind
from fetch_core.build.stations import CLEAR, EDGE, electrify, make

NOTHING = shapely.Polygon()


def rail(points, osm_id, **tags):
    return shapely.LineString(points), {"osm_id": osm_id, "railway": "rail", "usage": "", "service": "", "gauge": 1668.0, "electrified": "contact_line", "bridge": "", "tunnel": "", "layer": float("nan"), **tags}


def area(g, kind="platform", name="", **tags):
    return g, {"osm_id": "w1", "kind": kind, "name": name, "tags": json.dumps(tags)}


def station(solid=(), roads=NOTHING, **more):
    """Two tracks with a platform on each side of them, and a yard of two sidings beside"""
    rails = [rail([(-600, 0), (600, 0)], "w10"), rail([(-600, 4.5), (600, 4.5)], "w11"),
             rail([(-300, 0), (-260, -20), (0, -20), (250, -20)], "w12", service="siding"), rail([(-250, -26), (250, -26)], "w13", service="yard")]
    rails[0] = rail([(-600, 0), (-300, 0), (600, 0)], "w10")
    platforms = [area(shapely.box(-80, 6.6, 80, 12)), area(shapely.box(-80, -7.5, 80, -2.2))]
    inside = shapely.box(-580, -200, 580, 200)
    return make(rails, platforms, [], [(shapely.Point(0, 14), {"osm_id": "n1", "kind": "station", "name": "Villa del Río", "tags": "{}"})], list(solid), roads, None, inside, **more)


def cars(plan):
    return [o for o in plan.objects if o["kind"].startswith("train_")]


def test_what_belongs_to_railways_and_motorways():
    assert transport_kind({"railway": "platform"}) == "platform"
    assert transport_kind({"public_transport": "platform", "train": "yes"}) == "platform"
    assert transport_kind({"public_transport": "platform", "bus": "yes"}) is None
    assert transport_kind({"railway": "station", "station": "subway"}) is None  # below the ground
    assert transport_kind({"railway": "platform", "layer": "-1"}) is None
    assert transport_kind({"public_transport": "station", "bus": "yes"}) is None
    assert transport_kind({"barrier": "wall", "wall": "noise_barrier"}) == "noise_barrier"
    assert transport_kind({"amenity": "fuel"}) == "fuel"
    assert transport_kind({"railway": "signal", "disused": "yes"}) is None or transport_kind({"railway": "signal", "abandoned": "yes"}) is None
    assert transport_kind({"highway": "residential"}) is None


def test_platforms_lie_beside_the_track():
    plan, _ = station()
    platforms = [g for g, m in plan.areas if m["kind"] == "platform"]
    assert len(platforms) == 2
    for g in platforms:
        d = min(g.distance(shapely.LineString([(-600, y), (600, y)])) for y in (0, 4.5))
        assert d == pytest.approx(EDGE["rail"], abs=0.05)
    assert all(m["name"] == "Villa del Río" for g, m in plan.areas if m["kind"] == "platform")
    for line, m in plan.lines:  # the platform is on the left of its edge
        (x0, y0), (x1, y1) = line.coords[0], line.coords[-1]
        l = math.hypot(x1 - x0, y1 - y0)
        q = shapely.Point((x0 + x1) / 2 - (y1 - y0) / l, (y0 + y1) / 2 + (x1 - x0) / l)
        assert any(g.contains(q) for g in platforms)


def test_what_stands_on_a_platform_stays_on_it():
    plan, _ = station()
    platforms = shapely.union_all([g for g, m in plan.areas if m["kind"] == "platform"])
    on = [o for o in plan.objects if o["base"] == "platform"]
    assert {"platform_bench", "name_sign", "platform_lamp"} <= {o["kind"] for o in on}
    assert all(platforms.contains(shapely.Point(o["x"], o["y"])) for o in on)
    assert all(o["text"] == "Villa del Río" for o in on if o["kind"] == "name_sign")
    for i, a in enumerate(plan.taken):
        assert not any(a.buffer(-0.02).intersects(b) for b in plan.taken[:i])


def test_trains_stand_on_sidings_only():
    plan, parked = station()
    assert cars(plan)
    lines = [shapely.LineString([(-600, y), (600, y)]) for y in (0, 4.5)]
    for o in cars(plan):
        p = shapely.Point(o["x"], o["y"])
        assert min(q.distance(p) for q in lines) > CLEAR
        for k in ("a", "b"):  # both bogies on a siding
            assert min(abs(o[k + "y"] + 20), abs(o[k + "y"] + 26)) < 0.05
    assert {"w10", "w11"}.isdisjoint(parked)


def test_trains_keep_clear_of_houses_and_crossings():
    house = shapely.box(-100, -30, 120, -17)
    plan, _ = station(solid=[(house, {"building": "industrial"})])
    assert not any(house.dwithin(shapely.Point(o["x"], o["y"]), 6) for o in cars(plan))


def test_the_same_map_gives_the_same_station():
    assert station()[0].objects == station()[0].objects


def test_wires_where_the_map_does_not_say():
    pair = [rail([(0, 0), (900, 0)], "w1", electrified=""), rail([(0, 4), (900, 4)], "w2", electrified="")]
    single = [rail([(0, 500), (900, 500)], "w3", electrified="")]
    assert electrify(pair + single, []) == {"w1": "contact_line", "w2": "contact_line"}
    assert electrify(single, [(single[0][0], {"electrified": "yes"})]) == {"w3": "contact_line"}
    assert electrify(pair, [(shapely.LineString([(0, 2), (900, 2)]), {"electrified": "no"})]) == {"w1": "no", "w2": "no"}
    said = [rail([(0, 800 + i), (900, 800 + i)], f"w{i}") for i in range(10, 20)]
    assert electrify(pair + said, []) == {}  # a map that says it elsewhere is believed


def test_no_railway_no_station():
    plan, parked = make([], [], [], [], [], NOTHING, None, shapely.box(0, 0, 9, 9))
    assert not plan.objects and not parked
    assert np.isfinite(EDGE["tram"])
