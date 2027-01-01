"""The files of the asset sets (assets/models, assets/trees), as tiler/src/models.cpp reads them."""
from __future__ import annotations

import json
from pathlib import Path

import numpy as np

V = np.array


def weld(p, n, uv, c, tri):
    use, inv = np.unique(tri, return_inverse=True); inv = inv.reshape(tri.shape); p, n, uv, c = p[use], n[use], uv[use], c[use]
    key = np.round(np.concatenate([p * 1e4, n * 60, uv * 4096, c * 60], 1)).astype(np.int64); _, first, i2 = np.unique(key, axis=0, return_index=True, return_inverse=True)
    t = i2.ravel()[inv]; p = p[first]; a, b, d = p[t[:, 0]], p[t[:, 1]], p[t[:, 2]]; t = t[np.linalg.norm(np.cross(b - a, d - a), axis=1) > 1e-10]
    n = n[first]; return dict(p=p, n=n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9), uv=uv[first], c=c[first], tri=t)


def tangents(d):
    p, uv, t, n = d["p"], d["uv"].astype(float), d["tri"], d["n"]; e1, e2 = p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]; u1, u2 = uv[t[:, 1]] - uv[t[:, 0]], uv[t[:, 2]] - uv[t[:, 0]]
    k = u1[:, 0] * u2[:, 1] - u1[:, 1] * u2[:, 0]; k = np.where(np.abs(k) < 1e-12, 1e-12, k)[:, None]; T = (e1 * u2[:, 1:] - e2 * u1[:, 1:]) / k; B = (e2 * u1[:, :1] - e1 * u2[:, :1]) / k
    a, b = np.zeros_like(p, float), np.zeros_like(p, float)
    for i in range(3): np.add.at(a, t[:, i], T); np.add.at(b, t[:, i], B)
    a -= n * (a * n).sum(1, keepdims=True); l = np.linalg.norm(a, axis=1, keepdims=True); alt = np.cross(n, [0.3, .5, .81]); a = np.where(l > 1e-9, a / np.maximum(l, 1e-9), alt / np.maximum(np.linalg.norm(alt, axis=1, keepdims=True), 1e-9))
    return np.concatenate([a, np.where((np.cross(n, a) * b).sum(1, keepdims=True) < 0, -1., 1.)], 1)


# ------------------------------------------------------------------ files
TURN = V([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], float)          # z up, front +y -> y up, front +z


def write_level(path: Path, parts: dict, normal_mapped, turn=TURN):
    """one .bin with float positions, normals, tangents (materials with a normal map), texture coordinates, byte colours and indices"""
    blob, prims = bytearray(), []
    for name in sorted(parts):
        d = parts[name]; p, n = d["p"] @ turn.T, d["n"] @ turn.T; uv = d["uv"].astype(float).copy(); uv -= np.floor(uv.min(0)); uv[:, 1] = -uv[:, 1]; uv[:, 1] -= np.floor(uv[:, 1].min())
        if d.get("exact"): uv = np.stack([d["uv"][:, 0], 1 - d["uv"][:, 1]], 1)
        small = len(p) < 65536
        e = {"material": name, "vertex_count": len(p), "index_count": int(d["tri"].size), "index_type": 5123 if small else 5125,
             "min": np.float32(p).min(0).astype(float).tolist(), "max": np.float32(p).max(0).astype(float).tolist(), "offsets": {}}
        arrays = [("POSITION", p.astype("<f4")), ("NORMAL", n.astype("<f4")), ("TEXCOORD_0", uv.astype("<f4"))]
        if normal_mapped(name):
            t = tangents(d); arrays.append(("TANGENT", np.concatenate([t[:, :3] @ turn.T, t[:, 3:]], 1).astype("<f4")))
        if d.get("c") is not None:
            c = np.concatenate([np.clip(d["c"], 0, 1), np.ones((len(p), 1))], 1); arrays.append(("COLOR_0", (c * 255 + .5).astype(np.uint8)))
        if d.get("uv2") is not None: arrays.append(("TEXCOORD_1", d["uv2"].astype("<f4")))
        for k, a in arrays + [("indices", d["tri"].astype("<u2" if small else "<u4"))]:
            blob += b"\0" * (-len(blob) % 4); e["offsets"][k] = len(blob); blob += a.tobytes()
        prims.append(e)
    blob += b"\0" * (-len(blob) % 4); path.write_bytes(bytes(blob))
    return {"file": f"models/{path.name}", "byte_length": len(blob), "primitives": prims}


def triangles(level): return sum(e["index_count"] for e in level["primitives"]) // 3 if level else 0
def dump(path: Path, doc): path.write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
