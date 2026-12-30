"""Build assets/textures/plots: plaster, stone and blockwork for garden walls, leaves for hedges, and mosaic and ripples for swimming pools
(tiler plots, tiler pools).

Sources: Poly Haven (https://polyhaven.com), CC0 1.0, downloaded once to a cache folder; mosaic, foliage and ripples are computed here.
Usage (from the repository root, with the project venv):
  python tools/import_plot_textures.py [--cache .cache/polyhaven] [--out assets/textures/plots]

As in import_waterworks_textures.py the pictures are brought to one average brightness and the tiler sets the tone with vertex colours.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from import_textures import resize, srgb_to_linear, to_srgb255, write_jpg
from import_waterworks_textures import fetch

SETS = {
    "plaster": {"asset": "white_plaster_02", "size_m": 2.5, "colour": 0.4, "contrast": 0.6, "mean": 0.75, "roughness": 0.92},
    "stone": {"asset": "stone_wall", "size_m": 2.0, "colour": 0.75, "contrast": 1.0, "mean": 0.5, "roughness": 0.92},
    "concrete": {"asset": "concrete_block_wall", "size_m": 1.6, "colour": 0.3, "contrast": 0.8, "mean": 0.6, "roughness": 0.92},
}


def bands(a):
    """rows x columns x colours -> colours first, as import_textures has its pictures"""
    return np.moveaxis(a, 2, 0)


def mosaic(px=1024, tiles=32):
    """0.8 m of 2.5 cm glass tiles: slightly different tones, grooves between them -> colour (linear), normal map"""
    rng = np.random.default_rng(7)
    n, k = px, px // tiles
    tone = 0.74 + 0.10 * rng.standard_normal((tiles, tiles, 1)).clip(-1.6, 1.6) + 0.02 * rng.standard_normal((tiles, tiles, 3))
    lin = np.kron(tone, np.ones((k, k, 1)))
    e = np.minimum(np.arange(n) % k, k - 1 - np.arange(n) % k)
    edge = np.minimum(e[None, :], e[:, None])
    lin = np.where((edge < 1)[..., None], 0.62, lin)
    height = np.clip(edge / 2.5, 0, 1)
    dx, dy = np.roll(height, -1, 1) - np.roll(height, 1, 1), np.roll(height, -1, 0) - np.roll(height, 1, 0)
    return bands(np.clip(lin, 0, 1)), unit_normals(-0.5 * dx, 0.5 * dy)


def ripples(px=512, seed=3):
    """4 m of still water with a light breeze: waves that repeat at the edges -> normal map"""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:px, 0:px] / px * 2 * np.pi
    dx = dy = 0.0
    for _ in range(70):
        kx, ky = rng.integers(-16, 17, 2)
        k = np.hypot(kx, ky)
        if k < 3:
            continue
        s = np.cos(kx * x + ky * y + rng.uniform(0, 2 * np.pi)) * 0.05 / k ** 0.6
        dx, dy = dx + s * kx / k ** 0.6, dy + s * ky / k ** 0.6
    return unit_normals(-dx * 0.35, dy * 0.35)


def foliage(px=1024, seed=11):
    """1.2 m of clipped hedge: some thousand small leaves over each other, the deep ones dark -> colour (linear), normal map"""
    rng = np.random.default_rng(seed)
    lin, nx, ny = np.full((px, px, 3), 0.03), np.zeros((px, px)), np.zeros((px, px))
    n = 5200
    for i in range(n):
        depth = i / n                                        # 0 deep inside .. 1 outermost
        l, w = rng.uniform(17, 34), rng.uniform(6, 11)
        a, tilt = rng.uniform(0, 2 * np.pi), rng.normal(0, 0.45, 2)
        r = int(l) + 2
        cx, cy = rng.integers(0, px, 2)
        y, x = np.mgrid[-r:r + 1, -r:r + 1]
        u, v = (x * np.cos(a) + y * np.sin(a)) / l, (-x * np.sin(a) + y * np.cos(a)) / w
        leaf = np.abs(v) < 1 - u ** 2
        vein = np.abs(v) < 0.10
        tone = (0.12 + 0.88 * depth ** 1.6) * rng.uniform(0.7, 1.25)
        colour = np.array([0.80, 1.05, 0.55]) * tone + np.array([0.25, 0.12, 0.0]) * (rng.random() < 0.12) * tone
        ii, jj = (cy + y) % px, (cx + x) % px
        ii, jj, vv = ii[leaf], jj[leaf], v[leaf]
        lin[ii, jj] = colour * (1 + 0.22 * vein[leaf] - 0.15 * np.abs(vv))[:, None]
        nx[ii, jj], ny[ii, jj] = tilt[0] - np.sin(a) * vv * 0.35, tilt[1] - np.cos(a) * vv * 0.35
    lin *= 0.5 / lin.mean()
    return bands(np.clip(lin, 0, 1)), unit_normals(nx, ny)


def unit_normals(nx, ny):
    n = np.dstack([nx, ny, np.ones_like(nx)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    return bands(np.clip(n * 127.5 + 127.5, 0, 255))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", default=Path(".cache/polyhaven"), type=Path)
    ap.add_argument("--out", default=Path("assets/textures/plots"), type=Path)
    args = ap.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    args.out.mkdir(parents=True, exist_ok=True)
    doc = {"source": "Poly Haven (polyhaven.com), CC0 1.0; mosaic, foliage and ripples computed by tools/import_plot_textures.py", "materials": {}}
    for name, s in SETS.items():
        lin = srgb_to_linear(fetch(s["asset"], "diff", args.cache)).astype(np.float64)
        grey = lin.mean()
        lum = lin.mean(axis=0, keepdims=True)
        lin = lum + (lin - lum) * s["colour"]
        lin = s["mean"] * (lin / grey) ** s["contrast"]
        lin *= s["mean"] / lin.mean()
        write_jpg(np.clip(to_srgb255(np.clip(lin, 0, 1)), 0, 255), args.out / f"{name}.jpg", quality=88)
        write_jpg(np.clip(resize(fetch(s["asset"], "nor_gl", args.cache), 512, 512), 0, 255), args.out / f"{name}_n.jpg", quality=90)
        doc["materials"][name] = {"file": f"{name}.jpg", "normal_file": f"{name}_n.jpg", "size_m": s["size_m"], "roughness": s["roughness"],
                                  "asset": s["asset"], "url": f"https://polyhaven.com/a/{s['asset']}"}
    colour, normal = mosaic()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "mosaic.jpg", quality=90)
    write_jpg(normal, args.out / "mosaic_n.jpg", quality=92)
    doc["materials"]["porcelain"] = {"file": "mosaic.jpg", "normal_file": "mosaic_n.jpg", "size_m": 0.8, "roughness": 0.25}
    colour, normal = foliage()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "foliage.jpg", quality=88)
    write_jpg(normal, args.out / "foliage_n.jpg", quality=88)
    doc["materials"]["vegetation"] = {"file": "foliage.jpg", "normal_file": "foliage_n.jpg", "size_m": 1.2, "roughness": 0.75}
    write_jpg(ripples(), args.out / "ripples_n.jpg", quality=94)
    doc["materials"]["water"] = {"file": "", "normal_file": "ripples_n.jpg", "size_m": 4.0, "roughness": 0.03}
    (args.out / "plots.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (args.out / "LICENSE.txt").write_text(
        "Made by tools/import_plot_textures.py from Poly Haven textures (https://polyhaven.com), CC0 1.0 Universal\n"
        "(public domain dedication).\n\n" + "\n".join(f"  {m['asset']}: {m['url']}" for m in doc["materials"].values() if "asset" in m)
        + "\n\nThe mosaic, the foliage and the ripples are computed by the script.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
