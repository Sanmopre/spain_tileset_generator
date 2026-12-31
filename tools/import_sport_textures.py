"""Build assets/textures/sports: turf, rubber, clay, sand, bare earth, court concrete and formwork boards, and the net of goals (tiler sports
and tiler sites).

Sources: Poly Haven (https://polyhaven.com), CC0 1.0, downloaded once to a cache folder; turf and net are computed here.
Usage (from the repository root, with the project venv):
  python tools/import_sport_textures.py [--cache .cache/polyhaven] [--out assets/textures/sports]

As in import_plot_textures.py the pictures are brought to one average brightness and the tiler sets the tone with vertex colours."""
import argparse
import json
from pathlib import Path

import numpy as np

from import_plot_textures import bands, unit_normals
from import_textures import resize, srgb_to_linear, to_srgb255, write_jpg
from import_waterworks_textures import fetch

SETS = {
    "rubber": {"asset": "rubberized_track", "size_m": 1.5, "colour": 0.0, "contrast": 1.3, "mean": 0.6, "roughness": 0.92},
    "clay": {"asset": "red_sand", "size_m": 3.0, "colour": 0.3, "contrast": 1.2, "mean": 0.55, "roughness": 0.97},
    "sand": {"asset": "playground_sand", "size_m": 2.0, "colour": 0.4, "contrast": 0.8, "mean": 0.6, "roughness": 0.97},
    "earth": {"asset": "brown_mud_dry", "size_m": 3.0, "colour": 0.7, "contrast": 0.8, "mean": 0.5, "roughness": 0.97},
    "court": {"asset": "brushed_concrete", "size_m": 2.5, "colour": 0.2, "contrast": 0.7, "mean": 0.6, "roughness": 0.85},
    "plywood": {"asset": "plywood", "size_m": 1.25, "colour": 0.8, "contrast": 0.9, "mean": 0.5, "roughness": 0.8},
}


def turf(px=1024, size=1.6, natural=True, seed=3):
    """short grass seen from above: some ten thousand blades lying all ways over darker ones -> colour (linear), normal map"""
    rng = np.random.default_rng(seed)
    lin, nx, ny = np.full((px, px, 3), 0.18), np.zeros((px, px)), np.zeros((px, px))
    n = 52000 if natural else 64000
    metre = px / size
    t = np.linspace(0, 1, 26)
    for i in range(n):
        depth = i / n
        l = rng.uniform(0.018, 0.045) * metre * (1 if natural else 0.7)
        a, w = rng.uniform(0, 2 * np.pi), 1 if not natural else rng.integers(1, 3)
        bend = rng.normal(0, 0.5)
        x = np.cumsum(np.cos(a + bend * t)) * l / 26 + rng.uniform(0, px)
        y = np.cumsum(np.sin(a + bend * t)) * l / 26 + rng.uniform(0, px)
        tone = (0.3 + 0.7 * depth) * rng.uniform(0.75, 1.25)
        colour = np.array([1.0, 1.0, 1.0])
        if natural:
            colour = np.array([1.35, 1.0, 0.9]) if rng.random() < 0.10 else np.array([rng.uniform(0.8, 1.1), 1.0, rng.uniform(0.7, 1.0)])
        for k in range(w):
            jj, ii = (x - np.sin(a) * k).astype(int) % px, (y + np.cos(a) * k).astype(int) % px
            lin[ii, jj] = colour * (tone * (0.75 + 0.35 * t))[:, None]
            nx[ii, jj], ny[ii, jj] = -np.sin(a) * 0.35 * (k * 2 - 1 if w > 1 else rng.choice((-1, 1))), np.cos(a) * 0.35
    lin *= 0.5 / lin.mean()
    return bands(np.clip(lin, 0, 1)), unit_normals(nx, ny)


def goal_net(px=512, size=0.48, cord=0.0045):
    """0.48 m of knotted cord in 12 cm squares -> colour with alpha"""
    k = 4
    y, x = np.mgrid[0:px * k, 0:px * k] / (px * k) * size
    far = lambda a: np.abs((a / 0.12 + 0.5) % 1 - 0.5) * 0.12
    knot = np.hypot(far(x), far(y)) / 2.2
    d = np.minimum(np.minimum(far(x), far(y)), knot) / (cord / 2)
    alpha = (d < 1).astype(float).reshape(px, k, px, k).mean((1, 3))
    return np.dstack([np.full((px, px), 235.0)] * 3 + [alpha * 255]).astype(np.uint8)


def main():
    from PIL import Image
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", default=".cache/polyhaven", type=Path)
    ap.add_argument("--out", default="assets/textures/sports", type=Path)
    ap.add_argument("--px", default=512, type=int)
    a = ap.parse_args()
    a.cache.mkdir(parents=True, exist_ok=True)
    a.out.mkdir(parents=True, exist_ok=True)
    doc = {"source": "Poly Haven (polyhaven.com), CC0 1.0; turf and net computed by tools/import_sport_textures.py", "materials": {}}
    for name, s in SETS.items():
        lin = srgb_to_linear(resize(fetch(s["asset"], "diff", a.cache), a.px, a.px) / 255.0)
        grey = lin.mean(axis=0, keepdims=True)
        lin = grey + (lin - grey) * s["colour"]
        lin /= lin.mean(axis=(1, 2), keepdims=True) ** (1 - s["colour"]) * lin.mean() ** s["colour"]
        write_jpg(to_srgb255(np.clip(s["mean"] * (1 + (lin - 1) * s["contrast"]), 0, 1)), a.out / f"{name}.jpg")
        write_jpg(resize(fetch(s["asset"], "nor_gl", a.cache), a.px, a.px), a.out / f"{name}_n.jpg")
        doc["materials"][name] = {"file": f"{name}.jpg", "normal_file": f"{name}_n.jpg", "size_m": s["size_m"], "roughness": s["roughness"],
                                  "asset": s["asset"], "url": f"https://polyhaven.com/a/{s['asset']}"}
    for name, natural in (("grass", True), ("turf", False)):
        lin, nor = turf(natural=natural)
        write_jpg(to_srgb255(lin), a.out / f"{name}.jpg")
        write_jpg(nor, a.out / f"{name}_n.jpg")
        doc["materials"][name] = {"file": f"{name}.jpg", "normal_file": f"{name}_n.jpg", "size_m": 1.6, "roughness": 0.95}
    Image.fromarray(goal_net(), "RGBA").save(a.out / "net.png", optimize=True)
    doc["materials"]["net"] = {"file": "net.png", "normal_file": "", "size_m": 0.48, "roughness": 0.9}
    (a.out / "sports.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (a.out / "LICENSE.txt").write_text("Poly Haven (polyhaven.com), CC0 1.0 (the assets are named in sports.json); turf and net are computed by\n"
                                       "tools/import_sport_textures.py, part of this project.\n", encoding="utf-8")
    print(f"{len(doc['materials'])} materials in {a.out}")


if __name__ == "__main__":
    main()
