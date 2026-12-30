"""Make assets/textures/industry: the sheet metal and paint of tanks, silos, containers and cranes, their concrete and what is
written on them (tiler industry, tiler ships).

Drawn with numpy, nothing is downloaded: the profile of a corrugated sheet gives the normal map and the shading of its grooves, noise
gives stains. They are nearly white: the tiler's vertex colours give the paint. Every picture repeats without a seam.

  python tools/make_industry_textures.py [--out assets/textures/industry]"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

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
    """welded and painted plates: courses 2 m high, each plate 8 m long, dirt that runs down from the welds, rust where they lost their paint"""
    y, x = np.meshgrid(np.arange(n) / n * size, np.arange(n) / n * size, indexing="ij")
    lying = np.abs((y + 1) % 2 - 1)                                 # from the lying welds
    course = np.floor(y / 2).astype(int) % 4
    upright = np.abs((x - course * 2.0 + 4) % 8 - 4)               # every course starts elsewhere
    h = 0.004 * np.exp(-(lying / 0.02) ** 2) + 0.004 * np.exp(-(upright / 0.02) ** 2) + 0.004 * noise(n, 8, 5, rng)
    below = (y % 2) / 2
    streaks = np.clip(noise(n, 1, 128, rng) + 0.6 * noise(n, 2, 64, rng) - 0.55, 0, 1) * np.exp(-2.5 * below)
    wash = np.clip(noise(n, 1, 40, rng) + 0.5 * noise(n, 1, 150, rng) - 0.1, 0, 1)      # long pale and dark runs over all courses
    dirt = 0.5 * noise(n, 4, 4, rng) + 0.3 * noise(n, 16, 16, rng) + 0.2 * noise(n, 64, 64, rng)
    weld = np.exp(-(np.minimum(lying, upright) / 0.05) ** 2)
    rust = np.clip(noise(n, 40, 40, rng) + 0.6 * noise(n, 120, 120, rng) - 0.95, 0, 0.5) * 2 * weld
    grey = 0.90 + 0.04 * dirt - 0.09 * np.exp(-(lying / 0.03) ** 2) - 0.06 * np.exp(-(upright / 0.03) ** 2) - 0.07 * wash
    rgb = np.stack([grey - 0.24 * streaks - 0.30 * rust, grey - 0.36 * streaks - 0.55 * rust, grey - 0.46 * streaks - 0.68 * rust])
    return rgb, normals(h, size), size


def paint(n=1024, size=6.0, rng=None):
    """painted steel of a crane: chalky, dirt that ran down, a few chips that rust (many small ones close together, large bare stretches without)"""
    dirt = 0.5 * noise(n, 4, 4, rng) + 0.3 * noise(n, 18, 18, rng) + 0.2 * noise(n, 90, 90, rng)
    runs = np.clip(noise(n, 2, 90, rng) + 0.6 * noise(n, 3, 200, rng) - 0.5, 0, 1)
    where = np.clip(0.4 * noise(n, 5, 5, rng) + 0.5 * noise(n, 11, 11, rng), 0, 0.45)
    chips = np.clip((0.6 * noise(n, 110, 110, rng) + 0.6 * noise(n, 230, 230, rng) + 0.7 * where - 0.88) * 5, 0, 1)
    bleed = chips.copy()                                            # rust runs down from the chips
    for k in range(1, 40):
        bleed = np.maximum(bleed, np.roll(chips, k, 0) * (1 - k / 40) * 0.4)
    grey = 0.88 + 0.06 * dirt - 0.10 * runs
    rust = np.clip(0.8 * chips + 0.45 * bleed, 0, 1)
    rgb = np.stack([grey * (1 - 0.50 * rust), grey * (1 - 0.72 * rust), grey * (1 - 0.84 * rust)])
    return rgb, normals(0.0012 * dirt - 0.0006 * chips, size), size


def shell(n=1024, size=8.0, rng=None):
    """concrete poured in rising forms (silos, cooling towers, chimneys): a joint every 1.33 m, the marks of the boards, pores, rain that ran down"""
    y, x = np.meshgrid(np.arange(n) / n * size, np.arange(n) / n * size, indexing="ij")
    lift = size / 6
    joint = np.abs((y + lift / 2) % lift - lift / 2)
    pour = rng.uniform(-1, 1, 6)[(y / lift).astype(int) % 6]        # every lift has a slightly different grey
    board = rng.uniform(-1, 1, 64)[(x / size * 64).astype(int) % 64]
    edge = np.abs((x * 64 / size) % 1 - 0.5) > 0.46
    pores = np.clip(noise(n, 210, 210, rng) + 0.5 * noise(n, 330, 330, rng) - 1.0, 0, 0.3) / 0.3
    cloud = 0.5 * noise(n, 4, 5, rng) + 0.3 * noise(n, 13, 11, rng) + 0.2 * noise(n, 60, 60, rng)
    runs = np.clip(noise(n, 1, 70, rng) + 0.6 * noise(n, 2, 190, rng) - 0.35, 0, 1)
    fall = np.exp(-2.0 * (y % lift) / lift)
    grey = 0.47 + 0.06 * cloud + 0.022 * pour + 0.010 * board - 0.06 * np.exp(-(joint / 0.02) ** 2) - 0.012 * edge - 0.12 * pores - 0.17 * runs * (0.45 + 0.55 * fall)
    h = -0.004 * np.exp(-(joint / 0.015) ** 2) - 0.0015 * pores + 0.0010 * board - 0.0010 * edge + 0.0012 * cloud
    return np.stack([grey * 1.02, grey, grey * 0.955]), normals(h, size), size


# One picture for all sides of a container (kBoxSheet in tiler/src/industry_models.cpp knows the places): 2048 x 2048, 150 pixels to
# the metre up and down and 168 along the 40 ft sides.
BOX = {"side40a": (0, 0, 2048, 390), "side40b": (0, 390, 2048, 390), "side20a": (0, 780, 1024, 390), "side20b": (1024, 780, 1024, 390),
       "roof": (0, 1170, 2048, 366), "door_a": (0, 1536, 366, 390), "door_b": (366, 1536, 366, 390), "front_a": (732, 1536, 366, 390),
       "front_b": (1098, 1536, 366, 390), "plain": (1464, 1536, 584, 390)}


def container_box(n=2048, rng=None):
    rgb, nrm = np.full((3, n, n), 0.8), np.stack([np.full((n, n), v) for v in (127.5, 127.5, 255.0)])
    big = [noise(n, 40, 40, rng), noise(n, 170, 170, rng), noise(n, 8, 8, rng), noise(n, 500, 500, rng)]
    for name, (x0, y0, w, h) in BOX.items():
        side, door = name.startswith("side"), name.startswith("door")
        W = {"side40": 12.19, "side20": 6.06, "roof": 12.19}.get(name[:6].rstrip("_"), 2.44 if name != "plain" else 3.9)
        H = 2.44 if name == "roof" else 2.59
        x, y = np.meshgrid((np.arange(w) + 0.5) / w * W, (np.arange(h) + 0.5) / h * H)
        cut = (slice(y0, y0 + h), slice(x0, x0 + w))
        a, b, c, d = (np.roll(q, 311 * len(name) + 97 * x0, 1)[cut] for q in big)
        ends = np.minimum(x, W - x)
        deep = np.zeros_like(x)                                     # metres behind the frame
        dark = np.zeros_like(x)
        if name == "plain":
            pass
        elif name == "roof":
            t = (x / 0.21) % 1
            deep = -0.012 - 0.02 * np.interp(t, [0, 0.2, 0.5, 0.7, 1], [0, 1, 1, 0, 0])
            deep[(np.minimum(y, H - y) < 0.09) | (ends < 0.10)] = 0
        else:
            low, top = 0.16, 0.09
            panel = (ends > 0.13) & (y > top) & (y < H - low)
            if door:
                deep[panel] = -0.02
                ribs = np.zeros_like(x)                             # three shallow pressings in each leaf
                for q in (0.62, 1.29, 1.96):
                    ribs = np.maximum(ribs, np.clip(1 - np.abs(y - q) / 0.20, 0, 1) ** 0.3 * (np.abs(y - q) < 0.20))
                deep[panel] -= 0.022 * ribs[panel]
                gap = (np.abs(x - W / 2) < 0.018) & panel
                seal = panel & ((ends < 0.155) | (y < top + 0.025) | (y > H - low - 0.025))
                dark[gap] = 0.85
                dark[seal] = np.maximum(dark[seal], 0.65)
                deep[gap] = -0.05
            else:
                pitch, slope = 0.278, 0.07
                t = (x - W / 2) % pitch
                rib = np.interp(t, [0, 0.07, 0.07 + slope, 0.21, 0.21 + slope, pitch], [1, 1, 0, 0, 1, 1])
                deep[panel] = -0.008 - 0.036 * rib[panel]
            foot = np.clip((y - (H - 0.7)) / 0.7, 0, 1)
            if name.startswith("side20"):                           # pockets for a fork-lift
                for q in (-1.02, 1.02):
                    dark[(np.abs(x - W / 2 - q) < 0.18) & (y > H - 0.14) & (y < H - 0.03)] = 0.8
        grey = 0.80 + 2.8 * (deep + 0.02) + 0.035 * a + 0.025 * b + 0.03 * c
        # shade where the ribs lie deep under the rails; dirt low down; scratches; dents; patches of newer paint
        if side or door or name.startswith("front"):
            grey = grey - 0.06 * np.exp(-(y - 0.09).clip(0) / 0.05) * (deep < -0.004) - 0.10 * foot * (0.6 + 0.4 * a)
            streak = np.clip(noise(n, 1, 260, rng)[:h, x0:x0 + w] + 0.5 * noise(n, 1, 90, rng)[:h, x0:x0 + w] - 0.55, 0, 1) * np.exp(-1.0 * y)
            scratch = np.zeros_like(x)
            for _ in range(int(3 * W)):
                sx, sy, l, k = rng.uniform(0, W), rng.uniform(0.2, H), rng.uniform(0.15, 1.0), rng.uniform(-0.25, 0.25)
                scratch = np.maximum(scratch, (np.abs(y - sy - k * (x - sx)) < 0.008) * (np.abs(x - sx) < l / 2) * rng.uniform(0.2, 0.8))
            grey = grey - 0.10 * streak
        else:
            streak, scratch = np.clip(c - 0.2, 0, 1) * 0.6, np.zeros_like(x)
        edges = np.exp(-np.minimum(np.minimum(y, H - y), ends) / 0.12)
        flakes = np.clip((0.7 * b + 0.6 * d + 0.5 * a + 0.65 * edges - 1.02) * 5, 0, 1)
        if name == "roof":
            flakes = np.clip((0.7 * b + 0.6 * d + 0.7 * c - 0.85) * 5, 0, 1)      # roofs lose their paint in the middle
        rust = np.clip(flakes + 0.35 * streak + 0.35 * scratch, 0, 1)
        for q, k in enumerate((0.42, 0.68, 0.80)):
            rgb[q][cut] = grey * (1 - k * rust) * (1 - dark)
        nx = np.gradient(deep, W / w, axis=1)
        ny = -np.gradient(deep, H / h, axis=0)
        v = np.stack([-nx, -ny, np.ones_like(nx)])
        nrm[(slice(None),) + cut] = (v / np.linalg.norm(v, axis=0) * 0.5 + 0.5) * 255
    return rgb, nrm, 1.0


# What is written and painted on things, white on nothing (kMarks in tiler/src/industry_models.cpp knows the places): 2048 x 1024.
SIGNS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
MARKS = {"signs": (0, 0, 2016, 96), "line_a": (0, 100, 1000, 220), "line_b": (1024, 100, 1000, 220), "line_c": (0, 330, 1000, 220),
         "code_a": (1024, 330, 480, 160), "code_b": (1536, 330, 480, 160), "code_c": (1024, 500, 480, 160), "code_d": (1536, 500, 480, 160),
         "stripes": (0, 560, 512, 128), "diamond": (0, 700, 300, 300), "panel": (320, 700, 260, 300), "arrow": (600, 700, 300, 300)}


def marks():
    def font(px):
        return ImageFont.load_default(px)
    im = Image.new("L", (2048, 1024), 0)
    d = ImageDraw.Draw(im)

    def write(box, text, px, bold, spread=1.0):  # fills the height of the box as far as its width allows
        x0, y0, w, h = box
        big = Image.new("L", (len(text) * px * 2 + 40, px * 2), 0)
        ImageDraw.Draw(big).text((20, px // 4), text, 255, font=font(px), stroke_width=bold, stroke_fill=255)
        big = big.crop(big.getbbox())
        k = h / big.height
        im.paste(big.resize((min(w, int(big.width * k * spread)), h), Image.LANCZOS), (x0, y0))
    for i, c in enumerate(SIGNS):
        glyph = Image.new("L", (200, 200), 0)
        ImageDraw.Draw(glyph).text((40, 10), c, 255, font=font(130), stroke_width=7, stroke_fill=255)
        b = glyph.getbbox()
        g = glyph.crop(b).resize((max(18, min(46, int((b[2] - b[0]) * 0.72))), 84), Image.LANCZOS)
        im.paste(g, (i * 56 + (56 - g.width) // 2, 6))
    # three shipping lines that do not exist
    x, y, _, h = MARKS["line_a"]
    d.ellipse((x + 6, y + 6, x + h - 6, y + h - 6), fill=255)
    for k in range(3):
        d.line([(x + 30 + q * 20, y + 80 + k * 36 + 12 * np.sin(q * 1.2)) for q in range(9)], fill=0, width=14)
    write((x + h + 30, y + 45, 730, 130), "VELMARIS", 140, 9)
    x, y, _, h = MARKS["line_b"]
    d.polygon([(x + 10, y + h - 10), (x + 110, y + 10), (x + 210, y + h - 10)], fill=255)
    d.polygon([(x + 75, y + h - 10), (x + 110, y + 100), (x + 145, y + h - 10)], fill=0)
    write((x + h + 30, y + 45, 730, 130), "ORTANA BOX", 140, 6)
    x, y, _, h = MARKS["line_c"]
    write((x + 10, y + 10, 980, 140), "TREVOLINE", 140, 11)
    d.rectangle((x + 10, y + 170, x + 860, y + 200), fill=255)
    for name, code in (("code_a", "VLMU 482913 7"), ("code_b", "ORTU 730254 1"), ("code_c", "TRVU 915608 4"), ("code_d", "VLMU 267340 9")):
        x, y, w, _ = MARKS[name]
        write((x + 4, y + 8, w - 8, 64), code, 90, 4)
        write((x + 230, y + 92, 240, 52), "45G1" if name in ("code_a", "code_c") else "22G1", 90, 4)
    x, y, w, h = MARKS["stripes"]
    for k in range(-1, 5):
        d.polygon([(x + k * 128, y + h - 1), (x + k * 128 + 64, y + h - 1), (x + k * 128 + 192, y), (x + k * 128 + 128, y)], fill=255)
    d.rectangle((x + w, y - 2, x + w + 200, y + h + 2), fill=0)
    x, y, w, h = MARKS["diamond"]                                   # a warning sign: a flame in a square on its corner
    c, m = x + w / 2, y + h / 2
    d.polygon([(c, y + 4), (x + w - 4, m), (c, y + h - 4), (x + 4, m)], fill=255)
    d.polygon([(c, y + 22), (x + w - 22, m), (c, y + h - 22), (x + 22, m)], fill=0)
    d.polygon([(c, y + 28), (x + w - 28, m), (c, y + h - 28), (x + 28, m)], fill=255)
    d.polygon([(c - 6, m - 80), (c + 34, m - 20), (c + 44, m + 30), (c + 20, m + 62), (c - 24, m + 62), (c - 46, m + 26), (c - 26, m - 10), (c - 14, m + 8)], fill=0)
    d.rectangle((c - 52, m + 72, c + 52, m + 82), fill=0)
    x, y, w, h = MARKS["panel"]                                     # weights and measures, too small to read
    rows = np.random.default_rng(3)
    for k in range(9):
        q = x + 6
        while q < x + w - 30:
            l = int(rows.integers(14, 46))
            d.rectangle((q, y + 8 + k * 32, min(q + l, x + w - 6), y + 24 + k * 32), fill=255)
            q += l + 12
    x, y, w, h = MARKS["arrow"]
    d.polygon([(x + 150, y + 10), (x + 280, y + 150), (x + 195, y + 150), (x + 195, y + 290), (x + 105, y + 290), (x + 105, y + 150), (x + 20, y + 150)], fill=255)
    a = np.asarray(im)
    return Image.fromarray(np.stack([np.full_like(a, 235)] * 3 + [a], axis=-1), "RGBA")


SHEETS = {"container": (container, 0.6), "silo": (silo, 0.45), "tank": (tank, 0.55), "paint": (paint, 0.55),
          "shell": (shell, 0.92), "container_box": (container_box, 0.6)}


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
    marks().save(out / "marks.png", optimize=True)
    doc["materials"]["marks"] = {"file": "marks.png", "size_m": 1.0, "roughness": 0.6}
    (out / "industry.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (out / "LICENSE.txt").write_text("Drawn by tools/make_industry_textures.py, part of this project.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
