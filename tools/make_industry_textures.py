"""Make assets/textures/industry: the sheet metal and paint of tanks, silos, containers and cranes (tiler industry).

Drawn with numpy, nothing is downloaded: the profile of a corrugated sheet gives the normal map and the shading of its grooves, noise
gives stains. They are nearly white: the tiler's vertex colours give the paint. Every picture repeats without a seam.

  python tools/make_industry_textures.py [--out assets/textures/industry]"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np

from import_textures import to_srgb255, write_jpg


def noise(n: int, cells_y: int, cells_x: int, rng) -> np.ndarray:
    """smooth noise -1..1 that repeats at the edges"""
    g = rng.uniform(-1, 1, (cells_y, cells_x))

    def axis(cells):
        t = np.arange(n) * cells / n
        i = t.astype(int)
        f = t - i
        return i % cells, (i + 1) % cells, f * f * (3 - 2 * f)
    y0, y1, fy = axis(cells_y)
    x0, x1, fx = axis(cells_x)
    a = g[y0][:, x0] * (1 - fx) + g[y0][:, x1] * fx
    b = g[y1][:, x0] * (1 - fx) + g[y1][:, x1] * fx
    return a * (1 - fy[:, None]) + b * fy[:, None]


def normals(height: np.ndarray, metres: float) -> np.ndarray:
    """height in metres (rows run down the picture) -> normal map, OpenGL convention"""
    step = metres / height.shape[0]
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / (2 * step)
    dy = -(np.roll(height, -1, 0) - np.roll(height, 1, 0)) / (2 * step)
    n = np.stack([-dx, -dy, np.ones_like(dx)])
    return (n / np.linalg.norm(n, axis=0) * 0.5 + 0.5) * 255


def container(n=512, size=1.12, rng=None):
    """trapezoidal ribs, upright, 28 cm apart and 3.6 cm deep"""
    t = (np.arange(n) / n * 4) % 1
    h = np.interp(t, [0, 0.25, 0.38, 0.75, 0.88, 1], [0, 0, 1, 1, 0, 0]) * 0.036
    h = np.repeat(h[None], n, 0)
    grey = 0.80 + 0.12 * h / 0.036 + 0.03 * noise(n, 8, 8, rng) + 0.02 * noise(n, 40, 40, rng)
    return grey[None].repeat(3, 0), normals(h, size), size


def silo(n=512, size=0.84, rng=None):
    """galvanised sheet with round waves lying down, 10.5 cm apart, and the bolts of a joint"""
    y = np.arange(n) / n
    wave = 0.5 + 0.5 * np.cos(2 * np.pi * 8 * y)
    h = np.repeat((wave * 0.013)[:, None], n, 1)
    spangle = 0.5 * noise(n, 32, 32, rng) + 0.5 * noise(n, 64, 64, rng)
    grey = 0.74 + 0.16 * wave[:, None] + 0.05 * spangle
    return np.stack([grey * 0.98, grey, grey * 1.01]), normals(h, size), size


def tank(n=1024, size=8.0, rng=None):
    """welded and painted plates: courses 2 m high, each plate 8 m long, stains that run down from the welds"""
    y, x = np.meshgrid(np.arange(n) / n * size, np.arange(n) / n * size, indexing="ij")
    lying = np.abs((y + 1) % 2 - 1)                                 # from the lying welds
    course = np.floor(y / 2).astype(int) % 4
    upright = np.abs((x - course * 2.0 + 4) % 8 - 4)               # every course starts elsewhere
    h = 0.004 * np.exp(-(lying / 0.02) ** 2) + 0.004 * np.exp(-(upright / 0.02) ** 2) + 0.004 * noise(n, 8, 5, rng)
    below = (y % 2) / 2
    streaks = np.clip(noise(n, 1, 128, rng) + 0.6 * noise(n, 2, 64, rng) - 0.55, 0, 1) * np.exp(-2.5 * below)
    dirt = 0.5 * noise(n, 4, 4, rng) + 0.3 * noise(n, 16, 16, rng) + 0.2 * noise(n, 64, 64, rng)
    grey = 0.90 + 0.035 * dirt - 0.07 * np.exp(-(lying / 0.03) ** 2) - 0.05 * np.exp(-(upright / 0.03) ** 2)
    rgb = np.stack([grey - 0.22 * streaks, grey - 0.33 * streaks, grey - 0.42 * streaks])
    return rgb, normals(h, size), size


def paint(n=512, size=4.0, rng=None):
    """painted steel of a crane: chalky, with a little rust"""
    dirt = 0.5 * noise(n, 5, 5, rng) + 0.3 * noise(n, 20, 20, rng) + 0.2 * noise(n, 90, 90, rng)
    rust = np.clip(noise(n, 24, 24, rng) + 0.7 * noise(n, 70, 70, rng) - 1.05, 0, 0.5) * 2
    grey = 0.88 + 0.07 * dirt
    rgb = np.stack([grey * (1 - 0.45 * rust), grey * (1 - 0.68 * rust), grey * (1 - 0.8 * rust)])
    return rgb, normals(0.0015 * dirt, size), size


SHEETS = {"container": (container, 0.6), "silo": (silo, 0.45), "tank": (tank, 0.55), "paint": (paint, 0.55)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=Path("assets/textures/industry"), type=Path)
    out = ap.parse_args().out
    out.mkdir(parents=True, exist_ok=True)
    doc = {"source": "drawn by tools/make_industry_textures.py", "materials": {}}
    for name, (draw, roughness) in SHEETS.items():
        rgb, nrm, size = draw(rng=np.random.default_rng(7))
        write_jpg(np.clip(to_srgb255(np.clip(rgb, 0, 1)), 0, 255), out / f"{name}.jpg", quality=88)
        write_jpg(np.clip(nrm, 0, 255), out / f"{name}_n.jpg", quality=90)
        doc["materials"][name] = {"file": f"{name}.jpg", "normal_file": f"{name}_n.jpg", "size_m": size, "roughness": roughness}
        print(name, (out / f"{name}.jpg").stat().st_size // 1024, "KB")
    (out / "industry.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (out / "LICENSE.txt").write_text("Drawn by tools/make_industry_textures.py, part of this project.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
