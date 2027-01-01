"""Surfaces of the floods (build step floods)."""
import numpy as np

from spain_fetch.build.floods import flow, surface
from spain_fetch.fetchers.floods import blocks


def valley():
    """A river that falls 1 m in a km towards the east, with flat banks; the flood is 2 m deep within 200 m of it."""
    x, y = np.meshgrid(np.arange(100) * 20.0, np.arange(60) * 20.0)
    ground = 100.0 - x / 1000.0
    depth = np.where(np.abs(y - 600) < 200, 2.0, np.nan)
    return ground.astype("float32"), depth.astype("float32")


def test_the_surface_is_ground_and_depth_and_ends_soon_after_the_map():
    ground, depth = valley()
    level = surface(ground, depth, 2.0)
    assert np.abs(level[30, 20:80] - ground[30, 20:80] - 2.0).max() < 0.05
    wet = np.isfinite(depth[:, 50])
    there = np.isfinite(level[:, 50])
    assert there[wet].all() and there.sum() == wet.sum() + 2
    assert not np.isfinite(surface(ground, np.full_like(depth, np.nan), 2.0)).any()


def test_the_water_runs_down_the_valley():
    ground, depth = valley()
    east, north = flow(surface(ground, depth, 2.0), depth, 20.0)
    assert 0.5 < east[30, 50] < 2.0 and abs(north[30, 50]) < 0.1
    assert east[2, 50] == 0


def test_the_area_is_asked_for_in_blocks():
    parts = blocks(0, 0, 25000, 9000, 10000)
    assert sum((c - a) * (d - b) for a, b, c, d in parts) == 25000 * 9000
