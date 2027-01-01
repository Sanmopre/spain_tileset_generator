"""Detailed city districts: buildings, streets and street furniture made with Blender by the generator in
external/blender_procedural_generation, from the data of a workspace. Writes <ws>/detail/<name>/, which the tiler puts into
the tileset (tiler --detail ...; run_pipeline.ps1 -Buildings blender does all of it).

usage (the Python of the fetcher): python tools/district.py --ws ws/madrid --district regions/es/districts/madrid_latina.json
           [--generator external/blender_procedural_generation] [--python <python with bpy>] [--blender <blender executable>]
           [--zones regions/es/zones/zones.geojson] [--jobs 2] [--request-only]
       python tools/district.py --take recorded|newest     (the version of the generator)

Without --district the districts are the zones drawn in --zones: every zone with a style gets the detailed buildings, unless it says
"buildings": "simple"; zones close to each other are one district. An area without such a zone gets them everywhere when it is
small (WHOLE_KM2), or around its densest spot.

A district file: name; center [E, N] in the CRS of the workspace, or [lon, lat]; radius in metres (the buildings whose centre is
this near get the detail, and the ones around their streets), as large as you have time for, or instead of both an area, a GeoJSON polygon; middle: so many metres around that
are built the same way without the closest level of detail (default 150, 0 for none); style (a style name of the generator, or a file, relative to the
district file; without it the styles drawn in --zones apply, regions/<country>/zones/zones.geojson); years [[from, to, weight], ...] for buildings without a year (optional);
states: false leaves out the damaged and collapsed versions of the buildings (optional).

A stop does no harm: the same call again goes on with the blocks that are missing.

This file knows the workspace, and nothing of the inside of the generator: the two talk through request.json and
district.json, described in the generator's scripts/district.py, with one number (contract/generator.json) that both must know. So a newer
generator can be used as it comes, until that number changes.
"""
import argparse, json, math, os, pathlib, re, subprocess, sys, unicodedata

import numpy as np
import pyogrio, pyproj, shapely, shapely.geometry

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import submodule

MIDDLE_RADIUS = 110              # metres, of the district in the middle of a large area without zones: one to two hours of Blender on four cores
WHOLE_KM2 = 0.5                  # an area without zones is detailed everywhere up to this size: about two hours
TOGETHER = 300                   # metres between two zones that are still one district: its blocks reach over the edge of a zone
ROOT = pathlib.Path(__file__).resolve().parent.parent
CONTRACT = json.loads((ROOT / "contract" / "generator.json").read_text(encoding="utf-8"))["district"]
GENERATOR = ROOT / "external" / "blender_procedural_generation"
FLOOR = 3.1                      # metres per floor, for buildings that only have a height
FLOORS = {"house": 2, "detached": 2, "garage": 1, "shed": 1, "kiosk": 1, "service": 1, "church": 4, "cathedral": 6}
CIVIC = {"church", "cathedral", "religious", "monastery", "public", "civic", "government", "school", "college", "university", "library", "museum"}
SHOPS = {"retail", "commercial", "office", "hotel"}
# what a building is, from its type on the map or from its name (the generator has models for these kinds: scripts/landmarks.py)
KINDS = {"church": "church", "cathedral": "church", "chapel": "church", "religious": "church", "monastery": "monastery", "convent": "monastery", "townhall": "townhall",
         "government": "government", "public": "public", "civic": "public", "school": "school", "college": "university", "university": "university",
         "library": "library", "museum": "museum", "train_station": "station", "hospital": "hospital"}
NAMED = [(r"(real |antigu[oa] |santa )*(iglesia|parroquia|bas[ií]lica|catedral|ermita|colegiata|capilla|oratorio|santuario|igreja|s[ée] de)\b", "church"),
         (r"(convento|monasterio|mosteiro)\b", "monastery"), (r"(mercado|mercat|merkatua)\b", "market"), (r"(ayuntamiento|casa consistorial|casa de la villa|ajuntament|c[âa]mara municipal)\b", "townhall"),
         (r"(gran )?(teatro|teatre|cine|auditorio)\b", "theatre"), (r"museo?\b|museu\b", "museum"), (r"(palacio|palau|pal[áa]cio)\b", "palace"), (r"estaci[óo]n de\b", "station"), (r"biblioteca\b", "library")]
NO_BUILDING = {"roof", "ruins", "construction", "carport"}
COVERED = 0.6            # share of a building that a landmark's model has to cover to stand in for it
POINTS = {"amenity", "highway", "barrier", "natural", "emergency", "man_made"}


def kind_of(row):
    """church, market, townhall... or None. The name decides before the type; a shop or a hotel in an old palace stays one"""
    name, kind = (row.get("name") or "").strip().lower(), row.get("building") or "yes"
    if kind in SHOPS - {"retail", "commercial"} or kind in ("house", "roof", "service", "kiosk"):
        return None
    for pattern, k in NAMED:
        if re.match(pattern, name) and not (k == "church" and kind in ("school", "college", "university")):
            return k
    return KINDS.get(kind)


def looks_of(row):
    """what the map knows about one part, in the words of the request"""
    out = {k: round(float(row[k]), 2) for k in ("height", "roof_height") if row.get(k)}
    if row.get("height_source") == "lidar" and row.get("roof_z"):       # measured: from the street in front of it, where the generator starts
        out["height"] = round(float(row["roof_z"]) - float(row["street_z"]), 2)
    if row.get("roof_kind"):                                            # seen in the aerial photo (build step roofs)
        rise = float(row.get("roof_rise") or 0)
        top = float(row["roof_eave"]) + rise                            # above the mean ground, like "height"
        if row.get("roof_z") and row.get("street_z") and row.get("height"):
            top += float(row["roof_z"]) - float(row["street_z"]) - float(row["height"])
        out.update(height=round(top, 2), roof_cover=row["roof_kind"], roof_rgb=row["roof_rgb"])
        out["roof_height"] = round(rise, 2)
        shape = str(row.get("roof_shape") or "").lower()
        row = {**row, "roof_shape": "flat" if not rise else shape if shape not in ("", "flat") else "any", "roof_colour": None, "roof_material": None}
    out.update({k: str(row[k]).lower() for k in ("roof_shape", "roof_colour", "roof_material", "colour", "material") if row.get(k)})
    return out


def rows(gpkg, layer, box):
    """(attributes, geometry) of everything of a layer in the box; nothing if the workspace has no such layer"""
    if layer not in pyogrio.list_layers(gpkg)[:, 0]:
        return
    meta, _, wkb, data = pyogrio.raw.read(gpkg, layer=layer, bbox=box)
    for i, g in enumerate(shapely.from_wkb(wkb)):
        if g is not None and not g.is_empty:
            yield {k: None if v[i] is None or v[i] != v[i] else plain(v[i]) for k, v in zip(meta["fields"], data)}, g


def polygons(g):
    return [g] if g.geom_type == "Polygon" else [p for q in getattr(g, "geoms", []) for p in polygons(q)]


def points(ring):
    return [[round(x, 3), round(y, 3)] for x, y in shapely.get_coordinates(ring).tolist()]


def database_of(ws):
    """the workspace's database: the first by name (a folder lists its files in no order, so next() of a glob could change)"""
    found = sorted((pathlib.Path(ws) / "db").glob("*.gpkg"))
    if not found:
        raise SystemExit(f"{ws}: no database (db/*.gpkg): fetch the workspace first")
    return found[0]


def plain(v):
    return v.item() if hasattr(v, "item") else v


def tags_of(row, *names):
    t = json.loads(row.get("tags") or "{}")
    t.update({k: str(row[k]) for k in names if row.get(k) not in (None, "")})
    return t


def floors_of(row):
    if row.get("levels"):
        return max(1, round(float(row["levels"])))
    if row.get("height"):
        return max(1, round(float(row["height"]) / FLOOR))
    return FLOORS.get(row.get("building"), 4)


def building_ref(row):
    """what a building is known by, in the tiles and to a host of Iris (damaged buildings): its cadastral reference where it has
    one, for that stays the same when the map is edited; an OSM id changes when a mapper redraws the outline, and what a host
    said about the building would be lost with the next build. tools/atlas/atlas.py (buildings_in) says the same"""
    return str(row.get("cadastre_ref") or row.get("osm_id"))


def read_buildings(gpkg, box, landmarks=()):
    """buildings without overlaps: where the parts of the map lie on each other, the ground belongs to the tallest. "ref" is
    building_ref() of the first (tallest) part: the generator picks the looks by it, the previews in atlas use the same, and Iris
    knows the building by it. What stands for the most part on the ground of a landmark's model is left out"""
    models = shapely.union_all(list(landmarks)) if len(landmarks) else None
    decks = shapely.union_all([g for r, g in rows(gpkg, "helipads", box) if r["place"] == "roof"])       # the layer helipads puts them on the roofs
    found = []
    for r, g in rows(gpkg, "osm_buildings", box):
        if (r.get("building") or "yes") in NO_BUILDING:
            continue
        if models is not None and g.intersects(models) and shapely.make_valid(g).intersection(models).area > COVERED * g.area:
            continue
        found.append((floors_of(r), str(r.get("cadastre_ref") or r.get("part_of") or r["osm_id"]), r, shapely.make_valid(g)))
    found.sort(key=lambda f: (-f[0], f[1], str(f[2]["osm_id"])))
    done, groups = [], {}
    for floors, ref, r, g in found:
        for k in done:
            if g.intersects(k):
                g = g.difference(k)
        polys = []
        for p in polygons(g):
            p = p.buffer(-0.15).buffer(0.15, join_style="mitre") if p.area < 40 else p       # (slivers between two outlines)
            polys += [q for q in polygons(p) if q.area > 6]
        if not polys:
            continue
        done.append(g)
        b = groups.setdefault(ref, {"ref": building_ref(r), "use": "1_residential", "year": r.get("cadastre_year"), "dwellings": r.get("cadastre_dwellings"), "units": r.get("cadastre_units"), "parts": [], "osm_ids": []})
        kind = r.get("building") or "yes"
        if kind_of(r):
            b["kind"] = kind_of(r)
        if r.get("name"):
            b["name"] = r["name"]
        if kind in CIVIC:
            b["use"] = "4_3_publicServices"
        elif kind in SHOPS and "public" not in b["use"]:
            b["use"] = "4_2_retail"
        b["osm_ids"].append(str(r.get("osm_id") or r.get("cadastre_ref")))
        looks = looks_of(r)
        if g.intersection(decks).area > 4:          # no roof slopes up through a deck
            looks = {**{k: v for k, v in looks.items() if k != "roof_height"}, "roof_shape": "flat"}
        b["parts"].append({"floors_above": min(floors, 7) if kind in CIVIC and not r.get("levels") else floors, **looks,
                           "polys": [{"exterior": points(p.exterior), "holes": [points(h) for h in p.interiors]} for p in polys]})
    return list(groups.values())


def read_landmarks(gpkg, box):
    """the ground of what the tileset puts inside a district itself: the models of landmarks that stand in for a building, chimneys and
    water towers (the layer masts), and the slabs where helicopters land (the layer helipads)"""
    models = [shapely.make_valid(g) for r, g in rows(gpkg, "landmarks", box) if "buildings" in (r.get("drop") or "").split(",")]
    wide = lambda r: (r.get("diameter") or max(4.0, 0.12 * (r.get("height") or 40))) / 2 + 0.6
    models += [shapely.make_valid(g) for r, g in rows(gpkg, "helipads", box) if r["place"] != "roof"]
    return models + [g.buffer(wide(r), quad_segs=4) for r, g in rows(gpkg, "osm_masts", box) if r.get("kind") in ("chimney", "water_tower")]


def read_streets(gpkg, box):
    ways, nodes, names = [], [], []
    ids = {}

    def way(kind, r, pts, tags):
        # streets meet where they share a point: the generator goes by the number of the point
        ways.append({"id": f"{kind}{r['osm_id']}", "pts": pts, "nodes": [ids.setdefault((round(x, 1), round(y, 1)), len(ids) + 1) for x, y in pts], "tags": tags})

    for layer in ("osm_roads", "osm_paths"):
        for r, g in rows(gpkg, layer, box):
            t = tags_of(r, "highway", "name", "lanes", "surface", "bridge", "tunnel", "layer")
            if r.get("oneway") in (1, True, "1", "yes", "-1", -1):
                t["oneway"] = "yes"
            for line in getattr(g, "geoms", [g]):
                way(layer[4], r, points(line), t)
            if t.get("name") and layer == "osm_roads":
                names.append(t["name"])
    for r, g in rows(gpkg, "osm_land", box):
        t = tags_of(r, "name")
        k, _, v = (r.get("tag") or "").partition("=")
        if k and v:
            t[k] = v
        if t.get("highway") == "pedestrian":
            t["area"] = "yes"
        elif "highway" in t:
            continue
        for p in polygons(g):
            way("a", r, points(p.exterior), t)
    clear = shapely.union_all([g for _, g in rows(gpkg, "helipad_areas", box)])       # nothing stands where helicopters land, nor close by
    shapely.prepare(clear)
    for r, g in rows(gpkg, "osm_street_furniture", box):
        if r.get("listed") == "twice" or clear.intersects(g.centroid):        # (the city has listed it too)
            continue
        t = tags_of(r)
        k, _, v = (r.get("kind") or "").partition("=")
        t.setdefault(k, v)
        if POINTS & set(t):
            c = g.centroid
            nodes.append({"id": f"n{r['osm_id']}", "xy": [round(c.x, 3), round(c.y, 3)], "tags": t})
    for r, g in rows(gpkg, "osm_trees", box):
        c = g.centroid
        if clear.intersects(c):
            continue
        t = {"natural": "tree", **{k: str(r[k]) for k in ("species", "leaf_type") if r.get(k)}}
        if r.get("crown_diameter"):             # measured (build step lidar): the crown stands here, this high and this wide
            t.update(height=str(round(float(r["height"]), 1)), diameter_crown=str(round(float(r["crown_diameter"]), 1)))
        nodes.append({"id": f"t{r['osm_id']}", "xy": [round(c.x, 3), round(c.y, 3)], "tags": t})
    return ways, nodes, sorted(set(names))


def read_network(gpkg, box):
    """the curated streets (build step roadnet), so that the district has the same lanes as the tiles around it and as the traffic
    simulation; None for a workspace without them"""
    if "road_segments" not in pyogrio.list_layers(gpkg)[:, 0]:
        return None
    yes = lambda v: bool(v) and v == v
    rings = lambda p: [points(r) for r in (p.exterior, *p.interiors)]
    below = {r["road"] for r, _ in rows(gpkg, "road_segments", box) if yes(r["tunnel"])}
    have = set(pyogrio.list_layers(gpkg)[:, 0])
    ramps = shapely.union_all([g for r, g in rows(gpkg, "tunnel_areas", box) if r["kind"] == "open"]) if "tunnel_areas" in have else shapely.Point()
    parks = lambda r, g: [r["park_left"], r["park_right"]] if g.intersection(ramps).length < 3 else [0.0, 0.0]      # nobody parks on the ramp of a tunnel
    return {"streets": [{"id": r["road"], "pts": points(g), "highway": r["highway"], "oneway": yes(r["oneway"]), "lanes": int(r["lanes"]), "lane_width": round(r["lane_width"], 2),
                         "width": round(r["width"], 2), "park": parks(r, g), "bridge": yes(r["bridge"]), "tunnel": yes(r["tunnel"])}
                        for r, g in rows(gpkg, "road_segments", box)],
            "junctions": [{"id": r["junction"], "kind": r["kind"], "highway": r["highway"], "xy": [round(r["x"], 3), round(r["y"], 3)], "rings": rings(p), "bridge": yes(r["bridge"])}
                          for r, g in rows(gpkg, "road_junctions", box) if not yes(r["tunnel"]) for p in polygons(g)],
            "marks": [{"kind": r["kind"], "pts": points(g), "width": round(r["width"], 2), "dash": round(r["dash"], 2)} for r, g in rows(gpkg, "road_marks", box) if r["kind"] != "arrow" and r["road"] not in below],
            "islands": [{"id": r["roundabout"], "kind": r["kind"], "rings": rings(g)} for r, g in rows(gpkg, "road_islands", box)]}


SHORT = {"Calle": "C/", "Plaza": "PL.", "Avenida": "AV.", "Paseo": "P.º", "Costanilla": "COST.", "Travesía": "TRAV.", "Carrera": "CRA."}


def sign(name):
    """Calle de la Cava Baja -> C/ CAVA BAJA, for the plates on the corners"""
    first, _, rest = name.partition(" ")
    for a in ("de la ", "de los ", "de las ", "del ", "de "):
        if rest.startswith(a):
            rest = rest[len(a):]; break
    return f"{SHORT.get(first, first.upper())} {rest.upper()}".strip()


def read_style(style, folder, names, out):
    """a style file may leave the street names open: the plates then show the names of the place"""
    if not style or not style.endswith(".json"):
        return style
    with open(folder / style, encoding="utf-8") as f:
        s = json.load(f)
    b = s.setdefault("buildings", {})
    if "streets" not in b and names:
        b["streets"] = [n for n in map(sign, names) if len(n) <= 18][:24] or [sign(names[0])]
    with open(out / "style.json", "w", encoding="utf-8") as f:
        json.dump(s, f, ensure_ascii=False, indent=1)
    return "style.json"


def style_zones(zones):
    """the zone file, if it says what types of area there are (many only have building profiles)"""
    if not zones:
        return None
    with open(zones, encoding="utf-8") as f:
        m = json.load(f)
    if (m.get("style_defaults") or {}).get("style") or any((x.get("properties") or {}).get("style") for x in m.get("features", [])):
        return str(pathlib.Path(zones).resolve())


def crs_of(ws):
    with open(ws / "manifest.json", encoding="utf-8") as f:
        return json.load(f)["workspace"]["crs"]


def make_request(ws, spec, folder, out, zones=None):
    crs = crs_of(ws)
    to = pyproj.Transformer.from_crs(4326, crs, always_xy=True).transform
    area = None
    if spec.get("area"):
        area = shapely.make_valid(shapely.transform(shapely.geometry.shape(spec["area"]), to, interleaved=False))
        x, y = (round(v) for v in area.envelope.centroid.coords[0])
        radius = math.ceil(max(math.dist(p, (x, y)) for p in shapely.get_coordinates(area).tolist()))
    else:
        x, y = spec["center"]
        if abs(x) <= 180 and abs(y) <= 90:
            x, y = to(x, y)
        x, y, radius = round(x), round(y), spec["radius"]
    gpkg = database_of(ws)
    middle = spec.get("middle", 150)
    reach = 150 + (middle + spec.get("block", 100) if middle else 0)
    box = shapely.buffer(area if area is not None else shapely.Point(x, y).buffer(radius), reach).bounds
    ways, nodes, names = read_streets(gpkg, box)
    landmarks = read_landmarks(gpkg, box)
    buildings = read_buildings(gpkg, box, landmarks)
    if not buildings:
        sys.exit(f"no buildings within {radius + reach} m of {x}, {y} in {ws}")
    near = [n for n in names if any(w["tags"].get("name") == n and any(math.dist(p, (x, y)) < radius + 30 for p in w["pts"]) for w in ways)]
    r = {"contract": CONTRACT, "name": spec["name"], "crs": crs, "center": [x, y], "radius": radius, "ring": spec.get("ring", 25),
         "middle": middle, "block": spec.get("block", 100), "states": spec.get("states", True),
         "dem": os.path.relpath(ws / "norm" / "dem_orthometric.tif", out), "style": read_style(spec.get("style") or spec.get("around"), folder, near, out),
         "zones": None if spec.get("style") else style_zones(zones), "buildings": buildings, "ways": ways, "nodes": nodes}
    if area is not None:
        r["area"] = [{"exterior": points(p.exterior), "holes": [points(h) for h in p.interiors]} for p in polygons(area)]
    if landmarks:       # (a generator from before 2027 leaves it aside, and may plant a tree there)
        r["landmarks"] = [{"exterior": points(p.exterior), "holes": [points(h) for h in p.interiors]} for g in landmarks for p in polygons(g)]
    if any("diameter_crown" in n["tags"] for n in nodes):
        r["trees"] = "surveyed"       # none is made up in streets, squares and yards
    network = read_network(gpkg, box)
    if network:
        r["roads"] = network          # (a generator from before 2026-12-30 leaves it aside and draws the ways)
    if spec.get("years"):
        r["years"] = spec["years"]
    with open(out / "request.json", "w", encoding="utf-8") as f:
        json.dump(r, f, ensure_ascii=False)
    print(f"{spec['name']}: {len(buildings)} buildings, {len(ways)} ways, {len(nodes)} points around {x}, {y}")
    return r


def area_of(ws):
    """the area of a workspace as it was asked for, without the margin around it, in lon/lat"""
    with open(ws / "aoi.geojson", encoding="utf-8") as f:
        doc = json.load(f)
    shapes = {(x.get("properties") or {}).get("role"): shapely.geometry.shape(x["geometry"]) for x in doc.get("features", [])}
    return shapes.get("original") or next(iter(shapes.values()))


def slug(text):
    """a name that every program takes: letters without accents, digits and _"""
    plain_ = unicodedata.normalize("NFKD", str(text)).encode("ascii", "ignore").decode()
    return re.sub(r"\W+", "_", plain_).strip("_").lower()[:40].strip("_")


# (the streets reach over the edge of the zones: "around" is the style out there, the one of the largest zone, unless the map has a default)
def zones_of(area, crs, zones):
    """the zones in an area (lon/lat) -> ([(zone, its style, its detailed ground in metres)], whether the ground outside the zones may be detailed). The last zone drawn lies on top,
    as for the styles: a simple one takes its ground out of the detailed ones below it"""
    if not zones:
        return [], True
    with open(zones, encoding="utf-8") as f:
        doc = json.load(f)
    to = pyproj.Transformer.from_crs(4326, crs, always_xy=True).transform
    metres = lambda g: shapely.make_valid(shapely.transform(g, to, interleaved=False))
    aoi, out = metres(area), []
    for i, z in enumerate(doc.get("features", [])):
        p = z.get("properties") or {}
        kind = p.get("buildings") or ("detailed" if p.get("style") else None)     # (a zone with only a profile says how simple buildings look)
        if not kind or not z.get("geometry"):
            continue
        g = metres(shapely.geometry.shape(z["geometry"]))
        out = [(q, h.difference(g)) for q, h in out]
        if kind == "detailed":
            out.append(((p.get("name") or f"zone {i + 1}", p.get("style")), g.intersection(aoi)))
    return [(*q, g) for q, g in out if g.area > 100], (doc.get("style_defaults") or {}).get("buildings") != "simple"


def districts_of(ws, zones=None):
    """the districts of a workspace for which none is named: the zones drawn as detailed, else the whole area or its densest spot"""
    gpkg, crs = database_of(ws), crs_of(ws)
    drawn, outside = zones_of(area_of(ws), crs, zones)
    back = pyproj.Transformer.from_crs(crs, 4326, always_xy=True).transform
    lonlat = lambda g: shapely.geometry.mapping(shapely.transform(g, back, interleaved=False))

    def centres(g):
        """the middles of the buildings in it, and their ground"""
        found = [b for r, b in rows(gpkg, "osm_buildings", g.bounds) if (r.get("building") or "yes") not in NO_BUILDING]
        c = shapely.centroid(found) if found else np.array([], dtype=object)
        inside = shapely.intersects(g, c) if found else np.array([], dtype=bool)
        return shapely.get_coordinates(c[inside]) if found else np.empty((0, 2)), shapely.area(found)[inside] if found else np.empty(0)

    if drawn:
        whole = shapely.union_all([g.buffer(TOGETHER / 2) for *_, g in drawn])
        out = []
        for part in polygons(whole):
            mine = [(n, s, g.intersection(part)) for n, s, g in drawn if part.intersects(g)]
            g = shapely.union_all([g for *_, g in mine])
            if not len(centres(g)[0]):
                print(f"{', '.join(n for n, *_ in mine)}: no buildings there, left out")
                continue
            name = base = slug(mine[0][0]) or "zone"
            while name in {d["name"] for d in out}:
                name = f"{base}_{sum(d['name'].startswith(base) for d in out) + 1}"
            out.append({"name": name, "area": lonlat(g), "middle": 0, "around": max(mine, key=lambda m: m[2].area if m[1] else 0)[1]})
        return out
    if not outside:
        return []
    aoi = shapely.make_valid(shapely.transform(area_of(ws), pyproj.Transformer.from_crs(4326, crs, always_xy=True).transform, interleaved=False))
    at, size = centres(aoi)
    if not len(at):
        return []
    name = re.sub(r"\W+", "_", ws.name)
    if aoi.area <= WHOLE_KM2 * 1e6:
        return [{"name": name, "area": lonlat(aoi), "middle": 0}]
    # the spot with the most built ground around it, so far from the edge that the whole district lies in the area, if there is one
    well = aoi.buffer(-MIDDLE_RADIUS)
    spots = at[shapely.contains_xy(well, at)] if not well.is_empty else at[:0]
    spots = (spots if len(spots) else at)[:: max(1, len(at) // 2000)]
    built = [size[((at - s) ** 2).sum(axis=1) < MIDDLE_RADIUS ** 2].sum() for s in spots]
    x, y = spots[int(np.argmax(built))]
    return [{"name": name, "center": [round(x), round(y)], "radius": MIDDLE_RADIUS}]


def replaced(request, package):
    """osm_ids of the buildings of the workspace that the district contains, whole: the tiler leaves these out"""
    ids = {b["ref"]: b["osm_ids"] for b in request["buildings"]}
    return sorted({i for b in package["buildings"] for i in ids.get(b["ref"], [])})


def contract_of(generator, python):
    script = generator / "scripts" / "district.py"
    if not script.exists():
        return None
    r = subprocess.run([python, str(script), "--contract"], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def git(*a, cwd=None):
    return subprocess.run(["git", "-C", str(cwd or ROOT), *a], capture_output=True, text=True)


def take(which, python):
    """the generator at the version recorded in this repository, or at the newest one if that speaks our contract"""
    good, said = submodule.take(GENERATOR, which, lambda: contract_of(GENERATOR, python) == str(CONTRACT))
    if not good:
        sys.exit(f"generator: {said}")
    print(f"generator: {said}")


def check(generator, python):
    script = generator / "scripts" / "district.py"
    if not script.exists():
        sys.exit(f"no generator in {generator}: git submodule update --init external/blender_procedural_generation")
    said = contract_of(generator, python)
    if said != str(CONTRACT):
        sys.exit(f"the generator speaks contract {said}, tools/district.py {CONTRACT}: adapt tools/district.py, or go back to the submodule commit of this repository")
    return script


def made(a, name):
    if a.made:
        with open(a.made, "a", encoding="utf-8") as f:
            f.write(name + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--ws", type=pathlib.Path)
    p.add_argument("--district", type=pathlib.Path, help="default: the zones of --zones that are detailed, or the area itself (see above)")
    p.add_argument("--generator", default=GENERATOR, type=pathlib.Path)
    p.add_argument("--python", default=sys.executable, help="Python that runs the generator (numpy, shapely, Pillow..., and bpy unless --blender is given)")
    p.add_argument("--blender")
    p.add_argument("--zones")
    p.add_argument("--jobs", help="blocks built at the same time (default: what the processors and the memory allow)")
    p.add_argument("--take", choices=["recorded", "newest"], help="only set the generator (the submodule) to this version and stop")
    p.add_argument("--made", type=pathlib.Path, help="a file that the name of the district is added to when it is complete")
    p.add_argument("--request-only", action="store_true")
    a = p.parse_args()
    if a.take:
        return take(a.take, a.python)
    if not a.ws:
        p.error("--ws is needed")
    ws = a.ws.resolve()
    if a.district:
        with open(a.district, encoding="utf-8") as f:
            specs = [json.load(f)]
    else:
        specs = districts_of(ws, a.zones)
        print(f"detailed districts: {', '.join(d['name'] for d in specs) or 'none, every building is a simple one'}")
    for spec in specs:
        build(a, ws, spec)


def build(a, ws, spec):
    """one district, from the workspace to its package"""
    if spec.get("kind") == "airport":       # a whole airport has its own way in, with the same arguments
        import airport
        airport.main(["--ws", str(a.ws), "--airport", str(a.district), "--generator", str(a.generator), "--python", a.python]
                            + (["--blender", a.blender] if a.blender else []) + (["--jobs", a.jobs] if a.jobs else [])
                            + (["--request-only"] if a.request_only else []))
        return made(a, spec["name"])
    script = None if a.request_only else check(a.generator.resolve(), a.python)
    out = ws / "detail" / spec["name"]
    out.mkdir(parents=True, exist_ok=True)
    request = make_request(ws, spec, (a.district or ROOT / "x").resolve().parent, out, a.zones)
    if a.request_only:
        return
    subprocess.run([a.python, str(script), str(out / "request.json"), str(out)] + (["--blender", a.blender] if a.blender else []) + (["--jobs", a.jobs] if a.jobs else []), check=True)
    with open(out / "district.json", encoding="utf-8") as f:
        package = json.load(f)
    if package.get("contract") != CONTRACT:
        sys.exit(f"district.json follows contract {package.get('contract')}, expected {CONTRACT}")
    package["replaces"] = replaced(request, package)
    with open(out / "district.json", "w", encoding="utf-8") as f:
        json.dump(package, f, ensure_ascii=False, indent=1)
    made(a, spec["name"])
    print(f"{len(package['replaces'])} buildings of the map replaced -> {out}")


if __name__ == "__main__":
    main()
