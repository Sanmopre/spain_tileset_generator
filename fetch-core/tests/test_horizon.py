import json
import math

import numpy as np
import rasterio
from rasterio.transform import from_origin

from fetch_core.build import horizon as H


def test_the_tone_of_the_photo_is_found():
    rng = np.random.default_rng(1)
    refl = rng.uniform(0.02, 0.35, (3, 200_000))
    true = np.array([[-60.0, 500.0], [-70.0, 520.0], [-40.0, 470.0]])
    photo = true[:, :1] + true[:, 1:] * refl ** H.GAMMA
    assert np.abs(H.fit_tone(refl, photo) - true).max() < 12
    assert (H.fit_tone(refl[:, :100], photo[:, :100]) == H.TONE).all()        # too little to go by: the usual one


def test_a_difference_fades_out_past_the_edge():
    known = np.zeros((100, 100), bool)
    known[:, :50] = True
    diff = np.where(known, 10.0, 0.0)[None]
    out = H.spread(diff, known, (30.0, 30.0), 900.0, 60.0)[0]
    assert (out[known] == 10).all()                                           # the area itself is met exactly
    assert out[50, 50] > 9 and out[50, 95] < 1 and (np.diff(out[50, 50:]) <= 1e-9).all()


def _tif(p, a, transform, crs="EPSG:4326", nodata=None):
    p.parent.mkdir(parents=True, exist_ok=True)
    a = a if a.ndim == 3 else a[None]
    with rasterio.open(p, "w", driver="GTiff", count=a.shape[0], height=a.shape[1], width=a.shape[2], dtype=a.dtype, transform=transform, crs=crs, nodata=nodata) as d:
        d.write(a)


class _Workspace:
    def __init__(self, root):
        self.root, self.manifest = root, {"files": {"raw/horizon/0_height.tif": {"reach_m": 5000}}}

    def p(self, *parts):
        return self.root.joinpath(*parts)

    def norm(self, name):
        return self.root / "norm" / name

    def classes(self):
        return json.loads((self.root / "classes.json").read_text())


def test_the_ring_meets_the_area(tmp_path, monkeypatch):
    ws = _Workspace(tmp_path)
    n, step = 200, 0.0005                                                     # 11 km around the area, which is its middle fifth
    grid, inner = from_origin(9.0, 50.0, step, step), from_origin(9.04, 49.96, step / 5, step / 5)
    north = np.arange(n)[:, None] < 150                                       # sea in the south
    raw = tmp_path / "raw" / "horizon"
    _tif(raw / "0_height.tif", np.where(north, 107.0, 0.0).astype("float32") * np.ones((n, n), "float32"), grid)     # 7 m too high: roofs, trees
    _tif(raw / "0_water.tif", np.where(north, 0, 1).astype("uint8") * np.ones((n, n), "uint8"), grid)
    _tif(raw / "0_photo.tif", np.full((3, n, n), 1500, "uint16"), grid)
    _tif(raw / "0_classes.tif", np.full((n, n), 30, "uint8"), grid)
    _tif(raw / "egm2008.tif", np.full((40, 40), 50.0, "float32"), from_origin(7.0, 52.0, 0.1, 0.1))
    _tif(ws.norm("dem_ellipsoidal.tif"), np.full((200, 200), 150.0, "float32"), inner, nodata=-9999)
    _tif(ws.norm("ortho.tif"), np.full((3, 200, 200), 90, "uint8"), inner)
    monkeypatch.setattr(H, "ClassMap", lambda _: type("C", (), {"worldcover": {30: 5}, "classes": {}})())
    (tmp_path / "classes.json").write_text("{}")
    report = H.run(ws, lambda *_: None)
    assert report["levels"] == 1 and report["reach_m"] == 5000
    with rasterio.open(ws.norm("horizon/0_height.tif")) as s:
        h = s.read(1)
    assert abs(h[100, 100] - 150) < 0.01                                      # the area's own ground, above the ellipsoid
    assert abs(h[100, 121] - 150) < 1.5 and abs(h[5, 5] - 157) < 0.1          # it lets go of it over some distance
    assert np.allclose(h[180], 50 - H.SEA_DEPTH_M)                            # the floor under the sea
    with rasterio.open(ws.norm("horizon/0_photo.tif")) as s:
        rgb = s.read()
    assert np.abs(rgb[:, 100, 100].astype(int) - 90).max() <= 1 and np.abs(rgb[:, 100, 122].astype(int) - 90).max() < 12
    with rasterio.open(ws.norm("horizon/0_classes.tif")) as s:
        assert (s.read(1)[:140] == 5).all()
    assert any("Copernicus" in a for a in ws.manifest["attribution"])
    assert not math.isnan(float(h.sum()))
