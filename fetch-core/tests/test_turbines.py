"""Sizes of wind turbines that the map does not say."""
import math

import pytest
import shapely

from fetch_core.build import turbines as t

nan = math.nan


@pytest.mark.parametrize("model, rotor", [("G 58 - 0.85 MW", 58), ("Gamesa G 58/850", 58), ("G47/660", 47), ("AW 1500/77", 77), ("GE 130-3.8 MW", 130), ("SG 3.4-132", 132),
                                          ("E-82", 82), ("V 136 - 3.6 MW", 136), ("N163/5.9", 163), ("SG170 5.X", 170), ("unknown", None)])
def test_the_model_says_the_rotor(model, rotor):
    assert t.rotor_of({"model": model}) == rotor


def test_rated_power():
    assert t.rated({"generator:output:electricity": "850 kW"}) == 0.85 and t.rated({"generator:output:electricity": "2"}) == 2 and t.rated({"generator:output:electricity": "yes"}) is None
    assert t.rotor_of({"generator:output:electricity": "0.66 MW"}) == 47


def test_a_farm_has_one_kind():
    p = [shapely.Point(x, 0) for x in (0, 500, 900, 50000, 1200)]
    tags = [{"model": "G 58"}, {}, {"model": "G 58"}, {}, {"model": "V 150"}]
    rotor, hub, height = [nan] * 5, [55.0, nan, nan, nan, nan], [nan] * 5
    assert t.complete(p, tags, rotor, hub, height) == 4
    assert rotor[:3] == [58, 58, 58] and math.isnan(rotor[3]) and rotor[4] == 150
    assert hub[:3] == [55, 55, 55] and math.isnan(hub[3]) and hub[4] == 115           # another kind beside it does not lend its tower


def test_what_the_map_says_stays():
    rotor, hub, height = [90.0], [nan], [100.0]
    t.complete([shapely.Point(0, 0)], [{"model": "G 58"}], rotor, hub, height)
    assert rotor == [90] and math.isnan(hub[0]) and height == [100]
    assert t.hub_of(170) >= 100
