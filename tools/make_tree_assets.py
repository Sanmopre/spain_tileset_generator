"""Makes assets/trees: the trees and shrubs of `tiler trees` (single trees of the map, forests, scrub), each at three levels: 0 close, 1, and
2 pictures on cards: three crossed ones, and for programs that know how (Iris) one that turns to the camera and shows the tree from that
side, out of 64 (scripts/tree_views.py there; "views" of a material, TEXCOORD_1 of the cards). GROVES are pieces of wood in such pictures,
for the woods around an area (`tiler horizon_woods`). They are grown by the tree maker of the Blender generator (external/blender_procedural_generation: scripts/make_trees.py),
with the species of Spanish woods and fields; leaves and bark are drawn, or scans of Poly Haven (CC0).

  python tools/make_tree_assets.py              needs numpy, scipy, pillow

assets/trees/trees.json   materials, and models (group: conifer, broadleaf or shrub) with their levels, as assets/models/models.json
The names of the materials tell Iris what moves in the wind: foliage_... and bark_...; ..._far (the cards) stays still.
Its seasons go by them too: foliage_far_deciduous_... are the cards of the trees that lose their leaves (DECIDUOUS).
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
import tree_views as W                   # noqa: E402  (of the Blender generator: make_crop_assets knows where)

MT, TP, UP, V = C.MT, C.TP, C.UP, files.V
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
    # a third shape of the commonest
    "stone_pine_c": ("conifer", "pine", 1300, .80, ("parasol", 13.0, 5.0, 8.8, .28), 61, .8), "aleppo_pine_c": ("conifer", "pine", 1000, .76, ("dome", 8.4, 3.0, 2.5, .18), 62, 1.4),
    "black_pine_c": ("conifer", "pine", 950, .74, ("egg", 16.5, 2.5, 8.2, .21), 63, 1.2), "holm_oak_c": ("broadleaf", "holm", 1500, .72, ("egg", 8.6, 3.3, 1.5, .26), 64, 1.4),
    "oak_c": ("broadleaf", "oak", 1250, .92, ("dome", 8.2, 3.9, 1.9, .25), 65, 1.1),
    # those below stand only where their species is known to be (share 0): KINDS
    "cork_oak": ("broadleaf", "cork", 1400, .74, ("dome", 8.6, 4.0, 2.7, .33), 41, 0), "almond": ("broadleaf", "fruit", 1000, .60, ("vase", 4.8, 2.1, 1.3, .13), 42, 0),
    "eucalyptus_a": ("broadleaf", "eucalyptus", 1300, 1.05, ("egg", 19.0, 3.7, 7.5, .29), 43, 0), "eucalyptus_b": ("broadleaf", "eucalyptus", 1100, 1.0, ("vase", 16.0, 3.3, 6.0, .24), 44, 0),
    "plane_a": ("broadleaf", "plane", 1500, 1.05, ("dome", 14.0, 4.9, 3.6, .27), 45, 0), "plane_b": ("broadleaf", "plane", 1300, 1.0, ("egg", 11.5, 3.7, 3.4, .21), 46, 0),
    "lime_tree": ("broadleaf", "lime", 1400, .88, ("egg", 10.5, 3.4, 2.7, .19), 47, 0), "sophora": ("broadleaf", "sophora", 1200, .92, ("dome", 9.2, 3.6, 2.8, .18), 48, 0),
    "jacaranda": ("broadleaf", "jacaranda", 1100, .98, ("vase", 9.4, 3.7, 2.7, .18), 49, 0), "orange_tree": ("broadleaf", "orange", 900, .58, ("ball", 4.2, 1.5, 1.7, .085), 50, 0),
    "cedar": ("conifer", "fir", 1500, 1.10, ("cone", 14.5, 5.0, 1.8, .34), 51, 0), "date_palm": ("broadleaf", "palm", 0, 0, ("date", 9.5, 3.6, 7.8, .28), 52, 0),
    "fan_palm": ("broadleaf", "palm", 0, 0, ("fan", 11.0, 2.0, 9.2, .17), 53, 0),
    "kermes_a": ("shrub", "holm", 420, .42, ("ball", 1.55, 1.05, .12, .035), 31, 1.0), "kermes_b": ("shrub", "privet", 380, .36, ("ball", 1.35, .95, .10, .03), 32, 1.0),
    "rockrose": ("shrub", "olive", 420, .36, ("vase", 1.75, .90, .14, .03), 33, 1.0), "juniper": ("shrub", "cypress", 260, .55, ("spindle", 1.9, .55, .05, .04), 34, .6),
}
# the species a model stands for, by their scientific names: a genus, or genus and species (which wins). A tree of the map, of a city's
# inventory or of a stand of the national forest map takes one of them; without a name, or with one that is not here, the group decides.
KINDS = {
    "stone_pine": ["pinus pinea"], "aleppo_pine": ["pinus", "pinus halepensis", "pinus brutia", "pinus canariensis", "casuarina", "tamarix"],
    "black_pine": ["pinus nigra", "pinus sylvestris", "pinus pinaster", "pinus radiata", "pinus uncinata", "pinus strobus"],
    "fir": ["abies", "picea", "pseudotsuga", "larix", "sequoia", "sequoiadendron", "araucaria", "metasequoia"], "cedar": ["cedrus"],
    "cypress": ["cupressus", "platycladus", "thuja", "chamaecyparis", "x cupressocyparis", "cupressocyparis", "calocedrus", "juniperus", "taxus"],
    "holm_oak": ["quercus ilex", "quercus rotundifolia", "quercus coccifera", "ceratonia", "arbutus", "laurus", "magnolia grandiflora", "ficus", "phillyrea", "eriobotrya", "schinus", "pittosporum", "pistacia"],
    "cork_oak": ["quercus suber"], "oak": ["quercus", "castanea", "fagus", "juglans", "carya", "aesculus", "carpinus", "corylus"],
    "poplar_a": ["populus", "betula", "ginkgo"], "poplar_b": ["populus", "carpinus betulus", "liquidambar", "liriodendron"],
    "ash": ["fraxinus", "celtis", "alnus", "zelkova", "melia", "ailanthus", "prunus avium"], "elm": ["ulmus", "morus", "zelkova", "tipuana", "paulownia", "catalpa"],
    "lime_tree": ["tilia", "cercis", "firmiana", "pyrus", "malus", "ligustrum lucidum"], "plane": ["platanus", "acer", "broussonetia"],
    "sophora": ["styphnolobium", "sophora", "robinia", "gleditsia", "koelreuteria", "sorbus", "acacia", "pterocarya"],
    "jacaranda": ["jacaranda", "albizia", "parkinsonia"], "eucalyptus": ["eucalyptus", "salix", "corymbia", "elaeagnus", "grevillea", "brachychiton"],
    "almond": ["prunus", "crataegus", "lagerstroemia", "punica", "cydonia", "photinia"], "orange_tree": ["citrus", "ligustrum", "nerium", "hibiscus", "euonymus", "ilex"],
    "wild_olive": ["olea"], "date_palm": ["phoenix", "syagrus", "butia", "jubaea", "arecaceae"], "fan_palm": ["washingtonia", "trachycarpus", "chamaerops", "livistona", "brahea"],
    "kermes": ["buxus", "myrtus", "viburnum"], "juniper": [], "rockrose": ["cistus", "rosmarinus", "salvia"],
}
# pieces of wood, PATCH m wide: the trees in them with their shares, how many, whether they lose their leaves
PATCH = 24.0
GROVES = {
    "pine_a": ({"aleppo_pine_a": 3, "aleppo_pine_b": 2, "stone_pine_b": 1}, 15, 71), "pine_b": ({"stone_pine_a": 2, "aleppo_pine_c": 2, "aleppo_pine_b": 1}, 13, 72),
    "mountain_a": ({"black_pine_a": 3, "black_pine_b": 2, "black_pine_c": 1}, 20, 73), "mountain_b": ({"black_pine_c": 2, "black_pine_b": 2, "fir": 2}, 20, 74),
    "holm_a": ({"holm_oak_a": 2, "holm_oak_b": 2, "holm_oak_c": 1}, 15, 75), "holm_b": ({"holm_oak_b": 2, "holm_oak_c": 2, "wild_olive": 1}, 17, 76),
    "oak_a": ({"oak_a": 2, "oak_b": 2, "oak_c": 1}, 13, 77), "oak_b": ({"oak_b": 2, "oak_c": 2, "ash": 1}, 15, 78),
    "riverside_a": ({"poplar_a": 3, "poplar_b": 2, "ash": 2}, 18, 79), "riverside_b": ({"poplar_b": 2, "ash": 2, "elm": 2}, 15, 80),
    "gum_a": ({"eucalyptus_a": 2, "eucalyptus_b": 2}, 17, 81), "gum_b": ({"eucalyptus_b": 3, "eucalyptus_a": 1}, 15, 82),
    "pine_thin": ({"stone_pine_a": 1, "stone_pine_b": 1, "aleppo_pine_c": 1}, 4, 83), "holm_thin": ({"holm_oak_a": 2, "holm_oak_c": 1}, 3, 84), "oak_thin": ({"oak_a": 1, "oak_c": 2}, 4, 85),
}

def species(name):
    """the species that the model `name` stands for (oak_b: those of oak)"""
    return KINDS.get(name) or KINDS.get(name[:-2] if name[-2:] in ("_a", "_b", "_c") else name, [])


BARKS = {"cork": "jolcham_oak_bark_01", "fruit": "sakura_bark", "eucalyptus": "bark_platanus", "plane": "bark_platanus", "sophora": "tree_bark_03", "jacaranda": "chinese_hackberry_bark",
         "orange": "japanese_zelkova_bark", "palm": "palm_tree_bark", "pine": "pine_bark", "fir": "pine_bark", "cypress": "japanese_cedar_bark", "holm": "bark_willow_02", "oak": "jolcham_oak_bark_01", "birch": "birch_bark", "lime": "japanese_zelkova_bark", "hackberry": "chinese_hackberry_bark",
         "olive": "bark_willow_02", "privet": "chinese_hackberry_bark"}

DECIDUOUS = {"birch", "fruit", "hackberry", "jacaranda", "lime", "oak", "plane", "sophora"}

OWN_BARK = {"cork": (1.05, .72, .52), "eucalyptus": (1.45, 1.36, 1.18)}   # (a cork oak that was peeled is red, the bark of a gum tree peels itself)


def leaf_picture(name):
    """the leaves that the Blender generator does not have; the others are its own (make_crop_assets.leaf_atlas)"""
    import foliage as F
    gen = C.GEN / "textures" / "generated"
    if name == "palm": return F.palm(str(gen))
    if name not in ("eucalyptus", "cork") or (gen / f"leaf_{name}.png").exists(): return C.leaf_atlas(name)
    tone = lambda c, i: [v * (1 + .10 * math.sin(i * 2.1) + .04 * math.sin(i * 1.3 + 2 * j)) for j, v in enumerate(c)]
    if name == "eucalyptus":                                     # long sickles that hang from thin red twigs
        leaves = [F.feather(i, tone((.31, .37, .25), i), width=.15, belly=.30, tip=1.5, nv=9, stalk=.10) for i in range(5)]
        sprays = [F.broadleaf(leaves, 1.0, .20, 100 + i, bark=(.46, .30, .20), side=9, gap=.040, spread=.85, droop=.55, tone=.18) for i in range(4)]
    else:
        leaves = [F.feather(i, tone((.29, .34, .21), i), width=.52, belly=.42, teeth=7, tooth=.03, nv=6, stalk=.08) for i in range(5)]
        sprays = [F.broadleaf(leaves, .55, .064, 100 + i, bark=(.44, .40, .35), side=10, gap=.017, spread=1.0) for i in range(4)]
    F.atlas(str(gen), name, sprays)


def tint(leaf):
    import tree_table
    if leaf in OWN_BARK: return OWN_BARK[leaf]
    t = tree_table.BARK.get(leaf, tree_table.BARK["pine"])[1]; return t or (1, 1, 1)


_branches = MT.branches


def branches(Q, N, r, strands, lod, rng, tile=1.0):
    """without the twigs that the pictures of the leaves show anyway: in a wood they would be two thirds of all triangles"""
    least = r[0] * (.10, .2)[lod]
    _branches(Q, N, r, [s for k, s in enumerate(strands) if k == 0 or r[np.array(s[1:])].max() >= least], lod, rng, tile)


def grow(name):
    MT.branches = branches
    group, leaf, n, spray, form, seed, _ = TREES[name]; rng = np.random.default_rng(seed * 77); S = dict(spray=spray, sprays=n, forms=[form])
    if form[0] in ("date", "fan"): return MT.palm(S, form, rng)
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


def above(D): up = D["v"][D["q"]][..., 2].max(1) > .05; return {k: v if k == "v" else v[up] for k, v in D.items()}


def work(a):
    """a tree, its three pictures for the crossed cards, and those from all sides"""
    name, pics = a; L = grow(name); E = {f"{k}_0": v for k, v in above(L[0]).items()}; TP.UPRIGHT, TP.FLAT = (128, 192), (128, 128)
    return L, [TP.take(E, pics, view) for view in range(3)], W.atlases(above(L[0]), pics, px=64 if TREES[name][0] == "shrub" else W.PIXELS)


def shown(results, names):
    """passes them on, and says how far it is: 64 pictures of a tree take a minute"""
    for i, r in enumerate(results): print(f"pictures {i + 1}/{len(names)}", flush=True); yield r


def grove(a):
    """pictures of a piece of wood from all sides. made: the trees in it at level 1, with their pictures"""
    name, made = a; kinds, n, seed = GROVES[name]; rng = np.random.default_rng(seed); names = list(kinds); share = V(list(kinds.values()), float)
    spots = []; gap = PATCH / math.sqrt(n) * .92
    while len(spots) < n:
        p = rng.uniform(-PATCH / 2, PATCH / 2, 2); gap *= .999
        if all(np.hypot(*(p - q)) > gap for q in spots): spots.append(p)
    out = {k: [] for k in ("v", "q", "uv", "no", "mat")}; pics = []; first = {}; at = 0
    for k in names: first[k] = len(pics); pics += made[k][1]
    for p in spots:
        k = names[rng.choice(len(names), p=share / share.sum())]; D = above(made[k][0]); t = rng.uniform(0, 2 * math.pi); c, s = math.cos(t), math.sin(t); R = V([[c, -s, 0], [s, c, 0], [0, 0, 1]])
        size = rng.uniform(.78, 1.16); wide = size * rng.uniform(.9, 1.12)
        out["v"].append((D["v"] @ R.T) * [wide, wide, size] + [*p, 0]); out["q"].append(D["q"] + at); out["uv"].append(D["uv"]); out["no"].append(D["no"] @ R.T); out["mat"].append(D["mat"].astype(int) + first[k]); at += len(D["v"])
    D = {k: np.concatenate(v) for k, v in out.items()}; return float(np.percentile(D["v"][:, 2], 97)), D["v"], W.atlases(D, pics)


def save_views(name, a):
    """the two atlases as four JPEGs (the tiler joins them), and the entry of their material"""
    for what, k, q in (("colour", "colour", 88), ("normal", "normal", 86)):
        C.Image.fromarray(a[k][..., :3]).save(OUT / "textures" / f"views_{name}_{what}.jpg", quality=q)
    for what, k in (("cover", "colour"), ("height", "normal")): C.Image.fromarray(a[k][..., 3]).save(OUT / "textures" / f"views_{name}_{what}.jpg", quality=84)
    return {"name": f"views_{name}", "grid": W.GRID, "centre": [round(float(x), 4) for x in a["centre"]], "radius": round(float(a["radius"]), 4)}


def turning(d):
    """TEXCOORD_1 of the crossed cards: the corners of the card that turns to the camera; the others fold up (9)"""
    uv = np.full((len(d["p"]), 2), 9.0); a, b = d["tri"][0], d["tri"][len(d["tri"]) // 2]; order = list(a) + [i for i in b if i not in a]
    assert len(order) == 4 and len(set(order)) == 4 and list(b[:2]) == [a[0], a[2]] and b[2] == order[3], "two triangles of one card"
    uv[order] = [[-1, -1], [1, -1], [1, 1], [-1, 1]]; d["uv2"] = uv; return d


def crossed(c, H):
    """cards of C.Far with soft, round shading; both sides have a face of their own"""
    c["uv"][..., 1] = 1 - c["uv"][..., 1] / H; V = c["v"]; mid = V[:, 2].max() * .55; R = np.abs(V[:, :2]).max()
    lie = np.repeat(np.ptp(V[c["q"]][:, :, 2], axis=1) < .01, 4).reshape(-1, 4); q = V[c["q"]]; face = np.cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]); face /= np.linalg.norm(face, axis=1, keepdims=True); sides = []
    for s in (1, -1):
        no = np.stack([q[..., 0] / R, q[..., 1] / R, (q[..., 2] - mid) / V[:, 2].max()], -1) * .8 + s * face[:, None] * .45 + UP * .55; no = np.where(lie[..., None], UP, no)
        k = c["q"] if s > 0 else c["q"][:, ::-1]; sides.append(dict(v=V, q=k, uv=c["uv"] if s > 0 else c["uv"][:, ::-1], no=no if s > 0 else no[:, ::-1], mat=c["mat"]))
    return {k: np.concatenate([a[k] for a in sides]) if k != "v" else V for k in sides[0]}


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
        leaf_picture(l); C.save_leaf(l); C.save_bark(BARKS[l], f"bark_{l}", tint(l)); deep = {"pine": .52, "cypress": .47, "fir": .52, "olive": .66}.get(l, .62)
        mats[f"bark_{l}"] = {"texture": f"bark_{l}.jpg", "surface": "vegetation", "roughness": .92}; g = GEN / "textures" / "generated" / f"leaf_{l}.png"
        nor = tex / f"{BARKS[l]}_nor.jpg"
        if nor.exists(): C.Image.open(nor).convert("RGB").resize((512, 512), C.Image.BOX).save(OUT / "textures" / f"bark_{l}_n.jpg", quality=88); mats[f"bark_{l}"]["normal"] = f"bark_{l}_n.jpg"
        for k, f in ((f"foliage_{l}", 1.0), (f"foliage_{l}_inner", deep)): mats[k] = {"texture": f"leaf_{l}.png", "cutoff": .5, "factor": [f] * 3, "surface": "vegetation", "roughness": .88, "double_sided": True}
        pics[l] = [TP.picture(str(OUT / "textures" / f"bark_{l}.jpg"), (1, 1, 1)), TP.picture(str(g), (1, 1, 1)), TP.picture(str(g), (deep,) * 3)]
    far_mat = {"texture": "far.png", "cutoff": .4, "surface": "vegetation", "roughness": .92}
    with multiprocessing.get_context("fork" if "fork" in multiprocessing.get_all_start_methods() else "spawn").Pool(min(4, multiprocessing.cpu_count())) as pool:
        made = dict(zip(TREES, shown(pool.imap(work, [(n, pics[t[1]]) for n, t in TREES.items()]), TREES)))
        woods = dict(zip(GROVES, shown(pool.imap(grove, [(n, {k: (made[k][0][1], pics[TREES[k][1]]) for k in g[0]}) for n, g in GROVES.items()]), GROVES)))
    far = C.Far(); grown = {n: m[0] for n, m in made.items()}; cards = {}
    for n, (L, views, _) in made.items(): TP.take = lambda E, P, view: views[view]; cards[n] = far.model(L[0], None)
    H = far.save(); models = {}; turn = files.V([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)
    for n, L in grown.items():
        group, leaf, *_, share = TREES[n]; names = [f"bark_{leaf}", f"foliage_{leaf}", f"foliage_{leaf}_inner"]; out = []
        card = f"foliage_far{'_deciduous' if leaf in DECIDUOUS else ''}_{leaf}_{n}"; mats[card] = {**far_mat, "views": save_views(n, made[n][2])}
        for lod, D in enumerate((parts(L[0], names), parts(L[1], names), {k: turning(d) for k, d in parts(crossed(cards[n], H), [card]).items()})):
            out.append(files.write_level(OUT / "models" / f"{n}_{lod}.bin", D, lambda m: lod == 0 and "normal" in mats[m], turn))
        v = L[0]["v"]; lf = v[L[0]["q"][L[0]["mat"] > 0].ravel()]; tri = [files.triangles(l) for l in out]
        models[n] = {"group": group, "share": share, "species": species(n), "height_m": round(float(v[:, 2].max()), 3), "radius_m": round(float(np.percentile(np.hypot(lf[:, 0], lf[:, 1]), 97)), 3), "crown_m": round(float(np.percentile(lf[:, 2], 3)), 3), "triangles": tri, "levels": out}
        print(f"{n:15s} triangles {tri}, {sum(l['byte_length'] for l in out) / 1e6:.2f} MB, {models[n]['height_m']} m tall", flush=True)
    for n, (tall, v, a) in woods.items():
        # without the turning card (other programs): two crossed cards out of the pictures from the side
        leaf = next(iter(GROVES[n][0])); card = f"foliage_far{'_deciduous' if TREES[leaf][1] in DECIDUOUS else ''}_{TREES[leaf][1]}_grove_{n}"; mats[card] = {"texture": f"views_{n}_wood_colour.png", "cutoff": .4, "surface": "vegetation", "roughness": .92, "views": save_views(f"{n}_wood", a)}
        r, mid = a["radius"], a["centre"][1]; q = []; uv = []; no = []
        for i, j in ((0, 0), (0, W.GRID - 1)):
            d = W.direction(i, j); right = W.axes(d)[0]; x = files.V([right[0], -right[2], 0]); m = files.V([0, 0, mid]); face = files.V([d[0], -d[2], 0])
            for s in (1, -1): p = [m - x * r - UP * r, m + x * r - UP * r, m + x * r + UP * r, m - x * r + UP * r]; t = files.V([[i, j + 1], [i + 1, j + 1], [i + 1, j], [i, j]], float) / W.GRID; t[:, 1] = 1 - t[:, 1]; q.append(p[::s]); uv.append(t[::s]); no.append([face * s * .5 + UP * .8] * 4)
        q = files.V(q, float); k = np.arange(len(q) * 4).reshape(-1, 4); c = dict(v=q.reshape(-1, 3), q=k, uv=files.V(uv), no=files.V(no, float), mat=np.zeros(len(q), int))
        level = files.write_level(OUT / "models" / f"{n}_wood.bin", {m: turning(d) for m, d in parts(c, [card]).items()}, lambda m: False, turn)
        models[f"grove_{n}"] = {"group": "grove", "share": 1.0, "species": list(dict.fromkeys(s for k in GROVES[n][0] for s in species(k))), "height_m": round(tall, 3), "radius_m": PATCH / 2, "crown_m": .5, "triangles": [files.triangles(level)] * 3, "levels": [level] * 3}
        print(f"grove_{n:15s} {models[f'grove_{n}']['height_m']} m tall", flush=True)
    files.dump(OUT / "trees.json", {"source": {"name": "made by tools/make_tree_assets.py; leaf and bark scans: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"}, "materials": mats, "models": models})
    (OUT / "LICENSE.txt").write_text("Trees and shrubs for the tiler, grown by tools/make_tree_assets.py (CC0 1.0).\nBark, and some of the leaves: scans of Poly Haven (https://polyhaven.com), CC0 1.0 Universal.\n", encoding="utf-8")


if __name__ == "__main__":
    main()
