"""A detailed airport: terminals with their halls, passenger bridges, control tower, hangars, cargo sheds, car parks, stands with their
markings and equipment, made with Blender by the generator in external/blender_procedural_generation, from the data of a workspace. For
any airport of the map. Writes <ws>/detail/<name>/ like tools/district.py, which the tiler puts into the tileset (tiler district).
Runways and the taxiways outside the aprons stay in the airport layer of the tiler (tiler airport), which ends where this begins.

run_pipeline.ps1 -Buildings blender -District <airport file> does it all (tools/district.py hands files of this kind over).

usage (the Python of the fetcher): python tools/airport.py --ws ws/sevilla --airport regions/es/districts/sevilla_airport.json
           [--generator external/blender_procedural_generation] [--python <python with bpy>] [--blender <blender executable>]
           [--jobs 2] [--update] [--request-only]

An airport file: kind "airport"; name; optional: center ([E, N] in the CRS of the workspace, or [lon, lat]) and radius (metres), for a part
of a large airport (without them the whole aerodrome that lies in the workspace); aircraft, the share of the stands with a parked aircraft
(default 0.5; 0 leaves every stand empty for your own traffic); lettering, the name on the terminal (default: from the map); look (roof:
wave, arch, flat, shed or gable; frame, base: colours). Everything else comes from the map, or is worked out where the map has nothing.

The two sides talk through request.json, described in the generator's scripts/airport.py, with one number (CONTRACT), and through the
district.json of tools/district.py.
"""
import argparse, json, os, pathlib, re, subprocess, sys

import pyproj, shapely

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import district
from district import GENERATOR, plain, points, polygons, read_streets, rows, tags_of  # noqa: F401

CONTRACT = 1
MARGIN = 260                    # metres around the aprons and terminals that are read: roads and car parks
AIR = {"terminal", "hangar", "airport", "aircraft_hangar", "control_tower"}


def shape(p):
    return {"exterior": points(p.exterior), "holes": [points(h) for h in p.interiors]}


def contract_of(generator, python):
    script = generator / "scripts" / "airport.py"
    if not script.exists():
        return None
    r = subprocess.run([python, str(script), "--contract"], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def make_request(ws, spec, out):
    with open(ws / "manifest.json", encoding="utf-8") as f:
        crs = json.load(f)["workspace"]["crs"]
    gpkg = next((ws / "db").glob("*.gpkg"))
    everywhere = (-1e8, -1e8, 1e8, 1e8)
    if spec.get("center"):
        x, y = spec["center"]
        if abs(x) <= 180 and abs(y) <= 90:
            x, y = pyproj.Transformer.from_crs(4326, crs, always_xy=True).transform(x, y)
        part = shapely.Point(x, y).buffer(spec.get("radius", 600))
    else:
        part = None
    near = lambda g: part is None or g.intersects(part)
    field, aprons = [], []
    for r, g in rows(gpkg, "osm_aeroway_areas", everywhere):
        if r["aeroway"] == "aerodrome":
            field += [(r, p) for p in polygons(shapely.make_valid(g)) if near(p)]
        elif r["aeroway"] == "apron":
            aprons += [(r, p) for p in polygons(shapely.make_valid(g)) if near(p)]
    if not aprons:
        sys.exit(f"no aprons {'there' if part else 'in the workspace'}: nothing to build an airport on")
    ground = shapely.union_all([p for _, p in aprons])
    if part is not None:
        ground = ground.intersection(part.buffer(200))
    x0, y0, x1, y1 = ground.buffer(MARGIN).bounds
    box = (x0, y0, x1, y1)
    lines = [{"id": str(r["osm_id"]), "kind": r["aeroway"], "ref": r.get("ref") or "", "width": r.get("width"), "surface": r.get("surface") or "", "pts": points(q)}
             for r, g in rows(gpkg, "osm_aeroways", box) for q in getattr(g, "geoms", [g])]
    marks = [{"id": str(r["osm_id"]), "kind": r["aeroway"], "ref": r.get("ref") or "", "xy": [round(g.centroid.x, 3), round(g.centroid.y, 3)]} for r, g in rows(gpkg, "osm_aeroway_points", box)]
    buildings = [{"ref": str(r["osm_id"]), "osm_ids": [str(r["osm_id"])], "building": r.get("building") or "yes", "name": r.get("name") or "", "height": r.get("height"), "levels": r.get("levels"),
                  "polys": [shape(p) for p in polygons(shapely.make_valid(g)) if p.area > 6]} for r, g in rows(gpkg, "osm_buildings", box)]
    ways, nodes, _ = read_streets(gpkg, box)
    widths = {str(r["osm_id"]): r.get("width") for r, _ in rows(gpkg, "osm_roads", box)}
    for w in ways:
        w["width"] = plain(widths.get(w["id"][1:])) if w["id"][0] == "r" else None
    areas = [{"tag": r.get("tag") or "", "name": r.get("name") or "", "polys": [shape(p) for p in polygons(shapely.make_valid(g))]} for r, g in rows(gpkg, "osm_land", box)]
    name = spec.get("lettering") or next((r.get("name") for r, _ in field if r.get("name")), "")
    q = {"contract": CONTRACT, "name": spec["name"], "crs": crs, "dem": os.path.relpath(ws / "norm" / "dem_orthometric.tif", out), "part": shape(part) if part is not None else None, "lettering": name, "code": next((r["ref"] for r, _ in field if r.get("ref")), "airport"),
         "aircraft": spec.get("aircraft", .5), "look": spec.get("look") or {}, "field": [shape(p) for _, p in field], "aprons": [{"id": str(r["osm_id"]), "ref": r.get("ref") or "", "surface": r.get("surface") or "", **shape(p)} for r, p in aprons],
         "lines": lines, "points": marks, "buildings": buildings, "ways": ways, "areas": areas, "nodes": nodes}
    if spec.get("block"):
        q["block"] = spec["block"]
    with open(out / "request.json", "w", encoding="utf-8") as f:
        json.dump(q, f, ensure_ascii=False)
    print(f"{spec['name']}: {len(aprons)} aprons, {len(lines)} taxiways and runways, {len(marks)} gates and other points, {len(buildings)} buildings around")
    return q


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--ws", required=True, type=pathlib.Path)
    p.add_argument("--airport", type=pathlib.Path, help="default: the whole airport in the workspace")
    p.add_argument("--generator", default=GENERATOR, type=pathlib.Path)
    p.add_argument("--python", default=sys.executable, help="Python that runs the generator (numpy, shapely, Pillow..., and bpy unless --blender is given)")
    p.add_argument("--blender")
    p.add_argument("--jobs", help="blocks built at the same time (default: what the processors and the memory allow)")
    p.add_argument("--update", action="store_true", help="first take the newest version of the generator (the submodule)")
    p.add_argument("--request-only", action="store_true")
    a = p.parse_args(argv)
    ws = a.ws.resolve()
    if a.airport:
        with open(a.airport, encoding="utf-8") as f:
            spec = json.load(f)
    else:
        spec = {"name": re.sub(r"\W+", "_", ws.name) + "_airport"}
    if a.update and a.generator == GENERATOR:
        district.update(a.python)
    generator = a.generator.resolve()
    if not a.request_only and contract_of(generator, a.python) != str(CONTRACT):
        sys.exit(f"the generator in {generator} makes no airports that this tool understands (contract {contract_of(generator, a.python)}, here {CONTRACT}): update the submodule, or this repository")
    out = ws / "detail" / spec["name"]
    out.mkdir(parents=True, exist_ok=True)
    request = make_request(ws, spec, out)
    if a.request_only:
        return
    subprocess.run([a.python, str(generator / "scripts" / "airport.py"), str(out / "request.json"), str(out)] + (["--blender", a.blender] if a.blender else []) + (["--jobs", a.jobs] if a.jobs else []), check=True)
    with open(out / "district.json", encoding="utf-8") as f:
        package = json.load(f)
    if package.get("contract") != district.CONTRACT:
        sys.exit(f"district.json follows contract {package.get('contract')}, expected {district.CONTRACT}")
    package["replaces"] = package.pop("contains", [])                    # the buildings of the map that the airport brings itself
    with open(out / "district.json", "w", encoding="utf-8") as f:
        json.dump(package, f, ensure_ascii=False, indent=1)
    print(f"{len(package['replaces'])} buildings of the map replaced -> {out}")


if __name__ == "__main__":
    main()
