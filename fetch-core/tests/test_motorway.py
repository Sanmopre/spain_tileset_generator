import json

import numpy as np
import shapely
from fetch_core.build.motorway import Way, asphalt_width, make, panel, places, shield
from fetch_core.build.overture import signposts

NOTHING = shapely.Polygon()


def way(points, a, b, highway="motorway", width=10.5, lanes=2, **tags):
    return Way(shapely.LineString(points), highway, width, lanes, True, a, b, 120.0, False, [a + b], tags)


def world(booths=(), stations=(), houses=(), kms=(), barriers=(), ways=None):
    ways = ways or [way([(-1500, 0), (0, 0)], "a", "b", ref="A-6"), way([(0, 0), (1500, 0)], "b", "c", ref="A-6", destination="A Coruña"),
                    way([(0, 0), (60, -4), (200, -30), (420, -120)], "b", "d", "motorway_link", 6.0, 1, destination="Collado Villalba;Navacerrada", **{"destination:ref": "M-601"}),
                    way([(1500, 22), (0, 22), (-1500, 22)], "e", "f", ref="A-6")]
    solid = shapely.STRtree([g for g, _ in houses]) if houses else shapely.STRtree([shapely.Point(1e6, 1e6).buffer(1)])
    junctions = [(shapely.Point(0, 0), "39")]
    plan, marks = make(ways, junctions, [], list(booths), list(stations), list(barriers), list(kms), list(houses), solid, NOTHING, [], None)
    return ways, plan, marks


def signs(plan):
    return [(o, json.dumps(o["signs"], ensure_ascii=False)) for o in plan.objects if o.get("signs")]


def test_colours_of_road_numbers():
    assert shield("A-6", "blue") == "A-6"
    assert shield("N-603", "blue") == "{red:N-603}"
    assert shield("M-601", "blue") == "{orange:M-601}"
    assert places({"destination": "Segovia;Ávila;AP-61", "destination:ref": "AP-61"}, "blue") == ["AP-61", "Segovia", "Ávila"]


def test_a_panel_is_as_wide_as_its_text():
    a, b = panel(["Ávila"], "blue", .3), panel(["Collado Villalba"], "blue", .3)
    assert b["w"] > a["w"] and a["h"] == b["h"] and panel(["a", "b"], "blue", .3)["h"] > a["h"]


def test_an_exit_is_announced_and_marked():
    ways, plan, marks = world()
    kinds = {o["kind"] for o in plan.objects}
    assert {"sign", "crash_cushion", "delineator"} <= kinds and kinds & {"gantry", "cantilever"}
    text = " ".join(t for _, t in signs(plan))
    for word in ("Collado Villalba", "Navacerrada", "{orange:M-601}", "<exit> 39", "500 m"):
        assert word in text
    assert marks and all(m.within(shapely.box(0, -60, 300, 0)) for m in marks)


def test_nothing_stands_on_a_carriageway():
    kms = [(shapely.Point(k * 400.0, 3), {"network": "road", "line": "x", "km": 39 + k}) for k in range(-3, 4)]
    ways, plan, _ = world(kms=kms, barriers=[shapely.LineString([(-900, -14), (-300, -14)])])
    paved = shapely.union_all([w.line.buffer(w.width / 2, cap_style="flat") for w in ways])
    for o in plan.objects:
        if o["kind"] == "gantry":  # its legs
            h = np.radians(o["heading"])
            right = np.array([-np.cos(h), np.sin(h)]) * o["long"] / 2
            spots = [np.array([o["x"], o["y"]]) + s * right for s in (-1, 1)]
        else:
            spots = [(o["x"], o["y"])]
        assert not any(paved.contains(shapely.Point(p)) for p in spots), o
    assert not any(paved.intersects(g) for g, _ in plan.lines)
    assert {m["kind"] for _, m in plan.lines} == {"guard_rail", "noise_barrier"}
    posts = [o for o in plan.objects if o["kind"] == "km_post"]
    assert posts and all(o["signs"][0]["lines"][0] == "A-6" for o in posts)


def test_a_toll_plaza():
    lanes = [way([(-200, 5.5 * k), (200, 5.5 * k)], f"a{k}", f"b{k}", "motorway_link", 3.0, 1) for k in range(5)]
    _, plan, _ = world(booths=[shapely.Point(0, 5.5 * k + 2.7) for k in range(-1, 5)], ways=lanes)
    count = lambda k: sum(o["kind"] == k for o in plan.objects)
    assert count("toll_island") == 6 and count("lane_light") == 5
    roof = next(g for g, m in plan.areas if m["kind"] == "toll_canopy")
    assert all(roof.contains(shapely.Point(o["x"], o["y"])) for o in plan.objects if o["kind"] in ("toll_island", "toll_column"))
    for o in plan.objects:
        if o["kind"] == "toll_island":  # between the lanes
            assert min(abs(o["y"] - 5.5 * k) for k in range(5)) > 1.5 + 0.95 * o["wide"] - 0.01


def test_a_petrol_station():
    lot, roof = shapely.box(100, -70, 150, -30), shapely.box(110, -58, 132, -48)
    _, plan, _ = world(stations=[(lot, "Plenergy")], houses=[(roof, "roof")], ways=[way([(-300, 0), (300, 0)], "a", "b", "primary", 7.0)])
    pumps = [o for o in plan.objects if o["kind"] == "fuel_pump"]
    assert pumps and all(roof.contains(shapely.Point(o["x"], o["y"])) for o in pumps)
    canopy = next((g, m) for g, m in plan.areas if m["kind"] == "fuel_canopy")
    assert canopy[1]["name"] == "Plenergy" and "buildings" in canopy[1]["drop"]
    totem = next(o for o in plan.objects if o["kind"] == "fuel_totem")
    assert totem["signs"][0]["lines"] == ["Plenergy"]


def test_width_of_the_asphalt():
    off = np.arange(-15, 15.01, 0.5)
    v = np.full((20, len(off), 3), (92.0, 118.0, 60.0))
    v[:, np.abs(off) <= 7] = 105.0
    assert abs(asphalt_width(v, off) - 14.5) < 1.1
    assert asphalt_width(np.full((20, len(off), 3), (92.0, 150.0, 60.0)), off) is None  # no road there


def test_signposts_of_overture():
    rows = [{"id": "x", "destinations": [{"to_segment_id": "y", "labels": [{"type": "street", "value": "Segovia"}, {"type": "route_ref", "value": "AP-61"}, {"type": "street", "value": "Segovia"}]}]}, {"id": "y"}]
    assert signposts(rows) == {"y": {"destination": "Segovia", "destination:ref": "AP-61"}}


def test_pumps_stand_beside_the_lane_under_the_roof():
    lot, roof = shapely.box(100, -70, 150, -30), shapely.box(105, -58, 135, -46)
    lane = way([(90, -53), (160, -53)], "x", "y", "service", 3.5, 1)
    _, plan, _ = world(stations=[(lot, "Repsol")], houses=[(roof, "roof")], ways=[way([(-300, 0), (300, 0)], "a", "b", "primary", 7.0), lane])
    pumps = [o for o in plan.objects if o["kind"] == "fuel_pump"]
    assert pumps and all(abs(o["y"] + 53) > 1.75 + 0.6 for o in pumps)


def test_no_guard_rail_inside_a_wall():
    _, plan, _ = world()
    rails = [g for g, m in plan.lines if m["kind"] == "guard_rail"]
    m = rails[0].interpolate(rails[0].length / 2)
    wall = shapely.LineString([(m.x - 60, m.y), (m.x + 60, m.y)]).buffer(.4)
    _, plan, _ = world(houses=[(wall, "wall")])
    after = [g for g, m in plan.lines if m["kind"] == "guard_rail"]
    assert after and any(g.intersects(wall) for g in rails) and not any(g.dwithin(wall, .25) for g in after)
