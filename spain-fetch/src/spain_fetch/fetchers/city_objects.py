"""What stands in the streets of a city, as the city itself has listed it: every lamp with its kind of light, every traffic sign, traffic
light, bench, litter bin, cycle rack, drinking fountain and picnic table. Madrid publishes them (datos.madrid.es, CC BY 4.0).
Written as raw/city_objects/<city>.geojson (longitude, latitude; kind and tags in the words of OpenStreetMap), which the build step osm
of the core reads."""
from __future__ import annotations

import csv
import io
import json
import re
from collections import defaultdict

from pyproj import Transformer

from fetch_core.fetchers.common import aoi_bbox

from .. import config
from .city_trees import number

# dataset -> (how a row becomes an object, columns it needs)
LISTS = {
    "300573-0-unidades-luminosas-farolas": "lamps",
    "300273-0-senales-verticales": "signs",
    "207240-0-trafico-cabezas-semaforos": "signals",
    "300095-0-mobiliario-bancos": "amenity=bench",
    "300096-0-mobiliario-papeleras": "amenity=waste_basket",
    "300217-0-mobiliario-mesas": "leisure=picnic_table",
    "300051-0-fuentes": "amenity=drinking_water",
    "205099-0-aparca-bicis": "amenity=bicycle_parking",
}
ON_ONE_POST = 0.6          # m between signs that hang on the same post

# code of the sign in the city's table (without "Old" and the like) -> plate of assets/models (tools/models/signs.py)
PLATES = [(re.compile(p + "$"), n) for p, n in (
    (r"R-101.*", "no_entry"), (r"S-13.*|PPLUZ|CB_S-13.*", "crossing"), (r"R-1", "give_way"), (r"R-2", "stop"), (r"R-308.*", "no_parking"), (r"R-307.*", "no_stopping"),
    (r"Caj|CYD360CAJ|CajP|DC_CJ.*", "hours"), (r"S-17_MinusI.*", "parking_disabled_left"), (r"S-17_MinusD.*", "parking_disabled_right"),
    (r"S-17_MinusL.*", "parking_disabled_both"), (r"S-17_Minus.*", "parking_disabled"), (r"S-17_Bici.*", "parking_bikes"), (r"S-17.*", "parking"), (r"S-18.*", "taxi"),
    (r"S-11.*", "one_way"), (r"S-15.*", "dead_end"), (r"S-28.*|S-47.*", "residential"), (r"S-29.*", "residential_end"), (r"S-46.*", "crossing_bikes"),
    (r"S-41.*", "cycle_foot_way"), (r"P-15.*", "bump"), (r"P-21.*|CEscol.*", "children"), (r"(CB_)?P-20.*", "pedestrians"), (r"(CB_)?P-22.*|ATCICLO.*", "bikes"),
    (r"P-25.*", "two_way"), (r"P-4", "roundabout_ahead"), (r"P-3", "signals_ahead"), (r"P-.*", "danger"), (r"R-401a", "keep_right"), (r"R-401b", "keep_left"),
    (r"R-401c", "keep_either"), (r"R-400a", "go_right"), (r"R-400b", "go_left"), (r"R-400c", "ahead"), (r"R-400d", "turn_right"), (r"R-400e", "turn_left"),
    (r"R-402.*", "roundabout"), (r"R-403a", "ahead_right"), (r"R-403b", "ahead_left"), (r"R-403c", "left_right"), (r"R-407a.*|Carril Bici.*", "cycle_way"),
    (r"R-41[0-9].*", "footway"), (r"R-302.*", "no_right"), (r"R-303.*", "no_left"), (r"R-304.*", "no_u_turn"), (r"R-305.*", "no_overtaking"), (r"R-100.*|R-102.*", "closed"),
    (r"R-106.*|R-107.*", "no_lorries"), (r"R-114.*", "no_bikes"), (r"R-116.*", "no_pedestrians"), (r"CYD360.*", "loading"), (r"Motos_.*", "motorbikes"),
    (r"VMP.*|MotosVMP.*", "scooters"), (r"BTM.*|CICLOBTM.*", "bus_lane"), (r"ER_.*", "parking_zone"), (r"M120.*", "keep_clear"),
    (r"CLimpia.*|MU-39.*|PLimpio.*", "notice"), (r"B2b.*|B2d.*", "bend_right"), (r"B2a.*|B2c.*", "bend_left"))]


def plate(code: str) -> str:
    """"R-301_30" -> "limit_30"; "" for a sign that has no picture here (street names, ways to other towns)"""
    code = re.sub(r"Old$", "", (code or "").strip())
    if m := re.match(r"R-301_(\d+)", code):
        return f"limit_{m[1]}" if int(m[1]) in (10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 120) else ""
    return next((n for p, n in PLATES if p.match(code)), "")


def _clusters(points: list, reach: float) -> list[list[int]]:
    """numbers of the points that lie together, in the order of the list"""
    cells, out = defaultdict(list), []
    for i, (x, y) in enumerate(points):
        cx, cy = int(x // reach), int(y // reach)
        near = next((c for u in (-1, 0, 1) for v in (-1, 0, 1) for c in cells[cx + u, cy + v]
                     if (points[out[c][0]][0] - x) ** 2 + (points[out[c][0]][1] - y) ** 2 <= reach ** 2), None)
        if near is None:
            cells[cx, cy].append(len(out))
            out.append([i])
        else:
            out[near].append(i)
    return out


def lamps(rows):
    for n, r in enumerate(rows):
        light, kind = r["TIPOL"], r["tipo_bloqu"]
        tags = {"lamp_type": "led" if light == "LED" else "high_pressure_sodium"}
        if kind.startswith(("FV", "FF")):                     # the Villa and Fernandino lanterns of the old town and of parks
            tags["lamp_mount"] = "lantern"
        yield number(r["X_UTM"]), number(r["Y_UTM"]), "highway=street_lamp", tags, n


def signs(rows):
    keep = []
    for r in rows:
        gone = r["Fecha de Baja"] or "9999"
        if ("9999" in gone or gone.startswith("31/12/99")) and (p := plate(r["Código"])):     # (the table keeps the signs of the past)
            keep.append((number(r["Gis_X"]), number(r["Gis_Y"]), p, r["Código"]))
    keep = [k for k in keep if k[0] == k[0] and k[1] == k[1]]
    for n, group in enumerate(_clusters([k[:2] for k in keep], ON_ONE_POST)):
        front, back = [], []
        for i in group:
            side = front if keep[i][2] not in front else back                   # the same sign twice: one for each direction
            if len(side) < 4 and keep[i][2] not in side:
                side.append(keep[i][2])
        for side in (front, back):
            side.sort(key=lambda p: p == "hours")                               # the times of day hang under what they are about
        yield *keep[group[0]][:2], "traffic_sign", {"plates": ";".join(front), **({"plates:back": ";".join(back)} if back else {}), "ref": ";".join(keep[i][3] for i in group)}, n


def signals(rows):
    heads = [(number(r["utm_x"]), number(r["utm_y"]), r["id"], r["tipo_elem"]) for r in rows]
    heads = [h for h in heads if h[0] == h[0] and h[1] == h[1]]
    for group in _clusters([h[:2] for h in heads], 1.2):                        # the heads of one mast
        yield *heads[group[0]][:2], "highway=traffic_signals", {"heads": str(len(group))}, heads[group[0]][2]


def furniture(kind):
    def read(rows):
        for r in rows:
            if r.get("ESTADO", "OPERATIVO") != "FUERA_DE_SERVICIO":
                yield number(r["COORD_GIS_X"]), number(r["COORD_GIS_Y"]), kind, {"model": r["MODELO"]} if r.get("MODELO") else {}, r["ID"]
    return read


def table(data: bytes) -> list[dict]:
    """a table of the city: some are UTF-8 and some are not, some name their columns "X_UTM,N,19,11\""""
    try:
        text = data.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = data.decode("cp1252", errors="replace")
    rows = csv.reader(io.StringIO(text), delimiter=";")
    head = [h.split(",")[0].strip() for h in next(rows)]
    return [dict(zip(head, r)) for r in rows if len(r) >= len(head) - 1]


def newest(package: dict) -> str:
    """the address of the latest CSV file of a dataset (most are published again every night, under a new name)"""
    files = [r for r in package["resources"] if (r.get("format") or "").upper() == "CSV" and r.get("url")]
    if not files:
        raise ValueError("no CSV file in the dataset")
    day = lambda r: max(re.findall(r"20\d{6}", r["url"]), default="")
    return max(files, key=lambda r: (day(r), r.get("last_modified") or r.get("created") or ""))["url"]


def objects(name: str, rows: list[dict], bbox) -> list[dict]:
    """the features of a list inside the box"""
    how = LISTS[name]
    read = {"lamps": lamps, "signs": signs, "signals": signals}.get(how) or furniture(how)
    back = Transformer.from_crs("OGC:CRS84", "EPSG:25830", always_xy=True)
    to = Transformer.from_crs("EPSG:25830", "OGC:CRS84", always_xy=True)
    x0, y0, x1, y1 = back.transform_bounds(*bbox)
    out = []
    for x, y, kind, tags, ref in read(rows):
        if x0 <= x <= x1 and y0 <= y <= y1:
            lon, lat = to.transform(x, y)
            out.append({"type": "Feature", "geometry": {"type": "Point", "coordinates": [round(lon, 7), round(lat, 7)]},
                        "properties": {"kind": kind, "tags": tags, "ref": f"madrid:{name.split('-')[0]}:{ref}"}})
    return out


async def fetch(ws, http, log) -> dict:
    dest = ws.raw("city_objects") / "madrid.geojson"
    bbox = aoi_bbox(ws, 0.001)
    w, s, e, n = config.MADRID_BOUNDS
    if bbox[2] < w or bbox[0] > e or bbox[3] < s or bbox[1] > n:
        return {"none here": 1}
    entry = ws.entry(dest)
    if entry and entry.get("bbox") == bbox and ws.is_done(dest):
        return {"cached": 1}
    found, missing = [], []
    for name in LISTS:
        try:
            package = json.loads(await http.get_bytes(config.MADRID_CATALOGUE_URL, params={"id": name}))["result"]
            got = objects(name, table(await http.get_bytes(newest(package))), bbox)
            found += got
            log(f"  city_objects: {len(got)} of {name}")
        except Exception as ex:
            missing.append(name)
            log(f"  city_objects: {name} FAILED {ex!r}")
    if missing:
        ws.record_failure(dest, "city_objects", None, "missing: " + ", ".join(missing))
        if not found:
            return {"failed": 1}
    part = dest.with_name(dest.name + ".part")
    part.write_text(json.dumps({"type": "FeatureCollection", "credit": config.MADRID_OBJECTS_ATTRIBUTION, "features": found}, ensure_ascii=False), encoding="utf-8")
    part.replace(dest)
    if not missing:
        ws.record_file(dest, source="city_objects", url=config.MADRID_CATALOGUE_URL, chunk=None, crs="OGC:CRS84", vintage="2026", extra={"bbox": bbox, "features": len(found)})
    ws.set_vintage("city_objects", {"source": "Ayuntamiento de Madrid, street lighting, signs and furniture", "features": len(found)})
    return {"downloaded": 1, **({"failed": len(missing)} if missing else {})}
