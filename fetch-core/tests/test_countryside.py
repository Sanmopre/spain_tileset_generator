import math

import numpy as np
import shapely
from shapely.geometry import LineString, Point, box

from fetch_core.build import countryside as C
from fetch_core.build.plots import Near

NONE = Near([])


def feet(things):
    return [C.footprint(t["geom"].x, t["geom"].y, t["heading"], *C.SIZE[t["model"]]) for t in things if t["model"] in C.SIZE]


def test_a_farmyard_has_a_tractor_and_nothing_overlaps():
    yard, barn = box(0, 0, 80, 60), box(20, 40, 50, 55)
    ground, things = C.Ground(Near([barn.buffer(0.8)])), []
    C.furnish_yard(yard, [barn], "w1", ground, things, livestock=True)
    assert any(t["model"].startswith("tractor") for t in things) and len(things) >= 4
    f = feet(things)
    assert all(yard.covers(a) and not a.intersects(barn) for a in f)
    assert not any(a.intersects(b) for i, a in enumerate(f) for b in f[:i])
    again: list = []
    C.furnish_yard(yard, [barn], "w1", C.Ground(Near([barn.buffer(0.8)])), again, livestock=True)
    assert [(t["model"], t["heading"]) for t in again] == [(t["model"], t["heading"]) for t in things]


def test_a_boom_reaches_the_edge_of_a_round_field_and_misses_the_house():
    house = Point(150, 0).buffer(12)
    things: list = []
    assert C.booms([(Point(0, 0).buffer(300, 64), "a"), (box(1000, 0, 1500, 300), "square")], C.Ground(Near([house])), things) == 1
    spans = [t for t in things if t["model"] == "pivot_span"]
    assert len(spans) == 6 and len({t["heading"] for t in spans}) == 1
    a = math.radians(spans[0]["heading"])
    boom = LineString([(0, 0), (300 * math.cos(a), 300 * math.sin(a))])
    assert boom.distance(house) > 1


def test_machines_and_heaps_of_a_quarry_stand_on_its_flat_floor():
    pit, things = box(0, 0, 260, 220), []
    slope = lambda x, y, r: 0.5 if x < 100 else 0.0
    assert C.quarries([(pit, "q"), (box(0, 1000, 20, 1020), "small")], C.Ground(NONE), things, slope) == 1
    assert {"excavator", "wheel_loader", "dump_truck"} <= {t["model"] for t in things}
    assert sum(t["model"].startswith("heap") for t in things) >= 4
    assert all(t["geom"].x >= 100 or t["model"].startswith("heap") for t in things)


def test_enclosures_are_joined_and_lose_their_slivers():
    a, b, sliver = box(0, 0, 100, 100), box(100.5, 0, 200, 100), box(200, 40, 600, 48)
    p, = C.merged([C.Pasture(a, "a"), C.Pasture(b, "b"), C.Pasture(sliver, "c")])
    assert 19000 < p.geom.area < 20100 and p.geom.bounds[2] < 206


def test_trees_make_a_pasture_a_dehesa():
    trees = [Point(x, y) for x in range(5, 100, 25) for y in range(5, 100, 25)]
    open_, wood = C.under_trees([C.Pasture(box(200, 0, 300, 100), "a"), C.Pasture(box(0, 0, 100, 100), "b")], trees)
    assert not open_.wooded and wood.wooded


def test_a_fence_has_a_gate_where_the_track_comes_in_and_keeps_off_the_street():
    field, street = C.Pasture(box(0, 0, 120, 100), "f"), box(-20, -8, 140, 4)
    track, rows, things = box(58, 60, 61, 160), [], []
    km = C.enclose([field], [(track, 0)], Near([street.buffer(0.6)]), NONE, C.Ground(NONE), things, rows)
    assert 0.25 < km < 0.44 and len({r["kind"] for r in rows}) == 1
    assert all(r["geom"].distance(street) > 0.2 for r in rows)
    assert all(not r["geom"].intersects(track) for r in rows)


def test_animals_walk_inside_their_enclosure_and_round_the_trees():
    p = C.Pasture(box(0, 0, 200, 200), "h", wooded=True)
    trunks = Near([Point(x, y).buffer(1.3) for x in range(10, 200, 30) for y in range(10, 200, 30)])
    for ref in "hijk":
        rows: list = []
        p.ref = ref
        if not C.herds([p], C.Ground(trunks), rows):
            continue
        assert 3 <= len(rows) <= 130 and len({r["species"] for r in rows}) == 1
        for r in rows:
            assert p.geom.covers(r["geom"]) and not len(trunks.ids(r["geom"]))
        starts = [r["geom"].coords[0] for r in rows]
        assert min(math.dist(a, b) for i, a in enumerate(starts) for b in starts[:i]) > 0.95


def test_birds_where_they_belong():
    rows: list = []
    town = [(box(i * 25, j * 25, i * 25 + 15, j * 25 + 15), "yes", f"{i},{j}") for i in range(10) for j in range(10)]
    church = [(box(400, 0, 420, 30), "church", f"c{k}") for k in range(12)]
    C.birds(None, town + church, [(box(0, 300, 40, 340), {}, "sq")], [(LineString([(900, 0), (900, 200)]), "pier")], rows)
    kinds = [r["species"] for r in rows]
    assert {"pigeon", "swift", "gull", "stork"} == set(kinds)
    assert next(r for r in rows if r["species"] == "pigeon")["count"] == np.clip(1600 / 90, 8, 60).astype(int)
    assert 4 <= kinds.count("stork") <= 12


def test_the_width_of_a_firebreak():
    line = LineString([(0, 0), (100, 0)])
    out = C.firebreaks([(line, {"tags": '{"width": "25 m"}', "osm_id": "w1"}), (line, {"tags": None, "osm_id": "w2"}), (LineString([(0, 0), (5, 0)]), {"tags": "", "osm_id": "w3"})])
    assert [r["width"] for r in out] == [25.0, 12.0]


def test_footprints_turn_with_the_model():
    assert C.footprint(10, 10, 90, 4, 2).equals_exact(shapely.box(9, 8, 11, 12), 0.01) or C.footprint(10, 10, 90, 4, 2).symmetric_difference(shapely.box(9, 8, 11, 12)).area < 0.01


def test_no_herd_grazes_in_a_quarry():
    fields = [C.Pasture(box(0, 0, 200, 100), "a"), C.Pasture(box(110, 10, 140, 40), "b")]
    kept = C.outside(fields, [box(100, 0, 200, 100)])
    assert [p.ref for p in kept] == ["a"] and kept[0].geom.bounds[2] == 95
