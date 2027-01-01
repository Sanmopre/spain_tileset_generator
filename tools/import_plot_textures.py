"""Build assets/textures/plots: plaster, stone, brick and blockwork for walls, planks, corrugated sheet, wire nets and leaves for fences and
hedges, ballast for tracks, film for greenhouses, and mosaic and ripples for swimming pools (tiler plots, pools, barriers, rail,
greenhouses, energy).

Sources: Poly Haven (https://polyhaven.com), CC0 1.0, downloaded once to a cache folder; the rest is computed here.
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
    "brick": {"asset": "red_brick_03", "size_m": 1.0, "colour": 0.8, "contrast": 0.9, "mean": 0.5, "roughness": 0.92},
    "wood": {"asset": "brown_planks_03", "size_m": 1.0, "colour": 0.8, "contrast": 0.9, "mean": 0.5, "roughness": 0.88},
    "gravel": {"asset": "gravel_floor_02", "size_m": 4.5, "colour": 0.7, "contrast": 1.25, "mean": 0.5, "roughness": 0.95},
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


def net(kind, px=512, size=0.4, wire=0.0030):
    """0.4 m of wire: "chain" (5 cm diamonds) or "welded" (5 x 20 cm) -> colour with alpha (0..255), one row per pixel"""
    k = 4                                                    # drawn larger, then averaged
    y, x = np.mgrid[0:px * k, 0:px * k] / (px * k) * size
    far = lambda a, gap: np.abs((a / gap + 0.5) % 1 - 0.5) * gap
    if kind == "chain":
        g = size / 8                                         # both families of wires close after the picture's width
        d = np.stack([far(x + y, g), far(x - y, g)]) / np.sqrt(2)
    else:
        d = np.stack([far(x, size / 8), far(y - size / 4, size / 2) * 0.75])
    d = d.min(0) / (wire / 2)
    shade = 0.45 + 0.55 * np.sqrt(np.clip(1 - np.minimum(d, 1) ** 2, 0, 1))
    mean = lambda a: a.reshape(px, k, px, k).mean((1, 3))
    alpha = mean((d < 1).astype(float))
    tone = np.where(alpha > 0, mean(np.where(d < 1, shade, 0)) / np.maximum(alpha, 1e-6), 0.8)
    return np.dstack([to_srgb255(tone)] * 3 + [alpha * 255]).clip(0, 255).astype(np.uint8)


def sheet(px=512, size=1.0, ribs=4):
    """1 m of trapezoidal sheet: ribs, a little dirt in the grooves -> colour (linear), normal map"""
    x = np.arange(px) / px * ribs % 1
    edge = lambda a, b: np.clip((x - a) / (b - a), 0, 1)
    h = edge(0.30, 0.42) - edge(0.78, 0.90)
    slope = (np.roll(h, -1) - np.roll(h, 1)) * px / 2 * 0.035 / size
    rng = np.random.default_rng(4)
    streak = np.convolve(np.tile(rng.standard_normal(px), 3), np.ones(9) / 9, "same")[px:2 * px]
    tone = 0.78 + 0.10 * h + 0.03 * streak
    lin = np.repeat(np.repeat(tone[None, :, None], px, 0), 3, 2)
    return bands(np.clip(lin, 0, 1)), unit_normals(np.repeat(-slope[None], px, 0), np.zeros((px, px)))


def film(px=512, seed=21):
    """3 m of stretched plastic film: long soft folds, more across than along -> normal map"""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:px, 0:px] / px * 2 * np.pi
    dx = dy = 0.0
    for _ in range(60):
        kx, ky = rng.integers(-22, 23), rng.integers(-5, 6)
        k = np.hypot(kx, ky)
        if k < 2:
            continue
        s = np.cos(kx * x + ky * y + rng.uniform(0, 2 * np.pi) + 0.8 * np.sin(ky * x + 3 * y)) / k ** 0.5
        dx, dy = dx + s * kx / k, dy + s * ky / k
    return unit_normals(-dx * 0.035, dy * 0.035)


def sprig(px=512, seed=5):
    """0.36 m of clipped twigs with their leaves, seen from outside the hedge, flat on a card -> colour with alpha"""
    rng = np.random.default_rng(seed)
    out, a = np.zeros((px, px, 3)), np.zeros((px, px))
    y, x = np.mgrid[0:px, 0:px].astype(float)
    leaves = []
    for branch in range(11):
        ang = branch * 2 * np.pi / 11 + rng.normal(0, 0.12)
        n = rng.integers(7, 10)
        for i in range(n):
            r = px * 0.42 * (i + 1) / n * rng.uniform(0.9, 1.05)
            for side in (-1, 1):
                b = ang + side * rng.uniform(0.6, 1.1)
                leaves.append((px / 2 + r * np.cos(ang), px / 2 - r * np.sin(ang), b, rng.uniform(34, 50), rng.random()))
    for _ in range(90):
        r, ang = px * 0.44 * rng.random() ** 0.7, rng.uniform(0, 2 * np.pi)
        leaves.append((px / 2 + r * np.cos(ang), px / 2 - r * np.sin(ang), rng.uniform(0, 2 * np.pi), rng.uniform(32, 46), rng.random()))
    order = rng.permutation(len(leaves))
    for rank, i in enumerate(order):
        cx, cy, b, l, q = leaves[i]
        cx, cy = cx + np.cos(b) * l * 0.5, cy - np.sin(b) * l * 0.5
        if not (l < cx < px - l and l < cy < px - l):
            continue
        u, v = ((x - cx) * np.cos(b) - (y - cy) * np.sin(b)) / (l * 0.55), ((x - cx) * np.sin(b) + (y - cy) * np.cos(b)) / (l * 0.27)
        leaf = np.abs(v) < 1 - np.abs(u) ** 2.2
        tone = (0.45 + 0.55 * rank / len(order)) * (0.8 + 0.4 * q)
        c = np.array([0.78, 1.05, 0.5]) * tone * 0.62 + np.array([0.12, 0.05, 0]) * (q > 0.9)
        shade = 1 + 0.30 * (np.abs(v) < 0.09) - 0.18 * np.clip(v, 0, 1)
        out[leaf], a[leaf] = c * shade[leaf][:, None], 1
    out[a == 0] = out[a > 0].mean(0)
    return np.dstack([to_srgb255(out.clip(0, 1)), a * 255]).clip(0, 255).astype(np.uint8)


def litter(px=1024, size_m=8.0, seed=8):
    """8 m of tipped household waste: bags, sheets, boards and scraps on top of each other -> colour (linear), normal map"""
    from PIL import Image, ImageDraw, ImageFilter
    rng = np.random.default_rng(seed)
    tones = np.array([(214, 212, 205), (188, 186, 178), (150, 140, 122), (122, 98, 70), (160, 128, 88), (38, 38, 40), (62, 66, 70), (70, 96, 138), (96, 128, 150), (78, 110, 82),
                      (150, 62, 50), (190, 160, 78), (110, 104, 94), (92, 82, 68)])
    often = np.array([16, 14, 12, 10, 7, 9, 7, 4, 4, 3, 2, 2, 12, 12.0])
    colour, height = Image.new("RGB", (px, px), (88, 78, 64)), Image.new("F", (px, px), 0.0)
    for i in range(5200):
        big = 1 - i / 5200
        l = px / size_m * rng.uniform(0.08, 0.26 + 0.54 * big)
        w, x, y, a = l * rng.uniform(0.15, 0.95), rng.uniform(0, px), rng.uniform(0, px), rng.uniform(0, np.pi)
        n = int(rng.integers(4, 9))
        t = np.sort(rng.uniform(0, 2 * np.pi, n))
        ring = np.column_stack([np.cos(t) * l / 2, np.sin(t) * w / 2]) if n > 4 else np.array([(-l, -w), (l, -w), (l, w), (-l, w)]) / 2 * rng.uniform(0.75, 1.0, (4, 1))
        ring = ring @ np.array([[np.cos(a), np.sin(a)], [-np.sin(a), np.cos(a)]])
        c = tones[rng.choice(len(tones), p=often / often.sum())] * rng.uniform(0.6, 1.05)
        z, off = float(rng.uniform(0, 1)), max(1.5, l * 0.05)
        for dx in (-px, 0, px):
            for dy in (-px, 0, px):
                if not (-l < x + dx < px + l and -l < y + dy < px + l):
                    continue
                q = ring + (x + dx, y + dy)
                ImageDraw.Draw(colour, "RGBA").polygon([tuple(v) for v in q + off], fill=(18, 16, 14, 120))                  # (its shade)
                ImageDraw.Draw(colour).polygon([tuple(v) for v in q], fill=tuple(int(v) for v in c))
                ImageDraw.Draw(height).polygon([tuple(v) for v in q], fill=z)
                if n > 4:                                       # a bag: a lighter back and folds
                    ImageDraw.Draw(colour).polygon([tuple(v) for v in (ring * 0.55 - off * 0.6) + (x + dx, y + dy)], fill=tuple(int(min(255, v * 1.18 + 6)) for v in c))
                    ImageDraw.Draw(height).polygon([tuple(v) for v in (ring * 0.55) + (x + dx, y + dy)], fill=z + 0.35)
    lin = bands(srgb_to_linear(np.asarray(colour, float)))
    h = np.asarray(height)
    h = np.fft.ifft2(np.fft.fft2(h) * np.exp(-((np.fft.fftfreq(px)[:, None] ** 2 + np.fft.fftfreq(px)[None] ** 2) * 2 * (np.pi * 1.6) ** 2))).real
    dx, dy = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) / 2, (np.roll(h, -1, 0) - np.roll(h, 1, 0)) / 2
    return lin, unit_normals(-dx * 2.6, dy * 2.6)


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
    doc = {"source": "Poly Haven (polyhaven.com), CC0 1.0; nets, sprig, sheet, film, mosaic, foliage, litter and ripples computed by tools/import_plot_textures.py", "materials": {}}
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
    from PIL import Image
    for key, picture, size in (("wire_mesh#chain", net("chain"), 0.4), ("wire_mesh#welded", net("welded"), 0.4), ("vegetation#sprig", sprig(), 1.0)):
        file = key.split("#")[1] + ".png"
        Image.fromarray(picture).save(args.out / file, optimize=True)
        doc["materials"][key] = {"file": file, "normal_file": "", "size_m": size, "roughness": 0.7 if "wire" in key else 0.75}
    colour, normal = sheet()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "sheet.jpg", quality=90)
    write_jpg(normal, args.out / "sheet_n.jpg", quality=92)
    doc["materials"]["metal_sheet"] = {"file": "sheet.jpg", "normal_file": "sheet_n.jpg", "size_m": 1.0, "roughness": 0.5}
    write_jpg(film(), args.out / "film_n.jpg", quality=92)
    doc["materials"]["plastic_film"] = {"file": "", "normal_file": "film_n.jpg", "size_m": 3.0, "roughness": 0.3}
    colour, normal = mosaic()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "mosaic.jpg", quality=90)
    write_jpg(normal, args.out / "mosaic_n.jpg", quality=92)
    doc["materials"]["porcelain"] = {"file": "mosaic.jpg", "normal_file": "mosaic_n.jpg", "size_m": 0.8, "roughness": 0.25}
    colour, normal = foliage()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "foliage.jpg", quality=88)
    write_jpg(normal, args.out / "foliage_n.jpg", quality=88)
    doc["materials"]["vegetation"] = {"file": "foliage.jpg", "normal_file": "foliage_n.jpg", "size_m": 1.2, "roughness": 0.75}
    colour, normal = litter()
    write_jpg(np.clip(to_srgb255(colour), 0, 255), args.out / "litter.jpg", quality=86)
    write_jpg(normal, args.out / "litter_n.jpg", quality=88)
    doc["materials"]["gravel#litter"] = {"file": "litter.jpg", "normal_file": "litter_n.jpg", "size_m": 8.0, "roughness": 0.85}
    write_jpg(ripples(), args.out / "ripples_n.jpg", quality=94)
    doc["materials"]["water"] = {"file": "", "normal_file": "ripples_n.jpg", "size_m": 4.0, "roughness": 0.03}
    (args.out / "plots.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (args.out / "LICENSE.txt").write_text(
        "Made by tools/import_plot_textures.py from Poly Haven textures (https://polyhaven.com), CC0 1.0 Universal\n"
        "(public domain dedication).\n\n" + "\n".join(f"  {m['asset']}: {m['url']}" for m in doc["materials"].values() if "asset" in m)
        + "\n\nThe nets, the sprig, the sheet, the film, the mosaic, the foliage, the litter and the ripples are computed by the script.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
