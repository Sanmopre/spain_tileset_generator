import json

import pytest
import shapely

from spain_fetch.build import landcover_overrides as lo

CLASSES = [{"id": 3, "name": "forest"}, {"id": 10, "name": "sand"}]


def _write(tmp_path, features):
    (tmp_path / "x.geojson").write_text(json.dumps({"type": "FeatureCollection", "features": features}))


def _poly(x0, x1):
    return {"type": "Polygon", "coordinates": [[[x0, 0], [x1, 0], [x1, 10], [x0, 10], [x0, 0]]]}


def test_overrides_by_name_or_id_inside_the_area(tmp_path, monkeypatch):
    monkeypatch.setenv("SPAIN_LANDCOVER_OVERRIDES", str(tmp_path))
    _write(tmp_path, [{"type": "Feature", "properties": {"class": "sand"}, "geometry": _poly(0, 10)},
                      {"type": "Feature", "properties": {"class": 3}, "geometry": _poly(20, 30)},
                      {"type": "Feature", "properties": {"class": "sand"}, "geometry": _poly(500, 510)}])
    g, c, files = lo.load(lambda x, y: (x, y), shapely.box(-5, -5, 100, 100), CLASSES)
    assert c == [10, 3] and files == ["x"]
    assert g[0].area == 100


def test_unknown_class_or_line_is_refused(tmp_path, monkeypatch):
    monkeypatch.setenv("SPAIN_LANDCOVER_OVERRIDES", str(tmp_path))
    _write(tmp_path, [{"type": "Feature", "properties": {"class": "lava"}, "geometry": _poly(0, 10)}])
    with pytest.raises(ValueError, match="lava"):
        lo.load(lambda x, y: (x, y), shapely.box(-5, -5, 100, 100), CLASSES)
    _write(tmp_path, [{"type": "Feature", "properties": {"class": "sand"},
                       "geometry": {"type": "LineString", "coordinates": [[0, 0], [1, 1]]}}])
    with pytest.raises(ValueError, match="polygons"):
        lo.load(lambda x, y: (x, y), shapely.box(-5, -5, 100, 100), CLASSES)
