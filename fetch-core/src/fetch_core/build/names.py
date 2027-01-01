"""What places are called: the town, district and neighbourhood of a point, its street and house number, and the names of squares, parks and
buildings, as a client reads them: norm/names/index.json with one JSON file for every cell of a grid of longitude and latitude beside it.
`tools/pipeline.py` puts the folder into the tileset (contract/names.md).

Streets come from the map (osm_roads, osm_paths), with its spelling. The addresses are the official ones, which are written in capitals and
without articles (CALLE RIBERA CURTIDORES): each takes the spelling of the street of the map beside it that says the same."""
from __future__ import annotations

import json
import re
import shutil
import unicodedata

import numpy as np
import pyogrio
import shapely
from pyproj import Transformer

from .. import config

VERSION = 1
CELL = 0.01                    # degrees
REACH = 120.0                  # metres beyond its edge that a cell knows, so that one file answers for every point in it
SAME_STREET = 90.0             # metres between an address and the street of the map that it belongs to
LITTLE = {"de", "del", "la", "las", "los", "el", "y", "e", "i", "da", "do", "das", "dos", "d", "l", "les", "els", "en"}
KINDS = {"calle": "c", "cl": "c", "c": "c", "carrer": "c", "rua": "c", "avenida": "av", "avda": "av", "avinguda": "av", "avda.": "av", "paseo": "ps", "passeig": "ps", "pº": "ps",
         "plaza": "pl", "pza": "pl", "plaça": "pl", "praza": "pl", "glorieta": "gl", "ronda": "rd", "travesia": "tr", "carretera": "ct", "camino": "cm", "callejon": "cj", "cuesta": "cu"}
STREETS = re.compile(r"^(calle|avenida|paseo|carrer|avinguda|r[uú]a)\b", re.I)
SQUARES = re.compile(r"^(plaza|plazuela|glorieta|pla[çc]a|praza|plazoleta)\b", re.I)
PARKS = {"leisure=park": "park", "leisure=garden": "park", "leisure=nature_reserve": "park", "natural=water": "water", "landuse=reservoir": "water", "waterway=riverbank": "water",
         "landuse=cemetery": "cemetery", "leisure=stadium": "sports", "amenity=hospital": "hospital", "amenity=university": "school", "amenity=school": "school"}
ATTRIBUTION = "Addresses: official address registers through OpenAddresses, CC BY 4.0. Boundaries: OpenStreetMap contributors, geoBoundaries. Both by Overture Maps Foundation"


def key(street: str) -> str:
    """what two spellings of one street have in common"""
    s = unicodedata.normalize("NFKD", street.casefold())
    words = re.findall(r"[a-z0-9]+", "".join(c for c in s if not unicodedata.combining(c)))
    if words and words[0] in KINDS:
        words[0] = KINDS[words[0]]
    return " ".join(w for i, w in enumerate(words) if not i or w not in LITTLE)


def spelled(street: str) -> str:
    """a name in capitals as one writes it"""
    if street != street.upper():
        return street
    words = street.casefold().split()
    return " ".join(w if i and w in LITTLE else w[:1].upper() + w[1:] for i, w in enumerate(words))


def _table(db, layer, columns):
    if layer not in {r[0] for r in pyogrio.list_layers(db)}:
        return np.empty(0, object), {c: [] for c in columns}
    have = [c for c in columns if c in pyogrio.read_info(db, layer=layer)["fields"]]
    meta, _, wkb, data = pyogrio.raw.read(db, layer=layer, columns=have)
    d = {f: data[i] for i, f in enumerate(meta["fields"])}
    return shapely.from_wkb(wkb), {c: ["" if v is None or v != v else str(v) for v in d[c]] if c in d else [""] * len(wkb) for c in columns}


def _parquet(path) -> list[dict]:
    if not path.exists():
        return []
    import pyarrow.parquet as pq
    return pq.read_table(path).to_pylist()


def streets_of(db) -> dict[str, shapely.Geometry]:
    """name -> its lines, in the workspace's metres; not those in tunnels, which nobody stands on"""
    found: dict[str, list] = {}
    for layer in ("osm_roads", "osm_paths"):
        g, c = _table(db, layer, ("name", "tunnel"))
        for i, line in enumerate(g):
            if c["name"][i] and c["tunnel"][i] in ("", "no"):
                found.setdefault(c["name"][i], []).append(line)
    return {n: shapely.line_merge(shapely.multilinestrings([q for x in ls for q in shapely.get_parts(x)])) for n, ls in found.items()}


def match_addresses(points, rows: list[dict], streets: dict) -> list[str]:
    """the street of every address: the map's spelling where a street of the same name runs by"""
    by_key: dict[str, list[str]] = {}
    for n in streets:
        by_key.setdefault(key(n), []).append(n)
    out = []
    for p, r in zip(points, rows):
        near = [(streets[n].distance(p), n) for n in by_key.get(key(r["street"]), ())]
        out.append(min(near)[1] if near and min(near)[0] < SAME_STREET * 4 else spelled(r["street"]))
    return out


def areas_of(rows: list[dict], box) -> list[dict]:
    """the towns, districts and neighbourhoods: {kind, name, geometry (lon, lat, cut to the box)}"""
    found = []
    size = {}
    for r in rows:
        name = (r.get("names") or {}).get("primary")
        if not name or r.get("class") != "land":
            continue
        whole = shapely.make_valid(shapely.from_wkb(r["geometry"]))
        g = shapely.make_valid(shapely.intersection(whole, box))
        if g.area <= 0:
            continue
        kind = {"country": "country", "region": "region", "locality": "town", "localadmin": "town", "borough": "district", "macrohood": "district", "neighborhood": "district",
                "microhood": "neighbourhood"}.get(r["subtype"])
        if kind and not (kind == "neighbourhood" and (SQUARES.match(name) or STREETS.match(name))):
            found.append({"kind": kind, "name": name, "country": r.get("country") or "", "geometry": g, "whole": whole.area})
            size.setdefault(kind, []).append(whole.area)
    # what lies within a district is a part of it, whatever its rank is called
    districts = [f for f in found if f["kind"] == "district"]
    for f in districts:
        if any(d is not f and d["whole"] > f["whole"] * 1.5 and d["whole"] < min(size.get("town", [np.inf])) and d["geometry"].intersection(f["geometry"]).area > 0.8 * f["geometry"].area for d in districts):
            f["kind"] = "neighbourhood"
    # old shires are listed as neighbourhoods too: a part of a town is smaller than the town; and a border of another country is none of ours
    towns = max(size.get("town", [np.inf]))
    main = max((f for f in found if f["kind"] == "town"), key=lambda f: f["geometry"].area, default=None)
    return [f for f in found if not (f["kind"] in ("district", "neighbourhood") and f["whole"] >= towns) and not (f["kind"] == "country" and main and f["country"] != main["country"])]


def places_of(db) -> list[dict]:
    """squares, parks, waters and buildings with a name: {name, kind, geometry}"""
    out: dict[tuple, dict] = {}

    def add(name, kind, g):
        k = (key(name), kind)
        if k in out and out[k]["geometry"].distance(g) < 150:
            out[k]["geometry"] = shapely.union(out[k]["geometry"], g)
        else:
            out[k if k not in out else (*k, round(g.centroid.x), round(g.centroid.y))] = {"name": name, "kind": kind, "geometry": g}
    g, c = _table(db, "landmarks", ("name",))
    marks = set()
    for i, a in enumerate(g):
        add(c["name"][i], "landmark", a)
        marks.add(key(c["name"][i]))
    g, c = _table(db, "osm_buildings", ("name", "building"))
    for i, a in enumerate(g):
        if c["name"][i] and key(c["name"][i]) not in marks:
            add(c["name"][i], "church" if c["building"][i] in ("church", "cathedral", "chapel", "basilica", "monastery") else "building", a)
    g, c = _table(db, "osm_land", ("name", "tag"))
    for i, a in enumerate(g):
        if c["name"][i]:
            kind = "square" if SQUARES.match(c["name"][i]) else PARKS.get(c["tag"][i])
            if kind:
                add(c["name"][i], kind, a)
    g, c = _table(db, "osm_rural_areas", ("kind", "tags"))
    for i, a in enumerate(g):
        if c["kind"][i] == "square" and (n := json.loads(c["tags"][i] or "{}").get("name")):
            add(n, "square", a)
    return list(out.values())


def rounded(g, digits=6) -> list:
    return [[round(float(x), digits), round(float(y), digits)] for x, y in shapely.get_coordinates(g)]


def rings(g) -> list:
    return [[rounded(p.exterior), *(rounded(h) for h in p.interiors)] for p in shapely.get_parts(g) if p.geom_type == "Polygon" and len(p.exterior.coords) > 3]


def write(out, crs: str, bounds, streets: dict, addresses: list, areas: list, places: list, credit: list[str]) -> dict:
    """bounds: of the area in lon/lat; addresses: (point in metres, street, number, postcode)"""
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    there, back = Transformer.from_crs(4326, crs, always_xy=True), Transformer.from_crs(crs, 4326, always_xy=True)
    degrees = lambda g: shapely.transform(g, lambda a: np.column_stack(back.transform(a[:, 0], a[:, 1])))
    names = sorted(streets)
    lines = [shapely.simplify(streets[n], 0.4) for n in names]
    ltree = shapely.STRtree(lines)
    points = np.array([a[0] for a in addresses], dtype=object)
    atree = shapely.STRtree(points) if len(points) else None
    ptree = shapely.STRtree([p["geometry"] for p in places])
    w, s, e, n = bounds
    cells = []
    for ix in range(int(np.floor(w / CELL)), int(np.floor(e / CELL)) + 1):
        for iy in range(int(np.floor(s / CELL)), int(np.floor(n / CELL)) + 1):
            corner = shapely.box(ix * CELL, iy * CELL, (ix + 1) * CELL, (iy + 1) * CELL).segmentize(CELL / 4)
            box = shapely.transform(corner, lambda a: np.column_stack(there.transform(a[:, 0], a[:, 1]))).buffer(REACH)
            used: dict[str, int] = {}
            doc = {"streets": [], "addresses": [], "places": []}

            def street(name):
                if name not in used:
                    used[name] = len(doc["streets"])
                    doc["streets"].append({"name": name, "lines": []})
                return used[name]
            for k in sorted(ltree.query(box, predicate="intersects").tolist()):
                part = shapely.intersection(lines[k], box)
                doc["streets"][street(names[k])]["lines"] = [rounded(degrees(q)) for q in shapely.get_parts(part) if q.geom_type == "LineString"]
            for k in sorted(atree.query(box, predicate="contains").tolist()) if atree is not None else ():
                p, name, number, code = addresses[k]
                x, y = back.transform(p.x, p.y)
                doc["addresses"].append([round(x, 6), round(y, 6), street(name), number, code])
            for k in sorted(ptree.query(box, predicate="intersects").tolist()):
                g = places[k]["geometry"]
                x, y = back.transform(*shapely.get_coordinates(shapely.point_on_surface(g))[0])
                doc["places"].append({"name": places[k]["name"], "kind": places[k]["kind"], "at": [round(x, 6), round(y, 6)], "area_m2": round(g.area), "rings": rings(degrees(shapely.simplify(g, 1.0)))})
            if any(doc.values()):
                (out / f"{ix}_{iy}.json").write_text(json.dumps(doc, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
                cells.append([ix, iy])
    index = {"format": "place-names", "version": VERSION, "cell": CELL, "cells": cells, "attribution": credit,
             "areas": [{"kind": a["kind"], "name": a["name"], **({"country": a["country"]} if a["country"] else {}), "rings": rings(shapely.simplify(a["geometry"], 2e-5))} for a in areas]}
    (out / "index.json").write_text(json.dumps(index, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    return {"cells": len(cells), "streets": len(names), "addresses": len(addresses), "areas": len(areas), "places": len(places)}


def run(ws, log) -> dict:
    db = ws.db_path
    if not db.exists():
        log("  no database (run build osm first): skipped")
        return {"skipped": "no database"}
    aoi = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))["features"]
    bounds = shapely.geometry.shape(next((f for f in aoi if f["properties"].get("role") == "buffered"), aoi[0])["geometry"]).bounds
    streets = streets_of(db)
    rows = [r for r in _parquet(ws.p("raw", "names", "address.parquet")) if r.get("street") and r.get("number")]
    to = Transformer.from_crs(4326, ws.crs, always_xy=True)
    at = shapely.get_coordinates(shapely.from_wkb([r["geometry"] for r in rows])) if rows else np.empty((0, 2))
    points = shapely.points(np.column_stack(to.transform(at[:, 0], at[:, 1]))) if rows else []
    seen, addresses = set(), []
    for p, r, name in zip(points, rows, match_addresses(points, rows, streets)):
        number = str(r["number"]).strip().lstrip("0") or "0"
        k = (name, number, round(p.x / 3), round(p.y / 3))       # every flat has its own row
        if k not in seen:
            seen.add(k)
            addresses.append((p, name, number, r.get("postcode") or ""))
    areas = areas_of(_parquet(ws.p("raw", "names", "division_area.parquet")), shapely.box(*bounds).buffer(0.003))
    credit = [config.OVERTURE_ATTRIBUTION if config.OVERTURE_ATTRIBUTION in ws.manifest.get("attribution", []) else config.OSM_ATTRIBUTION, *([ATTRIBUTION] if rows or areas else [])]
    if (rows or areas) and ATTRIBUTION not in ws.manifest.setdefault("attribution", []):
        ws.manifest["attribution"].append(ATTRIBUTION)
    report = write(ws.norm("names"), ws.crs, bounds, streets, addresses, areas, places_of(db), credit)
    if not rows:
        log("  no addresses (fetch --only names): streets and places without house numbers")
    log("  " + ", ".join(f"{v} {k}" for k, v in report.items()))
    return {**report, "outputs": ["norm/names"]}
