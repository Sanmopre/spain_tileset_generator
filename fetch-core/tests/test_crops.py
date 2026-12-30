"""Farmland: trees and rows found in drawn photos, crops from OSM tags, states of arable fields."""
import numpy as np
import pytest
import shapely
import shapely.affinity

from fetch_core.build import crops, planting

RES = 0.5


def photo(h, w, soil=(178, 165, 146), seed=1):
    rng = np.random.default_rng(seed)
    return np.clip(np.array(soil, float)[:, None, None] + rng.normal(0, 5, (3, h, w)), 0, 255)


def paint(rgb, mask, color=(82, 88, 66)):
    for c in range(3):
        rgb[c][mask] = color[c]


def grove(size, spacing, radius, seed=1):
    """A photo with trees on a grid, and their places (m, x right, y down)."""
    rgb = photo(size, size)
    y, x = np.mgrid[0:size, 0:size] * RES
    at = [(a, b) for a in np.arange(spacing, size * RES - spacing / 2, spacing) for b in np.arange(spacing, size * RES - spacing / 2, spacing)]
    for a, b in at:
        paint(rgb, np.hypot(x - a, y - b) < radius)
    return rgb.astype(np.uint8), np.array(at)


def test_every_tree_of_a_grove_is_found_once():
    rgb, at = grove(200, 8.0, 2.2)
    dark = planting.darkness(rgb, RES)
    p, r, v = planting.find_trees(dark, np.ones(dark.shape, bool), (0.7, 4.5), RES)
    assert len(p) == len(at)
    d = np.linalg.norm(p[:, None] * RES - at[None], axis=2).min(1)
    assert d.max() < 0.6
    assert np.median(r) == pytest.approx(2.2, abs=0.35)


def test_bare_soil_has_no_trees():
    fid = np.ones((160, 160), np.int32)
    trees, rows, now = crops.read_block(photo(160, 160).astype(np.uint8), fid, ["olive"], fid > 0)
    assert len(trees) < 5 and not rows and not now


def test_vine_rows_are_followed_and_stop_at_a_track():
    n = 360
    rgb = photo(n, n)
    y, x = np.mgrid[0:n, 0:n] * RES
    a = np.radians(20)
    across, along = x * np.sin(a) + y * np.cos(a), x * np.cos(a) - y * np.sin(a)
    row = np.abs((across + 1.5) % 3.0 - 1.5) < 0.45
    track = np.abs(along - 80) < 4
    paint(rgb, row & ~track)
    fid = np.ones((n, n), np.int32)
    trees, rows, now = crops.read_block(rgb.astype(np.uint8), fid, ["vineyard"], fid > 0)
    assert len(rows) > 40 and not now
    assert np.median([r[3] for r in rows]) == pytest.approx(3.0, abs=0.05)
    for line, width, field, _ in rows:
        q = np.array(line) * RES
        u = q[:, 0] * np.sin(a) + q[:, 1] * np.cos(a)
        assert np.abs((u + 1.5) % 3.0 - 1.5).max() < 0.7                                    # on the row
        v = q[:, 0] * np.cos(a) - q[:, 1] * np.sin(a)
        assert not (v.min() < 77 and v.max() > 83)                                          # none crosses the track


def test_arable_land_of_the_map_planted_since_becomes_a_grove():
    rgb, at = grove(240, 7.0, 2.0)
    fid = np.ones((240, 240), np.int32)
    trees, _, now = crops.read_block(rgb, fid, ["arable"], fid > 0)
    assert now == {0: "olive"} and len(trees) >= 0.95 * len(at)
    # scattered bushes are no plantation
    rng = np.random.default_rng(3)
    rgb = photo(240, 240)
    y, x = np.mgrid[0:240, 0:240] * RES
    for a, b in rng.uniform(5, 115, (40, 2)):
        paint(rgb, np.hypot(x - a, y - b) < 1.6)
    trees, _, now = crops.read_block(rgb.astype(np.uint8), fid, ["arable"], fid > 0)
    assert not now and not trees


def test_weeds_and_fallow():
    g = np.stack(np.meshgrid(np.arange(8) * 7.0, np.arange(8) * 7.0), -1).reshape(-1, 2)
    xy = np.concatenate([g, g[:10] + [2.5, 2.0]])
    r = np.concatenate([np.full(64, 2.1), np.full(10, 0.8)])
    out = crops.weeds(xy, r, np.zeros(74, int))
    assert out[64:].all() and not out[:64].any()
    vines = np.stack(np.meshgrid(np.arange(20) * 2.5, np.arange(20) * 2.5), -1).reshape(-1, 2)
    spots = np.random.default_rng(2).uniform(0, 80, (300, 2))
    field = np.zeros(400, int)
    assert not crops.fallow(vines, np.full(400, 0.6), field, ["vineyard"]).any()
    assert crops.fallow(spots, np.full(300, 0.6), field[:300], ["vineyard"]).mean() > 0.7


@pytest.mark.parametrize("tags,crop", [
    ({"landuse": "orchard", "trees": "olive_trees"}, "olive"), ({"landuse": "orchard", "trees": "orange_trees"}, "citrus"),
    ({"landuse": "orchard"}, "fruit"), ({"landuse": "vineyard"}, "vineyard"), ({"landuse": "farmland", "crop": "olive"}, "olive"),
    ({"landuse": "farmland"}, "arable"), ({"landuse": "residential"}, None)])
def test_osm_crop(tags, crop):
    assert crops.osm_crop(tags) == crop


def test_field_states():
    assert crops.field_state(np.array([95, 118, 70])) == "green"
    assert crops.field_state(np.array([178, 164, 124])) == "ripe"
    assert crops.field_state(np.array([163, 153, 142])) == "bare"
    assert crops.species_of("bare", "a") == "ploughed"
    assert crops.species_of("ripe", "a", 480) == "stubble"
    assert crops.species_of("ripe", "a", 380) in ("wheat", "barley")
    assert crops.species_of("green", "x") == crops.species_of("green", "x")
    # the declared crop, where the photo allows it
    assert crops.species_of("ripe", "a", 380, "barley") == "barley" and crops.species_of("green", "a", 0, "wheat") == "wheat"
    assert crops.species_of("bare", "a", 0, "sunflower") == "ploughed" and crops.species_of("ripe", "a", 480, "wheat") == "stubble"


def test_rows_run_along_the_longest_side():
    f = shapely.affinity.rotate(shapely.box(0, 0, 200, 60), 30)
    assert crops.main_direction(f) == pytest.approx(30, abs=0.5)
