"""The ground beside the ramps of tunnels (build/ramps.py), on an elevation model that shows them as dents."""
from types import SimpleNamespace

import numpy as np
import rasterio
import shapely
from rasterio.transform import from_origin

from fetch_core.build import ramps, roadnet
from fetch_core.roads import tunnels
from test_roadnet import HOME, curate
from test_tunnels import deep, underpass


def workspace(tmp_path):
    """2 m cells; the ramps of the underpass are 4 m deep near their mouths, with edges 4 m wide"""
    x0, y0 = HOME[0] - 400, HOME[1] + 200
    x, y = np.meshgrid(x0 + 1 + 2 * np.arange(400), y0 - 1 - 2 * np.arange(200))
    dx, dy = np.abs(x - HOME[0]), np.abs(y - HOME[1])
    along = np.interp(dx, [45, 55, 120], [0, 4, 0])
    z = (100 - along * np.clip((9 - dy) / 4, 0, 1)).astype("float32")
    for k, up in (("orthometric", 0), ("ellipsoidal", 50)):
        with rasterio.open(tmp_path / f"dem_{k}.tif", "w", driver="GTiff", width=400, height=200, count=1, dtype="float32", crs="EPSG:25830",
                           transform=from_origin(x0, y0, 2, 2), nodata=-9999) as d:
            d.write(z + np.float32(up), 1)
    return SimpleNamespace(norm=lambda n: tmp_path / n), z


def read(ws, k="orthometric"):
    with rasterio.open(ws.norm(f"dem_{k}.tif")) as d:
        return d.read(1)


def test_the_dent_is_closed_and_comes_back(tmp_path):
    ws, before = workspace(tmp_path)
    net = curate(underpass(), ())
    measured = roadnet.ground_of(ws)
    found = tunnels.dents(net, measured)
    assert shapely.union_all(found).area > 500
    assert ramps.fill(ws, found, []) > 100
    after = read(ws)
    assert np.abs(after - 100).max() < 0.25 and np.allclose(read(ws, "ellipsoidal") - after, 50, atol=1e-3)
    t = tunnels.solve(net, roadnet.ground_of(ws), (), measured)
    outside = [k for i, k in t.roads.items() if i != deep(net)]
    assert min(k.z.min() for k in outside) < 96.3                       # the road keeps the depth that was measured
    ramps.undo(ws)
    assert np.allclose(read(ws), before, atol=1e-3) and not ws.norm("tunnel_ground.npz").exists()


def test_another_step_changed_the_ground_since(tmp_path):
    ws, before = workspace(tmp_path)
    ramps.fill(ws, tunnels.dents(curate(underpass(), ()), roadnet.ground_of(ws)), [])
    with rasterio.open(ws.norm("dem_orthometric.tif")) as d:
        profile = d.profile
    with rasterio.open(ws.norm("dem_orthometric.tif"), "w", **{**profile, "driver": "GTiff"}) as d:
        d.write(before + 7, 1)
    ramps.undo(ws)
    assert np.allclose(read(ws), before + 7)


def test_a_cutting_through_a_hill_is_ground_like_any_other():
    slope = lambda p: 100 + np.clip((np.abs(np.asarray(p).reshape(-1, 2)[:, 1] - HOME[1]) - 6) * 0.4, 0, 30)
    assert not tunnels.dents(curate(underpass(), ()), slope)
