import numpy as np
import shapely
from shapely.geometry import LineString, Point, box

from fetch_core.build import plots
from fetch_core.build.plots import Near, around_pools, clean_pools, plot_borders, pool_items, use_of

HOUSE = {"type": "house", "floors": 2.0, "dwellings": 1.0, "year": 1990.0}
NONE = Near([])


def street():
    """a street 6 m wide to the south, two houses with a garden side by side, an empty plot east of them"""
    parcels = [(box(0, 0, 20, 30), "A"), (box(20, 0, 40, 30), "B"), (box(40, 0, 60, 30), "C")]
    houses = [(box(5, 10, 15, 20), HOUSE), (box(25, 10, 40, 20), HOUSE)]     # B's stands on its eastern border
    return parcels, houses, Near([box(-20, -6.5, 80, 0.5)])


def borders(pools=(), drives=NONE, mapped=NONE, wet=NONE, lanes=NONE):
    parcels, houses, streets = street()
    return plot_borders(parcels, houses, list(pools), streets, drives, mapped, wet, lanes)


def test_closed_plots_share_a_border_and_stay_off_street_and_houses():
    rows, uses = borders()
    assert uses == {"house": 2}
    lines = [r for r in rows if r["piece"] != "hedge"]
    strip = box(19.9, 1, 20.1, 29.8)
    between = [r for r in lines if r["geom"].intersects(strip) and r["side"] == "party"]
    assert 28 < sum(r["geom"].intersection(strip).length for r in between) < 29 and {r["ref"] for r in between} == {"A"}      # once
    parcels, houses, streets = street()
    for r in rows:
        assert not r["geom"].intersects(streets.g[0].buffer(-0.01))
        assert all(r["geom"].distance(h) > 0.15 for h, _ in houses), r
    assert not any(r["ref"] == "C" for r in rows)


def test_gates_are_in_the_front_and_lines_have_their_plot_on_the_left():
    rows, _ = borders()
    parcels = {ref: p for p, ref in street()[0]}
    for ref in "AB":
        g = [r for r in rows if r["ref"] == ref and r["barrier"] == "gate"]
        assert sorted(r["piece"] for r in g) == ["car_gate", "door"] and all(r["side"] == "front" and abs(r["geom"].centroid.y - 0.5) < 0.01 for r in g)
        assert abs(next(r for r in g if r["piece"] == "car_gate")["geom"].length - plots.CAR_GATE) < 0.01
    for r in rows:
        (x0, y0), (x1, y1) = r["geom"].coords[0], r["geom"].coords[1]
        d = np.hypot(x1 - x0, y1 - y0)
        assert parcels[r["ref"]].contains(Point((x0 + x1) / 2 - (y1 - y0) / d * 0.05, (y0 + y1) / 2 + (x1 - x0) / d * 0.05))


def test_a_gate_stands_where_the_drive_comes_in_and_mapped_walls_replace_estimated_ones():
    rows, _ = borders(drives=Near([box(8.8, -5, 11.2, 9)]), mapped=Near([LineString([(0, 30), (40, 30)]).buffer(1.5)]))
    gate = next(r for r in rows if r["ref"] == "A" and r["piece"] == "car_gate")
    assert abs(gate["geom"].centroid.x - 10) < 0.1
    assert not any(r["geom"].centroid.y > 29 for r in rows if r["piece"] != "hedge")


def test_hedges_stand_inside_and_clear_of_everything():
    pool = {"geom": box(3, 23, 9, 27)}
    rows, _ = borders([pool], wet=Near([pool["geom"].buffer(1.5)]))
    parcels, houses, _ = street()
    for r in (r for r in rows if r["piece"] == "hedge"):
        body = r["geom"].buffer(0.3, cap_style="flat")
        assert dict((ref, p) for p, ref in parcels)[r["ref"]].buffer(0.01).covers(body)
        assert all(not body.intersects(h) for h, _ in houses) and not body.intersects(pool["geom"].buffer(1.4))


def test_which_plots_are_closed():
    b = lambda kind, area, floors=2, dwellings=1, year=1990: [{"type": kind, "area": area, "floors": floors, "dwellings": dwellings, "year": year}]  # noqa: E731
    assert use_of(box(0, 0, 20, 25), b("house", 120), False) == "house"
    assert use_of(box(0, 0, 10, 20), b("house", 90), False) == "terrace"
    assert use_of(box(0, 0, 10, 20), b("house", 190), False) is None                 # built all over: a town house
    assert use_of(box(0, 0, 50, 50), [], False) is None and use_of(box(0, 0, 50, 50), [], True) == "house"
    assert use_of(box(0, 0, 50, 50), b("apartments", 600, 6, 40, 1965), False) is None     # an estate on open lawns
    assert use_of(box(0, 0, 50, 50), b("apartments", 600, 6, 40, 1965), True) == "flats"
    assert use_of(box(0, 0, 50, 50), b("apartments", 600, 6, 40, 2004), False) == "flats"
    assert use_of(box(0, 0, 50, 50), b("industrial", 1500, 1, 0), False) == "industry"
    assert use_of(box(0, 0, 50, 50), b("church", 900, 1, 0), False) is None


def test_pools_cadastre_first_and_off_the_buildings():
    house = Near([box(0, 0, 10, 10)])
    cadastre = [(box(12, 0, 20, 4), {"id": "cat:1", "ref": "A"}), (box(2, 2, 8, 6), {"id": "cat:2", "ref": "A"}), (box(9, 5, 16, 9), {"id": "cat:3", "ref": "A"})]
    osm = [(box(12.5, 0.2, 20.4, 4.1), {"id": "w1"}), (box(40, 0, 48, 4), {"id": "w2"}), (box(60, 0, 61, 1), {"id": "w3"})]
    got = {q["id"]: q for q in clean_pools(cadastre, osm, house)}
    assert set(got) == {"cat:1", "cat:3", "w2"}        # cat:2 is indoors, w1 the same pool again, w3 a tub
    assert got["cat:3"]["geom"].distance(house.g[0]) > 0.5


def test_terraces_stay_in_the_plot_and_the_furniture_on_the_terrace():
    house = Near([box(0, 0, 10, 10)])
    pools = clean_pools([(box(12, 2, 22, 6), {"id": "p", "ref": "A"})], [], house)
    ground = around_pools(pools, house, Near([box(0, 0, 30, 7)]), NONE)
    parts = {k: shapely.union_all([g for g, part, _ in ground if part == k]) for k in ("coping", "terrace", "hole")}
    basin = pools[0]["geom"]
    assert parts["hole"].contains(basin) and basin.union(parts["coping"]).contains(parts["hole"])
    assert parts["terrace"].intersection(parts["coping"]).area < 1e-6 and parts["terrace"].intersection(basin).area < 1e-6
    assert box(0, 0, 30, 6.61).covers(parts["terrace"]) and not parts["terrace"].intersects(house.g[0])
    items = pool_items(pools, ground, house)
    assert [i["kind"] for i in items].count("ladder") == 1 and any(i["kind"] == "lounger" for i in items)
    assert all(parts["terrace"].contains(i["geom"]) for i in items if i["kind"] != "ladder")


def test_neighbouring_pools_share_one_terrace():
    pools = clean_pools([(box(0, 0, 10, 5), {"id": "a", "ref": ""}), (box(12, 0, 16, 5), {"id": "b", "ref": ""}), (box(60, 0, 70, 5), {"id": "c", "ref": ""})], [], NONE)
    around_pools(pools, NONE, NONE, NONE)
    k = {q["id"]: q["ground"] for q in pools}
    assert k["a"] == k["b"] != k["c"]


def test_service_roads_get_a_gate_where_they_end_and_stay_open_where_they_pass():
    rows, _ = borders(lanes=Near([box(12, -5, 17, 9)]))                             # ends in A: one gate as wide as the road
    gate = next(r for r in rows if r["ref"] == "A" and r["piece"] == "car_gate")
    assert abs(gate["geom"].length - 5) < 0.01 and abs(gate["geom"].centroid.x - 14.5) < 0.01
    through = box(1, -5, 4.5, 40)                                                   # in at the front, out at the back
    rows, _ = borders(lanes=Near([through]))
    assert not any(r["geom"].intersects(through.buffer(-0.01)) for r in rows)
    assert any(r["ref"] == "A" and r["piece"] == "car_gate" for r in rows)
