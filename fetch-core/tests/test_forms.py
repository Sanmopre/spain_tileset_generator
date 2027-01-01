"""The step forms: what is no house is not drawn as one.   pytest fetch-core/tests/test_forms.py"""
import math

import numpy as np
import shapely
from fetch_core.build import forms

NAN = float("nan")


def buildings(*rows):
    """(geometry, kind, height, group) -> the table"""
    g = np.array([r[0] for r in rows], dtype=object)
    text = lambda v: np.array(v, dtype=object)
    return g, {"osm_id": text([f"w{i}" for i in range(len(rows))]), "building": text([r[1] for r in rows]), "name": text([""] * len(rows)),
               "height": np.array([r[2] for r in rows], float), "part_of": text([r[3] if len(r) > 3 else "" for r in rows]), "roof_shape": text([""] * len(rows)),
               "area_m2": np.array([r[0].area for r in rows]), "cadastre_year": np.full(len(rows), 1900.0)}


def towers(*rows):
    full = [{"osm_id": f"t{i}", **forms.tower_row(tags)} for i, (_, tags) in enumerate(rows)]
    return [g for g, _ in rows], {k: np.array([r[k] for r in full], dtype=float if k in ("height", "roof_height") else object) for k in forms.TOWER_FIELDS}


NONE = ([], {k: np.empty(0) for k in forms.TOWER_FIELDS})
unmeasured = lambda g: NAN


def table(result):
    geoms, cols, masts, mc, report = result
    return [{"g": g, **{k: v[i] for k, v in cols.items()}} for i, g in enumerate(geoms)], [{"g": g, **{k: v[i] for k, v in mc.items()}} for i, g in enumerate(masts)], report


def test_tags_say_what_it_is():
    form = lambda **tags: (forms.tower_row({k.replace("__", ":"): v for k, v in tags.items()}) or {}).get("form")
    assert form(man_made="chimney") == form(building="chimney") == "chimney"
    assert form(man_made="tower", tower__type="bell_tower") == form(building="bell_tower") == "tower"
    assert form(historic="city_gate", building="yes") == form(building="triumphal_arch") == "plain"
    assert form(man_made="water_tower", building="yes") == "water_tower"
    assert form(building="apartments") is form(man_made="tower", tower__type="communication") is form(man_made="chimney", location="roof") is None


def test_a_mapped_chimney_leaves_the_houses():
    g, cols = buildings((shapely.Point(0, 0).buffer(2), "yes", 31.0), (shapely.box(20, 0, 40, 20), "yes", 9.0))
    b, masts, report = table(forms.decide(g, cols, *towers((shapely.Point(0, 0).buffer(2), {"man_made": "chimney", "building": "yes"})), [], {}, unmeasured))
    assert [r["osm_id"] for r in b] == ["w1"] and report["chimneys"] == 1
    assert masts[0]["kind"] == "chimney" and masts[0]["height"] == 31 and abs(masts[0]["diameter"] - 4) < 0.1


def test_a_chimney_that_the_map_calls_a_building_is_known_by_its_shape():
    thin, block = shapely.Point(0, 0).buffer(1.8), shapely.box(1, 0, 15, 20)
    b, masts, _ = table(forms.decide(*buildings((thin, "yes", 28.0)), *NONE, [], {}, unmeasured))
    assert not b and masts[0]["height"] == 28
    b, masts, _ = table(forms.decide(*buildings((thin, "yes", 28.0), (block, "apartments", 26.0)), *NONE, [], {}, unmeasured))
    assert len(b) == 2 and not masts            # the round stair of a block
    b, masts, _ = table(forms.decide(*buildings((thin, "yes", 8.0)), *NONE, [], {}, unmeasured))
    assert len(b) == 1 and not masts            # a kiosk


def test_a_mast_that_the_map_has_already_is_not_drawn_twice():
    mast = {"osm_id": ["n1"], "kind": ["chimney"], "height": [NAN], "construction": [""], "name": ["La Chimenea"], "operator": [""]}
    b, masts, _ = table(forms.decide(*buildings((shapely.Point(0, 0).buffer(1.5), "yes", 40.0)), *NONE, [shapely.Point(0.2, 0)], mast, unmeasured))
    assert not b and len(masts) == 1 and masts[0]["name"] == "La Chimenea" and masts[0]["height"] == 40


def test_the_slender_part_of_a_church_is_its_tower():
    b, _, _ = table(forms.decide(*buildings((shapely.box(0, 0, 20, 40), "church", 14.0, "c"), (shapely.box(20, 0, 27, 7), "church", 30.0, "c"), (shapely.box(20, 7, 26, 13), "church", 10.0, "c"),
                                            (shapely.box(50, 0, 57, 7), "apartments", 30.0)), *NONE, [], {}, unmeasured))
    assert [r["form"] for r in b] == ["", "tower", "", ""] and b[1]["roof_shape"] == "pyramidal"


def test_a_bell_tower_without_a_building_becomes_one():
    church, tower = shapely.box(0, 0, 20, 40), shapely.box(0, 0, 5, 5)
    g, cols = buildings((church, "church", 14.0))
    given = towers((tower, {"man_made": "tower", "tower:type": "bell_tower"}))
    first = forms.decide(g, cols, *given, [], {}, unmeasured)
    b, _, report = table(first)
    assert [r["form"] for r in b] == ["", "tower"] and report["towers added"] == 1
    assert math.isclose(b[0]["g"].area, 775) and b[1]["height"] == 17.5 and b[1]["part_of"] == "w0" and math.isnan(b[1]["cadastre_year"])
    # again, over its own result: nothing more happens
    cols = {k: forms._array(k, v) for k, v in first[1].items()}
    again, _, report = table(forms.decide(np.array(first[0], dtype=object), cols, *given, [], {}, unmeasured))
    assert len(again) == 2 and report["towers added"] == 0 and again[1]["form"] == "tower"
    b, _, _ = table(forms.decide(*buildings((church, "church", 14.0)), *given, [], {}, lambda g: 26.0))
    assert b[1]["height"] == 26                 # measured


def test_trees_and_buildings_do_not_share_a_place():
    bg = np.array([shapely.box(0, 0, 30, 30), shapely.box(50, 0, 80, 30)], dtype=object)
    trees = np.array([shapely.Point(x, 15) for x in (5, 15, 25, 55, 50.5)], dtype=object)
    none, inside = forms.under_trees(bg, np.array([NAN, 12.0]), trees, np.ones(5, bool))
    assert none.tolist() == [True, False]                                   # crowns and no roof: a car park under a garden
    assert inside.tolist() == [False, False, False, True, False]            # (the last one stands at the wall)
    none, inside = forms.under_trees(bg, np.array([NAN, 12.0]), trees, np.zeros(5, bool))
    assert not none.any() and inside.sum() == 4


def test_a_bridge_is_no_block_of_flats():
    b, _, report = table(forms.decide(*buildings((shapely.box(0, 0, 100, 10), "bridge_structure", 5.0), (shapely.box(200, 0, 220, 10), "house", 5.0)), *NONE, [], {}, unmeasured))
    assert [r["building"] for r in b] == ["house"] and report["bridges left out"] == 1
    bg, cols = buildings((shapely.box(0, 0, 100, 10), "yes", NAN), (shapely.box(200, 0, 220, 10), "yes", NAN), (shapely.box(300, 0, 320, 10), "yes", 9.0))
    cols["name"] = np.array(["Puente de Segovia", "Los Puentes", "Puente de Vallecas"], dtype=object)
    b, _, report = table(forms.decide(bg, cols, *NONE, [], {}, unmeasured))
    assert [r["name"] for r in b] == ["Los Puentes", "Puente de Vallecas"]          # (a name on a building that was measured is an address)


def test_a_bridge_among_the_buildings_is_drawn_as_one():
    from rasterio.transform import from_origin

    from fetch_core.build.forms import bridges, open_under

    deck, pier = shapely.box(0, -5, 100, 5), shapely.box(40, -8, 46, 8)
    path = shapely.LineString([(-5, 2), (105, 2)])
    (line, row), = bridges([deck, pier], ["Puente Viejo", ""], ["", "stone"], ["a", "b"], [], [path])
    assert row["name"] == "Puente Viejo" and row["material"] == "stone" and row["osm_id"] == "a"
    assert 9 < row["width"] < 11 and abs(line.interpolate(50).y) < 0.6      # (in its middle, not where the path is)
    assert not bridges([deck], [""], [""], ["a"], [path], [])               # a street runs over it: the streets draw it

    transform = from_origin(-20, 40, 2, 2)
    y = 40 - 2 * (np.arange(40) + 0.5)
    ground = np.repeat(np.where(np.abs(y) < 5, 110.0, 100.0)[:, None], 70, axis=1)
    x = -20 + 2 * (np.arange(70) + 0.5)
    ground[:, (x < 10) | (x > 90)] = 110.0                                  # the banks
    ground[:, (x > 50) & (x < 54)] = 104.0                                  # a hole in the measured bridge
    heights, cells = open_under(ground, transform, line, row["width"])
    assert np.allclose(heights, 110.0) and cells > 100
    middle = ground[np.argmin(np.abs(y))]
    assert (middle[(x > 16) & (x < 84)] < 105).all() and (middle[(x < 8) | (x > 92)] == 110).all()
