"""Build assets/textures/waterworks: concrete, rock and timber for dams, breakwaters and piers (tiler waterworks).

Sources: Poly Haven (https://polyhaven.com), CC0 1.0, downloaded once to a cache folder.
Usage (from the repository root, with the project venv):
  python tools/import_waterworks_textures.py [--cache .cache/polyhaven] [--out assets/textures/waterworks]

The colour maps are brought to one average brightness (MEAN, linear) and most of their colour cast is taken out, so the
tiler sets the tone with vertex colours: pale limestone, weathered concrete, grey timber. waterworks.json lists them.
"""
import argparse
import json
import urllib.request
from pathlib import Path

import numpy as np

from import_textures import read_jpg, resize, srgb_to_linear, to_srgb255, write_jpg

MEAN = 0.5
# name -> Poly Haven id, metres covered by the picture, how much of its colour is kept, contrast
SETS = {
    "concrete": {"asset": "concrete_layers_02", "size_m": 2.0, "colour": 0.6, "contrast": 1.0, "roughness": 0.88},
    "rock": {"asset": "rock_boulder_dry", "size_m": 1.8, "colour": 0.7, "contrast": 1.0, "roughness": 0.92},
    "timber": {"asset": "wood_planks_grey", "size_m": 1.5, "colour": 0.6, "contrast": 0.9, "roughness": 0.85},
}


def fetch(asset, part, cache):
    f = cache / f"{asset}_{part}_1k.jpg"
    if not f.exists():
        url = f"https://dl.polyhaven.org/file/ph-assets/Textures/jpg/1k/{asset}/{f.name}"
        print("download", url)
        req = urllib.request.Request(url, headers={"User-Agent": "tiler-asset-import"})
        with urllib.request.urlopen(req, timeout=120) as r:
            f.write_bytes(r.read())
    return read_jpg(f.read_bytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", default=Path(".cache/polyhaven"), type=Path)
    ap.add_argument("--out", default=Path("assets/textures/waterworks"), type=Path)
    args = ap.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    args.out.mkdir(parents=True, exist_ok=True)
    doc = {"source": "Poly Haven (polyhaven.com), CC0 1.0", "materials": {}}
    for name, s in SETS.items():
        lin = srgb_to_linear(fetch(s["asset"], "diff", args.cache)).astype(np.float64)
        grey = lin.mean(axis=0, keepdims=True)
        lin = grey + (lin - grey) * s["colour"]
        lin = MEAN * (lin / lin.mean()) ** s["contrast"]
        lin *= MEAN / lin.mean()
        write_jpg(np.clip(to_srgb255(np.clip(lin, 0, 1)), 0, 255), args.out / f"{name}.jpg", quality=88)
        nrm = fetch(s["asset"], "nor_gl", args.cache)
        write_jpg(np.clip(resize(nrm, 512, 512), 0, 255), args.out / f"{name}_n.jpg", quality=90)
        doc["materials"][name] = {"file": f"{name}.jpg", "normal_file": f"{name}_n.jpg", "size_m": s["size_m"],
                                  "roughness": s["roughness"], "asset": s["asset"],
                                  "url": f"https://polyhaven.com/a/{s['asset']}"}
        print(name, (args.out / f"{name}.jpg").stat().st_size // 1024, "KB")
    (args.out / "waterworks.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
    (args.out / "LICENSE.txt").write_text(
        "Made by tools/import_waterworks_textures.py from Poly Haven textures (https://polyhaven.com), CC0 1.0 Universal\n"
        "(public domain dedication).\n\n" + "\n".join(f"  {m['asset']}: {m['url']}" for m in doc["materials"].values()) + "\n",
        encoding="utf-8")


if __name__ == "__main__":
    main()
