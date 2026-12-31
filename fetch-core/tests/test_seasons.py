import json

import numpy as np
import rasterio
from PIL import Image

from fetch_core.build import seasons
from fetch_core.fetchers import sentinel2


def test_the_scenes_of_a_place():
    assert sentinel2.mgrs_square(-3.8825, 40.7321) == (30, "T", "VL")
    assert sentinel2.mgrs_square(-6.95, 37.26) == (29, "S", "PB")
    assert sentinel2.mgrs_square(5.32, 60.39)[0] == 32                    # south-west Norway
    assert len(sentinel2.squares((-3.9, 40.7, -3.85, 40.75))) == 1
    assert len(sentinel2.squares((-4.5, 40.0, -3.0, 41.2))) >= 4


def test_the_picture_lies_flat_around_the_middle():
    crs, transform, size, middle, side = sentinel2.area_grid((-3.92, 40.70, -3.84, 40.76))
    assert np.allclose(middle, [-3.88, 40.73]) and side[0] == side[1] == size * transform.a and transform.a == 10.0
    assert 6700 < side[0] < 6900                                          # as wide as it is high: 6.7 km of latitude
    assert sentinel2.area_grid((-5.0, 40.0, -3.0, 41.0))[2] <= sentinel2.MAX_PX + 1


def test_a_hidden_month_takes_its_neighbours():
    year = np.full((12, 1, 2), np.nan, "float32")
    year[0, 0, 0], year[4, 0, 0] = 0.0, 0.4
    out = seasons.fill_year(year)
    assert np.allclose(out[:5, 0, 0], [0, 0.1, 0.2, 0.3, 0.4], atol=1e-5)
    assert np.isclose(out[8, 0, 0], 0.2, atol=1e-5)                       # half way from May to January
    assert np.isnan(out[:, 0, 1]).all()


class Folder:
    def __init__(self, root):
        self.root, self.manifest = root, {"attribution": []}

    def p(self, *parts):
        return self.root.joinpath(*parts)

    def norm(self, name):
        self.p("norm").mkdir(exist_ok=True)
        return self.p("norm", name)

    def entry(self, _):
        return {"middle": [-3.88, 40.73], "size_m": [40, 40]}


def test_the_seasons_of_a_workspace(tmp_path):
    ws = Folder(tmp_path)
    assert seasons.run(ws, lambda _: None) == {"months": 0} and not ws.norm("seasons").exists()
    ws.p("raw", "sentinel2").mkdir(parents=True)
    for m in range(1, 13):
        ndvi = np.full((4, 4), 0.7 if m in (3, 4) else 0.2, "float32")
        ndvi[0, 0] = np.nan if m == 3 else ndvi[0, 0]
        with rasterio.open(ws.p("raw", "sentinel2", f"ndvi_{m:02d}.tif"), "w", driver="GTiff", width=4, height=4, count=1, dtype="uint8", nodata=0) as d:
            d.write(sentinel2.pack(ndvi), 1)
    seasons.run(ws, lambda _: None)
    said = json.loads((ws.norm("seasons") / "seasons.json").read_text())
    pictures = [np.asarray(Image.open(ws.norm("seasons") / n)) for n in said["months"]]
    assert said["version"] == 1 and len(pictures) == 12 and ws.manifest["attribution"]
    assert pictures[2][1, 1] == 255 and pictures[7][1, 1] == 0 and 100 < pictures[2][0, 0] < 160
