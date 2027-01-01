"""Makes assets/crops: the plants of `tiler crops` (olive, citrus and fruit trees, bush vines, vine rows on wires, olive hedges,
cereals, maize, sunflowers, alfalfa, stubble, ploughed ground), each at three levels of detail.

The trees are grown by the tree maker of the Blender generator (external/blender_procedural_generation: scripts/make_trees.py,
foliage.py, tree_pictures.py, plain numpy, no Blender needed) with the shapes trees have on farms: low crowns that nearly touch the
ground, one to three short stems. Vines and field crops are built here. The leaves are drawn, or scans of Poly Haven (CC0),
which are downloaded into the generator's textures/ when missing.

  python tools/make_crop_assets.py [--only olive,vine]        needs numpy, scipy, pillow

assets/crops/crops.json   materials, and models: levels 0 (close), 1 and 2 (pictures on cards), with their places in the .bin file of the level
assets/crops/models/*_<level>.bin POSITION, NORMAL, TEXCOORD_0 (float), indices (uint32); y up, metres, origin on the ground
assets/crops/textures/*   leaves, bark, and far.png: the pictures for level 2, taken of level 0
"""
from __future__ import annotations

import argparse
import json
import math
import multiprocessing
import sys
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = Path(__file__).resolve().parents[1]
GEN = ROOT / "external" / "blender_procedural_generation"
OUT = ROOT / "assets" / "crops"
sys.path.insert(0, str(GEN / "scripts"))
import foliage as F                      # noqa: E402
import make_trees as MT                  # noqa: E402
import tree_pictures as TP               # noqa: E402

UP = np.array([0., 0., 1.])
BROWN, GREY = (.36, .28, .20), (.44, .40, .35)


# ------------------------------------------------------------------ pictures
def fetch(kind: str, name: str, key: str, out: Path):
    if out.exists() or list(out.parent.glob(out.stem + ".*")):
        return
    req = lambda u: urllib.request.urlopen(urllib.request.Request(u, headers={"User-Agent": "procedural-crops-asset-fetch/1.0"}))
    f = json.load(req(f"https://api.polyhaven.com/files/{name}"))[key]["2k"]
    f = f.get("jpg") or f.get("png")
    out = out.with_suffix("." + f["url"].rsplit(".", 1)[1])
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(req(f["url"]).read())
    print("downloaded", out.name)


def sources():
    tex = GEN / "textures"
    (tex / "generated").mkdir(parents=True, exist_ok=True)
    maps = json.loads((GEN / "assets" / "manifest.json").read_text(encoding="utf-8"))["polyhaven_model_maps"]["items"]["island_tree_02"]["maps"]
    for m in maps:
        fetch("model", "island_tree_02", m, tex / "source" / f"island_tree_02_{m}.jpg")
    for n in ("bark_willow_02", "japanese_zelkova_bark", "sakura_bark", "farm_soil"):
        fetch("texture", n, "Diffuse", tex / f"{n}_diff.jpg")
    fetch("texture", "farm_soil", "nor_gl", tex / "farm_soil_nor.jpg")


def leaf_atlas(name: str):
    """textures/generated/leaf_<name>.png of the generator: 2 x 2 sprays"""
    gen = GEN / "textures" / "generated"
    if (gen / f"leaf_{name}.png").exists():
        return
    if name == "vine":
        leaves = [F.palmate(i, [v * (1 + .09 * math.sin(i * 2.1)) for v in (.35, .50, .17)], lens=(.66, .92, 1.0, .92, .66), angs=(-98, -48, 0, 48, 98),
                            notch=.72, teeth=4, stalk=.20) for i in range(5)]
        sprays = [F.broadleaf(leaves, .46, .125, 100 + i, bark=(.46, .42, .22), side=4, gap=.052, spread=1.1, droop=.35, tone=.18) for i in range(4)]
    else:
        sprays = F.species(str(GEN), name)
    F.atlas(str(gen), name, sprays)


def save_cut_out(im: Image.Image, path: Path):
    """The holes get the colour of the nearest leaf: black in them mixes into the leaves in the smaller copies of the picture that
    are drawn from some distance on, and the plants turn black."""
    a = np.array(im.convert("RGBA"))
    on = a[..., 3] > 127
    if on.any():
        at = ndimage.distance_transform_edt(~on, return_distances=False, return_indices=True)
        a[..., :3] = a[at[0], at[1], :3]
    Image.fromarray(a, "RGBA").save(path, optimize=True)


def save_leaf(name: str, size=1024):
    im = Image.open(GEN / "textures" / "generated" / f"leaf_{name}.png")
    save_cut_out(im.resize((size, size), Image.BOX), OUT / "textures" / f"leaf_{name}.png")


def save_bark(src: str, out: str, tint, size=512):
    a = np.asarray(Image.open(GEN / "textures" / f"{src}_diff.jpg").convert("RGB").resize((size, size), Image.BOX), np.float32) / 255
    a = TP.srgb(np.clip(TP.linear(a) * np.array(tint), 0, 1))
    Image.fromarray((a * 255 + .5).astype(np.uint8)).save(OUT / "textures" / f"{out}.jpg", quality=90)


# ------------------------------------------------------------------ meshes: dict v, q, uv, no, mat as in make_trees.Quads.arrays()
def join(parts, offsets):
    out = {k: [] for k in ("v", "q", "uv", "no", "mat")}
    n = 0
    for p, (o, a, s) in zip(parts, offsets):
        c, d = math.cos(a), math.sin(a)
        R = np.array([[c, -d, 0], [d, c, 0], [0, 0, 1]])
        out["v"].append(p["v"] @ R.T * s + np.array(o)); out["q"].append(p["q"] + n); out["uv"].append(p["uv"])
        out["no"].append(p["no"] @ R.T); out["mat"].append(p["mat"]); n += len(p["v"])
    return {k: np.concatenate(v) for k, v in out.items()}


def farm_tree(sp: str, spray: float, sprays: int, form, seed: int, fruit=0, stems=1):
    """two levels of a tree; several stems: that many smaller crowns that lean away from each other and share the foot"""
    rng = np.random.default_rng(seed)
    kind, H, R, base, r0 = form
    if stems == 1:
        S = dict(spray=spray, sprays=sprays, forms=[form], **(dict(fruit=fruit) if fruit else {}))
        return MT.broad(sp, S, form, rng)
    parts, at = [], []
    for i in range(stems):
        f = (kind, H * rng.uniform(.90, 1.0), R * .70, base, r0 * .78)
        S = dict(spray=spray, sprays=int(sprays / stems * 1.15), forms=[f])
        L = MT.broad(sp, S, f, rng)
        a = i * math.tau / stems + rng.uniform(-.3, .3)
        lean = np.array([math.cos(a), math.sin(a)]) * R * .40
        for l in L:                                         # the stem bends outwards from a common foot
            z = np.clip(l["v"][:, 2:3], 0, None); t = 1 - np.exp(-z / .9)
            l["v"][:, :2] += lean * t + np.array([math.cos(a), math.sin(a)]) * .16
        parts.append(L); at.append(((0, 0, 0), 0, 1))
    return [join([p[l] for p in parts], at) for l in range(2)]


def rows_of_sprays(Q, rng, n, x, y, z, size, lod, dark_under, tall=1.0, out=.55):
    """sprays that fill a wall along x: y across, z up; the outer ones look outwards"""
    X = np.stack([x, y, z], 1)
    side = np.sign(y + rng.normal(0, .02, n))
    D = np.stack([rng.normal(0, .45, n), side * out * rng.uniform(.4, 1.3, n), tall * rng.uniform(.0, 1.0, n)], 1)
    dark = (np.abs(y) < np.percentile(np.abs(y), 38)) & (z < dark_under)
    C = np.stack([x, y * .2, z - .35], 1)
    MT.sprays(Q, X, D, size * rng.uniform(.75, 1.25, n), rng.integers(0, 4, n), dark, C, lod, rng, droop=.35, vol=.62)


def vine_row(seed: int, L=2.0, every=1.0):
    """two metres of vines on wires: stems, the arm along the lower wire, shoots tied up between the upper ones"""
    out = []
    for lod in range(2):
        rng = np.random.default_rng(seed); Q = MT.Quads()
        for x0 in np.arange(-L / 2 + every / 2, L / 2, every):
            x0 = x0 + rng.normal(0, .05); z = np.linspace(-.12, .66, 8 if lod == 0 else 4); w = rng.uniform(0, 6.28, 2); t = np.clip(z / .66, 0, 1)
            stem = np.stack([x0 + .035 * np.sin(5 * t + w[0]) * t, .03 * np.sin(4 * t + w[1]) * t, z], 1)
            r = np.interp(t, [0, .15, .8, 1], [.040, .030, .027, .034]) * rng.uniform(.85, 1.15)
            MT.tube(Q, stem, r, (9, 4)[lod], rng, root=lod == 0, tile=.5)
            for sg in (-1, 1):
                a = np.linspace(0, 1, 5 if lod == 0 else 3); arm = stem[-1] + np.stack([sg * a * every * .5, .012 * np.sin(6 * a), .03 * np.sin(a * 2)], 1)
                MT.tube(Q, arm, .020 * (1 - .5 * a), (6, 3)[lod], rng, tile=.5)
            if lod == 0:
                for k in range(9):
                    x = x0 + (k - 4) * every / 9; z1 = rng.uniform(1.45, 1.85); s = np.linspace(0, 1, 5)
                    MT.tube(Q, np.stack([x + rng.normal(0, .05) * s, rng.normal(0, .07) * s, .68 + (z1 - .68) * s], 1), .0055 * (1 - .6 * s), 3, rng, tile=.5)
        n = (210, 58)[lod]; z = .60 + 1.12 * rng.random(n) ** .85; half = .17 + .10 * np.sin(np.clip((z - .55) / 1.2, 0, 1) * math.pi)
        rows_of_sprays(Q, rng, n, rng.uniform(-L / 2 - .02, L / 2 + .02, n), half * rng.choice([-1, 1], n) * rng.random(n) ** .5, z, (.30, .50)[lod], lod, 1.5)
        out.append(Q.arrays())
    return out


def bush_vine(seed: int):
    """a vine without wires (en vaso): a thick knotted head at knee height, shoots that arch out and hang over"""
    out = []
    for lod in range(2):
        rng = np.random.default_rng(seed); Q = MT.Quads(); h = .30
        z = np.linspace(-.12, h, 7 if lod == 0 else 4); t = np.clip(z / h, 0, 1)
        stem = np.stack([.04 * np.sin(4 * t), .03 * np.sin(3 * t + 1) * t, z], 1); MT.tube(Q, stem, np.interp(t, [0, .3, .8, 1], [.065, .048, .055, .07]), (10, 5)[lod], rng, root=lod == 0, tile=.5)
        X, D = [], []
        for i in range(11):
            a = i * 2.4 + rng.normal(0, .2); l = rng.uniform(.55, .85); s = np.linspace(0, 1, 7); e = rng.uniform(.9, 1.35)
            d = np.array([math.cos(a), math.sin(a)]); rr = l * (np.sin(s * 1.5) * math.cos(e) + .35 * s * s); zz = h + l * (s * math.sin(e) - .62 * s ** 2.2)
            p = np.stack([d[0] * rr, d[1] * rr, np.maximum(zz, .08)], 1) + [stem[-1][0], stem[-1][1], 0]
            if lod == 0: MT.tube(Q, p, .0065 * (1 - .6 * s) + .001, 4, rng, tile=.5)
            for f in np.linspace(.2, 1, (12, 4)[lod]):
                q = np.array([np.interp(f, s, p[:, k]) for k in range(3)]); X.append(q + rng.normal(0, .025, 3)); D.append([d[0] * .6 + rng.normal(0, .5), d[1] * .6 + rng.normal(0, .5), rng.uniform(.0, .9)])
        X, D = np.array(X), np.array(D); n = len(X)
        dark = X[:, 2] < np.percentile(X[:, 2], 32)
        MT.sprays(Q, X, D, (.24, .42)[lod] * rng.uniform(.75, 1.2, n), rng.integers(0, 4, n), dark, np.array([0, 0, .15]), lod, rng, droop=.4, vol=.7)
        out.append(Q.arrays())
    return out


def hedge(seed: int, L=2.0, every=1.4):
    """two metres of an olive (or almond) hedge cut by machine: 2.7 m tall, 1.4 m wide"""
    out = []
    for lod in range(2):
        rng = np.random.default_rng(seed); Q = MT.Quads()
        for x0 in (-L / 4, L / 4):
            z = np.linspace(-.12, 1.9, 9 if lod == 0 else 4); t = np.clip(z / 1.9, 0, 1); stem = np.stack([x0 + .04 * np.sin(5 * t), .04 * np.sin(4 * t + 1), z], 1)
            MT.tube(Q, stem, .035 * (1 - .75 * t) + .004, (9, 4)[lod], rng, root=lod == 0, tile=.6)
            for k in range((14, 0)[lod]):
                f = .25 + .7 * k / 14; a = k * 2.4; p0 = np.array([np.interp(f, t, stem[:, j]) for j in range(3)]); s = np.linspace(0, 1, 4)[:, None]
                MT.tube(Q, p0 + s * np.array([math.cos(a) * .55, math.sin(a) * .55, .5]), .010 * (1 - .7 * s[:, 0]), 3, rng, tile=.6)
        n = (620, 150)[lod]; z = .50 + 2.05 * rng.random(n); half = .60 * (1 - .35 * np.clip((z - 1.6) / 1.1, 0, 1) ** 2)
        rows_of_sprays(Q, rng, n, rng.uniform(-L / 2, L / 2, n), half * rng.choice([-1, 1], n) * rng.random(n) ** .45, z, (.40, .66)[lod], lod, 2.2)
        out.append(Q.arrays())
    return out


def post():
    Q = MT.Quads(); rng = np.random.default_rng(1)
    for a, b in (((0, 0, -.2), (0, 0, 1.85)),):
        MT.tube(Q, np.array([a, b], float), np.array([.032, .028]), 6, rng, tile=.5)
    q = Q.arrays()
    return [q, q]


def wires(L=2.0):
    Q = MT.Quads(); rng = np.random.default_rng(1)
    for z in (.68, 1.05, 1.45):
        MT.tube(Q, np.array([[-L / 2, 0, z], [L / 2, 0, z]]), np.array([.0025, .0025]), 3, rng, tile=.5)
    q = Q.arrays(); q["mat"][:] = 0
    return [q, None]


# ------------------------------------------------------------------ field crops: pictures of whole plants on cards
ARABLE = ("wheat", "barley", "stubble", "alfalfa", "maize", "sunflower", "head")        # cells of arable.png
CELL = {"wheat": (.5, .95), "barley": (.5, .80), "stubble": (.5, .22), "alfalfa": (.5, .60), "maize": (1.05, 2.35), "sunflower": (.8, 1.65), "head": (.34, .34)}


def plant_picture(name: str) -> np.ndarray:
    """RGBA, 512 x 512, of one cell: CELL[name] metres wide and tall"""
    w, h = CELL[name]; m = max(w, h); S = F.Spray(m, sum(map(ord, name))); r = S.rnd; T = lambda c, t: [v * t for v in c]
    stalk = lambda H: [(.012 * math.sin(i * .5), H * i / 12) for i in range(13)]
    if name in ("wheat", "barley"):
        straw = (.80, .68, .40) if name == "wheat" else (.84, .74, .48)
        for i in range(46):
            x = r.uniform(-w / 2 + .03, w / 2 - .03); t = .62 + .5 * i / 46 * r.uniform(.8, 1.15); H = h * r.uniform(.72, .93); p = S.axis(x, 0, r.gauss(0, .05), H, .10, 8)
            S.twig(p, .0036, .0026, T(straw, t * .92)); ex, ey, a = F._at(p, .999)
            if r.random() < .8:
                bx, by, ba = F._at(p, r.uniform(.25, .7)); q = S.axis(bx, by, ba + r.choice([-1, 1]) * r.uniform(.4, 1.1), r.uniform(.10, .2), 1.2, 6); S.twig(q, .006, .0015, T(straw, t * .85))
            nod = r.gauss(0, .25) if name == "wheat" else r.choice([-1, 1]) * r.uniform(.4, 1.1)
            ear = S.axis(ex, ey, a + nod, r.uniform(.075, .10), .3, 9)
            for k in range(9):
                x1, y1, b = F._at(ear, k / 9)
                for sg in (-1, 1):
                    S.twig([(x1, y1), (x1 + math.sin(b + sg * .5) * .014, y1 + math.cos(b + sg * .5) * .014)], .0062, .0032, T(straw, t * r.uniform(.92, 1.15)))
                    if name == "barley": S.twig([(x1, y1), (x1 + math.sin(b + sg * .22) * .10, y1 + math.cos(b + sg * .22) * .10)], .0011, .0006, T(straw, t * 1.1))
    elif name == "stubble":
        for i in range(60):
            t = .6 + .5 * i / 60; p = S.axis(r.uniform(-w / 2 + .02, w / 2 - .02), 0, r.gauss(0, .16), h * r.uniform(.45, .92), .1, 4); S.twig(p, .0044, .0036, T((.82, .72, .47), t * r.uniform(.85, 1.1)))
        for i in range(16):
            S.twig(S.axis(r.uniform(-w / 2 + .05, w / 2 - .05), r.uniform(.0, .03), r.choice([-1, 1]) * r.uniform(1.2, 1.5), r.uniform(.06, .16), .4, 5), .0036, .0022, T((.84, .75, .50), r.uniform(.8, 1.1)))
    elif name == "alfalfa":
        leaf = [F.feather(i, (.27, .44, .15), width=.42, belly=.55, nv=5, stalk=.10) for i in range(3)]
        for i in range(26):
            p = S.axis(r.uniform(-w / 2 + .07, w / 2 - .07), 0, r.gauss(0, .14), h * r.uniform(.6, .9), .2, 8); t = .55 + .55 * i / 26; S.twig(p, .003, .0018, T((.34, .44, .18), t))
            for k in range(13):
                x, y, a = F._at(p, .12 + .87 * k / 13)
                for d in (-.6, 0, .6): S.paste(r.choice(leaf), x, y, a + (1 if k % 2 else -1) * .8 + d, .032 * r.uniform(.8, 1.2), r.gauss(0, .5), r.gauss(0, .5), t * r.uniform(.85, 1.2), .15)
    elif name in ("maize", "sunflower"):
        if name == "maize":
            leaf = [F.feather(i, (.26, .43, .13), width=.115, belly=.38, tip=1.4, nv=2, stalk=.01) for i in range(4)]
            p = stalk(h * .84)
            for k in range(13):
                f = .10 + .80 * k / 13; x, y, a = F._at(p, f); sg = 1 if k % 2 else -1; q = S.axis(x, y, a + sg * .55, .56 * math.sin(.5 + 2.3 * f) + .10, 0, 10)
                for j in range(10):                          # an arching blade
                    b = .45 + 1.85 * (j / 9) ** 1.2; q[j + 1] = (q[j][0] + sg * math.sin(b) * .038 * (.55 + math.sin(.5 + 2.3 * f)), q[j][1] + math.cos(b) * .038 * (.55 + math.sin(.5 + 2.3 * f)))
                c = T((.26, .43, .13), .72 + .5 * f)
                for j in range(10): S.twig(q[j:j + 2], .062 * math.sin(.35 + 2.6 * j / 10) + .006, .062 * math.sin(.35 + 2.6 * (j + 1) / 10) + .004, T(c, 1 + .10 * math.sin(j)))
                S.twig(q, .006, .003, T(c, 1.35))
            S.twig(p, .026, .012, (.36, .48, .20)); x, y, a = F._at(p, .999)
            for d in (-.5, -.25, 0, .22, .5): S.twig(S.axis(x, y, a + d, .24, .3, 6), .008, .003, (.72, .62, .36))
            for f in (.42, .48): x, y, a = F._at(p, f); S.twig(S.axis(x, y, a + .35, .2, .1, 5), .05, .02, (.45, .56, .25))
        else:
            leaf = [F.feather(i, (.28, .43, .16), width=.82, belly=.36, tip=1.2, teeth=12, tooth=.02, nv=6, stalk=.26) for i in range(4)]
            p = stalk(h * .90); S.twig(p, .028, .016, (.42, .52, .24))
            for k in range(17):
                f = .14 + .80 * k / 17; x, y, a = F._at(p, f); S.paste(r.choice(leaf), x, y, a + (1 if k % 2 else -1) * r.uniform(1.1, 1.75), .34 * (1.05 - .45 * f), r.gauss(.1, .3), r.gauss(0, .5), .7 + .45 * f)
    else:                                                   # the head of a sunflower, seen from the front
        petal = [F.feather(i, (.95, .68, .06), width=.30, belly=.5, nv=2, stalk=.02) for i in range(3)]
        c = h / 2
        for ring, n in ((.155, 26), (.145, 22)):
            for i in range(n): a = i * math.tau / n + ring * 20; S.paste(r.choice(petal), math.sin(a) * .075, c + math.cos(a) * .075, a, ring - .065, 0, r.gauss(0, .3), r.uniform(.85, 1.1))
        for i in range(420):
            q = math.sqrt(i / 420) * .088; a = i * 2.39996; t = .55 + .6 * i / 420; S.twig([(math.sin(a) * q, c + math.cos(a) * q), (math.sin(a) * (q + .003), c + math.cos(a) * (q + .003))], .010, .009, T((.34, .20, .08), t))
    a = S.a; op = a > .5; idx = F.ndimage.distance_transform_edt(~op, return_distances=False, return_indices=True)
    img = np.dstack([np.minimum(S.rgb[idx[0], idx[1]] * 1.08, 1), a])
    px = img.shape[0] / m; img = img[img.shape[0] - int(h * px):, int((m - w) / 2 * px):int((m + w) / 2 * px)]
    return np.asarray(Image.fromarray((img.clip(0, 1) * 255).astype(np.uint8), "RGBA").resize((512, 512), Image.BOX))


def arable_atlas():
    big = np.zeros((1024, 2048, 4), np.uint8)
    for i, n in enumerate(ARABLE):
        big[i // 4 * 512:i // 4 * 512 + 512, i % 4 * 512:i % 4 * 512 + 512] = plant_picture(n)
    save_cut_out(Image.fromarray(big, "RGBA"), OUT / "textures" / "arable.png")
    return big


def cell_uv(name, pad=.004):
    i = ARABLE.index(name); u0, v1 = i % 4 / 4, 1 - i // 4 / 2
    return u0 + pad / 2, v1 - .5 + pad / 4, u0 + .25 - pad / 2, v1 - pad


def card(Q, foot, along, up, w, h, uv, no, mat=0, parts=1):
    """an upright picture; no: its normal (mostly up: a field is lit as one surface)"""
    u0, v0, u1, v1 = uv
    P = np.array([foot - along * w / 2, foot + along * w / 2, foot + along * w / 2 + up * h, foot - along * w / 2 + up * h])
    no = np.asarray(no, float); g = np.cross(along, up); flat = MT.unit(g * [1, 1, 0]); back = no - 2 * (no @ flat) * flat
    # two faces, one for each side: a two-sided one turns its normal round for its back, so that one that looks up looks down there (black)
    for q, n in (([0, 1, 2, 3], no), ([3, 2, 1, 0], back)) if no @ flat >= 0 else (([3, 2, 1, 0], no), ([0, 1, 2, 3], back)):
        Q.add(P, np.array([q]), np.array([[u0, v0], [u1, v0], [u1, v1], [u0, v1]]), np.repeat(n[None], 4, 0), mat)


def sown(name: str, seed: int):
    """level 0: 2 x 2 m of plants in their rows (along x); level 1: 4 x 4 m of the same, coarser"""
    out = []; w, h = CELL[name]; uv = cell_uv(name); gap = {"maize": .67, "sunflower": .67, "alfalfa": .18}.get(name, .182); wide = name in ("maize", "sunflower")
    for lod in range(2):
        rng = np.random.default_rng(seed); Q = MT.Quads(); L = 2.0 * (lod + 1); g = gap if wide else gap * (1, 3.67)[lod]; n = max(1, round(L / g))
        for j in range(n):
            y = -L / 2 + (j + .5) * L / n
            if wide:
                step = (.22 if name == "maize" else .33) * (1, 2)[lod]
                for x in np.arange(-L / 2 + step / 2, L / 2, step):
                    a = rng.uniform(0, math.pi); s = rng.uniform(.88, 1.08); f = np.array([x + rng.normal(0, .02), y + rng.normal(0, .02), -.03])
                    for b in ((a, a + math.pi / 2) if lod == 0 else (a,)):
                        d = np.array([math.cos(b), math.sin(b), 0]); card(Q, f, d, UP, w * s * (1, 1.25)[lod], h * s, uv, MT.unit(np.cross(d, UP) * .35 + UP))
                    if name == "sunflower":                  # the heads look east, a little down
                        d = np.array([.13, 0, -.0]); face = MT.unit(np.array([1., rng.normal(0, .2), -.25])); al = MT.unit(np.cross(UP, face)); u = np.cross(face, al)
                        card(Q, f + UP * (h * .90 * s - .15) + d, al, u, .32, .32, cell_uv("head"), MT.unit(face + UP * .5))
            else:
                m = round(L / (w * (1, 2)[lod])) + (1 if lod == 0 else 0)
                for i in range(m):
                    x = -L / 2 + (i + rng.uniform(.3, .7)) * L / m; a = rng.normal(0, .30); d = np.array([math.cos(a), math.sin(a), 0]); s = rng.uniform(.86, 1.10)
                    lean = MT.unit(UP + np.cross(d, UP) * rng.normal(0, .20)); card(Q, np.array([x, y + rng.normal(0, .03), -.03]), d, lean, w * (1.1, 2.1)[lod], h * s, uv, MT.unit(np.cross(d, UP) * rng.choice([-.3, .3]) + UP))
                    if lod == 0 and i % 2:                   # across the rows, so that it is closed from every side
                        a += math.pi / 2; d = np.array([math.cos(a), math.sin(a), 0]); card(Q, np.array([x, y, -.03]), d, UP, w, h * s * .97, uv, MT.unit(np.cross(d, UP) * .3 + UP))
        out.append(Q.arrays())
    return out


def furrows(seed: int, L=4.0):
    """4 x 4 m of ploughed ground: ridges along x, clods; sinks into the terrain at its edge"""
    rng = np.random.default_rng(seed); out = []
    for lod in range(2):
        nx, ny = ((40, 72), (6, 36))[lod]; x, y = np.meshgrid(np.linspace(-L / 2, L / 2, nx + 1), np.linspace(-L / 2, L / 2, ny + 1), indexing="ij")
        k = math.tau / (L / 8); n = F.ndimage.gaussian_filter(np.random.default_rng(seed).random((nx + 1, ny + 1)), (1.0, 1.2), mode="wrap"); n = (n - n.mean()) / n.std()
        z = .055 + .060 * np.sin(k * y + .25 * np.sin(x * math.tau / L)) + (.016 if lod == 0 else .006) * n
        edge = np.minimum(L / 2 - np.abs(x), L / 2 - np.abs(y)); z = np.where(edge < 1e-6, z - .10, z)
        gx, gy = np.gradient(z, x[:, 0], y[0]); no = MT.unit(np.stack([-gx, -gy, np.ones_like(z)], -1)).reshape(-1, 3)
        V = np.stack([x, y, z], -1).reshape(-1, 3); i, j = np.mgrid[0:nx, 0:ny]; b = i * (ny + 1) + j; q = np.stack([b, b + ny + 1, b + ny + 2, b + 1], -1).reshape(-1, 4)
        Q = MT.Quads(); Q.add(V, q, V[:, :2] / 2.0, no, 0); out.append(Q.arrays())
    return out


def litter(seed: int, L=4.0):
    """4 x 4 m of what lies on the ground of a grove or a vineyard: clods and stones, dry grass, a few weeds. Level 0 only."""
    rng = np.random.default_rng(seed); Q = MT.Quads(); n = 230; at = rng.uniform(-L / 2, L / 2, (n, 2)); size = .012 + .045 * rng.random(n) ** 3.5
    for (x, y), r in zip(at, size):
        c = np.array([x, y, 0.])
        if r < .024:                                         # most are small: four faces do
            b = np.arange(4) * math.tau / 4 + rng.uniform(0, 6); V = np.concatenate([np.stack([np.cos(b) * r * rng.uniform(.8, 1.2, 4), np.sin(b) * r, np.full(4, -.01)], 1), [[0, 0, r * .8]]])
            Q.add(V + c, np.array([[i, (i + 1) % 4, 4, 4] for i in range(4)]), V[:, :2] * 1.7 + rng.random(2), MT.unit(V + [0, 0, .02]), 0); continue
        a = np.arange(6) * math.tau / 6 + rng.uniform(0, 6); k = rng.uniform(.75, 1.2, 6); f = rng.uniform(.45, .8)
        low = np.stack([np.cos(a) * r * k, np.sin(a) * r * k, np.full(6, -.02)], 1); up = low * [.72, .72, 0] + [0, 0, r * f]; top = np.array([[0, 0, r * f * 1.25]])
        V = np.concatenate([low, up, top]); q = [[i, (i + 1) % 6, 6 + (i + 1) % 6, 6 + i] for i in range(6)] + [[6 + i, 6 + (i + 1) % 6, 6 + (i + 2) % 6, 12] for i in (0, 2, 4)]
        no = MT.unit(V * [1, 1, .9] + [0, 0, .02]); Q.add(V + c, np.array(q), (V[:, :2] + V[:, 2:]) * 1.7 + rng.random(2), no, 0)
    for i in range(26):
        name, mat = ("stubble", 1) if i < 19 else ("alfalfa", 2); w, h = CELL[name]; s = rng.uniform(.35, .75) * (1 if i < 19 else .45); p = np.array([*rng.uniform(-L / 2, L / 2, 2), -.015]); a = rng.uniform(0, 3.1)
        for b in (a, a + 1.6):
            d = np.array([math.cos(b), math.sin(b), 0]); card(Q, p, d, UP, w * s * .7, h * s, cell_uv(name), MT.unit(np.cross(d, UP) * .3 + UP), mat)
    return [Q.arrays(), None]


# ------------------------------------------------------------------ level 2: pictures of level 0
class Far:
    """all pictures in one, 2048 wide"""

    def __init__(self):
        self.items, self.x, self.y, self.row = [], 0, 0, 0

    def place(self, w, h):
        if self.x + w > 2048: self.x, self.y, self.row = 0, self.y + self.row, 0
        at = self.x, self.y; self.x += w; self.row = max(self.row, h); return at

    def model(self, D, P, strip=False):
        """cards with pictures of the mesh D. strip: a piece of a row, two sides and the top"""
        side, flat = ((256, 192), (256, 64)) if strip else ((128, 192), (128, 128)); Q = MT.Quads(); E = {f"{k}_0": v for k, v in D.items()}; m = TP.MARGIN; V = D["v"]
        cards = []
        for view in ((0, 2) if strip else (0, 1, 2)):
            TP.UPRIGHT, TP.FLAT = side, flat; w, h = side if view < 2 else flat; at = self.place(w, h); self.items.append((at, (w, h), TP.take(E, P, view), view)); cards.append((view, at, w, h))
        leaf = V[D["q"][D["mat"] > 0]].reshape(-1, 3)
        for view, (ax, ay), w, h in cards:
            r0, w0, r1, w1 = TP.extent(V, view); right, up, _ = TP.VIEWS[view]
            uv = (ax + m) / 2048, (ay + h - m), (ax + w - m) / 2048, (ay + m)            # v in pixels until the height is known
            if view == 2:
                z = np.percentile(leaf[:, 2], 90 if strip else 55); c = [(UP * z, UP)]
            elif strip:
                hw = np.percentile(np.abs(leaf[:, 1]), 72); c = [(np.array([0, -hw, 0]), np.array([0, -.6, .8])), (np.array([0, hw, 0]), np.array([0, .6, .8]))]
            else:
                c = [(np.zeros(3), UP)]
            for off, no in c:
                p = np.array([right * a + up * b + off for a, b in ((r0, w0), (r1, w0), (r1, w1), (r0, w1))])
                Q.add(p, np.array([[0, 1, 2, 3]]), np.array([[uv[0], uv[1]], [uv[2], uv[1]], [uv[2], uv[3]], [uv[0], uv[3]]]), np.repeat(np.array(no, float)[None], 4, 0), 0)
        return Q.arrays()

    def save(self):
        H = 1 << (self.y + self.row - 1).bit_length(); rgba = np.zeros((H, 2048, 4), np.float32); m = TP.MARGIN
        for (x, y), (w, h), (c, a, _), view in self.items:
            c, a = np.pad(c, ((m, m), (m, m), (0, 0))), np.pad(a, m)
            rgba[y:y + h, x:x + w, :3] = TP.srgb(TP.spread(c / np.maximum(a, 1e-3)[..., None], a) * 1.10); rgba[y:y + h, x:x + w, 3] = np.clip(a * 1.35, 0, 1)
        save_cut_out(Image.fromarray((rgba * 255 + .5).clip(0, 255).astype(np.uint8), "RGBA"), OUT / "textures" / "far.png")
        return H


# ------------------------------------------------------------------ files
def write(name, levels, mats):
    """levels: meshes (or None); mats: material name per index, per level -> entry of crops.json"""
    out, total = [], 0
    for lod, (D, names) in enumerate(zip(levels, mats)):
        blob = bytearray()
        if D is None:
            out.append(None); continue
        prims = []
        for mat in np.unique(D["mat"]):
            sel = D["mat"] == mat; q = D["q"][sel]; uv = D["uv"][sel].reshape(-1, 2); no = D["no"][sel].reshape(-1, 3); p = D["v"][q].reshape(-1, 3)
            key = np.round(np.concatenate([p * 1e4, uv * 1e4, no * 50], 1)).astype(np.int64); _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True); inv = inv.reshape(-1, 4)
            p, uv, no = p[first], uv[first], no[first]; no = no / np.maximum(np.linalg.norm(no, axis=1, keepdims=True), 1e-9)
            p, no = (np.stack([a[:, 0], a[:, 2], -a[:, 1]], 1).astype("<f4") for a in (p, no)); uv = np.stack([uv[:, 0], uv[:, 1] if names[mat].startswith("far") else 1 - uv[:, 1]], 1).astype("<f4")
            tri = np.concatenate([inv[:, [0, 1, 2]], inv[:, [0, 2, 3]]]); a, b, c = (p[tri[:, k]] for k in range(3)); tri = tri[np.linalg.norm(np.cross(b - a, c - a), axis=1) > 1e-10].astype("<u4")
            e = {"material": names[mat], "vertex_count": len(p), "index_count": int(tri.size), "min": p.min(0).tolist(), "max": p.max(0).tolist(), "offsets": {}}
            for k, arr in (("POSITION", p), ("NORMAL", no), ("TEXCOORD_0", uv), ("indices", tri)):
                e["offsets"][k] = len(blob); blob += arr.tobytes()
            prims.append(e)
        # a file per level: a tile of cards does not read the geometry of the close level
        (OUT / "models" / f"{name}_{lod}.bin").write_bytes(bytes(blob)); total += len(blob)
        out.append({"file": f"models/{name}_{lod}.bin", "byte_length": len(blob), "primitives": prims})
    v = levels[0]["v"]
    lf = levels[0]["mat"] > 0; r = np.hypot(*v[levels[0]["q"][lf].ravel()][:, :2].T) if lf.any() else np.hypot(v[:, 0], v[:, 1])
    tris = [0 if p is None else sum(e["index_count"] for e in p["primitives"]) // 3 for p in out]
    print(f"{name}: triangles {tris}, {total / 1e6:.2f} MB, {v[:, 2].max():.2f} m tall")
    return {"height_m": round(float(v[:, 2].max()), 3), "radius_m": round(float(np.percentile(r, 97)), 3),
            "half_width_m": round(float(np.percentile(np.abs(v[:, 1]), 97)), 3), "levels": out}


def grow_one(i): return GROW[i]()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); ap.parse_args()
    for d in ("models", "textures"): (OUT / d).mkdir(parents=True, exist_ok=True)
    for f in (OUT / "models").glob("*.bin"): f.unlink()
    sources()
    for n in ("olive", "orange", "fruit", "vine"): leaf_atlas(n); save_leaf(n)
    bark = {"olive": ("bark_willow_02", (.80, .80, .76)), "orange": ("japanese_zelkova_bark", (.52, .50, .42)), "fruit": ("sakura_bark", (1, 1, 1)), "vine": ("bark_willow_02", (.52, .44, .36))}
    for k, (s, t) in bark.items(): save_bark(s, f"bark_{k}", t)
    soil = Image.open(GEN / "textures" / "farm_soil_diff.jpg").convert("RGB").resize((1024, 1024), Image.BOX); a = np.asarray(soil, np.float32) / 255
    a = np.repeat(a.mean(2, keepdims=True), 3, 2) * .75 + a * .25; a = a / a.mean((0, 1)) * .62; Image.fromarray((a.clip(0, 1) * 255).astype(np.uint8)).save(OUT / "textures" / "soil.jpg", quality=88)   # (its colour comes from the photo)
    Image.open(GEN / "textures" / "farm_soil_nor.jpg").convert("RGB").resize((1024, 1024), Image.BOX).save(OUT / "textures" / "soil_n.jpg", quality=90)
    field = arable_atlas().astype(np.float32) / 255
    mats = {}
    for k in ("olive", "orange", "fruit", "vine"):
        deep = {"olive": .66}.get(k, .62)
        mats[f"bark_{k}"] = {"texture": f"bark_{k}.jpg", "surface": "vegetation"}
        mats[f"leaf_{k}"] = {"texture": f"leaf_{k}.png", "cutoff": .5, "surface": "vegetation"}
        mats[f"leaf_{k}_in"] = {"texture": f"leaf_{k}.png", "cutoff": .5, "factor": [deep] * 3, "surface": "vegetation"}
    mats["fruit"] = {"factor": [.88, .30, .02], "surface": "vegetation"}
    for k in ("far", "far_fruit", "far_vine"): mats[k] = {"texture": "far.png", "cutoff": .4, "surface": "vegetation"}     # those of plants that lose their leaves apart
    mats["steel"] = {"factor": [.42, .42, .40], "surface": "metal_sheet"}
    mats["post"] = {"factor": [.30, .22, .15], "surface": "wood"}
    mats["soil"] = {"texture": "soil.jpg", "normal": "soil_n.jpg", "tint": True, "shadows": False, "surface": "soil", "mean": np.round(TP.linear(a).mean((0, 1)), 4).tolist()}
    models, far = {}, Far(); pic = lambda k: [TP.picture(str(OUT / "textures" / f"bark_{k}.jpg"), (1, 1, 1)), TP.picture(str(GEN / "textures" / "generated" / f"leaf_{k}.png"), (1, 1, 1)),
                                               TP.picture(str(GEN / "textures" / "generated" / f"leaf_{k}.png"), (mats[f"leaf_{k}_in"]["factor"][0],) * 3), np.array([[[.88, .30, .02, 1]]], np.float32)]
    todo = [("olive_a", "olive", False, lambda: farm_tree("olive", .46, 2300, ("dome", 4.2, 2.35, .95, .21), 11)),
            ("olive_b", "olive", False, lambda: farm_tree("olive", .46, 2400, ("dome", 4.2, 2.45, .85, .20), 12, stems=2)),
            ("olive_c", "olive", False, lambda: farm_tree("olive", .46, 2500, ("dome", 4.0, 2.5, .80, .19), 13, stems=3)),
            ("citrus_a", "orange", False, lambda: farm_tree("orange", .52, 1500, ("ball", 3.0, 1.70, .45, .085), 21, fruit=70)),
            ("citrus_b", "orange", False, lambda: farm_tree("orange", .52, 1500, ("ball", 2.8, 1.65, .40, .08), 22, fruit=40)),
            ("fruit_a", "fruit", False, lambda: farm_tree("fruit", .52, 1300, ("dome", 3.8, 1.95, .95, .10), 31)),
            ("fruit_b", "fruit", False, lambda: farm_tree("fruit", .52, 1300, ("vase", 3.7, 1.85, .90, .10), 32)),
            ("bush_vine_a", "vine", False, lambda: bush_vine(41)), ("bush_vine_b", "vine", False, lambda: bush_vine(42)),
            ("vine_row_a", "vine", True, lambda: vine_row(51)), ("vine_row_b", "vine", True, lambda: vine_row(52)), ("vine_row_c", "vine", True, lambda: vine_row(53)),
            ("olive_hedge_a", "olive", True, lambda: hedge(61)), ("olive_hedge_b", "olive", True, lambda: hedge(62)),
            ("fruit_hedge_a", "fruit", True, lambda: hedge(63))]
    global GROW
    GROW = [t[3] for t in todo]
    if "fork" in multiprocessing.get_all_start_methods():       # (lambdas do not travel to other processes, forked ones have them)
        with multiprocessing.get_context("fork").Pool(min(4, multiprocessing.cpu_count())) as pool: grown = pool.map(grow_one, range(len(todo)), 1)
    else:
        grown = [g() for g in GROW]
    for (name, leaf, strip, _), L in zip(todo, grown):
        names = [f"bark_{leaf}", f"leaf_{leaf}", f"leaf_{leaf}_in", "fruit"]; card2 = far.model(L[0], pic(leaf), strip); models[name] = ([*L, card2], [names, names, [f"far_{leaf}" if leaf in ("fruit", "vine") else "far"]])
    H = far.save()
    for n, (L, _) in models.items(): L[2]["uv"][..., 1] /= H
    models["vine_post"] = ([*post(), None], [["post"]] * 3); models["vine_wires"] = ([*wires(), None], [["steel"]] * 3)
    for n in ("wheat", "barley", "stubble", "alfalfa", "maize", "sunflower"):
        i = ARABLE.index(n); c = field[i // 4 * 512:i // 4 * 512 + 512, i % 4 * 512:i % 4 * 512 + 512]; on = c[..., 3] > .5
        mats[f"field_{n}"] = {"texture": "arable.png", "cutoff": .4, "one_sided": True, "tint": n != "sunflower", "mean": np.round(TP.linear(c[..., :3])[on].mean(0), 4).tolist(), "surface": "grass" if n in ("wheat", "barley", "stubble", "alfalfa") else "vegetation"}
        for s in "ab": models[f"{n}_{s}"] = ([*sown(n, 70 + ord(s)), None], [[f"field_{n}"]] * 3)
    for s in "ab": models[f"ploughed_{s}"] = ([*furrows(80 + ord(s)), None], [["soil"]] * 3)
    mats["dry_grass"] = {"texture": "arable.png", "cutoff": .4, "one_sided": True, "factor": [.80, .76, .70], "shadows": False, "surface": "grass"}
    mats["weed"] = {"texture": "arable.png", "cutoff": .4, "one_sided": True, "factor": [.85, .85, .75], "shadows": False, "surface": "vegetation"}
    mats["clod"] = {"texture": "soil.jpg", "tint": True, "shadows": False, "surface": "soil", "mean": mats["soil"]["mean"]}
    for s in "abc": models[f"litter_{s}"] = ([*litter(90 + ord(s)), None], [["clod", "dry_grass", "weed"]] * 3)
    doc = {"source": {"name": "made by tools/make_crop_assets.py; leaf and bark scans: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"}, "materials": mats,
           "models": {n: write(n, *m) for n, m in models.items()}}
    (OUT / "crops.json").write_text(json.dumps(doc, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main()
