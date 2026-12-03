"""Build the street furniture models in assets/furniture for spain-tiler.

Sources:
  * Poly Haven models (https://polyhaven.com), CC0 1.0: street_lamp_01, wooden_picnic_table, utility_box_01. Downloaded once
    (1k glTF) into a cache folder through https://api.polyhaven.com/files/<id>.
  * Everything else is built here from simple shapes, in the style of Spanish streets: STOP (R-2) and give-way (R-1) signs,
    bus stop pole and shelter, yellow / blue / green recycling containers, a yellow Correos post box, park bench, papelera,
    drinking fountain, bollard, farm gate, lift gate, wooden power pole, information board, guidepost, picnic shelter, ...
    Sign faces are drawn with Pillow.

Usage (from the repository root, with the project venv; needs `pip install pillow`):
  .venv\\Scripts\\python tools\\import_furniture.py [--cache .cache/polyhaven] [--out assets/furniture]

Output (the layout spain-tiler reads; same idea as assets/trees):
  furniture.json        materials, models (one raw .bin each: POSITION, NORMAL, TEXCOORD_0, indices per primitive) and the
                        rules that map OSM tags to a model and a placement mode
  models/<name>.bin
  textures/*.png|jpg
Models are y-up, metres, front facing +z, standing on y = 0.
"""
import argparse
import io
import json
import math
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

POLYHAVEN = {
    # id: target height in metres (None: keep), model name
    "street_lamp_01": {"name": "street_lamp", "height_m": 4.2},
    "wooden_picnic_table": {"name": "picnic_table", "height_m": None},
    "utility_box_01": {"name": "street_cabinet", "height_m": 1.4},
}

# OSM kind (and optional tag conditions) -> model and placement. First match wins.
#   free: at the node, yaw from OSM direction=* (degrees) or a hash
#   face_road: front faces the nearest road (moved to the road side when the node is on the road)
#   road_edge: traffic sign: on the right-hand side of the road, facing oncoming traffic
#   across_road: gates and barriers: across the road at the node, scaled to the road width
RULES = [
    {"kind": "highway=street_lamp", "model": "street_lamp", "place": "face_road"},
    {"kind": "highway=bus_stop", "when": {"shelter": "yes"}, "model": "bus_shelter", "place": "face_road"},
    {"kind": "highway=bus_stop", "model": "bus_stop", "place": "face_road"},
    {"kind": "amenity=shelter", "when": {"shelter_type": "public_transport"}, "model": "bus_shelter", "place": "face_road"},
    {"kind": "amenity=shelter", "when": {"shelter_type": "rock_shelter"}, "model": None, "place": "free"},  # natural overhang
    {"kind": "amenity=shelter", "model": "picnic_shelter", "place": "free"},
    {"kind": "highway=stop", "model": "sign_stop", "place": "road_edge"},
    {"kind": "traffic_sign", "when": {"traffic_sign": "ES:R2"}, "model": "sign_stop", "place": "road_edge"},
    {"kind": "traffic_sign", "when": {"traffic_sign": "stop"}, "model": "sign_stop", "place": "road_edge"},
    {"kind": "highway=give_way", "model": "sign_give_way", "place": "road_edge"},
    {"kind": "traffic_sign", "when": {"traffic_sign": "ES:R1"}, "model": "sign_give_way", "place": "road_edge"},
    {"kind": "traffic_sign", "model": "sign_round", "place": "road_edge"},
    {"kind": "highway=traffic_signals", "model": "traffic_signals", "place": "road_edge"},
    {"kind": "highway=speed_camera", "model": "speed_camera", "place": "road_edge"},
    {"kind": "amenity=bench", "model": "bench", "place": "face_road"},
    {"kind": "amenity=waste_basket", "model": "waste_basket", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling_type": "centre"}, "model": "recycling", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:glass_bottles": "yes"}, "model": "container_glass", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:glass": "yes"}, "model": "container_glass", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:paper": "yes"}, "model": "container_paper", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:plastic_packaging": "yes"}, "model": "container_packaging", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:plastic": "yes"}, "model": "container_packaging", "place": "face_road"},
    {"kind": "amenity=recycling", "when": {"recycling:cans": "yes"}, "model": "container_packaging", "place": "face_road"},
    {"kind": "amenity=recycling", "model": "container_waste", "place": "face_road"},
    {"kind": "amenity=waste_disposal", "model": "container_waste", "place": "face_road"},
    {"kind": "amenity=drinking_water", "model": "drinking_fountain", "place": "free"},
    {"kind": "man_made=water_tap", "model": "drinking_fountain", "place": "free"},
    {"kind": "amenity=fountain", "model": "fountain", "place": "free"},
    {"kind": "amenity=post_box", "model": "post_box", "place": "face_road"},
    {"kind": "amenity=letter_box", "model": "post_box", "place": "face_road"},
    {"kind": "amenity=telephone", "model": "telephone", "place": "face_road"},
    {"kind": "emergency=phone", "model": "telephone", "place": "face_road"},
    {"kind": "amenity=bicycle_parking", "model": "bicycle_parking", "place": "face_road"},
    {"kind": "leisure=picnic_table", "model": "picnic_table", "place": "free"},
    {"kind": "tourism=picnic_site", "model": "picnic_table", "place": "free"},
    {"kind": "tourism=information", "when": {"information": "guidepost"}, "model": "guidepost", "place": "free"},
    {"kind": "tourism=information", "when": {"information": "board"}, "model": "info_board", "place": "face_road"},
    {"kind": "tourism=information", "when": {"information": "map"}, "model": "info_board", "place": "face_road"},
    {"kind": "tourism=information", "model": "guidepost", "place": "free"},
    {"kind": "barrier=gate", "model": "gate", "place": "across_road"},
    {"kind": "barrier=swing_gate", "model": "gate", "place": "across_road"},
    {"kind": "barrier=kissing_gate", "model": "gate", "place": "across_road"},
    {"kind": "barrier=lift_gate", "model": "lift_gate", "place": "across_road"},
    {"kind": "barrier=bollard", "model": "bollard", "place": "free"},
    {"kind": "barrier=block", "model": "concrete_block", "place": "free"},
    {"kind": "power=pole", "model": "power_pole", "place": "free"},
    {"kind": "man_made=utility_pole", "model": "power_pole", "place": "free"},
    {"kind": "man_made=street_cabinet", "model": "street_cabinet", "place": "face_road"},
    {"kind": "man_made=flagpole", "model": "flagpole", "place": "free"},
    {"kind": "emergency=fire_hydrant", "model": "fire_hydrant", "place": "free"},
    {"kind": "amenity=charging_station", "model": "charging_station", "place": "face_road"},
    {"kind": "amenity=vending_machine", "model": "street_cabinet", "place": "face_road"},
    {"kind": "advertising=column", "model": "advertising_column", "place": "free"},
]


def srgb_lin(c):
    c = np.asarray(c, dtype=np.float64) / 255.0
    return [round(float(v), 4) for v in np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)]


# Untextured materials: sRGB colour, roughness, metallic.
COLORS = {
    "metal_grey": ([120, 124, 128], 0.5, 0.6),
    "metal_dark": ([46, 48, 50], 0.55, 0.5),
    "galvanised": ([168, 172, 176], 0.45, 0.7),
    "wood": ([128, 88, 56], 0.85, 0.0),
    "wood_dark": ([86, 60, 40], 0.85, 0.0),
    "wood_pole": ([98, 78, 58], 0.9, 0.0),
    "granite": ([170, 166, 158], 0.8, 0.0),
    "concrete": ([176, 174, 168], 0.85, 0.0),
    "green_bin": ([46, 98, 52], 0.6, 0.0),
    "yellow_bin": ([226, 190, 28], 0.55, 0.0),
    "blue_bin": ([30, 82, 160], 0.55, 0.0),
    "glass_green": ([40, 120, 64], 0.55, 0.0),
    "correos_yellow": ([250, 200, 20], 0.5, 0.0),
    "red": ([190, 30, 30], 0.5, 0.0),
    "white": ([232, 232, 228], 0.6, 0.0),
    "black": ([24, 24, 26], 0.5, 0.0),
    "water": ([60, 110, 130], 0.1, 0.0),
    "glass": ([150, 175, 185], 0.1, 0.0),
    "clay_roof": ([160, 74, 48], 0.85, 0.0),
    "blue_sign": ([20, 70, 160], 0.5, 0.0),
    "lamp_red": ([200, 40, 30], 0.3, 0.0),
    "lamp_amber": ([230, 150, 20], 0.3, 0.0),
    "lamp_green": ([30, 170, 80], 0.3, 0.0),
}


class Mesh:
    """Triangles per material; flat-shaded (vertices are not shared between faces)."""

    def __init__(self):
        self.parts = {}  # material -> [pos list, nrm list, uv list]

    def _p(self, mat):
        return self.parts.setdefault(mat, [[], [], []])

    def tri(self, mat, a, b, c, uva=(0, 0), uvb=(1, 0), uvc=(1, 1)):
        a, b, c = (np.asarray(v, dtype=np.float64) for v in (a, b, c))
        n = np.cross(b - a, c - a)
        ln = np.linalg.norm(n)
        if ln < 1e-12:
            return
        n /= ln
        p = self._p(mat)
        for v, uv in ((a, uva), (b, uvb), (c, uvc)):
            p[0].append(v)
            p[1].append(n)
            p[2].append(uv)

    def quad(self, mat, a, b, c, d, uv=((0, 1), (1, 1), (1, 0), (0, 0))):
        """a b c d counter-clockwise seen from the front."""
        self.tri(mat, a, b, c, uv[0], uv[1], uv[2])
        self.tri(mat, a, c, d, uv[0], uv[2], uv[3])

    def box(self, mat, center, size, yaw=0.0, front_mat=None):
        cx, cy, cz = center
        sx, sy, sz = (s / 2 for s in size)
        cs, sn = math.cos(yaw), math.sin(yaw)

        def P(x, y, z):
            return (cx + cs * x + sn * z, cy + y, cz - sn * x + cs * z)

        # +z front, -z back, +x, -x, +y top, -y bottom
        self.quad(front_mat or mat, P(-sx, -sy, sz), P(sx, -sy, sz), P(sx, sy, sz), P(-sx, sy, sz))
        self.quad(mat, P(sx, -sy, -sz), P(-sx, -sy, -sz), P(-sx, sy, -sz), P(sx, sy, -sz))
        self.quad(mat, P(sx, -sy, sz), P(sx, -sy, -sz), P(sx, sy, -sz), P(sx, sy, sz))
        self.quad(mat, P(-sx, -sy, -sz), P(-sx, -sy, sz), P(-sx, sy, sz), P(-sx, sy, -sz))
        self.quad(mat, P(-sx, sy, sz), P(sx, sy, sz), P(sx, sy, -sz), P(-sx, sy, -sz))
        self.quad(mat, P(-sx, -sy, -sz), P(sx, -sy, -sz), P(sx, -sy, sz), P(-sx, -sy, sz))

    def cylinder(self, mat, x, z, y0, y1, r, seg=10, caps=True, r1=None):
        r1 = r if r1 is None else r1
        for i in range(seg):
            a0, a1 = 2 * math.pi * i / seg, 2 * math.pi * (i + 1) / seg
            p = lambda a, y, rr: (x + rr * math.sin(a), y, z + rr * math.cos(a))
            self.quad(mat, p(a0, y0, r), p(a1, y0, r), p(a1, y1, r1), p(a0, y1, r1),
                      uv=((i / seg, 1), ((i + 1) / seg, 1), ((i + 1) / seg, 0), (i / seg, 0)))
            if caps:
                self.tri(mat, (x, y1, z), p(a0, y1, r1), p(a1, y1, r1))
                self.tri(mat, (x, y0, z), p(a1, y0, r), p(a0, y0, r))

    def sweep(self, mat, path, r, seg=6):
        """Tube along a polyline (bike hoops, gate rails)."""
        path = [np.asarray(p, dtype=np.float64) for p in path]
        rings = []
        for i, p in enumerate(path):
            t = path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]
            t /= np.linalg.norm(t)
            up = np.array([0, 1, 0]) if abs(t[1]) < 0.9 else np.array([1, 0, 0])
            u = np.cross(t, up)
            u /= np.linalg.norm(u)
            v = np.cross(t, u)
            rings.append([p + r * (math.cos(2 * math.pi * k / seg) * u + math.sin(2 * math.pi * k / seg) * v) for k in range(seg)])
        for i in range(len(rings) - 1):
            for k in range(seg):
                a, b = rings[i][k], rings[i][(k + 1) % seg]
                c, d = rings[i + 1][(k + 1) % seg], rings[i + 1][k]
                self.quad(mat, a, b, c, d)

    def plate(self, front_mat, back_mat, poly, center, thickness=0.03):
        """Flat polygon in the xy plane (sign face), front +z, textured over its bounding box."""
        poly = np.asarray(poly, dtype=np.float64)
        x0, y0 = poly.min(axis=0)
        x1, y1 = poly.max(axis=0)
        cx, cy, cz = center
        uv = lambda p: ((p[0] - x0) / (x1 - x0), (y1 - p[1]) / (y1 - y0))
        zf, zb = cz + thickness / 2, cz - thickness / 2
        c = poly.mean(axis=0)
        for i in range(len(poly)):
            a, b = poly[i], poly[(i + 1) % len(poly)]
            self.tri(front_mat, (cx + c[0], cy + c[1], zf), (cx + a[0], cy + a[1], zf), (cx + b[0], cy + b[1], zf), uv(c), uv(a), uv(b))
            self.tri(back_mat, (cx + c[0], cy + c[1], zb), (cx + b[0], cy + b[1], zb), (cx + a[0], cy + a[1], zb))
            self.quad(back_mat, (cx + a[0], cy + a[1], zf), (cx + a[0], cy + a[1], zb), (cx + b[0], cy + b[1], zb),
                      (cx + b[0], cy + b[1], zf))

    def dome(self, mat, x, z, y0, r, h, seg=12, rings=5):
        for j in range(rings):
            p0, p1 = math.pi / 2 * j / rings, math.pi / 2 * (j + 1) / rings
            for i in range(seg):
                a0, a1 = 2 * math.pi * i / seg, 2 * math.pi * (i + 1) / seg
                P = lambda a, p: (x + r * math.cos(p) * math.sin(a), y0 + h * math.sin(p), z + r * math.cos(p) * math.cos(a))
                self.quad(mat, P(a0, p0), P(a1, p0), P(a1, p1), P(a0, p1))


# --- sign faces ------------------------------------------------------------------------------------------------
def font(size):
    for name in ("arialbd.ttf", "DejaVuSans-Bold.ttf", "Arial Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default(size=size)


def octagon(cx, cy, r):
    return [(cx + r * math.cos(math.pi / 8 + k * math.pi / 4), cy + r * math.sin(math.pi / 8 + k * math.pi / 4)) for k in range(8)]


def sign_textures(out):
    S = 256
    tex = {}
    # STOP (R-2): red octagon, white border, white text
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.polygon(octagon(S / 2, S / 2, S / 2), fill=(240, 240, 240, 255))
    d.polygon(octagon(S / 2, S / 2, S / 2 - 10), fill=(196, 22, 28, 255))
    d.text((S / 2, S / 2), "STOP", font=font(70), fill=(245, 245, 245, 255), anchor="mm")
    tex["sign_stop"] = im
    # give way (R-1): inverted triangle, red border, white inside
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.polygon([(0, 18), (S, 18), (S / 2, S - 8)], fill=(196, 22, 28, 255))
    d.polygon([(34, 36), (S - 34, 36), (S / 2, S - 50)], fill=(245, 245, 245, 255))
    tex["sign_give_way"] = im
    # generic regulatory sign: red ring, white disc (speed limit look-alike)
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse([2, 2, S - 2, S - 2], fill=(196, 22, 28, 255))
    d.ellipse([30, 30, S - 30, S - 30], fill=(245, 245, 245, 255))
    d.text((S / 2, S / 2), "40", font=font(96), fill=(20, 20, 20, 255), anchor="mm")
    tex["sign_round"] = im
    # bus stop plate: blue with a white "BUS"
    im = Image.new("RGBA", (S, S), (24, 80, 170, 255))
    d = ImageDraw.Draw(im)
    d.rectangle([8, 8, S - 8, S - 8], outline=(245, 245, 245, 255), width=8)
    d.text((S / 2, S / 2), "BUS", font=font(90), fill=(245, 245, 245, 255), anchor="mm")
    tex["sign_bus"] = im
    # information board: map-like panel
    im = Image.new("RGBA", (S * 2, S), (226, 216, 186, 255))
    d = ImageDraw.Draw(im)
    rng = np.random.default_rng(3)
    for _ in range(14):
        x, y = rng.integers(20, 2 * S - 60), rng.integers(50, S - 40)
        d.ellipse([x, y, x + rng.integers(30, 90), y + rng.integers(20, 60)], fill=(150 + rng.integers(0, 60), 180, 130, 255))
    for _ in range(6):
        pts = [(int(rng.integers(10, 2 * S - 10)), int(rng.integers(50, S - 10))) for _ in range(4)]
        d.line(pts, fill=(170, 60, 40, 255), width=4)
    d.rectangle([0, 0, 2 * S, 40], fill=(70, 100, 60, 255))
    d.text((S, 20), "Sierra de Guadarrama", font=font(26), fill=(245, 245, 235, 255), anchor="mm")
    d.rectangle([0, 0, 2 * S - 1, S - 1], outline=(90, 64, 40, 255), width=10)
    tex["info_panel"] = im
    # Correos post box front: yellow with the blue horn logo stand-in
    im = Image.new("RGBA", (S, S), (250, 200, 20, 255))
    d = ImageDraw.Draw(im)
    d.rectangle([40, 30, S - 40, 60], fill=(30, 30, 30, 255))  # slot
    d.ellipse([S / 2 - 50, 110, S / 2 + 50, 210], fill=(20, 50, 130, 255))
    d.ellipse([S / 2 - 30, 130, S / 2 + 30, 190], fill=(250, 200, 20, 255))
    d.text((S / 2, 236), "CORREOS", font=font(26), fill=(20, 50, 130, 255), anchor="mm")
    tex["post_box_front"] = im
    # lift gate arm: red/white stripes
    im = Image.new("RGBA", (S, 32), (240, 240, 240, 255))
    d = ImageDraw.Draw(im)
    for k in range(0, S, 64):
        d.rectangle([k, 0, k + 31, 32], fill=(200, 30, 30, 255))
    tex["stripes"] = im
    files = {}
    for name, im in tex.items():
        f = out / "textures" / f"{name}.png"
        im.save(f, optimize=True)
        files[name] = f"textures/{name}.png"
    return files


# --- procedural models ------------------------------------------------------------------------------------------
def sign_post(m, h=2.2):
    m.cylinder("galvanised", 0, 0, 0, h + 0.35, 0.035, seg=8)


def build_models():
    M = {}

    m = Mesh()  # STOP sign: plate centred at 2.2 m, facing +z
    sign_post(m)
    m.plate("sign_stop", "galvanised", octagon(0, 0, 0.35), (0, 2.25, 0.05))
    M["sign_stop"] = m

    m = Mesh()
    sign_post(m)
    m.plate("sign_give_way", "galvanised", [(-0.45, 0.26), (0.45, 0.26), (0, -0.52)], (0, 2.35, 0.05))
    M["sign_give_way"] = m

    m = Mesh()
    sign_post(m)
    m.plate("sign_round", "galvanised", [(0.3 * math.cos(2 * math.pi * k / 20), 0.3 * math.sin(2 * math.pi * k / 20)) for k in range(20)],
            (0, 2.25, 0.05))
    M["sign_round"] = m

    m = Mesh()
    sign_post(m, 2.6)
    m.plate("sign_bus", "galvanised", [(-0.25, -0.25), (0.25, -0.25), (0.25, 0.25), (-0.25, 0.25)], (0, 2.6, 0.05))
    M["bus_stop"] = m

    m = Mesh()  # bus shelter: frame, glass back and sides, roof, bench
    for x in (-1.9, 1.9):
        for z in (-0.6, 0.6):
            m.box("metal_dark", (x, 1.15, z), (0.08, 2.3, 0.08))
    m.box("metal_dark", (0, 2.35, 0), (4.0, 0.1, 1.5))
    m.box("glass", (0, 1.25, -0.62), (3.8, 1.9, 0.03))
    m.box("glass", (-1.92, 1.25, 0), (0.03, 1.9, 1.15))
    m.box("glass", (1.92, 1.25, 0), (0.03, 1.9, 1.15))
    m.box("wood", (0, 0.45, -0.35), (3.2, 0.06, 0.4))
    m.box("metal_dark", (0, 0.22, -0.35), (3.0, 0.44, 0.05))
    merge(m, M["bus_stop"], (2.4, 0, 0.9))  # bus stop pole at the front right of the shelter
    M["bus_shelter"] = m

    m = Mesh()  # traffic signals: pole + head with three lights facing +z
    m.cylinder("metal_dark", 0, 0, 0, 3.2, 0.06)
    m.box("black", (0, 2.9, 0.12), (0.3, 0.9, 0.22))
    for y, c in ((3.17, "lamp_red"), (2.9, "lamp_amber"), (2.63, "lamp_green")):
        m.plate(c, "black", [(0.09 * math.cos(2 * math.pi * k / 12), 0.09 * math.sin(2 * math.pi * k / 12)) for k in range(12)],
                (0, y, 0.24), 0.02)
    M["traffic_signals"] = m

    m = Mesh()
    m.cylinder("galvanised", 0, 0, 0, 3.0, 0.08)
    m.box("metal_grey", (0, 2.9, 0.1), (0.35, 0.3, 0.45))
    M["speed_camera"] = m

    m = Mesh()  # park bench: wooden slats, cast iron sides, front +z
    for x in (-0.75, 0.75):
        m.box("metal_dark", (x, 0.22, 0.1), (0.06, 0.44, 0.5))
        m.box("metal_dark", (x, 0.65, -0.17), (0.06, 0.45, 0.06), yaw=0)
    for k in range(4):
        m.box("wood", (0, 0.45, 0.27 - k * 0.12), (1.8, 0.04, 0.09))
    for k in range(3):
        m.box("wood", (0, 0.6 + k * 0.13, -0.2), (1.8, 0.09, 0.03))
    M["bench"] = m

    m = Mesh()  # papelera: green bin on a post
    m.cylinder("metal_dark", 0, 0, 0, 1.0, 0.03)
    m.cylinder("green_bin", 0, 0.22, 0.45, 0.95, 0.2, seg=12)
    M["waste_basket"] = m

    m = Mesh()  # recycling: yellow (packaging), blue (paper) containers and a green glass igloo
    for x, c in ((-1.6, "yellow_bin"), (0.0, "blue_bin")):
        m.box(c, (x, 0.75, 0), (1.5, 1.4, 1.2))
        m.box("metal_dark", (x, 1.5, 0), (1.55, 0.12, 1.25))
    m.cylinder("glass_green", 1.6, 0, 0, 0.6, 0.75, seg=14, caps=False)
    m.dome("glass_green", 1.6, 0, 0.6, 0.75, 0.75)
    m.cylinder("metal_dark", 1.6, 0, 1.3, 1.6, 0.06)
    M["recycling"] = m

    # single street containers (Spanish colour code): glass igloo, blue paper, yellow packaging, green general waste
    m = Mesh()
    m.cylinder("glass_green", 0, 0, 0, 0.6, 0.75, seg=14, caps=False)
    m.dome("glass_green", 0, 0, 0.6, 0.75, 0.75)
    m.cylinder("metal_dark", 0, 0, 1.3, 1.6, 0.06)
    M["container_glass"] = m
    for name, c in (("container_paper", "blue_bin"), ("container_packaging", "yellow_bin"), ("container_waste", "green_bin")):
        m = Mesh()
        m.box(c, (0, 0.75, 0), (1.5, 1.4, 1.2))
        m.box("metal_dark", (0, 1.5, 0), (1.55, 0.12, 1.25))
        for x in (-0.6, 0.6):
            m.cylinder("black", x, 0.45, 0.0, 0.05, 0.05, seg=8)
        M[name] = m

    m = Mesh()  # drinking fountain: granite pillar with a basin
    m.box("granite", (0, 0.5, 0), (0.35, 1.0, 0.35))
    m.box("granite", (0, 0.75, 0.3), (0.45, 0.08, 0.3))
    m.cylinder("galvanised", 0, 0.12, 0.9, 0.95, 0.02)
    M["drinking_fountain"] = m

    m = Mesh()  # fountain: round granite basin, water, central column
    m.cylinder("granite", 0, 0, 0, 0.55, 1.6, seg=24, caps=False)
    m.cylinder("granite", 0, 0, 0, 0.55, 1.35, seg=24, caps=False)
    m.cylinder("water", 0, 0, 0.42, 0.45, 1.35, seg=24)
    m.cylinder("granite", 0, 0, 0, 1.6, 0.18, seg=10)
    m.cylinder("granite", 0, 0, 1.4, 1.5, 0.4, seg=12)
    M["fountain"] = m

    m = Mesh()  # Correos post box
    m.box("correos_yellow", (0, 0.75, 0), (0.45, 0.7, 0.4), front_mat="post_box_front")
    m.box("correos_yellow", (0, 1.12, 0), (0.5, 0.05, 0.45))
    for x in (-0.18, 0.18):
        m.box("metal_dark", (x, 0.2, 0), (0.05, 0.4, 0.05))
    M["post_box"] = m

    m = Mesh()  # telephone: post with a hood
    m.box("metal_grey", (0, 0.6, 0), (0.12, 1.2, 0.12))
    m.box("blue_sign", (0, 1.6, 0.1), (0.6, 0.8, 0.35))
    m.box("black", (0, 1.45, 0.26), (0.25, 0.35, 0.05))
    M["telephone"] = m

    m = Mesh()  # bicycle parking: 4 inverted-U hoops
    for k in range(4):
        x = -1.2 + k * 0.8
        path = [(x - 0.3, 0, 0)] + [(x - 0.3 * math.cos(math.pi * i / 8), 0.75 + 0.25 * math.sin(math.pi * i / 8), 0)
                                     for i in range(9)] + [(x + 0.3, 0, 0)]
        m.sweep("galvanised", path, 0.025)
    M["bicycle_parking"] = m

    m = Mesh()  # info board: two posts and a tilted map panel facing +z
    for x in (-0.65, 0.65):
        m.box("wood_dark", (x, 0.75, 0), (0.1, 1.5, 0.1))
    m.plate("info_panel", "wood_dark", [(-0.7, -0.35), (0.7, -0.35), (0.7, 0.35), (-0.7, 0.35)], (0, 1.3, 0.07), 0.05)
    m.box("wood_dark", (0, 1.75, 0.0), (1.6, 0.06, 0.3))
    M["info_board"] = m

    m = Mesh()  # guidepost: wooden post with two finger boards
    m.box("wood_dark", (0, 1.15, 0), (0.12, 2.3, 0.12))
    m.box("wood", (0.4, 1.95, 0), (0.7, 0.15, 0.03))
    m.box("wood", (-0.4, 1.7, 0), (0.7, 0.15, 0.03), yaw=0.6)
    M["guidepost"] = m

    m = Mesh()  # farm gate: 4 m tubular gate between two posts (spans x)
    for x in (-2.1, 2.1):
        m.cylinder("galvanised", x, 0, 0, 1.4, 0.07)
    for y in (0.3, 0.7, 1.1):
        m.sweep("galvanised", [(-2.0, y, 0), (2.0, y, 0)], 0.025)
    for x in (-1.0, 0.0, 1.0):
        m.sweep("galvanised", [(x, 0.3, 0), (x, 1.1, 0)], 0.02)
    m.sweep("galvanised", [(-2.0, 0.3, 0), (0.0, 1.1, 0)], 0.02)
    M["gate"] = m

    m = Mesh()  # lift gate: post at x = 0, striped arm along +x (5 m)
    m.box("white", (0, 0.5, 0), (0.25, 1.0, 0.25))
    m.box("metal_dark", (-0.4, 0.95, 0), (0.6, 0.18, 0.12))
    m.box("stripes", (2.6, 0.95, 0), (5.0, 0.1, 0.08))
    M["lift_gate"] = m

    m = Mesh()
    m.cylinder("metal_dark", 0, 0, 0, 0.9, 0.08, seg=10)
    m.cylinder("white", 0, 0, 0.75, 0.82, 0.082, seg=10, caps=False)
    M["bollard"] = m

    m = Mesh()
    m.box("concrete", (0, 0.4, 0), (1.0, 0.8, 0.6))
    M["concrete_block"] = m

    m = Mesh()  # wooden power pole: 9 m, crossarm, insulators
    m.cylinder("wood_pole", 0, 0, 0, 9.0, 0.13, r1=0.09, seg=8)
    m.box("wood_pole", (0, 8.6, 0), (1.8, 0.1, 0.1))
    for x in (-0.8, 0.0, 0.8):
        m.cylinder("white", x, 0, 8.65, 8.9, 0.04, seg=6)
    M["power_pole"] = m

    m = Mesh()
    m.cylinder("galvanised", 0, 0, 0, 8.0, 0.06, r1=0.04)
    m.cylinder("concrete", 0, 0, 0, 0.3, 0.3, seg=10)
    M["flagpole"] = m

    m = Mesh()
    m.cylinder("red", 0, 0, 0, 0.75, 0.11, seg=10)
    m.cylinder("red", 0, 0, 0.75, 0.85, 0.08, seg=10)
    m.box("red", (0, 0.55, 0), (0.38, 0.1, 0.1))
    M["fire_hydrant"] = m

    m = Mesh()
    m.box("white", (0, 0.75, 0), (0.5, 1.5, 0.35))
    m.box("lamp_green", (0, 1.3, 0.18), (0.3, 0.15, 0.01))
    M["charging_station"] = m

    m = Mesh()
    m.cylinder("metal_dark", 0, 0, 0, 0.3, 0.65, seg=16)
    m.cylinder("white", 0, 0, 0.3, 2.8, 0.6, seg=16, caps=False)
    m.dome("metal_dark", 0, 0, 2.8, 0.65, 0.4, seg=16)
    M["advertising_column"] = m

    m = Mesh()  # picnic shelter: posts and a gabled roof (3 x 4 m)
    for x in (-1.4, 1.4):
        for z in (-1.9, 1.9):
            m.box("wood_dark", (x, 1.15, z), (0.15, 2.3, 0.15))
    for z0, z1 in ((-2.2, 2.2),):
        m.quad("clay_roof", (-1.8, 2.3, z1), (0, 3.1, z1), (0, 3.1, z0), (-1.8, 2.3, z0))
        m.quad("clay_roof", (0, 3.1, z1), (1.8, 2.3, z1), (1.8, 2.3, z0), (0, 3.1, z0))
        m.quad("wood_dark", (-1.8, 2.3, z0), (0, 3.1, z0), (0, 3.1, z1), (-1.8, 2.3, z1))
        m.quad("wood_dark", (0, 3.1, z0), (1.8, 2.3, z0), (1.8, 2.3, z1), (0, 3.1, z1))
    m.box("wood", (0, 0.75, 0), (0.9, 0.06, 2.0))
    m.box("wood_dark", (0, 0.37, 0), (0.1, 0.74, 1.6))
    M["picnic_shelter"] = m
    return M


def merge(dst, src, offset):
    for mat, (p, n, uv) in src.parts.items():
        d = dst._p(mat)
        d[0].extend(np.asarray(v) + np.asarray(offset) for v in p)
        d[1].extend(n)
        d[2].extend(uv)


# --- Poly Haven glTF -> parts ------------------------------------------------------------------------------------
COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
DTYPES = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}


def fetch(url, path):
    if not path.exists():
        print("download", url)
        path.parent.mkdir(parents=True, exist_ok=True)
        req = urllib.request.Request(url, headers={"User-Agent": "spain-tiler-asset-import"})
        with urllib.request.urlopen(req, timeout=180) as r:
            path.write_bytes(r.read())
    return path


def node_matrix(node):
    if "matrix" in node:
        return np.asarray(node["matrix"], dtype=np.float64).reshape(4, 4).T
    t = np.asarray(node.get("translation", [0, 0, 0]), dtype=np.float64)
    x, y, z, w = node.get("rotation", [0, 0, 0, 1])
    s = np.asarray(node.get("scale", [1, 1, 1]), dtype=np.float64)
    R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    M = np.eye(4)
    M[:3, :3] = R * s
    M[:3, 3] = t
    return M


def load_polyhaven(asset, cache, out):
    meta_path = cache / asset / "files.json"
    if not meta_path.exists():
        fetch(f"https://api.polyhaven.com/files/{asset}", meta_path)
    files = json.loads(meta_path.read_text(encoding="utf-8"))["gltf"]["1k"]["gltf"]
    gpath = fetch(files["url"], cache / asset / Path(files["url"]).name)
    for rel, inc in files.get("include", {}).items():
        fetch(inc["url"], cache / asset / rel)
    g = json.loads(gpath.read_text(encoding="utf-8"))
    bins = [(cache / asset / b["uri"]).read_bytes() for b in g["buffers"]]

    def acc(i):
        a = g["accessors"][i]
        bv = g["bufferViews"][a["bufferView"]]
        n = COMPONENTS[a["type"]]
        dt = DTYPES[a["componentType"]]
        stride = bv.get("byteStride")
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        if stride and stride != n * np.dtype(dt).itemsize:
            raw = np.frombuffer(bins[bv["buffer"]], np.uint8, stride * (a["count"] - 1) + n * np.dtype(dt).itemsize, off)
            return np.stack([np.frombuffer(raw[k * stride:k * stride + n * np.dtype(dt).itemsize].tobytes(), dt) for k in range(a["count"])])
        return np.frombuffer(bins[bv["buffer"]], dt, a["count"] * n, off).reshape(-1, n)

    mesh = Mesh()
    materials = {}
    spec = POLYHAVEN[asset]

    def visit(ni, parent):
        node = g["nodes"][ni]
        M = parent @ node_matrix(node)
        if "mesh" in node:
            for p in g["meshes"][node["mesh"]]["primitives"]:
                pos = acc(p["attributes"]["POSITION"]).astype(np.float64)
                nrm = acc(p["attributes"]["NORMAL"]).astype(np.float64)
                uv = acc(p["attributes"]["TEXCOORD_0"]).astype(np.float64) if "TEXCOORD_0" in p["attributes"] else np.zeros((len(pos), 2))
                idx = acc(p["indices"]).reshape(-1).astype(np.int64) if "indices" in p else np.arange(len(pos))
                pos = (M[:3, :3] @ pos.T).T + M[:3, 3]
                nm = np.linalg.inv(M[:3, :3]).T
                nrm = (nm @ nrm.T).T
                nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-12)
                mi = p.get("material", -1)
                mname = f"{spec['name']}_{mi}"
                if mname not in materials:
                    materials[mname] = g["materials"][mi] if mi >= 0 else {}
                part = mesh._p(mname)
                for k in idx:
                    part[0].append(pos[k])
                    part[1].append(nrm[k])
                    part[2].append(uv[k])
        for c in node.get("children", []):
            visit(c, M)

    for ni in g["scenes"][g.get("scene", 0)]["nodes"]:
        visit(ni, np.eye(4))
    # stand on y = 0, centred, scaled to the target height
    allp = np.concatenate([np.asarray(p[0]) for p in mesh.parts.values()])
    lo, hi = allp.min(axis=0), allp.max(axis=0)
    s = spec["height_m"] / (hi[1] - lo[1]) if spec["height_m"] else 1.0
    shift = np.array([(lo[0] + hi[0]) / 2, lo[1], (lo[2] + hi[2]) / 2])
    for part in mesh.parts.values():
        part[0] = [(np.asarray(v) - shift) * s for v in part[0]]
    # materials: base colour texture only (the Godot loader reads base colour), reduced to 512 px
    mats = {}
    for mname, m in materials.items():
        pbr = m.get("pbrMetallicRoughness", {})
        entry = {"color_linear": [round(float(v), 4) for v in pbr.get("baseColorFactor", [1, 1, 1, 1])],
                 "metallic": float(pbr.get("metallicFactor", 0.0)), "roughness": float(pbr.get("roughnessFactor", 0.8)),
                 "alpha_mode": m.get("alphaMode", "OPAQUE"), "alpha_cutoff": float(m.get("alphaCutoff", 0.5)),
                 "double_sided": bool(m.get("doubleSided", False)), "texture": None}
        # Poly Haven puts metalness in a texture: use a moderate constant
        entry["metallic"] = min(entry["metallic"], 0.5)
        if "baseColorTexture" in pbr:
            img = g["images"][g["textures"][pbr["baseColorTexture"]["index"]]["source"]]
            im = Image.open(cache / asset / img["uri"]).convert("RGBA" if entry["alpha_mode"] != "OPAQUE" else "RGB")
            im.thumbnail((512, 512), Image.LANCZOS)
            ext = "png" if entry["alpha_mode"] != "OPAQUE" else "jpg"
            f = out / "textures" / f"{mname}.{ext}"
            im.save(f, quality=88) if ext == "jpg" else im.save(f, optimize=True)
            entry["texture"] = f"textures/{mname}.{ext}"
        mats[mname] = entry
    return mesh, mats


# --- output ------------------------------------------------------------------------------------------------------
def write_model(name, mesh, out):
    blob = bytearray()

    def put(arr):
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        blob.extend(np.ascontiguousarray(arr).tobytes())
        return off

    prims = []
    allp = []
    for mat, (p, n, uv) in mesh.parts.items():
        if not p:
            continue
        pos = np.asarray(p, dtype=np.float32)
        nrm = np.asarray(n, dtype=np.float32)
        tex = np.asarray(uv, dtype=np.float32)
        # merge identical vertices (flat-shaded faces keep their own normals)
        key = np.concatenate([pos, nrm, tex], axis=1)
        uniq, inv = np.unique(np.round(key, 5), axis=0, return_inverse=True)
        pos, nrm, tex = uniq[:, :3].astype(np.float32), uniq[:, 3:6].astype(np.float32), uniq[:, 6:8].astype(np.float32)
        idx = inv.reshape(-1).astype(np.uint16 if len(pos) <= 65535 else np.uint32)
        allp.append(pos)
        prims.append({"material": mat, "vertex_count": int(len(pos)), "index_count": int(len(idx)),
                      "index_type": 5123 if idx.dtype == np.uint16 else 5125,
                      "min": [float(v) for v in pos.min(axis=0)], "max": [float(v) for v in pos.max(axis=0)],
                      "offsets": {"POSITION": put(pos), "NORMAL": put(nrm), "TEXCOORD_0": put(tex), "indices": put(idx)}})
    while len(blob) % 4:
        blob.append(0)
    (out / "models" / f"{name}.bin").write_bytes(bytes(blob))
    allp = np.concatenate(allp)
    lo, hi = allp.min(axis=0), allp.max(axis=0)
    return {"name": name, "file": f"models/{name}.bin", "byte_length": len(blob),
            "triangles": sum(p["index_count"] for p in prims) // 3,
            "height_m": round(float(hi[1]), 3), "half_extent_m": round(float(max(abs(lo[0]), hi[0], abs(lo[2]), hi[2])), 3),
            "width_m": round(float(hi[0] - lo[0]), 3), "primitives": prims}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", default=Path(".cache/polyhaven"), type=Path)
    ap.add_argument("--out", default=Path("assets/furniture"), type=Path)
    args = ap.parse_args()
    out = args.out
    (out / "models").mkdir(parents=True, exist_ok=True)
    (out / "textures").mkdir(parents=True, exist_ok=True)

    materials = {}
    for name, (rgb, rough, metal) in COLORS.items():
        materials[name] = {"color_linear": srgb_lin(rgb) + [1.0], "metallic": metal, "roughness": rough,
                           "alpha_mode": "OPAQUE", "alpha_cutoff": 0.5, "double_sided": False, "texture": None}
    for name, f in sign_textures(out).items():
        alpha = name.startswith("sign_") and name != "sign_bus"
        materials[name] = {"color_linear": [1, 1, 1, 1], "metallic": 0.0, "roughness": 0.5,
                           "alpha_mode": "MASK" if alpha else "OPAQUE", "alpha_cutoff": 0.5, "double_sided": False,
                           "texture": f}
    materials["glass"].update({"alpha_mode": "BLEND", "double_sided": True})
    materials["glass"]["color_linear"][3] = 0.35

    meshes = build_models()
    for asset in POLYHAVEN:
        mesh, mats = load_polyhaven(asset, args.cache, out)
        meshes[POLYHAVEN[asset]["name"]] = mesh
        materials.update(mats)
    models = [write_model(name, mesh, out) for name, mesh in meshes.items()]
    used = {p["material"] for m in models for p in m["primitives"]}
    materials = {k: v for k, v in materials.items() if k in used}
    names = {m["name"] for m in models}
    for r in RULES:
        assert r["model"] is None or r["model"] in names, r
    manifest = {
        "version": 1,
        "sources": [{"name": "Poly Haven", "url": "https://polyhaven.com", "license": "CC0 1.0",
                     "models": {a: f"https://polyhaven.com/a/{a}" for a in POLYHAVEN}},
                    {"name": "procedural (tools/import_furniture.py)", "license": "CC0 1.0"}],
        "materials": materials,
        "models": models,
        "rules": RULES,
    }
    (out / "furniture.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    (out / "LICENSE.txt").write_text(
        "Street furniture for spain-tiler, written by tools/import_furniture.py.\n\n"
        "Poly Haven models (https://polyhaven.com), CC0 1.0 Universal:\n"
        + "".join(f"  {a}: https://polyhaven.com/a/{a}\n" for a in POLYHAVEN)
        + "\nAll other models and the sign faces are generated by the script (CC0 1.0).\n",
        encoding="utf-8")
    for m in models:
        print(f"{m['name']:18s} {m['triangles']:6d} tris  {m['byte_length'] // 1024:5d} KB  h {m['height_m']:.2f} m")
    total = sum(f.stat().st_size for f in out.rglob("*") if f.is_file())
    print(f"total {total / 1e6:.2f} MB")


if __name__ == "__main__":
    main()
