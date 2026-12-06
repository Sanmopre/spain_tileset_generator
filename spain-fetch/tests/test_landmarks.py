import json
import struct

import numpy as np
import pytest
import shapely
from rasterio.transform import Affine

from spain_fetch.build.landmarks import FLATTEN_MARGIN_M, flatten, load_config, model_points, pack_glb, placement, to_local


def _write_box_glb(path, node):
    """A glTF box 20 (x) x 10 (y, up) x 40 (z) units, min corner at the origin, under one node."""
    pts = np.array([[x, y, z] for x in (0, 20) for y in (0, 10) for z in (0, 40)], dtype=np.float32)
    blob = pts.tobytes()
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [dict(node, mesh=0)],
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "mode": 0}]}],
           "accessors": [{"bufferView": 0, "componentType": 5126, "count": 8, "type": "VEC3",
                          "min": pts.min(0).tolist(), "max": pts.max(0).tolist()}],
           "bufferViews": [{"buffer": 0, "byteLength": len(blob)}], "buffers": [{"byteLength": len(blob)}]}
    js = json.dumps(doc).encode()
    js += b" " * (-len(js) % 4)
    path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(blob)) + struct.pack("<II", len(js), 0x4E4F534A)
                     + js + struct.pack("<II", len(blob), 0x004E4942) + blob)


def test_model_points_apply_nodes_and_turn_z_up(tmp_path):
    glb = tmp_path / "box.glb"
    _write_box_glb(glb, {"scale": [2, 2, 2], "translation": [5, 0, 0]})
    p = model_points(glb)
    # glTF x -> east, -z -> north, y -> up
    np.testing.assert_allclose(p.min(0), [5, -80, 0])
    np.testing.assert_allclose(p.max(0), [45, 0, 20])


def test_gltf_with_external_buffer_is_packed(tmp_path):
    glb = tmp_path / "box.glb"
    _write_box_glb(glb, {})
    b = glb.read_bytes()
    jl = struct.unpack_from("<I", b, 12)[0]
    doc = json.loads(b[20:20 + jl])
    (tmp_path / "box.bin").write_bytes(b[20 + jl + 8:])
    doc["buffers"][0]["uri"] = "box.bin"
    (tmp_path / "box.gltf").write_text(json.dumps(doc))
    (tmp_path / "packed.glb").write_bytes(pack_glb(tmp_path / "box.gltf"))
    np.testing.assert_allclose(model_points(tmp_path / "packed.glb"), model_points(glb))


def test_placement_base_centre_fit_and_heading(tmp_path):
    glb = tmp_path / "box.glb"
    _write_box_glb(glb, {})
    pts = model_points(glb)  # east 0..20, north -40..0, up 0..10
    e = {"origin": "base_centre", "scale": None, "fit_length_m": 80.0, "heading_deg": 90.0}
    pl = placement(e, pts)
    np.testing.assert_allclose(pl["origin"], [10, -20, 0])
    assert pl["scale"] == pytest.approx(2.0)  # the 40 long side becomes 80 m
    loc = to_local(e, pl, pts)
    # turned 90 deg clockwise: the long north-south side now runs east-west
    np.testing.assert_allclose(loc.min(0), [-40, -20, 0], atol=1e-9)
    np.testing.assert_allclose(loc.max(0), [40, 20, 20], atol=1e-9)


def test_config_defaults_and_checks(tmp_path):
    f = tmp_path / "l.yaml"
    f.write_text("landmarks:\n  - {id: a, model: m.glb, anchor: {lon: -3.7, lat: 40.4}}\n")
    (e,) = load_config(f)
    assert e["origin"] == "base_centre" and e["ground"] == "terrain" and e["terrain"] == "flatten"
    assert e["drop"] == ["buildings", "furniture", "roads", "trees"]
    for bad in ["- {id: a, model: m.glb}",
                "- {id: 'a b', model: m.glb, anchor: {lon: 0, lat: 0}}",
                "- {id: a, model: m.glb, anchor: {lon: 0, lat: 0}, replace: {drop: [cars]}}",
                "- {id: a, model: m.glb, anchor: {lon: 0, lat: 0}}\n- {id: a, model: n.glb, anchor: {lon: 0, lat: 0}}"]:
        f.write_text(bad)
        with pytest.raises(ValueError):
            load_config(f)


def test_flatten_levels_inside_and_blends_out():
    res = 5.0
    dem = np.tile(100 + 0.05 * (np.arange(200) + 0.5) * res, (200, 1))  # 5 % slope eastwards over 1 km
    orig = dem.copy()
    poly = shapely.box(400, 400, 600, 600)
    flatten(dem, Affine(res, 0, 0, 0, -res, 1000), poly, 125.0)
    inside = dem[int((1000 - 590) / res):int((1000 - 410) / res), int(410 / res):int(590 / res)]
    assert np.allclose(inside, 125.0)
    far = int((600 + FLATTEN_MARGIN_M + 10) / res)
    assert np.array_equal(dem[:, far:], orig[:, far:])  # untouched beyond the blend margin
