"""Make assets/textures/facades/shopfronts.jpg and shopfronts_lit.jpg: what is seen through the windows of the shops of the simple
buildings, and the signs over them (tiler buildings: closeParts). The first is their look by day (dark behind the glass), the second what
shines at night. One sheet of 2048 x 2048: eight rooms of 512 x 512 in the upper half (a window of 4.4 m x 2.5 m), 32 signs of
512 x 128 in the lower one (4.4 m x 0.3 m: the letters are drawn wide and squeezed). SHOPS says which signs belong to which room; its order
is that of kShops in tiler/src/building_details.cpp.

Drawn with Pillow, nothing is downloaded. The names are kinds of shop, none is a brand.

  python tools/make_shop_textures.py [--out assets/textures/facades]"""
from __future__ import annotations

import argparse
import random
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

SIZE, ROOM, SIGN = 2048, 512, (512, 128)
FONTS = ["liberation/LiberationSans-Bold.ttf", "dejavu/DejaVuSans-Bold.ttf", "liberation/LiberationSerif-Bold.ttf", "dejavu/DejaVuSerif-Bold.ttf"]
# (colour of the room's light, its walls, kind of goods, [sign, its ground, its letters] * 4)
SHOPS = [
    ((255, 214, 160), (196, 170, 130), "food", [("FRUTERÍA", "#1d6b2a", "#fff6d8"), ("ALIMENTACIÓN", "#c22a1c", "#ffffff"), ("PANADERÍA", "#6d3f1b", "#ffe2a8"), ("CARNICERÍA", "#8d1420", "#ffffff")]),
    ((235, 240, 255), (205, 210, 215), "phones", [("MÓVILES", "#0f3f9a", "#ffffff"), ("INFORMÁTICA", "#e8ecef", "#14387a"), ("ELECTRÓNICA", "#10131a", "#58c7ff"), ("FOTOCOPIAS", "#f2c318", "#1a1a1a")]),
    ((255, 226, 190), (214, 196, 176), "clothes", [("MODA", "#111111", "#ffffff"), ("ZAPATERÍA", "#efe6d6", "#3a2a20"), ("BOUTIQUE", "#7a1640", "#ffd9e4"), ("MERCERÍA", "#e6ddf2", "#5a2f7a")]),
    ((255, 236, 212), (222, 214, 204), "salon", [("PELUQUERÍA", "#f4f0ea", "#1f1f1f"), ("ESTÉTICA", "#d8729a", "#ffffff"), ("ÓPTICA", "#0e6f8c", "#ffffff"), ("CLÍNICA DENTAL", "#f2f7f8", "#1686a8")]),
    ((255, 232, 200), (190, 160, 130), "books", [("LIBRERÍA", "#173f35", "#f3e6c0"), ("PAPELERÍA", "#f0a11c", "#23180a"), ("ESTANCO", "#7b2018", "#ffd34a"), ("FERRETERÍA", "#1c3f7c", "#ffd84a")]),
    ((255, 190, 110), (120, 74, 42), "bar", [("BAR", "#a3161a", "#ffffff"), ("CERVECERÍA", "#2a1a0e", "#ffc860"), ("CAFETERÍA", "#4a2a16", "#ffe9c8"), ("TABERNA", "#5d1218", "#ffdf9c")]),
    ((255, 200, 130), (150, 92, 60), "restaurant", [("RESTAURANTE", "#1a1a1c", "#ffd9a0"), ("PIZZERÍA", "#136b35", "#ffffff"), ("MARISQUERÍA", "#0d4a78", "#ffffff"), ("ASADOR", "#6a2412", "#ffe0b0")]),
    ((236, 248, 255), (226, 232, 234), "pharmacy", [("FARMACIA", "#e9f6ec", "#0b8a3c"), ("FARMACIA", "#0b8a3c", "#ffffff"), ("BANCO", "#0c2f6b", "#ffffff"), ("CAJERO", "#e8eef4", "#0c2f6b")]),
]


def font(name: str, size: int):
    for folder in ("/usr/share/fonts/truetype", ""):
        try:
            return ImageFont.truetype(str(Path(folder) / name) if folder else Path(name).name, size)
        except OSError:
            continue
    raise SystemExit(f"font not found: {name}")


def shade(c, f):
    return tuple(max(0, min(255, int(v * f))) for v in c)


def room(kind: str, light, wall, r: random.Random) -> Image.Image:
    """The lit room, seen straight from the street: a back wall in perspective, a ceiling with lamps, and its goods."""
    s = ROOM
    im = Image.new("RGB", (s, s), wall)
    d = ImageDraw.Draw(im)
    x0, x1, y0, y1 = 88, s - 88, 96, 372            # the back wall
    d.polygon([(0, 0), (s, 0), (x1, y0), (x0, y0)], fill=shade((240, 238, 230), 0.92))
    d.polygon([(0, s), (s, s), (x1, y1), (x0, y1)], fill=shade(wall, 0.55))
    d.polygon([(0, 0), (x0, y0), (x0, y1), (0, s)], fill=shade(wall, 0.72))
    d.polygon([(s, 0), (x1, y0), (x1, y1), (s, s)], fill=shade(wall, 0.72))
    d.rectangle([x0, y0, x1, y1], fill=shade(wall, 0.9))
    for k in range(1, 8):                             # floor tiles
        x = s * k / 8
        d.line([(x0 + (x1 - x0) * k / 8, y1), ((x - s / 2) * 1.25 + s / 2, s)], fill=shade(wall, 0.45), width=2)
    bright = [(220, 60, 50), (240, 180, 50), (70, 150, 70), (50, 100, 190), (240, 240, 235), (200, 110, 50), (150, 60, 120), (40, 40, 46)]
    if kind == "food":
        bright = [(214, 60, 40), (240, 150, 30), (240, 210, 70), (90, 160, 50), (170, 40, 60), (200, 190, 120)]
    if kind == "pharmacy":
        bright = [(250, 250, 250), (180, 220, 200), (120, 180, 220), (240, 220, 160), (230, 150, 150)]

    def shelves(xa, ya, xb, yb, rows, size):
        d.rectangle([xa, ya, xb, yb], fill=shade(wall, 0.62))
        for row in range(rows):
            base = ya + (yb - ya) * (row + 1) / rows
            x = xa + 3
            while x < xb - 4:
                w = r.uniform(*size)
                h = (yb - ya) / rows * r.uniform(0.45, 0.82)
                c = shade(r.choice(bright), r.uniform(0.75, 1.05))
                d.rectangle([x, base - h, min(x + w, xb - 2), base - 2], fill=c)
                x += w + r.choice([1, 1, 2, 5])
            d.rectangle([xa, base - 3, xb, base], fill=shade(wall, 1.15))

    if kind in ("food", "books", "phones", "pharmacy"):
        shelves(x0 + 8, y0 + 34, x1 - 8, y1 - 40, 5 if kind != "phones" else 3, {"food": (10, 24), "books": (4, 10), "phones": (18, 34), "pharmacy": (8, 18)}[kind])
    if kind == "clothes":
        for y in (y0 + 60, y0 + 170):
            d.line([(x0 + 14, y), (x1 - 14, y)], fill=(70, 66, 62), width=4)
            for x in range(x0 + 20, x1 - 30, 17):
                d.polygon([(x, y + 6), (x + 15, y + 6), (x + 17, y + 84), (x - 2, y + 84)], fill=shade(r.choice(bright), r.uniform(0.6, 1)))
        for x in (120, 380):                           # figures in the window
            c = r.choice(bright)
            d.ellipse([x - 13, 190, x + 13, 222], fill=(222, 214, 204))
            d.polygon([(x - 34, 236), (x + 34, 236), (x + 24, 340), (x - 24, 340)], fill=c)
            d.polygon([(x - 26, 340), (x + 26, 340), (x + 20, 470), (x - 20, 470)], fill=shade(c, 0.4))
    if kind == "salon":
        for x in (120, 226, 332):
            d.rectangle([x, y0 + 60, x + 72, y1 - 70], fill=(206, 222, 232), outline=(120, 120, 124), width=4)
            d.rounded_rectangle([x + 8, y1 - 30, x + 66, y1 + 66], 12, fill=(38, 38, 44))
    if kind in ("bar", "restaurant"):
        shelves(x0 + 40, y0 + 40, x1 - 40, y0 + 150, 2, (6, 12))
        d.rectangle([x0 - 20, y1 - 74, x1 + 20, y1 + 24], fill=shade(wall, 0.5))
        d.rectangle([x0 - 26, y1 - 84, x1 + 26, y1 - 72], fill=shade((210, 200, 180), 0.8))
        for x in (70, 210, 350, 470):                  # tables, chairs, guests
            d.ellipse([x - 44, 424, x + 44, 448], fill=shade((150, 100, 60), 0.9) if kind == "bar" else (238, 232, 222))
            d.rectangle([x - 4, 440, x + 4, 506], fill=(40, 34, 30))
        for x in (118, 262, 420):
            c = shade(r.choice(bright), 0.55)
            d.ellipse([x - 15, 322, x + 15, 358], fill=(196, 150, 120))
            d.rounded_rectangle([x - 28, 360, x + 28, 452], 14, fill=c)
    if kind not in ("clothes", "bar", "restaurant", "salon"):
        d.rectangle([110, 384, 330, 474], fill=shade(wall, 0.7))          # the counter, and goods in the window
        d.rectangle([104, 376, 336, 386], fill=shade((230, 226, 216), 0.95))
        x = 350
        while x < 500:
            w = r.uniform(16, 34)
            h = r.uniform(24, 70)
            d.rectangle([x, 500 - h, x + w, 500], fill=r.choice(bright))
            x += w + 3
        d.ellipse([196, 300, 224, 334], fill=(206, 162, 132))
        d.rounded_rectangle([180, 334, 240, 380], 12, fill=shade(r.choice(bright), 0.7))
    # Light: lamps on the ceiling and what they do to the room
    glow = Image.new("RGB", (s, s), shade(light, 0.50))
    g = ImageDraw.Draw(glow)
    warm = kind in ("bar", "restaurant")
    lamps = [(130, 118), (256, 104), (382, 118)] if warm else [(s * (0.14 + 0.24 * i), 40 + 26 * j) for i in range(4) for j in range(2)]
    for x, y in lamps:
        g.ellipse([x - 120, y - 80, x + 120, y + 200], fill=light)
    glow = glow.filter(ImageFilter.GaussianBlur(48))
    im = ImageChops.multiply(im, glow)
    d = ImageDraw.Draw(im)
    for x, y in lamps:
        if warm:
            d.line([(x, 0), (x, y - 12)], fill=(20, 18, 16), width=2)
            d.ellipse([x - 13, y - 13, x + 13, y + 13], fill=(255, 244, 214))
        else:
            d.rectangle([x - 34, y - 5, x + 34, y + 5], fill=(255, 255, 250))
    return im.filter(ImageFilter.GaussianBlur(0.8))


def sign(text: str, ground: str, letters: str, face: str) -> Image.Image:
    wide = Image.new("RGB", (1792, 128), ground)
    d = ImageDraw.Draw(wide)
    f = font(face, 92)
    while d.textlength(text, font=f) > 1500:
        f = font(face, int(f.size * 0.9))
    d.text((896, 64), text, font=f, fill=letters, anchor="mm")
    d.rectangle([4, 4, 1787, 123], outline=letters, width=3)
    return wide.resize(SIGN, Image.LANCZOS)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default="assets/textures/facades")
    out = Path(ap.parse_args().out)
    day, lit = Image.new("RGB", (SIZE, SIZE)), Image.new("RGB", (SIZE, SIZE))
    for k, (light, wall, kind, signs) in enumerate(SHOPS):
        at = (k % 4 * ROOM, k // 4 * ROOM)
        inside = room(kind, light, wall, random.Random(100 + k))
        lit.paste(inside, at)
        # By day the glass shows little of it, bluish
        day.paste(ImageChops.multiply(inside, Image.new("RGB", inside.size, (58, 64, 70))), at)
        for j, (text, ground, letters) in enumerate(signs):
            board = sign(text, ground, letters, FONTS[(k + j) % len(FONTS)])
            at = (j * SIGN[0], SIZE // 2 + k * SIGN[1])
            day.paste(board, at)
            lit.paste(board, at)
    day.save(out / "shopfronts.jpg", quality=88, optimize=True)
    lit.save(out / "shopfronts_lit.jpg", quality=88, optimize=True)


if __name__ == "__main__":
    main()
