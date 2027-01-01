"""Materials and pictures of tools/make_model_assets.py. Tiling pictures are scans of Poly Haven (CC0) or made here from noise; signs,
labels, posters and screens share one picture (print.jpg), drawn here."""
from __future__ import annotations

import json
import math
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[2]
GEN = ROOT / "external" / "blender_procedural_generation"
FONTS = GEN / "assets" / "fonts"
CACHE = ROOT / "tools" / "models" / "cache"          # downloads, not in the repository


def lin(c): c = np.asarray(c, float) / 255; return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4).round(4).tolist()


# ------------------------------------------------------------------ materials
# picture: a name of TILES (metres that one copy covers: size); color: sRGB, multiplied with the picture; surface: tiler/src/materials.cpp
def _m(surface, color=(255, 255, 255), rough=.5, metal=0.0, picture=None, size=1.0, **kw):
    return dict(surface=surface, factor=lin(color), rough=rough, metal=metal, picture=picture, size=size, **kw)


def _paint(*c, rough=.42): return _m("painted_metal", c, rough, 0.0, "paint", 1.9)
def _plastic(*c, rough=.55): return _m("plastic", c, rough, 0.0, "grain", .7)


MATERIALS = {
    "steel": _m("steel", (205, 208, 210), .48, .75, "zinc", 1.1),
    "steel_dark": _m("steel", (120, 122, 124), .55, .7, "zinc", 1.1),
    "steel_far": _m("steel", (150, 153, 155), .6, .5),                     # (without a picture: bars thinner than a pixel)
    "inox": _m("steel", (190, 192, 194), .30, .9, "zinc", .4),
    "alu": _m("aluminium", (200, 202, 204), .40, .8),
    "iron": _m("painted_metal", (44, 45, 47), .52, .3, "cast", .5),
    "iron_green": _m("painted_metal", (34, 66, 50), .5, .2, "cast", .5),
    "copper": _m("steel", (150, 92, 66), .45, .9),
    "conductor": _m("aluminium", (120, 122, 124), .55, .5),
    "cable": _m("rubber", (26, 26, 27), .65),
    "rubber": _m("rubber", (30, 30, 31), .85, 0, "grain", .4),
    "hole": _m("plastic", (9, 9, 10), .9),
    "white": _paint(232, 232, 228), "light_grey": _paint(186, 189, 188), "grey": _paint(134, 138, 140), "anthracite": _paint(58, 61, 65),
    "black": _paint(28, 29, 31), "red": _paint(186, 28, 30), "blue": _paint(24, 72, 150), "yellow": _paint(238, 190, 20), "green": _paint(38, 92, 58),
    "correos": _paint(250, 196, 16), "machine_green": _paint(110, 126, 114), "turbine_white": _paint(228, 230, 230, rough=.38), "orange": _paint(224, 98, 24),
    "p_green": _plastic(30, 104, 58), "p_blue": _plastic(24, 78, 148), "p_yellow": _plastic(240, 188, 18), "p_dark": _plastic(52, 60, 56), "p_grey": _plastic(112, 118, 118),
    "p_brown": _plastic(108, 70, 40), "p_black": _plastic(30, 31, 32), "p_white": _plastic(224, 225, 222), "p_orange": _plastic(232, 92, 20),
    "porcelain": _m("porcelain", (96, 52, 34), .18), "glass_insulator": _m("glass", (118, 160, 150), .12), "polymer": _m("rubber", (122, 126, 130), .6),
    "glass": _m("glass", (34, 42, 44), .06, .1), "pane": _m("glass", (176, 200, 200), .05, 0, alpha=.22),
    "bulb": _m("light", (255, 246, 226), .25), "lens_red": _m("glass", (190, 20, 16), .2), "lens_amber": _m("glass", (232, 140, 12), .2), "lens_green": _m("glass", (18, 160, 84), .2),
    "lens_off_red": _m("glass", (74, 14, 12), .25), "lens_off_amber": _m("glass", (92, 58, 12), .25), "lens_off_green": _m("glass", (12, 60, 38), .25),
    "planks": _m("wood", (216, 206, 194), .8, 0, "planks", 1.6), "slats": _m("wood", (214, 172, 132), .7, 0, "timber", .8, fibres=True), "timber": _m("wood", (178, 146, 116), .85, 0, "timber", 1.0, fibres=True), "pole_wood": _m("wood", (112, 116, 116), .9, 0, "timber", 1.0, fibres=True),
    "concrete": _m("concrete", (236, 234, 228), .88, 0, "concrete", 2.2), "concrete_dark": _m("concrete", (170, 167, 160), .9, 0, "concrete", 2.2),
    "concrete_far": _m("concrete", (168, 165, 158), .9),
    "granite": _m("stone", (236, 234, 230), .72, 0, "granite", 1.1), "tiles": _m("roof_tile", (255, 255, 255), .85, 0, "tiles", 2.0),
    "water": _m("glass", (30, 58, 60), .04, 0), "bitumen": _m("asphalt", (70, 70, 72), .9, 0, "concrete", 2.0),
    "print": _m("painted_metal", (255, 255, 255), .45, 0, "print"), "signs": _m("painted_metal", (255, 255, 255), .45, 0, "signs"), "screen": _m("glass", (255, 255, 255), .12, 0, "print"),
    "cells": _m("solar_panel", (255, 255, 255), .16, .15, "cells", 1.0), "sheet": _m("metal_sheet", (214, 216, 214), .45, .3, "sheet", 1.2),
    "brick": _m("brick", (226, 218, 210), .9, 0, "brick", 1.5), "gravel": _m("gravel", (150, 146, 138), .95),
    "render": _m("plaster", (226, 219, 204), .93, 0, "grain", .9), "render_dark": _m("plaster", (150, 146, 138), .93, 0, "grain", .9), "brass": _m("steel", (170, 140, 80), .35, .9), "conservator": _paint(150, 156, 154), "radome": _plastic(206, 208, 206, rough=.45),
    "rail_rust": _m("steel", (112, 82, 62), .75, .25, "cast", .5), "sleeper_wood": _m("wood", (92, 80, 68), .92, 0, "timber", 1.0, fibres=True), "sleeper_wood_far": _m("wood", (56, 48, 40), .92),
    "farm_green": _paint(34, 84, 44), "farm_cream": _paint(214, 196, 120), "red_oxide": _paint(136, 54, 38), "wrap": _m("plastic", (206, 214, 204), .32, 0, "grain", .7),
    "straw": _m("vegetation", (255, 255, 255), .92, 0, "straw", .9), "drystone": _m("stone", (255, 255, 255), .95, 0, "drystone", 2.0),
    "soot": _m("concrete", (30, 28, 27), .95),
    # cemeteries, beaches, salt pans, ski lifts (places.py)
    "marble": _m("stone", (232, 230, 226), .35, 0, "granite", 2.4), "marble_dark": _m("stone", (92, 92, 96), .3, 0, "granite", 2.4), "sandstone": _m("stone", (222, 196, 152), .9, 0, "granite", 1.6),
    "limewash": _m("plaster", (250, 248, 242), .95, 0, "grain", 1.6),
    "cloth_white": _m("plastic", (236, 234, 226), .95), "cloth_blue": _m("plastic", (28, 92, 168), .95), "cloth_red": _m("plastic", (196, 44, 40), .95), "cloth_yellow": _m("plastic", (240, 196, 52), .95),
    "cloth_green": _m("plastic", (44, 138, 96), .95), "cloth_orange": _m("plastic", (236, 122, 40), .95), "flower_red": _m("vegetation", (206, 36, 52), .95), "flower_yellow": _m("vegetation", (244, 200, 60), .95),
    "flower_white": _m("vegetation", (240, 236, 232), .95), "leaves": _m("vegetation", (58, 92, 44), .95),
    # what moves by itself in clients that know how (docs/guide/moving.md: the kinds and their numbers); without them it stands still
    "flag": _m("plastic", (255, 255, 255), .8, 0, "print", motion=("flag", 1.7)),
    "jet": _m("glass", (176, 200, 200), .05, 0, alpha=.45, motion=("jet", 1.6)), "ripples": _m("glass", (30, 58, 60), .04, 0, motion=("ripples",)),
    "flue": _m("concrete", (16, 15, 15), .95, motion=("smoke",)),
    "signal_red": _m("glass", (190, 20, 16), .2, motion=("signal", 0)), "signal_amber": _m("glass", (92, 58, 12), .25, motion=("signal", 1)), "signal_green": _m("glass", (12, 60, 38), .25, motion=("signal", 2)),
    "signal_stop": _m("glass", (74, 14, 12), .25, motion=("signal", 3)), "signal_walk": _m("glass", (18, 160, 84), .2, motion=("signal", 4)),
}
# scans: Poly Haven name, pixels, tone (multiplier, or None), share of its own colour that is kept
SCANS = {"drystone": ("stacked_stone_wall", 1024), "planks": ("brown_planks_03", 1024), "timber": ("fine_grained_wood", 512), "concrete": ("concrete_floor_02", 1024), "tiles": ("clay_roof_tiles", 1024), "sheet": ("box_profile_metal_sheet", 512), "brick": ("red_brick_03", 1024)}


# ------------------------------------------------------------------ tiling pictures
def noise(n, scale, seed, power=1.0):
    """periodic noise, 0..1; scale: pixels of its blobs"""
    f = np.fft.fft2(np.random.default_rng(seed).standard_normal((n, n))); k = np.hypot(*np.meshgrid(np.fft.fftfreq(n), np.fft.fftfreq(n)))
    a = np.fft.ifft2(f * np.exp(-(k * scale * 2.4) ** 2)).real; lo, hi = np.percentile(a, (1, 99)); return np.clip((a - lo) / (hi - lo), 0, 1) ** power


def normal_map(h, strength):
    dx, dy = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * strength, (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * strength; l = np.sqrt(dx * dx + dy * dy + 1)
    return np.stack([-dx / l, dy / l, 1 / l], 2) * .5 + .5


def fetch(kind, name, key, res="1k"):
    out = CACHE / f"{name}_{key}.jpg"
    if not out.exists():
        req = lambda u: urllib.request.urlopen(urllib.request.Request(u, headers={"User-Agent": "procedural-model-asset-fetch/1.0"}))
        f = json.load(req(f"https://api.polyhaven.com/files/{name}"))[key]; out.parent.mkdir(parents=True, exist_ok=True); out.write_bytes(req(f[res]["jpg"]["url"]).read()); print("downloaded", out.name)
    return out


def tile(name):
    """-> (colour, normal) of a tiling picture, floats 0..1; colour or normal may be None"""
    if name == "zinc":                                                   # hot-dip galvanising: crystals of slightly different grey
        n = 512; rng = np.random.default_rng(4); p = rng.random((420, 2)) * n; g = rng.normal(0, 1, 420); y, x = np.mgrid[0:n, 0:n]; best = np.full((n, n), 1e9); who = np.zeros((n, n), int)
        for i, (a, b) in enumerate(p):
            dx, dy = np.abs(x - a), np.abs(y - b); d = np.minimum(dx, n - dx) ** 2 + np.minimum(dy, n - dy) ** 2; m = d < best; best[m] = d[m]; who[m] = i
        a = .86 + .035 * g[who] + .05 * (noise(n, 60, 1) - .5) - .10 * (noise(n, 5, 2) > .9)
        return np.clip(np.repeat(a[..., None], 3, 2) * [1, 1, 1.01], 0, 1), normal_map(noise(n, 5, 3) + .3 * g[who] / 3, .35)
    if name == "paint":                                                  # orange peel, dust, some scratches and chips
        n = 512; a = .95 + .07 * (noise(n, 70, 11) - .5) - .16 * noise(n, 26, 12, 3.0) * noise(n, 120, 13); im = Image.new("L", (n, n), 0); d = ImageDraw.Draw(im); rng = np.random.default_rng(6)
        for _ in range(60):
            x, y = rng.integers(20, n - 90, 2); t = rng.uniform(0, 6.28); l = rng.uniform(8, 60); d.line([x, y, x + math.cos(t) * l, y + abs(math.sin(t)) * l], fill=int(rng.integers(40, 170)))
        a = a - np.asarray(im.filter(ImageFilter.GaussianBlur(.6)), float) / 255 * .22
        return np.clip(a[..., None] * [1, .99, .975], 0, 1), normal_map(noise(n, 4, 14), .14)
    if name == "grain":
        n = 256; a = .93 + .10 * (noise(n, 40, 21) - .5) - .10 * noise(n, 14, 22, 2.5); return np.clip(a[..., None] * [1, .995, .985], 0, 1), normal_map(noise(n, 1.8, 23), .28)
    if name == "cast":
        n = 256; a = .90 + .2 * (noise(n, 24, 31) - .5) - .15 * noise(n, 6, 32, 3); return np.clip(a[..., None] * [1, .985, .96], 0, 1), normal_map(noise(n, 2.6, 33), .42)
    if name == "granite":                                                # grains of quartz, feldspar and mica
        n = 512; f, m = noise(n, 2.4, 41), noise(n, 2.0, 42); a = .74 + .12 * (f - .5) + .06 * (noise(n, 50, 43) - .5); a = np.where(m > .86, a * .62, a); a = np.where(noise(n, 2.6, 44) > .9, a * 1.16, a)
        return np.clip(a[..., None] * [1.01, 1, .985], 0, 1), normal_map(noise(n, 2.4, 45), .5)
    if name == "straw":                                                  # stalks lying mostly along the bale
        n = 512; im = Image.new("RGB", (n, n), (150, 122, 66)); h = Image.new("L", (n, n), 0); d, e = ImageDraw.Draw(im), ImageDraw.Draw(h); rng = np.random.default_rng(8)
        for i in range(9000):
            x, y = rng.uniform(0, n, 2); t = rng.normal(0, .55); l = rng.uniform(14, 60); k = rng.uniform(.62, 1.12) * (.55 + .45 * i / 9000); c = np.array([222, 190, 120]) * k * [1, rng.uniform(.95, 1.02), rng.uniform(.82, 1.05)]
            for ox in (-n, 0, n):
                for oy in (-n, 0, n):
                    q = [x + ox, y + oy, x + ox + math.cos(t) * l, y + oy + math.sin(t) * l]
                    if max(q[0], q[2]) < 0 or min(q[0], q[2]) > n or max(q[1], q[3]) < 0 or min(q[1], q[3]) > n: continue
                    w = 2 if i % 3 else 3; d.line(q, fill=tuple(int(min(255, v)) for v in c), width=w); e.line(q, fill=int(60 + 190 * i / 9000), width=w)
        return np.asarray(im, float) / 255, normal_map(np.asarray(h.filter(ImageFilter.GaussianBlur(.8)), float) / 255, 1.1)
    if name == "cells":                                                  # one module, 1.13 x 2.28 m: 6 x 24 half cells, busbars, frame; u across, v up the slope
        W, H = 512, 1024; im = Image.new("RGB", (W, H), (196, 200, 203)); d = ImageDraw.Draw(im); rng = np.random.default_rng(3); d.rectangle([14, 14, W - 15, H - 15], fill=(152, 158, 164))
        cw, ch = (W - 36) / 6, (H - 48) / 24
        for i in range(6):
            for j in range(24):
                x, y = 18 + i * cw, 18 + j * ch + (12 if j > 11 else 0); s = rng.integers(-3, 4); c = (15 + s, 23 + s, 44 + s * 2)
                q = 5; d.polygon([(x + q, y + 1), (x + cw - q - 1, y + 1), (x + cw - 2, y + q), (x + cw - 2, y + ch - 2), (x + 1, y + ch - 2), (x + 1, y + q)] if j % 2 == 0 else
                                 [(x + 1, y + 1), (x + cw - 2, y + 1), (x + cw - 2, y + ch - q), (x + cw - q - 1, y + ch - 2), (x + q, y + ch - 2), (x + 1, y + ch - q)], fill=c)
                for b in range(1, 10): d.line([x + b * cw / 10, y + 1, x + b * cw / 10, y + ch - 2], fill=(74, 82, 98))
        return np.asarray(im, float) / 255, None
    src, n = SCANS[name]; c = Image.open(fetch("texture", src, "Diffuse")).convert("RGB").resize((n, n), Image.LANCZOS); m = Image.open(fetch("texture", src, "nor_gl")).convert("RGB").resize((n, n), Image.LANCZOS)
    a = np.asarray(c, float) / 255; grey = {"concrete": .3, "sheet": .15, "drystone": .38}.get(name, 1.0); a = a.mean(2, keepdims=True) * (1 - grey) + a * grey
    if name == "timber": a = a.mean((0, 1)) + (a - a.mean((0, 1))) * 1.1; a = a / a.mean() * .62; a = a * .55 + a.mean(2, keepdims=True) * .45
    if name == "concrete": a = a.mean((0, 1)) + (a - a.mean((0, 1))) * .55
    if name == "drystone": a = a / a.mean((0, 1)) * [.52, .49, .44]
    if name in ("concrete", "sheet"): a = a / a.mean((0, 1)) * {"concrete": .72, "sheet": .82}[name]
    return np.clip(a, 0, 1), np.asarray(m, float) / 255


# ------------------------------------------------------------------ the printed picture
S = 2048
RED, WHITE, BLACK, SIGN_BLUE = (190, 20, 26), (240, 240, 238), (20, 20, 20), (12, 74, 152)
CELLS = {}                                                              # name -> (x, y, w, h)


def cell(name):
    x, y, w, h = CELLS[name]; m = 1.0; return (x + m) / S, 1 - (y + h - m) / S, (x + w - m) / S, 1 - (y + m) / S


def font(name, size): return ImageFont.truetype(str(FONTS / f"{name}.ttf"), size)


def fit(d, box, text, name, color, size=400):
    x0, y0, x1, y1 = box; f = font(name, 100); b = d.textbbox((0, 0), text, font=f); s = min(size, 100 * (x1 - x0) / max(b[2] - b[0], 1), 100 * (y1 - y0) / max(b[3] - b[1], 1)); f = font(name, max(6, int(s)))
    b = d.textbbox((0, 0), text, font=f); d.text(((x0 + x1 - b[2] + b[0]) / 2 - b[0], (y0 + y1 - b[3] + b[1]) / 2 - b[1]), text, font=f, fill=color)


def ring(text=None, inside=WHITE, border=RED, color=BLACK, w=300):
    im = Image.new("RGB", (w, w), border); d = ImageDraw.Draw(im); q = int(w * .115) if inside == WHITE else int(w * .04); d.ellipse([q, q, w - q, w - q], fill=inside)
    if text: fit(d, (w * .2, w * .27, w * .8, w * .73), text, "montserrat", color)
    return im, d


def recycle(d, x, y, r, color, w):
    for k in range(3):
        a = -90 + k * 120; d.arc([x - r, y - r, x + r, y + r], a + 18, a + 100, fill=color, width=w); t = math.radians(a + 108); p = (x + math.cos(t) * r, y + math.sin(t) * r); q = t + math.pi / 2
        d.polygon([(p[0] + math.cos(q + s) * w * 1.5, p[1] + math.sin(q + s) * w * 1.5) for s in (0, 2.1, 4.2)], fill=color)


def label(text, back, icon=None, w=360, h=250, color=WHITE):
    im = Image.new("RGB", (w, h), back); d = ImageDraw.Draw(im); d.rectangle([8, 8, w - 9, h - 9], outline=color, width=4); fit(d, (24, h * .70, w - 24, h * .90), text, "oswald", color); recycle(d, w / 2, h * .37, h * .20, color, 12); return im


def drawn():
    """name -> picture"""
    P = {}; O = {}
    im = Image.new("RGB", (400, 400), RED); d = ImageDraw.Draw(im); k = lambda r: [(200 + r * math.cos(math.pi / 8 + i * math.pi / 4), 200 + r * math.sin(math.pi / 8 + i * math.pi / 4)) for i in range(8)]
    d.rectangle([0, 0, 400, 400], fill=WHITE); d.polygon(k(200), fill=RED); fit(d, (58, 130, 342, 270), "STOP", "oswald", WHITE); P["stop"] = im
    im = Image.new("RGB", (460, 400), RED); d = ImageDraw.Draw(im); d.polygon([(78, 45), (382, 45), (230, 312)], fill=WHITE); P["give_way"] = im
    im = Image.new("RGB", (460, 400), RED); d = ImageDraw.Draw(im); d.polygon([(230, 88), (78, 355), (382, 355)], fill=WHITE); d.rounded_rectangle([218, 165, 242, 275], 12, fill=BLACK); d.ellipse([216, 296, 244, 324], fill=BLACK); P["danger"] = im
    for v in (20, 30, 40, 50, 60, 70, 80, 90, 100, 120): P[f"limit_{v}"] = ring(str(v))[0]
    im, d = ring(inside=RED); d.rectangle([54, 122, 246, 178], fill=WHITE); P["no_entry"] = im
    im, d = ring(inside=SIGN_BLUE, border=RED); q = 34; d.ellipse([q, q, 300 - q, 300 - q], fill=SIGN_BLUE); d.line([70, 70, 230, 230], fill=RED, width=32); P["no_parking"] = im
    im, d = ring(inside=SIGN_BLUE, border=WHITE); d.polygon([(150, 52), (222, 138), (180, 138), (180, 246), (120, 246), (120, 138), (78, 138)], fill=WHITE); P["ahead"] = im
    im = Image.new("RGB", (300, 300), SIGN_BLUE); d = ImageDraw.Draw(im); d.rectangle([7, 7, 292, 292], outline=WHITE, width=5); d.polygon([(150, 38), (262, 250), (38, 250)], fill=WHITE)      # crossing
    for i in range(5): d.polygon([(78 + i * 32, 236), (92 + i * 32, 236), (100 + i * 23, 206), (92 + i * 23, 206)], fill=BLACK)
    d.ellipse([146, 88, 164, 106], fill=BLACK); d.line([152, 108, 146, 152], fill=BLACK, width=15); d.line([146, 150, 124, 200], fill=BLACK, width=10); d.line([147, 150, 170, 198], fill=BLACK, width=10); d.line([150, 114, 124, 138], fill=BLACK, width=7); d.line([152, 114, 176, 136], fill=BLACK, width=7); P["crossing"] = im
    im = Image.new("RGB", (300, 420), (10, 82, 160)); d = ImageDraw.Draw(im); d.rounded_rectangle([75, 40, 225, 205], 22, fill=WHITE); d.rectangle([92, 62, 208, 128], fill=(10, 82, 160)); d.ellipse([92, 146, 116, 170], fill=(10, 82, 160)); d.ellipse([184, 146, 208, 170], fill=(10, 82, 160))
    d.rectangle([90, 200, 118, 222], fill=WHITE); d.rectangle([182, 200, 210, 222], fill=WHITE); fit(d, (40, 245, 260, 300), "BUS", "montserrat", WHITE)
    for i, (n, c) in enumerate((("3", (222, 60, 40)), ("12", (40, 150, 80)), ("C2", (240, 170, 20)))): d.rounded_rectangle([28 + i * 84, 330, 102 + i * 84, 392], 8, fill=c); fit(d, (38 + i * 84, 342, 92 + i * 84, 380), n, "montserrat", WHITE)
    P["bus"] = im
    rng = np.random.default_rng(5)
    im = Image.new("RGB", (300, 420), (246, 246, 242)); d = ImageDraw.Draw(im); d.rectangle([0, 0, 300, 52], fill=(10, 82, 160)); fit(d, (14, 10, 286, 42), "HORARIOS  LINEA 3", "oswald", WHITE)
    for r in range(17): d.rectangle([12, 64 + r * 20, 40, 78 + r * 20], fill=(10, 82, 160)); d.text((18, 63 + r * 20), f"{r + 6:02d}", font=font("montserrat", 12), fill=WHITE); [d.text((52 + 34 * c, 63 + r * 20), f"{(c * 9 + r * 7) % 60:02d}", font=font("montserrat", 12), fill=(50, 50, 52)) for c in range(7)]
    P["timetable"] = im
    im = Image.new("RGB", (640, 440), (232, 224, 198)); a = noise(512, 60, 8); a = np.asarray(Image.fromarray((a * 255).astype(np.uint8)).resize((640, 440)), float) / 255; g = np.zeros((440, 640, 3)); g[:] = (226, 220, 190)
    g = np.where(a[..., None] > .55, (186, 206, 152), g); g = np.where(a[..., None] > .72, (150, 184, 124), g); con = (np.abs((a * 14) % 1 - .5) < .05)[..., None]; g = np.where(con, g * .82, g); im = Image.fromarray(g.astype(np.uint8)); d = ImageDraw.Draw(im)
    x = np.linspace(20, 620, 40); d.line([(u, 250 + 70 * math.sin(u / 70) + 20 * math.sin(u / 23)) for u in x], fill=(90, 150, 200), width=7); d.line([(u, 180 + 60 * math.sin(u / 110 + 2)) for u in x], fill=(250, 210, 80), width=6)
    for c, q in (((200, 40, 40), 1), ((40, 90, 190), 2.4)): d.line([(320 + (120 + 40 * math.sin(3 * t + q)) * math.cos(t) * q * .7, 260 + (90 + 25 * math.sin(2 * t)) * math.sin(t)) for t in np.linspace(0, 6.28, 60)], fill=c, width=4)
    d.rectangle([0, 0, 640, 62], fill=(66, 88, 52)); fit(d, (20, 12, 620, 50), "SENDEROS Y ENTORNO NATURAL", "oswald", (240, 236, 214)); d.rectangle([462, 300, 628, 428], fill=(246, 242, 226), outline=(66, 88, 52), width=3)
    for i in range(5): d.line([474, 322 + i * 21, 500, 322 + i * 21], fill=[(200, 40, 40), (40, 90, 190), (250, 190, 40), (90, 150, 200), (60, 120, 60)][i], width=5); d.line([510, 322 + i * 21, 510 + int(rng.integers(50, 105)), 322 + i * 21], fill=(90, 90, 84), width=5)
    P["map"] = im
    for i, (t, km) in enumerate((("CASTILLO", "2,4 km"), ("FUENTE VIEJA", "0,8 km"), ("MIRADOR", "3,1 km"))): im = Image.new("RGB", (440, 90), (52, 84, 46)); d = ImageDraw.Draw(im); d.rectangle([5, 5, 434, 84], outline=(236, 232, 210), width=3); fit(d, (24, 24, 270, 66), t, "montserrat", (240, 238, 220)); fit(d, (300, 28, 410, 62), km, "montserrat", (250, 210, 60)); P[f"way_{i}"] = im
    P["l_glass"] = label("VIDRIO", (28, 110, 58)); P["l_paper"] = label("PAPEL Y CARTON", (20, 74, 152)); P["l_pack"] = label("ENVASES", (228, 172, 10), color=(40, 38, 30)); P["l_waste"] = label("RESTO", (72, 80, 76)); P["l_bio"] = label("ORGANICA", (120, 76, 40))
    im = Image.new("RGB", (300, 300), (250, 198, 16)); d = ImageDraw.Draw(im); n = (18, 44, 110); d.ellipse([70, 60, 230, 220], outline=n, width=20); d.polygon([(130, 140), (240, 88), (240, 196)], fill=n); d.rectangle([110, 20, 190, 44], fill=n); [d.rectangle([110 + i * 32, 6, 126 + i * 32, 24], fill=n) for i in range(3)]; fit(d, (30, 240, 270, 284), "CARTAS", "montserrat", n); P["post"] = im
    im = Image.new("RGB", (300, 360), (244, 244, 240)); d = ImageDraw.Draw(im); fit(d, (20, 18, 280, 50), "RECOGIDAS", "montserrat", (18, 44, 110)); [d.line([24, 80 + i * 24, 24 + int(rng.integers(120, 250)), 80 + i * 24], fill=(90, 92, 96), width=5) for i in range(11)]; P["notice"] = im
    im = Image.new("RGB", (240, 330), (14, 40, 66)); d = ImageDraw.Draw(im); d.rounded_rectangle([20, 24, 220, 110], 10, fill=(24, 120, 170)); fit(d, (36, 44, 204, 90), "22 kW", "montserrat", WHITE); d.polygon([(130, 130), (84, 214), (118, 214), (106, 284), (160, 190), (124, 190)], fill=(120, 230, 120)); d.rounded_rectangle([20, 296, 220, 314], 6, fill=(120, 230, 120)); P["ev_screen"] = im
    im = Image.new("RGB", (300, 300), (22, 132, 82)); d = ImageDraw.Draw(im); d.ellipse([40, 40, 260, 260], outline=WHITE, width=14); d.polygon([(166, 70), (100, 164), (146, 164), (132, 232), (200, 134), (152, 134)], fill=WHITE); P["ev"] = im
    im = Image.new("RGB", (300, 220), (12, 60, 130)); d = ImageDraw.Draw(im); fit(d, (20, 20, 280, 110), "TELEFONO", "montserrat", WHITE); d.arc([70, 120, 230, 260], 200, 340, fill=WHITE, width=26); d.rounded_rectangle([62, 168, 104, 206], 8, fill=WHITE); d.rounded_rectangle([196, 168, 238, 206], 8, fill=WHITE); P["phone"] = im
    im = Image.new("RGB", (200, 200), (180, 182, 184)); d = ImageDraw.Draw(im); [[d.rounded_rectangle([34 + 46 * i, 16 + 44 * j, 70 + 46 * i, 48 + 44 * j], 6, fill=(60, 62, 66)), fit(d, (44 + 46 * i, 22 + 44 * j, 60 + 46 * i, 42 + 44 * j), "123456789*0#"[j * 3 + i], "montserrat", WHITE)] for i in range(3) for j in range(4)]; P["keys"] = im
    im = Image.new("RGB", (180, 180), (250, 206, 10)); d = ImageDraw.Draw(im); d.polygon([(90, 14), (170, 162), (10, 162)], outline=BLACK, fill=(250, 206, 10), width=9); d.polygon([(98, 44), (72, 104), (90, 104), (80, 146), (112, 88), (92, 88)], fill=BLACK); P["volt"] = im
    im = Image.new("RGB", (512, 40), WHITE); d = ImageDraw.Draw(im); [d.polygon([(i * 64, 0), (i * 64 + 32, 0), (i * 64 + 32, 40), (i * 64, 40)], fill=RED) for i in range(8)]; P["stripes"] = im
    im = Image.new("RGB", (512, 40), (18, 18, 18)); d = ImageDraw.Draw(im); [d.polygon([(i * 64, 40), (i * 64 + 32, 40), (i * 64 + 64, 0), (i * 64 + 32, 0)], fill=(250, 200, 10)) for i in range(-1, 8)]; P["hazard"] = im
    im = Image.new("RGB", (240, 160)); d = ImageDraw.Draw(im); d.rectangle([0, 0, 240, 160], fill=(170, 22, 32)); d.rectangle([0, 40, 240, 120], fill=(240, 188, 12)); d.rounded_rectangle([56, 62, 82, 100], 6, fill=(150, 40, 34)); d.rectangle([58, 54, 80, 62], fill=(196, 150, 40)); P["flag"] = im
    im = Image.new("RGB", (240, 160), (28, 30, 32)); d = ImageDraw.Draw(im); [d.rectangle([12, 14 + i * 12, 228, 18 + i * 12], fill=(8, 8, 9)) for i in range(12)]; P["vents"] = im
    im = Image.new("RGB", (300, 80), (20, 24, 30)); d = ImageDraw.Draw(im); fit(d, (14, 10, 150, 70), "3 Centro", "montserrat", (250, 170, 30)); fit(d, (200, 14, 286, 66), "4 min", "montserrat", (250, 170, 30)); P["next_bus"] = im
    post = Image.open(GEN / "assets" / "clutter" / "posters.png").convert("RGB")
    for i in range(10): P[f"poster_{i}"] = post.crop((i % 5 * 400 + 6, i // 5 * 566 + 8, i % 5 * 400 + 380, i // 5 * 566 + 540)).resize((280, 398), Image.LANCZOS)
    return P


def print_atlas(out: Path | None):
    P = drawn(); im = Image.new("RGB", (S, S), (128, 128, 128)); x = y = row = 0
    P = {k: p.resize((248, 248), Image.LANCZOS) if p.size == (300, 300) else p.resize((p.width * 7 // 8, p.height * 7 // 8), Image.LANCZOS) for k, p in P.items()}
    for name, p in sorted(P.items(), key=lambda kv: (-kv[1].height, kv[0])):
        w, h = p.size
        if x + w + 8 > S: x, y, row = 0, y + row, 0
        if y + h + 8 > S: raise SystemExit("print.jpg is full")
        im.paste(p.resize((w + 8, h + 8)), (x, y)); im.paste(p, (x + 4, y + 4)); CELLS[name] = (x + 4, y + 4, w, h); x += w + 8; row = max(row, h + 8)
    if out: im.save(out, quality=91, subsampling=0)
    return y + row


def save(used, out: Path):
    """pictures of the materials that the models use -> entries of models.json"""
    out.mkdir(parents=True, exist_ok=True); pics = {MATERIALS[m]["picture"] for m in used if MATERIALS[m]["picture"]}; normal = {}
    for p in sorted(pics - {"print", "signs"}):
        c, n = tile(p); Image.fromarray((c * 255 + .5).astype(np.uint8)).save(out / f"{p}.jpg", quality=90)
        if n is not None: Image.fromarray((n * 255 + .5).astype(np.uint8)).save(out / f"{p}_n.jpg", quality=90)
        normal[p] = n is not None
    if "print" in pics: print_atlas(out / "print.jpg")
    if "signs" in pics: __import__("signs").atlas(out / "signs.jpg")
    doc = {}
    for m in sorted(used):
        s = MATERIALS[m]; e = doc[m] = {"surface": s["surface"], "factor": s["factor"], "roughness": s["rough"], "metallic": s["metal"]}
        if s["picture"]: e["texture"] = s["picture"] + ".jpg"
        if normal.get(s["picture"]): e["normal"] = s["picture"] + "_n.jpg"
        for k in ("alpha", "emissive"):
            if k in s: e[k] = s[k]
        if "motion" in s: e["motion"] = list(s["motion"])
    return doc
