import math

import numpy as np
import shapely
from shapely.geometry import LineString, Point, box

from fetch_core.build import places as P
from fetch_core.build.osm import rural_kind
from fetch_core.build.plots import Near

NONE = Near([])


def feet(things):
    return [P.footprint(t["geom"].x, t["geom"].y, t["heading"], t["length"], t["width"]) for t in things]


def overlaps(things, least=0.3):
    f = feet(things)
    a, b = shapely.STRtree(f).query(f, predicate="intersects")
    return [(things[i]["model"], things[j]["model"]) for i, j in zip(a, b) if i < j and f[i].intersection(f[j]).area > least]


def test_kinds_of_the_map():
    assert rural_kind({"landuse": "cemetery"}) == rural_kind({"amenity": "grave_yard"}) == "cemetery"
    assert rural_kind({"aerialway": "chair_lift"}) == "lift" and rural_kind({"aerialway": "zip_line"}) is None
    assert rural_kind({"aerialway": "pylon"}) == "lift_pylon"
    assert rural_kind({"landuse": "landfill", "disused": "yes"}) is None


def test_a_cemetery_has_a_wall_a_gate_and_rows_that_do_not_overlap():
    ground, path, chapel = box(0, 0, 90, 70), box(43, -20, 47, 40), box(38, 42, 52, 60)
    niches = box(4, 4, 9.5, 50)                                     # a long narrow building: two rows back to back
    put = P.Places(Near([chapel.buffer(.5), path.buffer(.4)]))
    done = P.cemetery(ground, "w1", Near([chapel, niches]), Near([path]), NONE, put)
    rows = [t for t in put.things if t["model"].startswith("niche")]
    assert done["niches"] == len(rows) >= 2 * 13 and all(niches.buffer(.1).contains(t["geom"]) for t in rows)
    assert {round(t["heading"]) for t in rows} >= {0, 180}
    assert [a["kind"] for a in put.areas] == ["niches", "cemetery"] and put.areas[0]["drop"] == "buildings"
    gate, = (t for t in put.things if t["model"] == "cemetery_gate")
    assert gate["geom"].distance(Point(45, 0)) < 1 and abs(gate["heading"] - 270) < 1
    wall = shapely.union_all([l["geom"] for l in put.lines])
    assert 280 < wall.length < 320 and wall.distance(path) > 0.1
    tombs = [t for t in put.things if t["model"].startswith("tomb")]
    assert len(tombs) > 100 and not overlaps(put.things)
    assert not any(f.intersects(chapel) or f.intersects(path) for f in feet(tombs))
    assert len(put.trees) > 10 and all(t["species"].startswith("Cupressus") for t in put.trees)
    again = P.Places(Near([chapel.buffer(.5), path.buffer(.4)]))
    P.cemetery(ground, "w1", Near([chapel, niches]), Near([path]), NONE, again)
    assert [(t["model"], t["heading"]) for t in again.things] == [(t["model"], t["heading"]) for t in put.things]


def test_a_wall_of_the_map_along_a_cemetery_is_enough():
    mapped = [shapely.LineString([(-1, 0), (-1, 70)]), shapely.LineString([(90, 30), (130, 30)])]      # along the west; the other only meets the east side
    put = P.Places(NONE)
    P.cemetery(box(0, 0, 90, 70), "w1", NONE, Near([box(43, -20, 47, 40)]), Near(mapped), put)
    wall = shapely.union_all([l["geom"] for l in put.lines])
    assert wall.intersection(box(-3, 8, 3, 62)).is_empty
    assert wall.intersection(box(87, 5, 93, 65)).length > 55


def test_a_town_beach_is_full_and_a_lonely_one_nearly_empty():
    sand, sea = box(0, 0, 900, 60), box(-500, -900, 1400, 0)
    town = Near([box(x, 90, x + 12, 110) for x in range(0, 900, 15)])
    put = P.Places(town)
    done = P.beach(sand, "b", Near([sea]), town, put, lambda q: np.clip(q[:, 1], 0, None) * .2)
    assert done["parasols"] > 60 and done["umbrellas"] > 20 and done["bars"] >= 2
    assert not overlaps(put.things) and all(sand.covers(f) for f in feet(put.things))
    assert min(t["geom"].y for t in put.things) > 5                 # (dry from 3.5 m on)
    bar = next(t for t in put.things if t["model"] == "chiringuito")
    assert abs(bar["heading"] - 270) < 3                            # it looks at the sea
    lonely = P.Places(NONE)
    done = P.beach(sand, "b", Near([sea]), NONE, lonely)
    assert done["parasols"] == done["bars"] == 0 and done["umbrellas"] < 25
    assert P.beach(sand, "b", NONE, town, P.Places(NONE))["parasols"] == 0


def test_nothing_on_a_beach_stands_where_the_tide_comes():
    sand, sea = box(0, 0, 900, 100), box(-500, -900, 1400, 0)
    town = Near([box(x, 130, x + 12, 150) for x in range(0, 900, 15)])
    slope = lambda q: np.clip(q[:, 1], 0, None) * .1
    gijon, alicante = P.dry_above(-5.65, 43.54), P.dry_above(-0.48, 38.34)
    assert gijon > 2.3 > 1 > alicante                               # (spring tides rise to 2.3 m at Gijon)
    put = P.Places(town)
    assert P.beach(sand, "b", Near([sea]), town, put, slope, gijon)["parasols"] > 20
    loose = [t for t in put.things if t["model"] != "boardwalk"]
    assert min(t["geom"].y for t in loose) * .1 >= gijon


def test_salt_ponds_take_their_colour_from_the_photo():
    ponds = [(box(0, 0, 50, 40), "a"), (box(53, 0, 103, 40), "b")]
    put = P.Places(NONE)
    assert P.salt_pans(ponds, NONE, put, lambda g: (200, 180, 175) if g.centroid.x < 50 else (140, 70, 60)) == 2
    assert [(a["kind"], a["drop"]) for a in put.areas] == [("salt_pan", "water"), ("brine", "water")]
    sluice, = (t for t in put.things if t["model"] == "salt_sluice")
    assert 50 < sluice["geom"].x < 53


def test_a_landfill_has_one_open_face_with_its_machines():
    put = P.Places(NONE)
    assert P.landfill(box(0, 0, 400, 300), "d", put, lambda x, y, r: 0.0) == 1
    kinds = [t["model"] for t in put.things]
    assert kinds.count("waste_tip") == 1 and kinds.count("landfill_compactor") == 1 and kinds.count("landfill_gas_well") > 15
    seen = P.Places(NONE)                                     # the photo shows the waste in one corner
    P.landfill(box(0, 0, 400, 300), "d", seen, lambda x, y, r: 0.0, litter=lambda x, y: 10.0 if x > 300 and y > 200 else -10.0)
    tip = next(t["geom"] for t in seen.things if t["model"] == "waste_tip")
    assert tip.x > 300 and tip.y > 200
    assert P.landfill(box(0, 0, 40, 30), "small", P.Places(NONE), lambda x, y, r: 0.0) == 0


def test_round_towers_on_a_ridge_are_windmills():
    ridge = lambda q: 30 * np.exp(-(q[:, 1] / 60) ** 2)
    row = [(Point(x, 0).buffer(3.2), "yes", "", f"m{x}") for x in range(0, 400, 90)]
    kiosk = [(Point(200, 900).buffer(3.2), "yes", "", "kiosk"), (box(100, 20, 106, 26), "yes", "", "hut")]
    assert {ref for _, ref, _ in P.windmills([], row + kiosk, ridge)} == {r[3] for r in row}
    assert P.windmills([(Point(200, 900), "n1")], kiosk, ridge)[0][1:] == ("kiosk", "osm")
    assert P.windmills([(Point(0, 500), "n2")], [], ridge)[0][1:] == ("n2", "osm")


def lift_row(tags, **more):
    return {"osm_id": "w9", "kind": "lift", "tags": '{"aerialway": "%s", "aerialway:occupancy": "4"}' % tags, **more}


def test_a_lift_clears_the_ground_between_its_stations():
    hill = lambda q: 20 * np.sin(np.asarray(q)[:, 0] / 90) + np.asarray(q)[:, 0] * .2
    put, line = P.Places(NONE), LineString([(0, 0), (900, 0)])
    assert P.lift(line, lift_row("chair_lift"), NONE, [], NONE, hill, put)
    row, = put.lines
    heights, xy = [float(v) for v in row["heights"].split(",")], shapely.get_coordinates(row["geom"])
    what = row["supports"].split(",")
    assert len(heights) == len(xy) == len(what) >= 9 and what[0] == what[-1] == "station" and heights[0] == 4.6 and row["seats"] == 4
    z = hill(xy) + heights
    for i in range(1, len(xy) - 2):
        t = np.linspace(.1, .9, 9)
        x = xy[i, 0] + t * (xy[i + 1, 0] - xy[i, 0])
        rope = z[i] + t * (z[i + 1] - z[i]) - 4 * row["sag"] * (xy[i + 1, 0] - xy[i, 0]) * t * (1 - t)
        assert (rope - hill(np.column_stack([x, 0 * x]))).min() > 5
    assert [t["model"] for t in put.things] == ["lift_station"] * 2 and [round(t["heading"]) for t in put.things] == [0, 180]


def test_a_cable_car_hangs_on_the_towers_of_the_landmarks():
    put, line = P.Places(NONE), LineString([(0, 0), (600, 0), (1200, 0)])
    towers = [(Point(0, 0).buffer(10), 69.0), (Point(600, 0).buffer(10), 71.0)]
    P.lift(line, lift_row("cable_car"), Near([Point(600, 1)]), towers, NONE, lambda q: np.zeros(len(q)), put)
    assert put.lines[0]["supports"] == "tower,tower,station" and put.lines[0]["heights"].startswith("69.00,71.00,")
    assert [t["model"] for t in put.things] == ["gondola_station"]
