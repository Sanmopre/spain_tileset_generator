import math

import numpy as np
import shapely
from fetch_core.build.industry import make, rect, tank_design, under
from fetch_core.build.osm import industry_kind

NOTHING = shapely.Polygon()


def plan(features=(), yards=(), ports=(), water=NOTHING, quays=(), solid=(), roads=NOTHING, rails=()):
    for g in (water, roads):
        shapely.prepare(g)
    return make(list(features), list(yards), list(ports), lambda x, y: True, water, list(quays), list(solid), roads, rails=rails)


def ground(o):
    """What an object covers on the ground."""
    if o["design"] == "ship_to_shore":  # its legs; the boom is high above
        h = math.radians(o["heading"])
        n = o["length"] / 2
        return rect(o["x"] - n * math.sin(h), o["y"] - n * math.cos(h), o["heading"], o["length"], o["width"])
    if o["design"] == "yard_gantry":  # stands over its stack: checked on its own
        return rect(o["x"], o["y"], o["heading"], o["width"], o["length"])
    if o["kind"] == "container_block":
        return rect(o["x"], o["y"], o["heading"], o["length"], o["width"])
    return shapely.Point(o["x"], o["y"]).buffer(max(o.get("radius") or 0, 0.5))


def apart(objects):
    shapes = [ground(o).buffer(-0.05) for o in objects]
    for i, a in enumerate(shapes):
        for j in range(i):
            assert not a.intersects(shapes[j]), (objects[i], objects[j])


def test_what_belongs_to_industry():
    assert industry_kind({"man_made": "storage_tank"}) == "storage_tank"
    assert industry_kind({"building": "silo"}) == "silo"
    assert industry_kind({"man_made": "crane", "crane:type": "portal_crane"}) == "crane"
    assert industry_kind({"man_made": "storage_tank", "location": "underground"}) is None
    assert industry_kind({"man_made": "silo", "demolished": "yes"}) is None
    assert industry_kind({"man_made": "pipeline"}) is None  # most run under the ground
    assert industry_kind({"man_made": "pipeline", "location": "overground"}) == "pipeline"
    assert industry_kind({"man_made": "tower", "tower:type": "lighting"}) == "light_mast"
    assert industry_kind({"building": "yes"}) is None


def test_tank_designs():
    assert tank_design("storage_tank", {"content": "wastewater"}, 20, False)[0] == "open"
    assert tank_design("storage_tank", {"content": "water"}, 12, False)[0] == "concrete"
    for d in (3, 12, 30, 80):
        for tags in ({}, {"content": "fuel"}, {"content": "oil", "height": "15 m"}, {"content": "gas"}):
            design, height = tank_design("storage_tank", tags, d, True)
            assert design and 1.5 < height < 80, (tags, d)
    assert tank_design("storage_tank", {"content": "oil", "height": "15 m"}, 30, True)[1] == 15


def test_a_tank_farm():
    features = [(shapely.Point(40 * i, 45 * j).buffer(13 if (i + j) % 2 else 9), f"w{i}{j}", "storage_tank", {"content": "fuel"}) for i in range(4) for j in range(3)]
    features.append((shapely.Point(3, 2).buffer(8), "w_twice", "storage_tank", {}))  # the same tank, mapped twice
    p = plan(features)
    tanks = [o for o in p.objects if o["kind"] == "storage_tank"]
    assert len(tanks) == 12
    apart(tanks)
    dykes = [shapely.LineString(line) for line, m in p.lines if m["kind"] == "dyke"]
    assert dykes
    for d in dykes:
        assert d.is_closed
        for t in tanks:  # around the tanks, never through one
            assert d.distance(shapely.Point(t["x"], t["y"])) > t["radius"] + 0.5
    drops = [m["drop"] for _, m in p.areas]
    assert any("buildings" in d for d in drops)
    # the same input gives the same place
    again = plan(features)
    assert [(o["x"], o["design"], o["height"]) for o in again.objects] == [(o["x"], o["design"], o["height"]) for o in p.objects]


def test_a_row_of_silos_gets_its_conveyor():
    p = plan([(shapely.Point(16.5 * i, 0).buffer(7.5), f"w{i}", "silo", {}) for i in range(5)])
    silos = [o for o in p.objects if o["kind"] == "silo"]
    assert len(silos) == 5 and len({o["design"] for o in silos}) == 1
    apart(p.objects)
    over = [shapely.LineString(line) for line, m in p.lines if m["kind"] in ("gallery", "silo_house")]
    assert over and max(over[0].distance(shapely.Point(o["x"], o["y"])) for o in silos) < 1


def test_a_container_terminal():
    yard = shapely.box(0, 0, 700, 300)
    water = shapely.box(-500, 300, 1200, 1500)
    street = shapely.LineString([(0, 120), (700, 120)]).buffer(5)
    office = shapely.box(20, 20, 80, 60)
    p = plan(yards=[(yard, "w1", {"industrial": "container_terminal"})], water=water, solid=[office], roads=street)
    cranes = [o for o in p.objects if o["design"] == "ship_to_shore"]
    stacks = [o for o in p.objects if o["kind"] == "container_block"]
    assert len(cranes) >= 5 and len(stacks) >= 5
    for c in cranes:
        assert abs((c["heading"] + 180) % 360 - 180) < 3  # the boom points to the water
        assert 280 < c["y"] < 300.5
    apart(cranes + stacks)
    blocked = shapely.union_all([street, office, water.buffer(-0.5)])
    for s in stacks:
        assert not ground(s).intersects(blocked) and yard.buffer(0.5).contains(ground(s))
    for g in (o for o in p.objects if o["design"] == "yard_gantry"):  # it straddles a stack
        assert any(ground(s).contains(shapely.Point(g["x"], g["y"]).buffer(1)) or ground(s).intersects(ground(g)) for s in stacks)
        assert not ground(g).intersects(office)
    assert all(o["estimated"] for o in cranes + stacks)


def test_no_quay_no_cranes():
    p = plan(yards=[(shapely.box(0, 0, 400, 300), "w1", {"industrial": "container_terminal"})])
    assert not [o for o in p.objects if o["design"] == "ship_to_shore"]


def test_mapped_cranes_keep_their_place():
    p = plan([(shapely.Point(100, 280), "n1", "crane", {"crane:type": "portal_crane"}), (shapely.Point(300, 100), "n2", "crane", {"crane:type": "tower_crane"})],
             water=shapely.box(-500, 300, 1200, 900))
    by = {o["osm_id"]: o for o in p.objects}
    assert by["n1"]["design"] == "portal" and (by["n1"]["x"], by["n1"]["y"]) == (100, 280) and not by["n1"].get("estimated")
    assert np.isfinite(by["n1"]["heading"])


def test_a_building_drawn_around_its_silos_goes():
    cells = [shapely.Point(8 * i, 8 * j).buffer(4) for i in range(5) for j in range(2)]
    battery, office = shapely.box(-4, -4, 36, 12), shapely.box(30, 10, 80, 40)
    assert under([battery, office], cells) == [battery]
