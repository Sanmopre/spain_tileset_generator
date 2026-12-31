import pytest

from spain_fetch.build import native_trees as N


@pytest.mark.parametrize("where, lon, lat, height, first", [
    ("Santiago de Compostela", -8.55, 42.85, 250, "eucalyptus"), ("Pozoblanco", -4.88, 38.43, 640, "quercus ilex"), ("Alicante hills", -0.6, 38.5, 300, "pinus halepensis"),
    ("Navacerrada", -4.0, 40.79, 1800, "pinus sylvestris"), ("Valladolid", -4.7, 41.6, 700, "quercus ilex"), ("Tenerife", -16.6, 28.3, 1200, "pinus canariensis"),
    ("Mallorca", 2.9, 39.7, 150, "pinus halepensis")])
def test_the_commonest_tree_of_the_country(where, lon, lat, height, first):
    mix = N.native(lon, lat, height, town=False)
    assert max(mix, key=mix.get) == first, where


def test_orange_trees_in_seville_and_none_in_madrid():
    seville, madrid = N.native(-5.99, 37.39, 10, True), N.native(-3.70, 40.42, 650, True)
    assert max(seville, key=seville.get) == "citrus"
    assert max(madrid, key=madrid.get) == "platanus" and "citrus" not in madrid


def test_every_mix_adds_up_more_or_less():
    for name, mix in vars(N).items():
        if isinstance(mix, dict) and name.isupper() and name != "MFE_SPECIES":
            assert sum(mix.values()) == pytest.approx(1.0, abs=0.08), name


def test_a_stand_of_the_forest_map():
    assert N.stand([45, 246, 0], [7, 3, 0]) == {"quercus ilex": .7, "quercus suber": .3}
    assert N.stand([None, "x"], [None, None]) == {}


def test_the_palette_gives_equal_mixes_one_number():
    p = N.Palette({4: ("evergreen_oak", "broadleaf", (5, 10)), 10: ("other_broadleaf", "broadleaf", (6, 14))})
    a = p.number({"quercus ilex": 1.0}, 4)
    assert a == p.number({"quercus ilex": 1.0}, 4) == 11 and p.number({}, 4) == 4
    assert p.entries[11]["species"] == {"quercus ilex": 1.0} and p.entries[11]["height_range_m"] == [5, 10]
    for i in range(400):
        assert p.number({"pinus pinea": i / 1000}, 10) <= 250
