import numpy as np
import shapely
from rasterio.transform import Affine

from spain_fetch.build.airport import MAX_CHANGE_M, RUNWAY_MARGIN, RUNWAY_SIGMA_M, Grid, grade_band, weight


def _noisy_slope(n=400, res=5.0, seed=0):
    """A 2 km x 2 km DEM: a 0.5 % slope eastwards plus 0.3 m of noise."""
    rng = np.random.default_rng(seed)
    x = (np.arange(n) + 0.5) * res
    dem = np.tile(100 + 0.005 * x, (n, 1)) + rng.normal(0, 0.3, (n, n))
    return dem, Grid(Affine(res, 0, 0, 0, -res, n * res), dem.shape)


def test_runway_is_smooth_along_and_level_across():
    dem, grid = _noisy_slope()
    orig = dem.copy()
    line = shapely.LineString([(200, 1000), (1800, 1000)])  # east-west, 60 m wide
    assert grade_band(grid, dem, orig, line, 30.0, RUNWAY_MARGIN, RUNWAY_SIGMA_M) > 0
    rows = [int((2000 - y) / 5) for y in (975, 1000, 1025)]  # 25 m either side of the centreline
    cols = slice(80, 320)                                     # 400..1600 m, away from the ends
    across = dem[rows, cols]
    assert np.abs(across - across[1]).max() < 1e-6            # level across the runway
    along = dem[rows[1], cols]
    trend = 100 + 0.005 * ((np.arange(80, 320) + 0.5) * 5)
    assert np.abs(along - trend).max() < 0.1                  # the slope stays, the noise goes
    assert np.abs(orig[rows[1], cols] - trend).max() > 0.6
    # far from the runway nothing changes
    assert np.array_equal(dem[:50], orig[:50])


def test_grading_never_moves_ground_more_than_the_limit():
    dem, grid = _noisy_slope()
    dem[195:205, 150:160] -= 8.0  # a road cutting under the runway
    orig = dem.copy()
    grade_band(grid, dem, orig, shapely.LineString([(200, 1000), (1800, 1000)]), 30.0, RUNWAY_MARGIN, RUNWAY_SIGMA_M)
    assert np.abs(dem - orig).max() <= MAX_CHANGE_M + 1e-9


def test_weight_blends_smoothly():
    w = weight(np.array([0.0, 10.0, 35.0, 50.0, 100.0]), 10.0, 50.0)
    assert w[0] == 1 and w[1] == 1 and 0 < w[2] < 1 and 0 < w[3] < w[2] and w[4] == 0
