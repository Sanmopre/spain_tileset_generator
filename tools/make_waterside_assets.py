"""Makes assets/waterside: what stands along rivers and lakes (tiler waterside): common reed, cattail and rush in clumps, and the
rocks of river beds. Each model has three levels of detail, the lighter ones with fewer and wider leaves.

  python tools/make_waterside_assets.py        needs numpy and pillow; the same files in every run

assets/waterside/waterside.json          materials, and models: size, levels 0 (close), 1, 2 (far)
assets/textures/waterworks/falling_water.jpg
assets/waterside/models/*_<level>.bin    as in assets/models (tools/models/files.py)
Plants have no pictures: their colours are in the vertices. Rocks are drawn with the rock of assets/textures (tiler waterside).
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "models"))
from files import dump, triangles, write_level  # noqa: E402

OUT = HERE.parent / "assets" / "waterside"
# (as they look; the files have them linear)
GREEN, YOUNG, STRAW, BROWN, PLUME = [np.array(c, float) for c in ((.33, .43, .17), (.45, .52, .23), (.62, .54, .34), (.30, .19, .11), (.52, .43, .33))]
RUSH = np.array((.25, .35, .17))


class Leaves:
    """strips of quads, drawn from both sides; their normals lean upwards, so that a clump is lit like one thing"""

    def __init__(self): self.p, self.n, self.uv, self.c, self.t = [], [], [], [], []

    def strip(self, line, widths, side, colours):
        """line: points from the foot to the tip; side: across; a width of 0 ends in a point"""
        b = sum(len(x) for x in self.p); line = np.asarray(line, float); side = np.asarray(side, float) / np.linalg.norm(side); rows, at = [], b
        for q, w, c in zip(line, widths, colours):
            pts = [q] if w <= 1e-6 else [q - side * w / 2, q + side * w / 2]
            self.p.append(np.array(pts)); self.c.append(np.array([c] * len(pts))); self.uv.append(np.zeros((len(pts), 2)))
            out = np.array([q[0], q[1], 0.0]); n = out / max(np.linalg.norm(out), 1e-6) * .55 + np.array([0, 0, .84]); self.n.append(np.array([n / np.linalg.norm(n)] * len(pts)))
            rows.append(list(range(at, at + len(pts)))); at += len(pts)
        for a, d in zip(rows, rows[1:]):
            if len(a) == 2 and len(d) == 2: self.t += [(a[0], a[1], d[1]), (a[0], d[1], d[0])]
            elif len(a) == 2: self.t.append((a[0], a[1], d[0]))
            elif len(d) == 2: self.t.append((a[0], d[1], d[0]))

    def spindle(self, foot, up, r, length, colour, sides):
        """a thin body along `up`: the seed head of a cattail, a plume"""
        b = sum(len(x) for x in self.p); up = np.asarray(up, float) / np.linalg.norm(up); s = np.cross(up, [1, .1, 0]); s /= np.linalg.norm(s); u = np.cross(up, s); prof = [(0, .3), (.12, 1), (.85, 1), (1, .3)] if sides > 3 else [(0, .8), (1, .8)]
        for h, k in prof:
            ring = [s * math.cos(i * math.tau / sides) + u * math.sin(i * math.tau / sides) for i in range(sides)]
            self.p.append(np.array([foot + up * h * length + q * r * k for q in ring])); self.n.append(np.array(ring)); self.c.append(np.array([colour] * sides)); self.uv.append(np.zeros((sides, 2)))
        for i in range(len(prof) - 1):
            for j in range(sides):
                k = (j + 1) % sides; a, d = b + i * sides, b + (i + 1) * sides; self.t += [(a + j, a + k, d + k), (a + j, d + k, d + j)]

    def part(self): return dict(p=np.concatenate(self.p), n=np.concatenate(self.n), uv=np.concatenate(self.uv), c=np.clip(np.concatenate(self.c), 0, 1) ** 2.2, tri=np.array(self.t))


def shade(c, h):
    """darker at the foot, where the neighbours take the light"""
    return np.clip(c * (.35 + .65 * min(1.0, h)), 0, 1)


def reed(rng, lod, height, radius, stems, dry):
    """Phragmites: stems with leaves that hang to one side, some with a plume"""
    m = Leaves(); lee = rng.uniform(0, math.tau); every = (1, 2, 5)[lod]
    for i in range(stems):
        r, a = radius * math.sqrt(rng.uniform()), rng.uniform(0, math.tau); foot = np.array([r * math.cos(a), r * math.sin(a), 0]); h = height * rng.uniform(.68, 1.0); lean = rng.normal(0, .05, 2) + foot[:2] * .12
        old = rng.uniform() < dry; col = STRAW * rng.uniform(.8, 1.1) if old else GREEN * rng.uniform(.85, 1.2) + (YOUNG - GREEN) * rng.uniform(0, .7); plume = rng.uniform() < .45; hang = [(rng.uniform(.55, .95), lee + rng.normal(0, .9), rng.uniform(.28, .5)) for _ in range(5)]; turn = rng.uniform(0, math.tau)
        if i % every: continue
        wide = (1, 1.7, 3.4)[lod]; at = lambda t: foot + np.array([lean[0] * h * t * t, lean[1] * h * t * t, h * t])
        steps = (0, .5, 1) if lod < 2 else (0, 1); side = (math.cos(turn), math.sin(turn), 0)
        m.strip([at(t) for t in steps], [.012 * wide] * len(steps), side, [shade(col * .9, t + .1) for t in steps])
        for k, (t, way, l) in enumerate(hang):
            if lod == 1 and k > 3 or lod == 2 and k > 1: continue
            d = np.array([math.cos(way), math.sin(way), 0]); q = at(t * (1 if lod < 2 else .8)); l *= height / 2.6 * (1 if lod < 2 else 1.5); across = np.cross(d, [0, 0, 1])
            line = [q, q + d * l * .45 + np.array([0, 0, l * .38]), q + d * l + np.array([0, 0, l * .12])]; tip = np.clip(col * 1.25, 0, 1)
            m.strip(line if lod < 2 else [line[0], line[2]], [.022 * wide, .026 * wide, 0] if lod < 2 else [.03 * wide, 0], across, [shade(col, t + .15), col, tip] if lod < 2 else [col, tip])
        if plume:
            q = at(1.0); d = np.array([math.cos(lee), math.sin(lee), 0]); c = PLUME * rng.uniform(.8, 1.1)
            for turned in ((0, 1.6) if lod == 0 else (0,)):
                s = np.array([math.cos(turn + turned), math.sin(turn + turned), 0]); m.strip([q - [0, 0, .02], q + d * .05 + [0, 0, .12], q + d * .14 + [0, 0, .27]], [.02, .065 * min(wide, 2), 0], s, [c * .8, c, c])
    return {"leaves_reed": m.part()}


def cattail(rng, lod, height, radius, stems, dry):
    """Typha: stiff upright leaves, brown heads"""
    m = Leaves(); every = (1, 2, 5)[lod]; wide = (1, 1.7, 3.6)[lod]
    for i in range(stems):
        r, a = radius * math.sqrt(rng.uniform()), rng.uniform(0, math.tau); foot = np.array([r * math.cos(a), r * math.sin(a), 0]); h = height * rng.uniform(.65, 1.0); lean = rng.normal(0, .09, 2) + foot[:2] * .2; turn = rng.uniform(0, math.tau); old = rng.uniform() < dry; bend = rng.uniform(0, .5)
        col = STRAW * rng.uniform(.75, 1.05) if old else GREEN * rng.uniform(.9, 1.3); head = rng.uniform() < .22
        if i % every: continue
        at = lambda t: foot + np.array([lean[0] * h * t * (1 + bend * t), lean[1] * h * t * (1 + bend * t), h * t * (1 - .12 * bend * t)]); side = np.array([math.cos(turn), math.sin(turn), 0])
        if head:
            m.strip([at(0), at(.95)], [.012 * wide] * 2, side, [shade(col, .1), col]); q = at(.80); m.spindle(q, at(.95) - q, .016 * (1, 1.2, 1.7)[lod], .19, BROWN * rng.uniform(.8, 1.3), (6, 4, 3)[lod])
        else:
            t = (0, .35, .7, 1) if lod == 0 else (0, .5, 1) if lod == 1 else (0, 1); m.strip([at(x) for x in t], [.02 * wide * k for k in ((1, 1, .8, 0) if lod == 0 else (1, .9, 0) if lod == 1 else (1, 0))], side, [shade(col * (1 + .25 * x), x + .1) for x in t])
    return {"leaves_reed": m.part()}


def rush(rng, lod, height, radius, stems, dry):
    """Juncus: a dense tuft of thin round blades"""
    m = Leaves(); every = (1, 3, 9)[lod]; wide = (1, 2.2, 5)[lod]
    for i in range(stems):
        r, a = radius * math.sqrt(rng.uniform()) * .5, rng.uniform(0, math.tau); foot = np.array([r * math.cos(a), r * math.sin(a), 0]); h = height * rng.uniform(.6, 1.0); out = np.array([math.cos(a), math.sin(a)]) * rng.uniform(.1, .6); turn = rng.uniform(0, math.tau); col = STRAW * .8 if rng.uniform() < dry else RUSH * rng.uniform(.8, 1.5)
        if i % every: continue
        at = lambda t: foot + np.array([out[0] * h * t * t, out[1] * h * t * t, h * t * (1 - .15 * t)]); t = (0, .5, 1) if lod < 2 else (0, 1)
        m.strip([at(x) for x in t], [.007 * wide, .006 * wide, 0] if lod < 2 else [.007 * wide, 0], (math.cos(turn), math.sin(turn), 0), [shade(col * (1 + .3 * x), x + .1) for x in t])
    return {"leaves_reed": m.part()}


def rock(rng, lod, flat):
    """a boulder that a river has rounded, about 1 m in radius around the origin"""
    g = (1 + 5 ** .5) / 2; p = np.array([(-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g), (0, -1, -g), (0, 1, -g), (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1)], float); p /= np.linalg.norm(p[0])
    t = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    cuts = [(v / np.linalg.norm(v), rng.uniform(.62, .95)) for v in rng.normal(0, 1, (9, 3))]; waves = [(rng.normal(0, 1, 3) * k, rng.uniform(0, 6), .05 / k ** .6) for k in (1.6, 2.6, 4.5, 8, 13)]; squash = np.array([rng.uniform(.85, 1.15), rng.uniform(.75, 1), flat])
    for _ in range((3, 2, 1)[lod]):
        mid, new, p = {}, [], list(p)
        def half(a, b):
            k = (min(a, b), max(a, b))
            if k not in mid: q = p[a] + p[b]; mid[k] = len(p); p.append(q / np.linalg.norm(q))
            return mid[k]
        for a, b, c in t: d, e, f = half(a, b), half(b, c), half(c, a); new += [(a, d, f), (b, e, d), (c, f, e), (d, e, f)]
        t = new
    d = np.array(p); r = np.ones(len(d))
    for v, k in cuts: s = d @ v; r = np.where(s > 0, np.minimum(r, 1 / (np.maximum(s / k, 1e-6) ** 6 + 1 + 1e-9) ** (1 / 6) * 1.02 + 0), r)
    for w, o, a in waves: r = r + np.sin(d @ w * 2 + o) * a
    q = d * r[:, None] * squash; T = np.array(t); n = np.zeros_like(q); f = np.cross(q[T[:, 1]] - q[T[:, 0]], q[T[:, 2]] - q[T[:, 0]])
    for i in range(3): np.add.at(n, T[:, i], f)
    n /= np.linalg.norm(n, axis=1, keepdims=True); tone = .78 + .3 * np.clip(q[:, 2] / flat, -1, 1)[:, None] * .5 + np.sin(q @ np.array([5., 7, 3]))[:, None] * .05; c = np.clip(np.array([.40, .37, .32]) * tone, 0, 1)
    # stained dark and green where the water comes and goes
    uv = np.stack([np.arctan2(q[:, 1], q[:, 0]) / math.tau * 3, q[:, 2] * .5], 1); uv = np.stack([q[:, 0] + q[:, 2] * .5, q[:, 1] + q[:, 2] * .5], 1) * .5
    return {"rock_river": dict(p=q, n=n, uv=uv, c=c, tri=T)}


KITS = {"reed_1": (reed, 11, dict(height=3.0, radius=.62, stems=46, dry=.3)), "reed_2": (reed, 12, dict(height=2.5, radius=.7, stems=52, dry=.2)), "reed_3": (reed, 13, dict(height=3.5, radius=.55, stems=38, dry=.45)),
        "cattail_1": (cattail, 21, dict(height=2.1, radius=.5, stems=70, dry=.15)), "cattail_2": (cattail, 22, dict(height=1.7, radius=.55, stems=64, dry=.3)),
        "rush_1": (rush, 31, dict(height=1.0, radius=.35, stems=170, dry=.2)), "rush_2": (rush, 32, dict(height=.75, radius=.4, stems=150, dry=.3)),
        **{f"rock_{i + 1}": (rock, 41 + i, dict(flat=f)) for i, f in enumerate((.72, .55, .85, .62))}}


def falling_water(path):
    """8 x 8 m of white water that runs downwards, without seams: torn streaks, long along the fall (what a client without a shader of its own shows)"""
    from PIL import Image
    rng = np.random.default_rng(7); n = 512; f = np.fft.fft2(rng.normal(0, 1, (n, n))); ky, kx = np.meshgrid(np.fft.fftfreq(n) * n, np.fft.fftfreq(n) * n, indexing="ij"); out = np.zeros((n, n))
    for long, wide, share in ((3, 14, .5), (9, 45, .35), (30, 90, .3)): v = np.real(np.fft.ifft2(f * np.exp(-(ky / long) ** 2 - (kx / wide) ** 2) * (np.hypot(kx, ky) > 1))); out += v / v.std() * share
    v = np.clip(.72 + .17 * out / out.std(), .3, 1)[..., None] * np.array([.95, .985, 1.0]); Image.fromarray((v * 255).astype(np.uint8)).save(path, quality=90)


def main():
    (OUT / "models").mkdir(parents=True, exist_ok=True); models = {}
    for name, (make, seed, how) in KITS.items():
        levels = []
        for lod in range(3):
            parts = make(np.random.default_rng(seed), lod, **how); levels.append(write_level(OUT / "models" / f"{name}_{lod}.bin", parts, lambda m: lod == 0 and m.startswith("rock")))
            if lod == 0: p = np.concatenate([e["p"] for e in parts.values()])
        lo, hi = p.min(0), p.max(0); models[name] = {"height_m": round(float(hi[2]), 3), "width_m": round(float(hi[0] - lo[0]), 3), "half_extent_m": round(float(np.abs(p[:, :2]).max()), 3), "triangles": [triangles(l) for l in levels], "levels": levels}
        print(f"{name:12s} triangles {models[name]['triangles']}, {models[name]['height_m']} m")
    falling_water(HERE.parent / "assets" / "textures" / "waterworks" / "falling_water.jpg")
    dump(OUT / "waterside.json", {"source": {"name": "made by tools/make_waterside_assets.py; the rock's picture: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"},
                                  "materials": {"leaves_reed": {"factor": [1, 1, 1], "double_sided": True, "surface": "vegetation"}, "rock_river": {"texture": "rock.jpg", "normal": "rock_n.jpg", "surface": "rock"}}, "models": models})


if __name__ == "__main__":
    main()
