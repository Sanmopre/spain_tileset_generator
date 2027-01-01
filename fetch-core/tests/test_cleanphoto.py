"""The photo without shadows and cars, on an invented street: blocks of flats, trees, cars, and a sun whose place is known."""
import math

import numpy as np
import pytest
from scipy import ndimage

from fetch_core.build import cleanphoto as cp

RES = 0.25
AZ, EL = 129.0, 57.5
SKY = np.array([0.11, 0.14, 0.20])          # light of the sky alone; sun and sky together are 1


def street(size_m=160):
    """-> light as the camera saw it, light without shadows and cars, height of things (on CELL), cars"""
    rng = np.random.default_rng(3)
    n, m = int(size_m / RES), int(size_m / cp.CELL)
    high = np.zeros((m, m), np.float32)
    high[30:60, 20:130] = 18          # two blocks with a street of 25 m between them
    high[85:115, 20:130] = 15
    houses = high > 0
    fine = np.repeat(np.repeat(houses, 4, 0), 4, 1)
    grain = ndimage.gaussian_filter(rng.normal(0, 1, (n, n)), 0.8)
    bare = np.stack([np.full((n, n), v) for v in (0.20, 0.19, 0.17)]) * (1 + 0.10 * grain / grain.std() * 0.5)
    bare[:, 280:300] = bare[:, 280:300] * 0.45       # a strip of asphalt along the street
    shade = cp.cast(high, np.zeros_like(high), AZ, math.tan(math.radians(EL)), cp.CELL)
    shade = np.repeat(np.repeat(shade, 4, 0), 4, 1) & ~fine
    cars = np.zeros((n, n), bool)
    for x in (150, 180, 260, 330, 420):
        cars[326:333, x:x + 18] = cars[262:269, x + 30:x + 48] = True       # in the shade and in the sun
    seen = np.where(cars, np.array([0.55, 0.56, 0.58])[:, None, None], bare)
    soft = ndimage.gaussian_filter(shade.astype(np.float32), 1.0)
    seen = seen * (1 - soft * (1 - SKY[:, None, None]))
    bare[:, fine] = seen[:, fine] = 0.3
    return seen.astype(np.float32), bare.astype(np.float32), high, cars, shade, fine


def test_the_sun_is_found():
    seen, _, high, _, _, _ = street()
    small = seen.reshape(3, high.shape[0], 4, high.shape[1], 4).mean((2, 4))
    dark = -np.log(cp.brightness(small) + 0.01)
    for arc in (None, cp.day_arc(40.4, 7)):
        az, el, clear = cp.find_sun(dark, high, np.zeros_like(high), high == 0, cp.CELL, arc)
        assert abs(az - AZ) < 8 and abs(el - EL) < 7 and clear > 0.5


def test_the_day_of_the_sun():
    noon = max(cp.day_arc(40.4, 6), key=lambda p: p[1])
    assert noon[0] == pytest.approx(180, abs=0.1) and noon[1] == pytest.approx(90 - 40.4 + 23.3, abs=0.5)
    morning = cp.day_arc(40.4, 6)[0]
    assert morning[0] < 110
    assert max(h for _, h in cp.day_arc(40.4, 12)) < 27


def test_no_sun_without_buildings():
    flat = np.zeros((200, 200), np.float32)
    assert cp.find_sun(flat, flat, flat, flat == 0, 1.0) is None


def cleaned():
    seen, bare, high, cars, shade, houses = street()
    use = ~houses
    mask = cp.shadow_mask(seen, shade, ~use, RES) * use
    inner = use & ~ndimage.binary_dilation(houses, iterations=3)
    gain = cp.gains(seen, mask, inner, 0.85 / SKY, RES)
    mask = cp.not_shade(seen, mask, gain, inner, RES)
    out = cp.light_up(seen, mask, gain, RES)
    hole, source = cp.find_cars(out, use, mask, RES)
    return seen, bare, cars, shade, inner, out, hole, cp.tame(cp.fill(out, hole, source, RES), mask, use, RES)


def test_shadows_and_cars_go():
    seen, bare, cars, shade, inner, lit, hole, out = cleaned()
    deep = ndimage.binary_erosion(shade, iterations=6) & inner & ~cars
    for c in range(3):
        before, after = seen[c][deep].mean() / bare[c][deep].mean(), lit[c][deep].mean() / bare[c][deep].mean()
        assert before < 0.25 and after == pytest.approx(1, abs=0.15)
    assert hole[cars & ~shade].mean() > 0.95
    ratio = cp.brightness(out) / cp.brightness(bare)
    assert (cars & shade).any()
    for where in (cars & shade, cars & ~shade):         # (they were 3 times as bright)
        assert np.median(ratio[where]) == pytest.approx(1, abs=0.25) and np.percentile(ratio[where], 90) < 1.5


def test_the_sunny_ground_stays():
    seen, _, cars, shade, inner, _, hole, out = cleaned()
    away = ndimage.binary_erosion(~shade & ~cars & inner, iterations=14)
    assert away.sum() > 5000
    assert (np.abs(out - seen).max(0)[away] > 1e-6).mean() < 0.03
    asphalt = np.zeros_like(cars)
    asphalt[282:298, 20:-20] = True          # the border of two pavements is no car
    assert hole[asphalt].mean() < 0.02


def test_plants_are_green_in_the_sun_and_in_the_shade():
    for light in (np.ones(3), SKY):
        pixel = lambda *c: (np.array(c) * light)[:, None, None] * np.ones((3, 20, 20))
        assert cp.greenness(pixel(0.05, 0.11, 0.04).astype(np.float32), RES).min() > 0 or light is SKY
        assert cp.greenness(pixel(0.20, 0.19, 0.17).astype(np.float32), RES).max() < 0
    dark = (np.array([0.10, 0.22, 0.08]) * SKY)[:, None, None] * np.ones((3, 20, 20))
    assert cp.greenness(dark.astype(np.float32), RES).min() > 0


def test_red_roof_edges_over_the_pavement():
    light = np.full((3, 200, 200), 0.2, np.float32)
    roofs = np.zeros((200, 200), bool)
    roofs[:80] = True
    light[:, :90] = np.array([0.35, 0.14, 0.09])[:, None, None]       # the roof shows 2.5 m beyond the footprint
    rim = cp.roof_edges(light, roofs, ~roofs, RES)
    assert rim[81:88, 20:180].mean() > 0.95 and rim[100:].sum() == 0


def test_a_full_car_park_goes_and_a_busy_street_stays():
    """Rows of cars with little between them leave no pavement to compare with; lane marks are edges too, but fewer."""
    rng = np.random.default_rng(5)
    n = int(100 / RES)
    light = np.stack([np.full((n, n), v) for v in (0.13, 0.13, 0.135)]) * (1 + 0.04 * rng.normal(0, 1, (n, n)))
    cars = np.zeros((n, n), bool)
    for y in range(40, 160, 20):                # cars of 4.5 x 1.8 m, half a metre apart
        for x in range(40, 180, 9):
            light[:, y:y + 18, x:x + 7] = rng.choice([0.02, 0.06, 0.35, 0.6])
            cars[y:y + 18, x:x + 7] = True
    marks = np.zeros((n, n), bool)
    for y in range(240, 340, 14):               # lanes of 3.5 m with broken lines
        for x in range(20, 380, 30):
            marks[y:y + 1, x:x + 14] = True
    light[:, marks] = 0.5
    paved = np.ones((n, n), bool)
    hole, _ = cp.find_cars(light.astype(np.float32), paved, np.zeros((n, n), np.float32), RES)
    assert hole[cars].mean() > 0.85
    assert hole[230:350].mean() < 0.12


def test_nothing_is_touched_beyond_the_area_that_was_fetched(tmp_path):
    import json
    from pyproj import Transformer
    from rasterio.crs import CRS
    back = Transformer.from_crs(25830, 4326, always_xy=True).transform
    ring = [back(x, y) for x, y in ((440000, 4474000), (441000, 4474000), (441000, 4475000), (440000, 4475000), (440000, 4474000))]
    path = tmp_path / "aoi.geojson"
    assert cp.known_area(str(path), CRS.from_epsg(25830)) is None
    path.write_text(json.dumps({"features": [{"properties": {"role": "buffered"}, "geometry": {"type": "Polygon", "coordinates": [ring]}}]}))
    known = cp.known_area(str(path), CRS.from_epsg(25830))
    assert not cp.outside(known, (440100, 4474100, 440200, 4474200), (100, 100), 1.0).any()
    edge = cp.outside(known, (439950, 4474100, 440050, 4474200), (100, 100), 1.0)
    assert edge[:, :49].all() and not edge[:, 51:].any()


def test_lit_up_pavement_is_not_blue():
    n = 400
    light = np.full((3, n, n), 0.2, np.float32)
    shade = np.zeros((n, n), np.float32)
    shade[:, 150:300] = 1
    light[:, :, 150:300] = np.array([0.16, 0.2, 0.27])[:, None, None]
    out = cp.neutral(light, np.ones((n, n), bool), shade, RES)
    assert np.array_equal(out[:, :, :140], light[:, :, :140])
    before, after = (x[2, 200, 225] / x[0, 200, 225] for x in (light, out))
    assert before > 1.6 and after < 1.2
    assert np.allclose(cp.brightness(out), cp.brightness(light), rtol=0.01)
