import json
import math
from pathlib import Path

import numpy as np
import pytest
import shapely

from fetch_core.build import landmarks, modelkit
from fetch_core.build.modelkit import Model, Part, Window, rectangle

LIST = Path(__file__).resolve().parents[2] / "regions/es/landmarks/landmarks.yaml"


def triangles(part, mat):
    return np.concatenate([v[f] for v, _, _, f in part.data[mat]])


def area(t):
    return np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1).sum() / 2


def test_a_wall_has_real_holes_and_the_windows_stand_behind_it():
    p = Part()
    w = Window(1.0, 2.0, depth=0.4, bars=None, trim=None, sill=False)
    p.wall("brick", (0, 0), (10, 0), 0, 5, [(3, 1, w), (7, 1, w)])
    assert area(triangles(p, "brick")) == pytest.approx(50 - 2 * 2.0)
    glass = triangles(p, "glass")
    assert area(glass) == pytest.approx(4.0) and np.allclose(glass[:, :, 1], 0.4)


@pytest.mark.parametrize("draw", [
    lambda p: p.box("stone", 0, 0, 0, 2, 3, 4),
    lambda p: p.lathe("stone", 0, 0, [(1, 0), (2, 1), (0, 4)], 16),
    lambda p: p.pitched("stone", rectangle(0, 0, 8, 6), 0, 45),
    lambda p: p.beam("stone", (0, 0, 0), (1, 2, 3), 0.5),
    lambda p: p.put(turned(), 5, 0, 0, 30, mirror=True)])
def test_shapes_are_seen_from_outside(draw):
    p = Part()
    draw(p)
    v = np.concatenate([v[f] for v, _, _, f in p.data["stone"]])
    n = np.concatenate([n[f[:, 0]] for _, n, _, f in p.data["stone"]])
    face = np.cross(v[:, 1] - v[:, 0], v[:, 2] - v[:, 0])
    out = v.mean(1) - v.reshape(-1, 3).mean(0)
    assert ((face * n).sum(1) > -1e-9).all()                 # the triangles turn the way their normals say
    assert (face * out).sum() > 0


def turned():
    q = Part()
    q.box("stone", 0, 0, 0, 1, 2, 3)
    return q


def test_a_porch_is_open_and_buttresses_stand_outside_the_wall():
    p = Part()
    p.porch("stone", 0, 0, 0, 6, 2, 8, [(0, 0, Window(2, 4, depth=.4, bars=None, trim=None, sill=False))], top=None)
    assert area(triangles(p, "stone")) == pytest.approx(2 * 6 * 8 + 2 * 2 * 8 - 8 + 12 * .4)     # (and the sides of the opening)
    b = Part()
    b.buttresses("stone", [(-10, -5), (10, -5), (10, 5), (-10, 5)], 0, 9, 5, out=1.5)
    x, y = triangles(b, "stone").reshape(-1, 3)[:, :2].T
    assert x.max() == pytest.approx(11.5) and y.max() == pytest.approx(6.5)
    assert not ((abs(x) < 9.3) & (abs(y) < 4.9)).any()


def test_a_hipped_roof_covers_its_outline_and_rises_to_the_ridge():
    p = Part()
    top = p.pitched("tile", rectangle(0, 0, 10, 6), 5, 45, step=0.5)
    t = triangles(p, "tile")
    assert top == pytest.approx(8.0, abs=0.3) and t[:, :, 2].max() == pytest.approx(8.0, abs=0.3)
    assert area(t * (1, 1, 0)) == pytest.approx(60, rel=0.02)


def test_a_drawn_model_carries_its_footprint_and_materials(tmp_path):
    (tmp_path / "house.py").write_text(
        "from fetch_core.build.modelkit import *\n"
        "def make(m, variant):\n"
        "    m.footprint = rectangle(0, 0, 10, 6)\n"
        "    m.prism('brick', rectangle(0, 0, 10, 6), 0, 9 if variant == 'tall' else 3, top='tile')\n", encoding="utf-8")
    logs = []
    assert landmarks.prepare_model(tmp_path / "house.py", tmp_path / "out/a.glb", logs.append, "tall").startswith("drawn")
    assert landmarks.prepare_model(tmp_path / "house.py", tmp_path / "out/a.glb", logs.append, "tall") == "up to date"
    pts = landmarks.model_points(tmp_path / "out/a.glb")
    np.testing.assert_allclose(pts.max(0), [5, 3, 9])
    assert landmarks.model_footprint(tmp_path / "out/a.glb").area == pytest.approx(60)
    doc, _ = landmarks._read_gltf(tmp_path / "out/a.glb")
    assert {m["name"]: m["extras"]["surface_material"] for m in doc["materials"]} == {"brick": "brick", "tile": "roof_tile"}


def test_the_replaced_ground_is_the_models_own_footprint():
    own = shapely.Polygon([(0, 0), (10, 0), (10, 10), (0, 10)], [[(3, 3), (7, 3), (7, 7), (3, 7)]])    # a courtyard
    e = {"footprint": "auto", "buffer_m": 0.5, "heading_deg": 90.0, "lon": -3.7, "lat": 40.4}
    pl = {"origin": np.zeros(3), "scale": 1.0}
    g = landmarks.footprint(e, pl, np.zeros((1, 3)), Path("."), "EPSG:25830", shapely.MultiPolygon([own]))
    assert g.area == pytest.approx(11 * 11 - 3 * 3, rel=0.01)
    c = shapely.transform(shapely.Point(-3.7, 40.4), lambda xy: np.column_stack(
        landmarks.Transformer.from_crs("EPSG:4326", "EPSG:25830", always_xy=True).transform(xy[:, 0], xy[:, 1])))
    assert g.centroid.x > c.x and g.centroid.y < c.y          # turned clockwise: north east becomes south east


def test_every_listed_landmark_has_its_script_and_stands_on_its_outline():
    entries = landmarks.load_config(LIST)
    outlines = json.loads((LIST.parent / "models/outlines.json").read_text(encoding="utf-8"))
    known = set(json.loads((LIST.parents[3] / "contract/surface_materials.json").read_text(encoding="utf-8"))["materials"])
    assert len(entries) >= 20
    assert {m[5] for m in modelkit.MATERIALS.values()} <= known
    for m in modelkit.MATERIALS.values():
        assert m[0] is None or (modelkit.PICTURES / f"{m[0]}.jpg").exists()
    for e in entries:
        assert (LIST.parent / e["model"]).exists(), e["id"]
        if e["id"] in outlines:                               # the scripts draw around the anchor of the outlines
            o = outlines[e["id"]]
            assert (e["lon"], e["lat"], e["origin"], e["heading_deg"]) == (o["lon"], o["lat"], "model", 0.0), e["id"]


def test_a_landmark_script_draws_a_solid_model(tmp_path):
    m = modelkit.make(LIST.parent / "models/torre_del_oro.py", tmp_path / "oro.glb")
    pts = landmarks.model_points(tmp_path / "oro.glb")
    assert m.triangles > 5000 and 35 < pts[:, 2].max() < 40 and math.isclose(pts[:, 2].min(), 0, abs_tol=0.3)


@pytest.mark.parametrize("name", ["faro_moncloa", "san_francisco"])
def test_normals_and_tangents_have_length_1(tmp_path, name):    # or the validator stops the pipeline
    modelkit.make(LIST.parent / f"models/{name}.py", tmp_path / "a.glb")
    doc, buffers = landmarks._read_gltf(tmp_path / "a.glb")
    seen = set()
    for p in doc["meshes"][0]["primitives"]:
        for what, k in (("NORMAL", 3), ("TANGENT", 4)):
            if what in p["attributes"]:
                a = doc["accessors"][p["attributes"][what]]
                view = doc["bufferViews"][a["bufferView"]]
                x = np.frombuffer(buffers[0], "<f4", a["count"] * k, view["byteOffset"] + a.get("byteOffset", 0)).reshape(-1, k)
                np.testing.assert_allclose(np.linalg.norm(x[:, :3], axis=1), 1, atol=2e-3)
                seen.add(what)
    assert seen == {"NORMAL", "TANGENT"}
