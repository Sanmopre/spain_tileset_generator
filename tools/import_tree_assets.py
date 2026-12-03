"""Import tree models into assets/trees for spain-tiler.

Source: Quaternius "Stylized Nature MegaKit" (Standard), CC0 1.0.
  https://quaternius.com/packs/stylizednaturemegakit.html
  mirror: https://opengameart.org/content/stylized-nature-megakit
  file:   https://opengameart.org/sites/default/files/stylized_nature_megakitstandard.zip

Usage (from the repository root, with the project venv):
  .venv\\Scripts\\python tools\\import_tree_assets.py --zip <stylized_nature_megakitstandard.zip> [--out assets/trees]

What it does, once, so the tiler stays simple:
  * keeps only the models listed in MODELS, and only POSITION, NORMAL, TEXCOORD_0, COLOR_0 (baked bark AO) and indices,
  * writes each model's geometry as one raw .bin, in the exact layout the tiles reference (no per-tile copies),
  * shrinks the textures (2048 px PNG -> 512 px leaves / 256 px bark) and drops normal maps (most clients ignore them),
  * recolours or tones leaf textures towards Sierra de Guadarrama greens,
  * measures each model (height, crown, trunk, average colours) for the tiler's low-poly distance proxies,
  * writes trees.json, the manifest spain-tiler reads.
"""
import argparse
import io
import json
import struct
import warnings
import zipfile
from pathlib import Path

import numpy as np
import rasterio
from rasterio.errors import NotGeoreferencedWarning
from rasterio.io import MemoryFile

warnings.filterwarnings("ignore", category=NotGeoreferencedWarning)

SOURCE = {
    "name": "Stylized Nature MegaKit (Standard) by Quaternius",
    "url": "https://quaternius.com/packs/stylizednaturemegakit.html",
    "download": "https://opengameart.org/sites/default/files/stylized_nature_megakitstandard.zip",
    "license": "CC0 1.0 Universal (public domain dedication)",
}

# Textures: output name, size in px, format, and colour treatment.
#   tone:    multiply sRGB by these factors (darken a too bright green)
#   recolor: replace the hue, keep the brightness pattern (the pack's bush leaves are autumn red)
TEXTURES = {
    "Leaf_Pine_C.png": {"out": "leaves_pine.png", "size": 512},
    "Leaves_NormalTree_C.png": {"out": "leaves_broadleaf.png", "size": 512, "tone": [0.78, 0.74, 1.0]},
    "Leaves_TwistedTree_C.png": {"out": "leaves_shrub.png", "size": 512, "recolor": [92, 112, 52]},
    "Bark_NormalTree.png": {"out": "bark.jpg", "size": 256},
}

# Models kept, by group. The lightest variants of the pack: every tree is drawn up to ~300-450 m away.
MODELS = {
    "conifer": ["Pine_2", "Pine_4", "Pine_5"],
    "broadleaf": ["CommonTree_3", "CommonTree_4", "CommonTree_5"],
    "shrub": ["Bush_Common"],
}

# Real-world heights the instances are scaled to (metres), per group.
GROUPS = {
    "conifer": {"height_range_m": [11.0, 20.0], "proxy": "cone"},      # Pinus sylvestris / pinaster
    "broadleaf": {"height_range_m": [6.0, 12.0], "proxy": "ellipsoid"},  # Quercus pyrenaica / ilex, ash
    "shrub": {"height_range_m": [0.7, 1.8], "proxy": "ellipsoid"},     # Cistus, Retama
}

COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
DTYPES = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}


def srgb_to_linear(c):
    c = np.asarray(c, dtype=np.float64) / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def read_png(zf, name):
    with MemoryFile(zf.read(name)) as mem, mem.open() as src:
        return src.read().astype(np.float32)  # bands x h x w


def downscale(img, size):
    """Box filter to size x size; colour is averaged weighted by alpha so leaf edges don't darken."""
    bands, h, w = img.shape
    fy, fx = h // size, w // size
    blocks = img[:, : size * fy, : size * fx].reshape(bands, size, fy, size, fx)
    if bands == 4:
        a = blocks[3]
        asum = a.sum(axis=(1, 3))
        rgb = (blocks[:3] * a).sum(axis=(2, 4)) / np.maximum(asum, 1e-6)
        # fully transparent blocks: plain average, so mip levels don't bleed black into the leaves
        plain = blocks[:3].mean(axis=(2, 4))
        rgb = np.where(asum > 0, rgb, plain)
        return np.concatenate([rgb, blocks[3].mean(axis=(1, 3))[None]], axis=0)
    return blocks.mean(axis=(2, 4))


def write_image(arr, path, fmt):
    arr = np.clip(np.rint(arr), 0, 255).astype(np.uint8)
    bands, h, w = arr.shape
    if fmt == "JPEG":
        arr = arr[:3]
        bands = 3
    opts = {"quality": 88} if fmt == "JPEG" else {"zlevel": 9}
    with rasterio.open(path, "w", driver=fmt, width=w, height=h, count=bands, dtype="uint8", **opts) as dst:
        dst.write(arr)
    for aux in path.parent.glob(path.name + ".aux.xml"):
        aux.unlink()


def process_texture(zf, src_name, spec, out_dir):
    img = read_png(zf, f"glTF/{src_name}")
    img = downscale(img, spec["size"])
    if "tone" in spec:
        img[:3] *= np.asarray(spec["tone"], dtype=np.float32)[:, None, None]
    if "recolor" in spec:
        lum = img[:3].max(axis=0)
        w = img[3] / 255.0 if img.shape[0] == 4 else np.ones_like(lum)
        mean = (lum * w).sum() / max(w.sum(), 1e-6)
        shade = lum / max(mean, 1e-6)
        img[:3] = np.asarray(spec["recolor"], dtype=np.float32)[:, None, None] * shade[None]
    out = out_dir / spec["out"]
    write_image(img, out, "JPEG" if out.suffix == ".jpg" else "PNG")
    # alpha-weighted average colour, for the distance proxies
    w = img[3] / 255.0 if img.shape[0] == 4 else np.ones(img.shape[1:])
    avg = (np.clip(img[:3], 0, 255) * w).sum(axis=(1, 2)) / max(w.sum(), 1e-6)
    return {"file": f"textures/{spec['out']}", "avg_srgb": [round(float(v), 1) for v in avg]}


def accessor(gltf, bins, index):
    a = gltf["accessors"][index]
    bv = gltf["bufferViews"][a["bufferView"]]
    n = COMPONENTS[a["type"]]
    if bv.get("byteStride") not in (None, n * np.dtype(DTYPES[a["componentType"]]).itemsize):
        raise ValueError("interleaved buffer views are not supported")
    data = bins[bv["buffer"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    return np.frombuffer(data, DTYPES[a["componentType"]], a["count"] * n, off).reshape(-1, n)


def import_model(zf, name, group, textures, out_dir):
    gltf = json.loads(zf.read(f"glTF/{name}.gltf"))
    bins = [zf.read(f"glTF/{b['uri']}") for b in gltf["buffers"]]
    if len(gltf["nodes"]) != 1 or any(k in gltf["nodes"][0] for k in ("matrix", "rotation", "scale", "translation")):
        raise ValueError(f"{name}: expected one untransformed node")
    blob = bytearray()

    def put(arr):
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        blob.extend(np.ascontiguousarray(arr).tobytes())
        return off

    prims, leaf_pts, bark_pts, ao = [], [], [], []
    for p in gltf["meshes"][0]["primitives"]:
        if p.get("mode", 4) != 4:
            raise ValueError(f"{name}: only triangles are supported")
        mat = gltf["materials"][p["material"]]
        tex_index = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        src_image = gltf["images"][gltf["textures"][tex_index]["source"]]["uri"]
        if src_image not in TEXTURES:
            raise ValueError(f"{name}: texture {src_image} not in TEXTURES")
        pos = accessor(gltf, bins, p["attributes"]["POSITION"]).astype(np.float32)
        nrm = accessor(gltf, bins, p["attributes"]["NORMAL"]).astype(np.float32)
        uv = accessor(gltf, bins, p["attributes"]["TEXCOORD_0"]).astype(np.float32)
        # baked bark AO; the source slightly exceeds 1.0, which glTF forbids: clamp, store as normalized RGBA bytes
        col = np.clip(accessor(gltf, bins, p["attributes"]["COLOR_0"])[:, :3].astype(np.float32), 0.0, 1.0)
        col8 = np.concatenate([np.rint(col * 255), np.full((col.shape[0], 1), 255)], axis=1).astype(np.uint8)
        idx = accessor(gltf, bins, p["indices"]).reshape(-1)
        idx = idx.astype(np.uint16 if pos.shape[0] <= 65535 else np.uint32)
        is_leaf = "leaf" in mat["name"].lower() or "leaves" in mat["name"].lower()
        (leaf_pts if is_leaf else bark_pts).append(pos)
        if not is_leaf:
            ao.append(float(col.mean()))
        prims.append({
            "kind": "leaves" if is_leaf else "bark",
            "texture": TEXTURES[src_image]["out"],
            "alpha_mode": mat.get("alphaMode", "OPAQUE"),
            "alpha_cutoff": float(mat.get("alphaCutoff", 0.5)),
            "double_sided": bool(mat.get("doubleSided", False)),
            "vertex_count": int(pos.shape[0]),
            "index_count": int(idx.shape[0]),
            "index_type": 5123 if idx.dtype == np.uint16 else 5125,
            "min": [float(v) for v in pos.min(axis=0)],
            "max": [float(v) for v in pos.max(axis=0)],
            "offsets": {
                "POSITION": put(pos), "NORMAL": put(nrm), "TEXCOORD_0": put(uv), "COLOR_0": put(col8), "indices": put(idx),
            },
        })
    while len(blob) % 4:
        blob.append(0)
    (out_dir / "models").mkdir(parents=True, exist_ok=True)
    (out_dir / "models" / f"{name}.bin").write_bytes(bytes(blob))

    allp = np.concatenate(leaf_pts + bark_pts)
    base_y, top_y = float(allp[:, 1].min()), float(allp[:, 1].max())
    leaves = np.concatenate(leaf_pts) if leaf_pts else allp
    radial = np.hypot(leaves[:, 0], leaves[:, 2])
    trunk = np.concatenate(bark_pts) if bark_pts else None
    trunk_r = 0.0
    if trunk is not None:
        low = trunk[trunk[:, 1] < base_y + 1.0]
        trunk_r = float(np.percentile(np.hypot(low[:, 0], low[:, 2]), 75)) if len(low) else 0.15
    leaf_tex = next(t for t in (pp["texture"] for pp in prims if pp["kind"] == "leaves"))
    bark_tex = next((pp["texture"] for pp in prims if pp["kind"] == "bark"), None)
    leaf_rgb = srgb_to_linear(textures[leaf_tex]["avg_srgb"])
    bark_rgb = srgb_to_linear(textures[bark_tex]["avg_srgb"]) * (np.mean(ao) if ao else 1.0) if bark_tex else leaf_rgb
    triangles = sum(pp["index_count"] for pp in prims) // 3
    return {
        "name": name,
        "group": group,
        "file": f"models/{name}.bin",
        "byte_length": len(blob),
        "triangles": triangles,
        "height_m": round(top_y - base_y, 3),
        "base_y": round(base_y, 3),
        "proxy": {
            "shape": GROUPS[group]["proxy"],
            "crown_base_m": round(float(np.percentile(leaves[:, 1], 5)), 3),
            "crown_top_m": round(float(leaves[:, 1].max()), 3),
            "crown_radius_m": round(float(np.percentile(radial, 90)), 3),
            "trunk_radius_m": round(min(max(trunk_r, 0.08), 0.6), 3),
            "leaf_color_linear": [round(float(v), 4) for v in leaf_rgb],
            "bark_color_linear": [round(float(v), 4) for v in bark_rgb],
        },
        "primitives": prims,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--zip", required=True, type=Path, help="stylized_nature_megakitstandard.zip")
    ap.add_argument("--out", default=Path("assets/trees"), type=Path)
    args = ap.parse_args()

    out = args.out
    (out / "textures").mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.zip) as zf:
        license_text = zf.read("License_Standard.txt").decode("utf-8", "replace")
        textures = {spec["out"]: process_texture(zf, src, spec, out / "textures") for src, spec in TEXTURES.items()}
        models = [import_model(zf, name, group, textures, out) for group, names in MODELS.items() for name in names]

    manifest = {
        "version": 1,
        "source": SOURCE,
        "textures": {k: v for k, v in textures.items()},
        "groups": {g: {"height_range_m": v["height_range_m"], "models": MODELS[g]} for g, v in GROUPS.items()},
        "models": models,
    }
    (out / "trees.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    (out / "LICENSE.txt").write_text(
        f"{SOURCE['name']}\n{SOURCE['url']}\nLicense: {SOURCE['license']}\n\n"
        "Imported (reduced textures, recoloured leaves, raw geometry) by tools/import_tree_assets.py.\n\n"
        "Original license file:\n\n" + license_text,
        encoding="utf-8",
    )
    for m in models:
        print(f"{m['name']:14s} {m['group']:9s} {m['triangles']:6d} tris  {m['byte_length'] // 1024:5d} KB  h {m['height_m']:.2f} m")
    print("textures:", ", ".join(f"{k} {(out / v['file']).stat().st_size // 1024} KB" for k, v in textures.items()))


if __name__ == "__main__":
    main()
