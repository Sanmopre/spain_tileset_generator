"""Makes assets/models: the models that the tiler places by themselves or in rows (street furniture, power line fittings, masts'
antennas, wind turbines, substations, rail...), each at three levels of detail, with the shade of the sky in their vertex colours.

  python tools/make_model_assets.py [--only bench,fountain] [--jobs 4]
  needs bpy (the version of the Blender generator), numpy, pillow, and the submodule external/blender_procedural_generation

assets/models/models.json      materials, and models: size, levels 0 (close), 1, 2 (far; the lightest) with their places in the .bin
assets/models/models/*_<level>.bin   POSITION, NORMAL, TANGENT, TEXCOORD_0 (float), COLOR_0 (4 bytes), indices; y up, front +z, metres
assets/models/textures/*
The shapes: tools/models/*.py; materials, signs and labels: tools/models/pictures.py.
"""
from __future__ import annotations

import argparse
import multiprocessing
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:] = [str(HERE / "models")] + [p for p in sys.path if "scripts" not in Path(p).parts]        # (a helper process inherits what bpy added, and would find that one's folder in place of bpy)
OUT = HERE.parent / "assets" / "models"
SETS = ("street", "power", "energy", "masts", "rail", "farm", "signs", "places")
# models that move as a whole (docs/guide/moving.md)
MOTION = {"turbine_rotor": ["rotor", 4.0, 16.0], "turbine_nacelle": ["yaw"], "wire_ball": ["on_wire"], "wire_spacer": ["on_wire"]}


def kits():
    out = {}
    for s in SETS: out.update({k: (s, f) for k, f in __import__(s).KITS.items()})
    return out


def one(name):
    import core
    import numpy as np
    import pictures
    if not pictures.CELLS: pictures.print_atlas(None); __import__("signs").atlas()
    t = time.time(); f = kits()[name][1]; sizes = {m: v["size"] for m, v in pictures.MATERIALS.items()}; levels, hidden = [], []; opt = getattr(f, "options", {})
    for lod in range(3):
        mk = core.Mesh(lod); f(mk); d, h = core.finish(mk, sizes, **{**opt, **(dict(shade=0) if 0 else {})}); hidden.append(h)
        for m, e in d.items(): e["p"] = np.asarray(e["p"], float)
        levels.append(core.write_level(OUT / "models" / f"{name}_{lod}.bin", d, lambda m: lod == 0 and pictures.MATERIALS[m]["picture"] not in (None, "print", "signs", "cells")))
        if lod == 0: P = np.concatenate([e["p"] for e in d.values()])
    lo, hi = P.min(0), P.max(0)
    tri = [core.triangles(l) for l in levels]
    return name, {"height_m": round(float(hi[2]), 3), "width_m": round(float(hi[0] - lo[0]), 3), "half_extent_m": round(float(np.abs(P[:, :2]).max()), 3), "triangles": tri, "levels": levels, **({"motion": MOTION[name]} if name in MOTION else {})}, hidden, time.time() - t


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", default=""); ap.add_argument("--jobs", type=int, default=min(4, multiprocessing.cpu_count())); a = ap.parse_args()
    import core
    import json
    import pictures
    K = kits(); names = [n for n in a.only.split(",") if n] or list(K); (OUT / "models").mkdir(parents=True, exist_ok=True); man = OUT / "models.json"
    old = json.loads(man.read_text(encoding="utf-8"))["models"] if man.exists() else {}
    models = {n: m for n, m in old.items() if n in K} if a.only else {}
    with multiprocessing.get_context("spawn").Pool(a.jobs) as pool:
        for name, m, hidden, t in pool.imap_unordered(one, names, 1):
            models[name] = m; print(f"{name:22s} triangles {m['triangles']} (unseen ones dropped: {hidden}), {sum(l['byte_length'] for l in m['levels']) // 1024} KB, {m['height_m']} m, {t:.1f} s", flush=True)
    keep = {l["file"] for m in models.values() for l in m["levels"]}
    for f in (OUT / "models").glob("*.bin"):
        if f"models/{f.name}" not in keep: f.unlink()
    used = {e["material"] for m in models.values() for l in m["levels"] for e in l["primitives"]}
    core.dump(man, {"source": {"name": "made by tools/make_model_assets.py; scans of wood, concrete, tiles and sheet metal: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"},
                    "materials": pictures.save(used, OUT / "textures"), "models": {n: models[n] for n in K if n in models}})
    print(f"{len(models)} models, {sum(f.stat().st_size for f in OUT.rglob('*') if f.is_file()) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
