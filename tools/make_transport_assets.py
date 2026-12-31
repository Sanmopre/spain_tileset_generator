"""Makes assets/transport: trains, station and motorway furniture for the tiler's layers stations and motorway, in the same form as assets/models
(tools/make_model_assets.py, whose workshop this uses), and the letters of the road signs.

  python tools/make_transport_assets.py [--only fuel_pump,train_tank] [--jobs 4]

assets/transport/models.json, models/, textures/     as in assets/models
assets/textures/transport/letters.jpg, letters.json  signs: every letter on every colour of panel, with its width
The shapes: tools/models/trains.py, stations.py, motorway.py; pictures: tools/models/transport_pictures.py. Letters: Overpass (OFL), which follows the
letters of road signs.
"""
from __future__ import annotations

import argparse
import json
import multiprocessing

import make_model_assets as mma

mma.OUT = mma.HERE.parent / "assets" / "transport"
mma.SETS = ("trains", "stations", "motorway")


def one(name):
    import transport_pictures
    transport_pictures.install()
    return mma.one(name)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", default=""); ap.add_argument("--jobs", type=int, default=min(4, multiprocessing.cpu_count())); a = ap.parse_args()
    import core
    import transport_pictures
    transport_pictures.install()
    import pictures
    K = mma.kits(); names = [n for n in a.only.split(",") if n] or list(K); out = mma.OUT; (out / "models").mkdir(parents=True, exist_ok=True); man = out / "models.json"
    old = json.loads(man.read_text(encoding="utf-8"))["models"] if man.exists() else {}
    models = {n: m for n, m in old.items() if n in K} if a.only else {}
    with multiprocessing.get_context("spawn").Pool(a.jobs) as pool:
        for name, m, hidden, t in pool.imap_unordered(one, names, 1):
            models[name] = m; print(f"{name:22s} triangles {m['triangles']}, {sum(l['byte_length'] for l in m['levels']) // 1024} KB, {m['height_m']} m, {t:.1f} s", flush=True)
    keep = {l["file"] for m in models.values() for l in m["levels"]}
    for f in (out / "models").glob("*.bin"):
        if f"models/{f.name}" not in keep: f.unlink()
    used = {e["material"] for m in models.values() for l in m["levels"] for e in l["primitives"]}
    core.dump(man, {"source": {"name": "made by tools/make_transport_assets.py; scans of concrete and sheet metal: Poly Haven", "license": "CC0 1.0", "url": "https://polyhaven.com"},
                    "materials": pictures.save(used, out / "textures"), "models": {n: models[n] for n in K if n in models}})
    transport_pictures.letters(out.parent / "textures" / "transport")
    print(f"{len(models)} models, {sum(f.stat().st_size for f in out.rglob('*') if f.is_file()) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
