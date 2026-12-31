"""Materials and pictures of tools/make_transport_assets.py, put into the workshop of the other models (pictures.py)."""
from __future__ import annotations

import json
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import pictures as P
from pictures import BLACK, RED, SIGN_BLUE, WHITE, _m, _paint, fit

FONT = Path(__file__).resolve().parent / "fonts" / "overpass.ttf"
MATERIALS = {
    "livery": _m("painted_metal", rough=.34, metal=.05, picture="livery"), "train_glass": _m("glass", (26, 32, 36), .06, .1), "train_dark": _m("painted_metal", (54, 53, 51), .7, .2, "cast", .8),
    "train_red": _paint(176, 26, 42, rough=.34), "train_rust": _m("painted_metal", (104, 66, 50), .75, .1, "paint", 1.9), "roof": _m("painted_metal", (134, 136, 136), .62, .1, "paint", 2.4), "wheel": _m("steel", (96, 88, 82), .5, .75, "cast", .5),
    "lamp_glass": _m("glass", (214, 220, 222), .08), "tank_grey": _paint(196, 198, 196, rough=.45), "hopper_brown": _m("painted_metal", (120, 74, 54), .72, .05, "paint", 1.9), "wagon_grey": _paint(150, 156, 158),
    "box_blue": _paint(28, 70, 132, rough=.5), "box_red": _paint(150, 40, 34, rough=.5), "box_green": _paint(34, 96, 74, rough=.5), "box_ochre": _paint(196, 128, 44, rough=.5),
    "station_grey": _paint(104, 110, 116), "station_white": _paint(226, 228, 228), "station_dark": _paint(38, 41, 46), "red_station": _paint(168, 32, 44),
    "rail_red": _m("glass", (255, 40, 24), .2, emissive=[1.0, .06, .03]), "rail_green": _m("glass", (40, 255, 130), .2, emissive=[.05, 1.0, .3]), "rail_amber": _m("glass", (255, 170, 30), .2, emissive=[1.0, .45, .03]),
    "bulb": _m("light", (255, 246, 226), .25, emissive=[.15, .14, .12]), "screen": _m("glass", (255, 255, 255), .12, 0, "print", emissive=[.8, .8, .8]),
    "sos_orange": _paint(236, 106, 20), "sos_yellow": _paint(240, 186, 14), "toll_blue": _paint(32, 74, 122), "fuel_paint": _paint(20, 104, 116), "reflector_amber": _m("plastic", (244, 160, 20), .15),
}
GREEN = (0, 104, 74)


def drawn():
    D = {}; new = lambda w, h, c: (lambda im: (im, ImageDraw.Draw(im)))(Image.new("RGB", (w, h), c))
    for n, t in (("n_commuter", "465-032"), ("n_highspeed", "103-018"), ("n_metro", "M-8147"), ("n_loco", "253-047")):
        im, d = new(420, 66, {"n_commuter": (233, 233, 230), "n_highspeed": (236, 236, 234), "n_metro": (32, 104, 176), "n_loco": (206, 208, 206)}[n]); fit(d, (14, 10, 406, 56), t, "montserrat", (40, 42, 46) if n != "n_metro" else WHITE); D[n] = im
    for n, c, t in (("c_blue", (28, 70, 132), "MARENOR"), ("c_red", (150, 40, 34), "TRAMONTANA"), ("c_green", (34, 96, 74), "VERDEMAR"), ("c_ochre", (196, 128, 44), "LEVANTIA")): im, d = new(520, 190, c); fit(d, (20, 40, 500, 150), t, "montserrat", WHITE); D[n] = im
    im, d = new(300, 300, (196, 198, 196)); d.rectangle([20, 40, 280, 240], fill=(238, 120, 16), outline=BLACK, width=8); d.line([20, 140, 280, 140], fill=BLACK, width=8); fit(d, (60, 58, 240, 126), "30", "montserrat", BLACK); fit(d, (50, 154, 250, 224), "1202", "montserrat", BLACK); D["hazmat"] = im
    im, d = new(400, 400, WHITE); d.ellipse([6, 6, 394, 394], outline=(30, 32, 36), width=10)
    for i in range(12): a = i * math.pi / 6; r = 130 if i % 3 else 118; d.line([200 + r * math.sin(a), 200 - r * math.cos(a), 200 + 172 * math.sin(a), 200 - 172 * math.cos(a)], fill=BLACK, width=16 if i % 3 == 0 else 8)
    d.line([200, 200, 200 + 92 * math.sin(5.4), 200 - 92 * math.cos(5.4)], fill=BLACK, width=18); d.line([200, 200, 200 + 140 * math.sin(.9), 200 - 140 * math.cos(.9)], fill=BLACK, width=12); D["clock"] = im
    im, d = new(720, 200, (10, 14, 30)); amber = (255, 190, 60)
    d.rectangle([0, 0, 720, 34], fill=(30, 70, 140)); [fit(d, (x, 6, x + w, 28), t, "montserrat", WHITE) for x, w, t in ((14, 70, "HORA"), (150, 110, "DESTINO"), (590, 90, "ANDEN"))]
    for i, (h, t, v) in enumerate((("10:42", "Aeropuerto", "2"), ("10:47", "Centro", "1"), ("10:55", "Universidad", "3"), ("11:02", "Regional", "2"))): y = 44 + i * 39; [fit(d, (x, y, x + w, y + 26), s, "montserrat", amber) for x, w, s in ((14, 90, h), (150, 14 * len(t), t), (620, 22, v))]
    D["departures"] = im
    im, d = new(300, 210, (236, 240, 244)); d.rectangle([0, 0, 300, 44], fill=(168, 32, 44)); fit(d, (20, 10, 280, 36), "BILLETES", "montserrat", WHITE)
    for i in range(6): x, y = 16 + i % 3 * 92, 58 + i // 3 * 72; d.rounded_rectangle([x, y, x + 82, y + 60], 8, fill=((48, 110, 170), (70, 150, 110), (230, 150, 40), (120, 90, 160), (60, 130, 160), (150, 160, 170))[i])
    D["tickets"] = im
    im, d = new(260, 520, (24, 28, 34)); rng = np.random.default_rng(4)
    for r in range(6):
        for c in range(5): q = tuple(int(v) for v in rng.integers(60, 245, 3)); x, y = 14 + c * 48, 18 + r * 82; d.rounded_rectangle([x, y, x + 38, y + 62], 7, fill=q); d.rectangle([x + 5, y + 18, x + 33, y + 38], fill=(240, 240, 236))
        d.rectangle([8, 84 + r * 82, 252, 90 + r * 82], fill=(150, 152, 156))
    D["vending"] = im
    im, d = new(560, 184, (18, 60, 116)); fit(d, (190, 30, 540, 100), "Paso inferior", "montserrat", WHITE); fit(d, (190, 116, 420, 158), "Subway", "montserrat", (190, 206, 226)); [d.rectangle([30 + i * 26, 40 + i * 24, 60 + i * 26 + 60, 64 + i * 24], fill=WHITE) for i in range(4)]; D["exit"] = im
    im, d = new(220, 140, WHITE); fit(d, (20, 26, 200, 116), "E2", "montserrat", BLACK); D["sig_no"] = im
    im, d = new(512, 80, WHITE); [d.polygon([(i * 64, 0), (i * 64 + 32, 0), (i * 64 + 32, 80), (i * 64, 80)], fill=RED) for i in range(8)]; D["stripes"] = im
    im, d = new(300, 300, RED); d.rectangle([40, 118, 260, 182], fill=WHITE); D["stop_disc"] = im
    im, d = new(300, 366, SIGN_BLUE); d.rectangle([8, 8, 292, 358], outline=WHITE, width=6); fit(d, (50, 36, 250, 130), "SOS", "montserrat", WHITE); d.arc([60, 180, 240, 340], 200, 340, fill=WHITE, width=30); d.rounded_rectangle([50, 238, 100, 290], 10, fill=WHITE); d.rounded_rectangle([200, 238, 250, 290], 10, fill=WHITE); D["sos"] = im
    im, d = new(640, 480, GREEN); d.rectangle([8, 8, 632, 472], outline=WHITE, width=8)
    for s in (-1, 1):
        for i in range(3): x = 320 + s * (40 + i * 88); d.polygon([(x, 60), (x + s * 46, 60), (x + s * 92, 240), (x + s * 46, 420), (x, 420), (x + s * 46, 240)], fill=WHITE)
    D["nose"] = im
    im, d = new(256, 208, (240, 186, 14)); [d.polygon([(128 + s * (8 + i * 40), 10), (128 + s * (28 + i * 40), 10), (128 + s * (68 + i * 40), 198), (128 + s * (48 + i * 40), 198)], fill=BLACK) for s in (-1, 1) for i in range(3)]; D["nose_small"] = im
    im, d = new(400, 200, (18, 18, 18)); [d.polygon([(i * 80, 200), (i * 80 + 40, 200), (i * 80 + 140, 0), (i * 80 + 100, 0)], fill=(250, 200, 10)) for i in range(-2, 5)]; D["hazard"] = im
    im, d = new(300, 300, (12, 14, 16)); g = (40, 255, 120)
    for i in range(20):                                                                     # an arrow of single lamps
        for j in range(20):
            x, y = (i - 9.5) / 9.5, (j - 9.5) / 9.5
            if (abs(x) < .22 and y < .15) or (y >= .0 and abs(x) < .85 * (1 - y) and y < .95): d.ellipse([15 + i * 13.6, 15 + j * 13.6, 24 + i * 13.6, 24 + j * 13.6], fill=g)
    D["lane_open"] = im
    im, d = new(360, 240, (30, 34, 40)); d.rectangle([20, 16, 250, 86], fill=(150, 176, 150)); d.rectangle([20, 100, 250, 160], fill=(150, 176, 150)); fit(d, (60, 28, 240, 76), "42,18", "special-elite", (20, 30, 20)); fit(d, (60, 108, 240, 152), "27,90", "special-elite", (20, 30, 20)); fit(d, (262, 36, 346, 66), "EUROS", "montserrat", WHITE); fit(d, (262, 116, 346, 146), "LITROS", "montserrat", WHITE)
    for i, c in enumerate(((36, 140, 70), (30, 30, 30), (240, 188, 20))): d.rounded_rectangle([24 + i * 110, 176, 118 + i * 110, 224], 8, fill=c); fit(d, (36 + i * 110, 186, 106 + i * 110, 214), ("95", "DIESEL", "98")[i], "montserrat", WHITE)
    D["pump"] = im
    im, d = new(360, 565, (20, 24, 28))
    for i, (t, p, c) in enumerate((("Gasolina 95", "1,549", (36, 140, 70)), ("Gasolina 98", "1,689", (240, 188, 20)), ("Diésel", "1,459", (70, 72, 76)), ("Diésel +", "1,529", (120, 124, 130)))): y = 10 + i * 138; d.rounded_rectangle([12, y, 348, y + 42], 6, fill=c); fit(d, (24, y + 8, 336, y + 34), t, "montserrat", WHITE); fit(d, (50, y + 54, 310, y + 122), p, "montserrat", (255, 208, 70))
    D["prices"] = im
    im, d = new(300, 300, (20, 104, 116)); d.ellipse([20, 20, 280, 280], fill=WHITE); d.polygon([(150, 50), (214, 164), (150, 160)], fill=(20, 104, 116)); d.ellipse([86, 120, 214, 248], fill=(20, 104, 116)); D["fuel_mark"] = im
    im, d = new(300, 250, SIGN_BLUE); fit(d, (30, 30, 270, 110), "AIRE", "montserrat", WHITE); fit(d, (30, 140, 270, 220), "AGUA", "montserrat", WHITE); D["air"] = im
    for i in (4, 8): D[f"poster_{i}"] = P_drawn_posters()[i]
    return D


def P_drawn_posters():
    post = Image.open(P.GEN / "assets" / "clutter" / "posters.png").convert("RGB"); return {i: post.crop((i % 5 * 400 + 6, i // 5 * 566 + 8, i % 5 * 400 + 380, i // 5 * 566 + 540)).resize((280, 398), Image.LANCZOS) for i in range(10)}


def install():
    if P.MATERIALS.get("livery"): return
    P.MATERIALS.update(MATERIALS); P.drawn = drawn; tile = P.tile

    def mine(name):
        if name == "livery": import trains; return trains.livery(), None
        return tile(name)
    P.tile = mine


# ------------------------------------------------------------------ letters of the signs
# panel, letters. The first word is what the tiler asks for (tiler/src/lettering.hpp)
PANELS = {"blue": ((0, 82, 158), (244, 244, 240)), "white": ((240, 240, 236), (16, 16, 18)), "green": ((0, 118, 72), (244, 244, 240)), "red": ((186, 20, 28), (244, 244, 240)),
          "orange": ((240, 130, 20), (16, 16, 18)), "yellow": ((250, 204, 20), (16, 16, 18)), "station": ((30, 44, 74), (244, 244, 240)), "black": ((14, 15, 17), (255, 190, 50))}
CHARS = "ABCDEFGHIJKLMNÑOPQRSTUVWXYZÁÉÍÓÚÜÇÀÈÒabcdefghijklmnñopqrstuvwxyzáéíóúüçàèòïâêôãõ0123456789-.,/()'·:+&ºª"
SIZE, ROW = 2048, 64


def _symbol(d, name, x, y, c):
    """64 x 64: down arrow, up-right, right, left, up, motorway, exit, fuel, bed, food"""
    p = lambda q: d.polygon([(x + a, y + b) for a, b in q], fill=c)
    turn = lambda q, k: [((a - 32) * math.cos(k) - (b - 32) * math.sin(k) + 32, (a - 32) * math.sin(k) + (b - 32) * math.cos(k) + 32) for a, b in q]
    arrow = [(27, 60), (37, 60), (37, 28), (50, 38), (50, 26), (32, 6), (14, 26), (14, 38), (27, 28)]
    turns = {"<up>": 0, "<upright>": math.pi / 4, "<right>": math.pi / 2, "<down>": math.pi, "<left>": -math.pi / 2, "<upleft>": -math.pi / 4}
    if name in turns: p(turn(arrow, turns[name]))
    elif name == "<motorway>": [p(q) for q in ([(6, 60), (24, 60), (30, 20), (27, 20)], [(58, 60), (40, 60), (34, 20), (37, 20)], [(4, 26), (60, 26), (60, 18), (4, 18)], [(12, 18), (18, 18), (18, 32), (12, 32)], [(46, 18), (52, 18), (52, 32), (46, 32)])]
    elif name == "<exit>": p([(16, 60), (26, 60), (26, 4), (16, 4)]); p([(26, 40), (44, 18), (36, 12), (58, 6), (58, 30), (51, 24), (32, 48), (26, 50)])
    elif name == "<fuel>": p([(12, 58), (40, 58), (40, 8), (12, 8)]); d.rectangle([x + 17, y + 14, x + 35, y + 28], fill=d.bg); d.line([(x + 40, y + 34), (x + 47, y + 36), (x + 47, y + 52), (x + 53, y + 52), (x + 53, y + 22), (x + 45, y + 12)], fill=c, width=4)
    elif name == "<food>": d.rectangle([x + 18, y + 8, x + 22, y + 58], fill=c); [d.rectangle([x + 12 + i * 6, y + 6, x + 14 + i * 6, y + 24], fill=c) for i in range(3)]; d.rectangle([x + 12, y + 22, x + 27, y + 27], fill=c); p([(40, 58), (46, 58), (46, 6), (38, 14), (36, 34), (40, 36)])


SYMBOLS = ("<up>", "<upright>", "<right>", "<down>", "<left>", "<upleft>", "<motorway>", "<exit>", "<fuel>", "<food>")


def letters(out: Path):
    out.mkdir(parents=True, exist_ok=True)
    f = ImageFont.truetype(str(FONT), 50)
    try: f.set_variation_by_axes([700])
    except OSError: pass
    s = 4; g = ImageFont.truetype(str(FONT), 50 * s); g.set_variation_by_axes([700]); pad = 3
    im = Image.new("RGB", (SIZE, SIZE)); y = 0; doc = {"size": SIZE, "row": ROW, "cap": 0.0, "panels": {}, "glyphs": {}}; b = g.getbbox("H"); top = b[1] / s; cap = (b[3] - b[1]) / s; doc["cap"] = round(cap / ROW, 4)
    widths = {c: g.getlength(c) / s for c in CHARS}; base = 13                               # the head of a capital lies `base` pixels below the top of its row (room for accents)
    doc["base"] = round(base / ROW, 4)
    for name, (back, ink) in PANELS.items():
        x, y0 = 0, y; big = Image.new("RGB", (SIZE * s, ROW * 4 * s), back); d = ImageDraw.Draw(big); d.bg = back; row = 0
        def place(w):
            nonlocal x, row
            if x + w > SIZE: x, row = 0, row + 1
            q = x; x += w; return q
        q = place(ROW); doc["panels"][name] = [q + 8, y0 + row * ROW + 8, 48, 48]            # an empty piece: the panel itself
        for c in CHARS:
            w = math.ceil(widths[c]) + 2 * pad; q = place(w); d.text(((q + pad) * s, (row * ROW + base - top) * s), c, font=g, fill=ink)
            if name == "blue": doc["glyphs"][c] = [q, row * ROW, w, round(widths[c], 2)]
        q0 = Image.new("RGB", (ROW * s * 1, ROW * s), back)
        for n in SYMBOLS:
            q = place(ROW + 4); t = Image.new("RGB", (64 * 1, 64), back)
            big2 = Image.new("RGB", (64 * s, 64 * s), back); dd = ImageDraw.Draw(big2)
            class Pen:                                                                       # the symbols are drawn s times as large
                bg = back
                def polygon(self, pts, fill): dd.polygon([(a * s, e * s) for a, e in pts], fill=fill)
                def rectangle(self, b4, fill): dd.rectangle([v * s for v in b4], fill=fill)
                def line(self, pts, fill, width): dd.line([(a * s, e * s) for a, e in pts], fill=fill, width=width * s, joint="curve")
            _symbol(Pen(), n, 0, 0, ink); big.paste(big2, ((q + 2) * s, row * ROW * s))
            if name == "blue": doc["glyphs"][n] = [q, row * ROW, ROW + 4, ROW]
        h = (row + 1) * ROW; im.paste(big.resize((SIZE, ROW * 4), Image.LANCZOS).crop((0, 0, SIZE, h)), (0, y0)); y += h
        if y > SIZE: raise SystemExit("letters.jpg is full")
        doc["panels"][name] = [*doc["panels"][name], y0]
    im.crop((0, 0, SIZE, SIZE)).save(out / "letters.jpg", quality=94, subsampling=0, optimize=True)
    (out / "letters.json").write_text(json.dumps(doc, ensure_ascii=False, indent=0) + "\n", encoding="utf-8")
