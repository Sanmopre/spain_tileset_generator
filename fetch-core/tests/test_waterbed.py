import numpy as np
import rasterio
import rasterio.features
import shapely
from rasterio.transform import from_origin

from fetch_core.build import waterbed as W

RES = 5.0


def _cells(x0, y0, x1, y1, shape):
    m = np.zeros(shape, bool)
    m[int(y0 / RES):int(y1 / RES), int(x0 / RES):int(x1 / RES)] = True
    return m


def test_a_river_runs_downhill_and_falls_at_its_weir():
    shape = (40, 400)                                        # 2 km from west (up) to east, 60 m wide
    mask = _cells(0, 60, 2000, 120, shape)
    x = (np.arange(400) + 0.5) * RES
    true = 100 - 0.001 * x - 3.0 * (x > 1000)
    dem = np.round(np.tile(true, (40, 1)) + np.random.default_rng(1).normal(0, 0.3, shape))    # whole metres, like the service
    dem[mask & (np.abs(np.tile(x, (40, 1)) - 500) < 12)] += 8                                  # a bridge left in it
    falls = np.tile(np.abs(x - 1000) < 6, (40, 1)) & mask
    level, fe, fn, half, along = W.river_surface(mask, dem, falls, RES)
    mid = level[18]
    assert np.isfinite(level[mask]).all() and np.isnan(level[~mask]).all()
    assert (np.diff(mid) < 0.02).all()                       # never up
    away = np.abs(x - 1000) > 30
    assert np.abs(mid - true)[away].max() < 0.7              # the bridge does not lift it
    assert mid[190] - mid[210] > 2.3                         # the weir is a step, not a slope
    assert (fe[18, 10:-10] > 0.9).all() and np.abs(fn[18, 10:-10]).max() < 0.4
    assert 25 < np.median(half[mask]) <= 35
    bed = W.river_bed(mask, half, along, RES)
    assert bed[~mask].max() == 0 and bed[18, 100:300].mean() > 2 * bed[12, 100:300].mean() > 0


def test_the_pool_behind_a_slanting_weir():
    shape = (60, 300)                                        # 100 m wide; the weir runs along it for 1 km, from bank to bank
    mask = _cells(0, 100, 1500, 200, shape)
    x, y = np.meshgrid((np.arange(300) + 0.5) * RES, (np.arange(60) + 0.5) * RES)
    across = 100 + (x - 250) / 10                            # row of the weir at x: above it (smaller y) is the river below the weir
    dem = np.where(x < 250, 53.0, np.where((x > 1250) | (y < across), 50.0, 53.0))
    weir = rasterio.features.rasterize([shapely.LineString([(250, 95), (1250, 205)])], out_shape=shape,
                                       transform=rasterio.Affine(RES, 0, 0, 0, RES, 0), all_touched=True) > 0
    level, *_ = W.river_surface(mask, dem, weir & mask, RES)
    beside = mask & (x > 400) & (x < 1100) & (np.abs(y - across) > 15)
    assert np.abs(level - dem)[beside].max() < 0.5


def test_two_arms_around_an_island():
    shape = (60, 200)
    mask = _cells(0, 50, 1000, 250, shape) & ~_cells(300, 120, 700, 180, shape)
    dem = np.tile(50 - 0.002 * (np.arange(200) + 0.5) * RES, (60, 1))
    level, *_ = W.river_surface(mask, dem, np.zeros(shape, bool), RES)
    assert np.abs(level - dem)[mask].max() < 0.4       # (its ends are a little flat)


def test_levels_never_rise_downstream():
    z = np.array([10.0, 12.0, 11.0, 15.0, np.nan, 16.0])
    lv = W.falling_levels(z, np.ones(6), np.arange(5), np.arange(1, 6))
    assert (np.diff(lv) >= -1e-9).all() and lv[0] == 10 and 11 <= lv[1] <= 12 and lv[3] == 15


def test_a_reservoir_is_deepest_at_its_dam():
    shape = (60, 400)
    mask = _cells(0, 50, 2000, 250, shape)
    dam = np.zeros(shape, bool)
    dam[10:50, 399] = True
    d = W.reservoir_bed(mask, dam, 60.0, RES)
    mid = d[30]
    assert 50 < mid[385] <= 60 and mid[200] < 0.65 * mid[385] and mid[2] < 3
    assert d[11].max() < 12 and d[~mask].max() == 0           # shallow at the shore
    assert (W.lake_bed(mask, 0.3, RES)[30] <= 80).all()


def test_width_of_a_river_mapped_as_a_line():
    tr = from_origin(0, 1000, RES, RES)
    water = np.zeros((200, 400), bool)
    water[90:102] = True                                     # 60 m wide
    water[20:40, 50:90] = True                               # a lake beside it
    line = shapely.LineString([(0, 520), (2000, 520)])
    area = W.measured_river(line, water, tr)
    assert abs(area.area / 2000 - 60) < 6 and area.bounds[3] < 600
    bridge = water.copy()
    bridge[:, 200:220] = False                               # hidden for 100 m: it goes on with the width beside it
    whole = W.measured_river(line, bridge, tr)
    assert len(whole.geoms) == 1 and abs(whole.area / area.area - 1) < 0.03
    bridge[:, 150:270] = False                               # 600 m: nobody knows
    assert len(W.measured_river(line, bridge, tr).geoms) == 2
    water[90:102] = False
    water[95:97] = True                                      # 10 m: too narrow to measure
    assert W.measured_river(line, water, tr) is None


def test_which_areas_are_rivers():
    long = shapely.box(0, 0, 3000, 60)
    line = [shapely.LineString([(-100, 30), (3100, 30)])]
    assert W.is_river({"natural": "water", "water": "river"}, long, [])
    assert W.is_river({"natural": "water"}, long, line) and not W.is_river({"natural": "water"}, long, [])
    assert not W.is_river({"natural": "water", "water": "reservoir"}, long, line)
    assert not W.is_river({"natural": "water"}, shapely.box(0, 0, 3000, 2000), line)     # a lake a river runs through


def test_build_and_a_survey(tmp_path):
    shape, tr = (100, 100), from_origin(0, 500, RES, RES)
    dem = np.full(shape, 20.0)
    dem[:, :10] = 30.0
    lake = {"geom": shapely.box(100, 100, 400, 400), "river": False, "draw": 1}
    dry = {"geom": shapely.box(0, 0, 40, 40), "river": False, "draw": 0}
    bands, rep = W.build([lake, dry], [], [], dem, tr, "EPSG:25830", tmp_path, lambda *_: None)
    assert lake["level"] == 20 and lake["depth_source"] == "shore" and lake["depth_max"] > 1
    assert bands[0][50, 50] == 20 and bands[1][50, 50] > 1 and bands[1][2, 2] == 0 and bands[1][99, 0] == 0
    prof = dict(driver="GTiff", width=100, height=100, count=1, dtype="float32", crs="EPSG:25830", transform=tr, nodata=-9999)
    with rasterio.open(tmp_path / "s.tif", "w", **prof) as d:
        d.write(np.full(shape, 7.0, "float32"), 1)
    bands, _ = W.build([lake], [], [], dem, tr, "EPSG:25830", tmp_path, lambda *_: None)
    assert lake["depth_source"] == "survey" and abs(bands[1][50, 50] - 13) < 0.01


def test_flat_patches_in_a_river_are_no_islands(tmp_path):
    shape, tr = (100, 400), from_origin(0, 500, RES, RES)
    dem = np.full(shape, 25.0)
    dem[30:70] = np.linspace(20, 18, 400)                    # a river 200 m wide
    dem[45:52, 100:115] = 22.31                              # dead level: water that the elevation model filled in wrongly
    rng = np.random.default_rng(1)
    dem[45:52, 250:265] = 22 + rng.random((7, 15))           # a gravel bar
    river = {"geom": shapely.box(0, 150, 2000, 350), "river": True, "draw": 1}
    bands, _ = W.build([river], [], [], dem, tr, "EPSG:25830", tmp_path, lambda *_: None)
    assert (bands[1][46:51, 102:113] > 2).all()              # the ground goes down under the water there
    assert (bands[1][46:51, 252:263] == 0).all()
