"""Makes assets/trees: the trees and shrubs of `tiler trees` (single trees of the map, forests, scrub), each at three levels: 0 close, 1, and
2 pictures on cards. They are grown by the tree maker of the Blender generator (external/blender_procedural_generation: scripts/make_trees.py),
with the species of Spanish woods and fields; leaves and bark are drawn, or scans of Poly Haven (CC0).

  python tools/make_tree_assets.py              needs numpy, scipy, pillow

assets/trees/trees.json   materials, and models (group: conifer, broadleaf or shrub) with their levels, as assets/models/models.json
The names of the materials tell Iris what moves in the wind: foliage_... and bark_...; ..._far (the cards) stays still.
Its seasons go by them too: foliage_far_deciduous are the cards of the trees that lose their leaves (DECIDUOUS).
"""
from __future__ import annotations

import json
import math
import multiprocessing
import shutil
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE / "models")]
import files                             # noqa: E402
import make_crop_assets as C             # noqa: E402

MT, TP, UP = C.MT, C.TP, C.UP
OUT = HERE.parent / "assets" / "trees"

# name: group, leaf, sprays, metres of a spray, (kind of crown, height, radius, lowest boughs, radius of the trunk), seed, share among its group
TREES = {
    "stone_pine_a": ("conifer", "pine", 1250, .80, ("parasol", 11.5, 4.4, 7.0, .25), 1, 1.0), "stone_pine_b": ("conifer", "pine", 1050, .78, ("parasol", 9.0, 3.6, 5.0, .21), 2, 1.0),
    "aleppo_pine_a": ("conifer", "pine", 1200, .78, ("dome", 12.0, 3.2, 4.4, .21), 3, 1.5), "aleppo_pine_b": ("conifer", "pine", 1100, .76, ("egg", 10.5, 2.7, 3.2, .18), 4, 1.5),
    "black_pine_a": ("conifer", "pine", 1200, .76, ("egg", 14.0, 2.6, 5.4, .20), 5, 1.5), "black_pine_b": ("conifer", "pine", 1000, .72, ("weep", 12.0, 2.3, 4.0, .17), 6, 1.2),
    "fir": ("conifer", "fir", 1500, .95, ("cone", 12.5, 2.5, .9, .19), 7, .35), "cypress": ("conifer", "cypress", 1100, .78, ("spindle", 10.0, .85, .3, .15), 8, .25),
    "holm_oak_a": ("broadleaf", "holm", 1500, .72, ("dome", 7.4, 3.6, 2.0, .28), 11, 1.6), "holm_oak_b": ("broadleaf", "holm", 1300, .70, ("dome", 6.4, 3.0, 1.7, .23), 12, 1.6),
    "oak_a": ("broadleaf", "oak", 1400, .98, ("dome", 11.5, 4.6, 2.9, .30), 13, 1.2), "oak_b": ("broadleaf", "oak", 1200, .92, ("egg", 10.0, 3.6, 2.6, .24), 14, 1.2),
    "poplar_a": ("broadleaf", "birch", 1500, .66, ("column", 15.0, 1.9, 2.8, .20), 15, .5), "poplar_b": ("broadleaf", "lime", 1200, .86, ("column", 13.0, 2.2, 2.6, .19), 16, .5),
    "ash": ("broadleaf", "hackberry", 1400, .92, ("dome", 11.0, 3.9, 3.0, .22), 17, .8), "elm": ("broadleaf", "lime", 1300, .95, ("vase", 10.5, 3.4, 2.7, .20), 18, .6),
    "wild_olive": ("broadleaf", "olive", 1200, .60, ("dome", 5.0, 2.2, 1.2, .20), 19, .3),
    "kermes_a": ("shrub", "holm", 420, .42, ("ball", 1.55, 1.05, .12, .035), 31, 1.0), "kermes_b": ("shrub", "privet", 380, .36, ("ball", 1.35, .95, .10, .03), 32, 1.0),
    "rockrose": ("shrub", "olive", 420, .36, ("vase", 1.75, .90, .14, .03), 33, 1.0), "juniper": ("shrub", "cypress", 260, .55, ("spindle", 1.9, .55, .05, .04), 34, .6),
}
BARKS = {"pine": "pine_bark", "fir": "pine_bark", "cypress": "japanese_cedar_bark", "holm": "bark_willow_02", "oak": "jolcham_oak_bark_01", "birch": "birch_bark", "lime": "japanese_zelkova_bark", "hackberry": "chinese_hackberry_bark",
         "olive": "bark_willow_02", "privet": "chinese_hackberry_bark"}

DECIDUOUS = {"birch", "hackberry", "lime", "oak"}


def tint(leaf):
    import tree_table
    t = tree_table.BARK.get(leaf, tree_table.BARK["pine"])[1]; return t or (1, 1, 1)


_branches = MT.branches


def branches(Q, N, r, strands, lod, rng, tile=1.0):
    """without the twigs that the pictures of the leaves show anyway: in a wood they would be two thirds of all triangles"""
    least = r[0] * (.10, .2)[lod]
    _branches(Q, N, r, [s for k, s in enumerate(strands) if k == 0 or r[np.array(s[1:])].max() >= least], lod, rng, tile)


def grow(name):
    MT.branches = branches
    group, leaf, n, spray, form, seed, _ = TREES[name]; rng = np.random.default_rng(seed * 77); S = dict(spray=spray, sprays=n, forms=[form])
    if form[0] == "cone": return MT.fir(S, form, rng)
    if form[0] == "spindle": return MT.spindle(S, form, rng)
    L = MT.broad(leaf, S, form, rng)
    if group == "shrub" and form[0] != "spindle":                # several thin stems from one root would cost much and hide in the leaves: the crown comes down to the ground
        for l in L: l["v"][:, 2] = np.where(l["v"][:, 2] > 0, l["v"][:, 2] * 1.04 - .04, l["v"][:, 2])
    return L


def parts(D, names):
    """quads of the tree maker -> parts as files.write_level wants them"""
    out = {}
    for m in np.unique(D["mat"]):
        s = D["mat"] == m; q = D["q"][s]; k = np.arange(q.size).reshape(-1, 4)
        d = files.weld(D["v"][q].reshape(-1, 3).astype(float), D["no"][s].reshape(-1, 3).astype(float), D["uv"][s].reshape(-1, 2), np.ones((q.size, 3)), np.concatenate([k[:, [0, 1, 2]], k[:, [0, 2, 3]]])); d["c"] = None; out[names[m]] = d
    return out


def work(a):
    """a tree and its three pictures for far away"""
    name, pics = a; L = grow(name); up = L[0]["v"][L[0]["q"]][..., 2].max(1) > .05; E = {f"{k}_0": v if k == "v" else v[up] for k, v in L[0].items()}; TP.UPRIGHT, TP.FLAT = (128, 192), (128, 128)
    return L, [TP.take(E, pics, view) for view in range(3)]


def main():
    C.OUT = OUT; GEN = C.GEN
    for d in ("models", "textures"): shutil.rmtree(OUT / d, ignore_errors=True); (OUT / d).mkdir(parents=True)
    leaves = sorted({t[1] for t in TREES.values()}); tex = GEN / "textures"; C.sources(); import foliage as F
    maps = json.loads((GEN / "assets" / "manifest.json").read_text(encoding="utf-8"))["polyhaven_model_maps"]["items"]
    for model, spec in maps.items():
        for m in spec["maps"]: C.fetch("model", model, m, tex / "source" / f"{model}_{m}.jpg")
    for b in sorted(set(BARKS[l] for l in leaves) - {"birch_bark"}): C.fetch("texture", b, "Diffuse", tex / f"{b}_diff.jpg"); C.fetch("texture", b, "nor_gl", tex / f"{b}_nor.jpg")
    if not (tex / "birch_bark_diff.jpg").exists(): F.birch_bark(str(GEN))
    mats = {}; pics = {}
    for l in leaves:
        C.leaf_atlas(l); C.save_leaf(l); C.save_bark(BARKS[l], f"bark_{l}", tint(l)); deep = {"pine": .52, "cypress": .47, "fir": .52, "olive": .66}.get(l, .62)
        mats[f"bark_{l}"] = {"texture": f"bark_{l}.jpg", "surface": "vegetation", "roughness": .92}; g = GEN / "textures" / "generated" / f"leaf_{l}.png"
        nor = tex / f"{BARKS[l]}_nor.jpg"
        if nor.exists(): C.Image.open(nor).convert("RGB").resize((512, 512), C.Image.BOX).save(OUT / "textures" / f"bark_{l}_n.jpg", quality=88); mats[f"bark_{l}"]["normal"] = f"bark_{l}_n.jpg"
        for k, f in ((f"foliage_{l}", 1.0), (f"foliage_{l}_inner", deep)): mats[k] = {"texture": f"leaf_{l}.png", "cutoff": .5, "factor": [f] * 3, "surface": "vegetation", "roughness": .88, "double_sided": True}
        pics[l] = [TP.picture(str(OUT / "textures" / f"bark_{l}.jpg"), (1, 1, 1)), TP.picture(str(g), (1, 1, 1)), TP.picture(str(g), (deep,) * 3)]
    mats["foliage_far"] = {"texture": "far.png", "cutoff": .4, "surface": "vegetation", "roughness": .92}; mats["foliage_far_deciduous"] = dict(mats["foliage_far"])
    with multiprocessing.get_context("fork" if "fork" in multiprocessing.get_all_start_methods() else "spawn").Pool(min(4, multiprocessing.cpu_count())) as pool: made = dict(zip(TREES, pool.map(work, [(n, pics[t[1]]) for n, t in TREES.items()], 1)))
    far = C.Far(); grown = {n: m[0] for n, m in made.items()}; cards = {}
    for n, (L, views) in made.items(): TP.take = lambda E, P, view: views[view]; cards[n] = far.model(L[0], None)
    H = far.save(); models = {}
    for n, L in grown.items():
        group, leaf, *_, share = TREES[n]; names = [f"bark_{leaf}", f"foliage_{leaf}", f"foliage_{leaf}_inner"]; c = cards[n]; c["uv"][..., 1] = 1 - c["uv"][..., 1] / H; out = []
        V = c["v"]; mid = V[:, 2].max() * .55; R = np.abs(V[:, :2]).max()                 # soft, round shading of the cards; both sides have a face of their own
        lie = np.repeat(np.ptp(V[c["q"]][:, :, 2], axis=1) < .01, 4).reshape(-1, 4); q = V[c["q"]]; face = np.cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]); face /= np.linalg.norm(face, axis=1, keepdims=True); sides = []
        for s in (1, -1):
            no = np.stack([q[..., 0] / R, q[..., 1] / R, (q[..., 2] - mid) / V[:, 2].max()], -1) * .8 + s * face[:, None] * .45 + UP * .55; no = np.where(lie[..., None], UP, no)
            k = c["q"] if s > 0 else c["q"][:, ::-1]; sides.append(dict(v=V, q=k, uv=c["uv"] if s > 0 else c["uv"][:, ::-1], no=no if s > 0 else no[:, ::-1], mat=c["mat"]))
        both = {k: np.concatenate([a[k] for a in sides]) if k != "v" else V for k in sides[0]}
        for lod, (D, nm) in enumerate(((L[0], names), (L[1], names), (both, ["foliage_far_deciduous" if leaf in DECIDUOUS else "foliage_far"]))):
            out.append(files.write_level(OUT / "models" / f"{n}_{lod}.bin", parts(D, nm), lambda m: lod == 0 and "normal" in mats[m], files.V([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)))
        v = L[0]["v"]; lf = v[L[0]["q"][L[0]["mat"] > 0].ravel()]; tri = [files.triangles(l) for l in out]
        models[n] = {"group": group, "share": share, "height_m": round(float(v[:, 2].max()), 3), "radius_m": round(float(np.percentile(np.hypot(lf[:, 0], lf[:, 1]), 97)), 3), "crown_m": round(float(np.percentile(lf[:, 2], 3)), 3), "triangles": tri, "levels": out}
        print(f"{n:15s} triangles {tri}, {sum(l['byte_length'] for l in out) / 1e6:.2f} MB, {models[n]['height_m']} m tall", flush=True)
    files.dump(OUT / "trees.json", {"source": {"name": "made by tools/make_tree_assets.py; leaf and bark scans: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"}, "materials": mats, "models": models})
    (OUT / "LICENSE.txt").write_text("Trees and shrubs for the tiler, grown by tools/make_tree_assets.py (CC0 1.0).\nBark, and some of the leaves: scans of Poly Haven (https://polyhaven.com), CC0 1.0 Universal.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
