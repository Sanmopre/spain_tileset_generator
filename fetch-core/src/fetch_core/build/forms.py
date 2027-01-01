"""What is no house: chimneys, towers and gates, which the layer of buildings would otherwise give storeys and windows.

Step "forms" (after the buildings have their measured heights, before "heights" puts them on the ground):
  osm_buildings  a column `form`: "tower" (bell towers, clock towers, watch towers: plain walls, openings only under the roof), "plain"
                 (gates, walls, windmills: no windows at all), or "" (a building like others). Bell towers that the map has only as
                 a tower become buildings of their own, cut out of the church they belong to (`form_added` = 1). Chimneys, water
                 towers and television towers leave the table: the layer masts draws them
                 So do bridges that the map lists with the buildings
                 So do buildings that are only under the trees of a garden
  osm_trees      without those that would grow through a building
  osm_masts      those, with their measured height and their diameter

What a thing is comes from its tags (osm_towers, written by the osm step) and, where the map only says "building", from its shape: a
church's slender part that rises over the rest is its tower; a thin round building that stands alone and is many times higher than wide is
a chimney."""
from __future__ import annotations

import math
import re

import numpy as np
import pyogrio
import rasterio
import shapely

from .landmarks import NODATA
from .osm import write_layer
from .rasters import write_array_cog

CHURCHES = {"church", "cathedral", "chapel", "basilica", "monastery", "religious", "convent", "temple", "mosque", "shrine"}
TOWER_TYPES = {"bell_tower", "defensive", "clock", "watchtower", "minaret", "campanile"}
TOWER_BUILDINGS = {"tower", "bell_tower", "campanile", "minaret", "clock_tower"}
PLAIN_BUILDINGS = {"gate", "city_gate", "gatehouse", "triumphal_arch", "wall", "city_wall", "windmill", "lighthouse", "obelisk", "pigeonry", "dovecote", "transformer_tower"}
BRIDGE = re.compile(r"^(puente|pasarela|viaducto|viaducte|pont|ponte|viaduto|passarel·?la|passarela)\b", re.I)
NO_BUILDINGS = {"bridge", "bridge_structure", "viaduct"}      # some maps list them with the buildings; the layer structures draws the bridges (table bridges)
PLAIN_MADE = {"windmill", "lighthouse", "obelisk"}
MAST_KINDS = {"chimney", "water_tower", "communications_tower"}     # what the layer masts has models for, instead of a building

SAME = 0.5                     # how much of each other two outlines have to cover to be one thing
TOWER_AREA = (6.0, 220.0)      # m2 of a church's part that can be its tower
MAPPED_AREA = (2.5, 450.0)     # m2 of a tower that the map names
SLENDER, OVER = 1.25, 1.18     # a tower is this much higher than wide, and than the middle of its church
CHIMNEY_WIDTH, CHIMNEY_HEIGHT, CHIMNEY_SLENDER = (1.5, 12.0), 14.0, 3.5


def tower_row(tags: dict) -> dict | None:
    """What the osm step keeps of a tower, a chimney or a gate (table osm_towers), or None."""
    from ..classes import parse_length
    made, kind, building, historic = (tags.get(k) or "" for k in ("man_made", "tower:type", "building", "historic"))
    if building == "no":
        building = ""
    form = ""
    for k in MAST_KINDS:
        if k in (made, building):
            form = k
    if not form and (kind in TOWER_TYPES or made in TOWER_TYPES or building in TOWER_BUILDINGS or (historic == "tower" and made != "mast")):
        form = "tower"
    if not form and (building in PLAIN_BUILDINGS or made in PLAIN_MADE or historic == "city_gate"):
        form = "plain"
    if not form or tags.get("location") in ("underground", "indoor", "roof", "rooftop") or any(tags.get(k) == "yes" for k in ("demolished", "abandoned:building", "razed")):
        return None
    number = lambda k: float(v) if (v := parse_length(tags.get(k))) else np.nan
    return {"form": form, "type": kind or made or building or historic, "name": tags.get("name") or "", "height": number("height"), "roof_shape": tags.get("roof:shape") or "",
            "roof_height": number("roof:height"), "colour": tags.get("building:colour") or "", "material": tags.get("building:material") or ""}


TOWER_FIELDS = ("osm_id", "form", "type", "name", "height", "roof_shape", "roof_height", "colour", "material")


def _table(db, layer):
    if layer not in {row[0] for row in pyogrio.list_layers(db)}:
        return np.empty(0, object), {}
    meta, _, wkb, data = pyogrio.raw.read(db, layer=layer)
    return shapely.from_wkb(wkb), {f: data[i] for i, f in enumerate(meta["fields"])}


def width_of(g) -> tuple[float, float]:
    """the two sides of the smallest rectangle round an outline, the shorter one first"""
    c = shapely.get_coordinates(shapely.minimum_rotated_rectangle(g))
    if len(c) < 4:
        return 0.0, 0.0
    a, b = math.dist(c[0], c[1]), math.dist(c[1], c[2])
    return min(a, b), max(a, b)


def roundness(g) -> float:
    """1 for a circle, 0.785 for a square"""
    p = max(shapely.get_parts(g), key=lambda q: q.area)
    return 4 * math.pi * p.area / p.length ** 2 if p.length else 0.0


def church_tower(g, height: float, middle: float) -> bool:
    """whether a part of a church is its tower: small, compact, higher than wide, and higher than most of the church"""
    w, l = width_of(g)
    return TOWER_AREA[0] <= g.area <= TOWER_AREA[1] and w > 1.8 and l < 1.7 * w and g.area > 0.6 * w * l and height > SLENDER * w and height > max(OVER * middle, 9.0)


def lone_chimney(g, height: float) -> bool:
    w, l = width_of(g)
    return roundness(g) > 0.9 and l < 1.15 * w and CHIMNEY_WIDTH[0] <= w <= CHIMNEY_WIDTH[1] and height >= max(CHIMNEY_HEIGHT, CHIMNEY_SLENDER * w)


def middle_height(areas, heights) -> float:
    """the height that half of the ground of a building has or stays under"""
    k = [(h, a) for a, h in zip(areas, heights) if math.isfinite(h)]
    k.sort()
    half, done = sum(a for _, a in k) / 2, 0.0
    for h, a in k:
        done += a
        if done >= half:
            return h
    return 0.0


class Measured:
    """heights over the ground from what the lidar step reads: points, else grids; NaN where nothing was measured"""
    def __init__(self, ws):
        from . import lidar
        self.lidar, self.grids = lidar, lidar.Grids(ws)
        self.cloud = lidar.Cloud(files) if (files := lidar.sources(ws)) else None

    def over(self, g, reach=1.0) -> float:
        L = self.lidar
        x0, y0, x1, y1 = g.buffer(reach + 12).bounds
        if self.cloud is not None and self.cloud.touches((x0, y0, x1, y1)):
            x, y, z, c = self.cloud.read((x0, y0, x1, y1))
            ground = np.isin(c, L.GROUND)
            on = shapely.contains_xy(g.buffer(0.3), x, y) & ~ground & ~np.isin(c, L.VEGETATION)
            if ground.sum() >= 5 and on.sum() >= 3:
                return float(np.percentile(z[on], 99) - np.median(z[ground]))
        box = (x0, y0, x0 + math.ceil(x1 - x0), y0 + math.ceil(y1 - y0))
        if self.grids.files["buildings"] and self.grids.touches(box):
            v = self.grids.read("buildings", box, 0.5)
            h, w = v.shape
            gx, gy = np.meshgrid(box[0] + (np.arange(w) + .5) * .5, box[3] - (np.arange(h) + .5) * .5)
            v = v[shapely.contains_xy(g.buffer(reach), gx, gy)]
            if np.isfinite(v).any() and np.nanmax(v) > 2:
                return float(np.nanmax(v))
        return math.nan


def under_trees(bg, height, trees, measured_trees) -> tuple[np.ndarray, np.ndarray]:
    """(buildings that are none, trees that stand in a building). Where the survey saw crowns and no roof, what the map has is a car park
    under a garden, or a house that is gone; elsewhere the tree is the one that is wrong."""
    none, inside = np.zeros(len(bg), bool), np.zeros(len(trees), bool)
    if not len(bg) or not len(trees):
        return none, inside
    core = shapely.buffer(bg, -1.0)
    t, b = shapely.STRtree(core).query(trees, predicate="intersects")
    seen = np.bincount(b[measured_trees[t]], minlength=len(bg))
    unmeasured = ~np.isfinite(height) | (height < 2)
    none = unmeasured & (seen >= np.maximum(3, shapely.area(bg) / 600))
    inside[t[~none[b]]] = True
    return none, inside


def decide(bg, bc, towers, tc, masts, mc, measured, crossing=None) -> tuple:
    """(buildings, their columns, masts, their columns, report) from the same tables before. `measured`: height over the ground of an outline"""
    n = len(bg)
    text = lambda k: [str(v) if v is not None and v == v else "" for v in bc[k]] if k in bc else [""] * n
    numbers = lambda c, k, m: np.array([float(v) if v is not None else np.nan for v in c[k]], float) if k in c else np.full(m, np.nan)
    kind, name, group, oid = text("building"), text("name"), text("part_of"), text("osm_id")
    height = numbers(bc, "height", n)
    bg = np.array(bg, dtype=object)
    form = np.array(["" if a else f for a, f in zip(numbers(bc, "form_added", n) == 1, text("form"))], dtype=object) if "form" in bc else np.full(n, "", object)
    was_added = numbers(bc, "form_added", n) == 1
    form[:] = np.where(was_added, "tower", "")
    keep = np.ones(n, bool)
    masts = list(masts)
    mc = {k: list(v) for k, v in mc.items()} or {k: [] for k in ("osm_id", "kind", "height", "construction", "name", "operator")}
    mc.setdefault("diameter", [np.nan] * len(masts))
    new, report = [], {"chimneys": 0, "other masts": 0, "towers": 0, "towers added": 0, "plain": 0, "bridges left out": 0}
    shape = {}          # roof shapes of towers that have none
    tree = shapely.STRtree(bg)

    def to_mast(i, what, g, h, label, ref):
        """a building, or an outline without one (i None), becomes a mast: the one that the map has there already, or a new one"""
        at = [j for j, p in enumerate(masts) if mc["kind"][j] == what and p.distance(g) < 2.0]
        d = 2 * math.sqrt(g.area / math.pi)
        if not math.isfinite(h):
            h = measured(g)
        if at:
            j = at[0]
            if not (mc["height"][j] is not None and mc["height"][j] == mc["height"][j]):
                mc["height"][j] = h
            mc["diameter"][j] = d
        else:
            masts.append(shapely.centroid(g))
            for k in mc:
                mc[k].append({"osm_id": ref, "kind": what, "height": h, "name": label, "diameter": d}.get(k, np.nan if k in ("height", "diameter") else ""))
        if i is not None:
            keep[i] = False
        report["chimneys" if what == "chimney" else "other masts"] += 1

    for i in range(n):
        if is_bridge(kind[i], name[i], height[i]):
            keep[i] = False
            report["bridges left out"] += 1

    # ---- what the map names
    for t, g in enumerate(towers):
        g = shapely.make_valid(g)
        r = {k: tc[k][t] for k in tc}
        near = [i for i in tree.query(g, predicate="intersects") if keep[i]]
        share = {i: bg[i].intersection(g).area for i in near}
        same = [i for i in near if share[i] > SAME * bg[i].area]
        h = float(r["height"]) if r["height"] is not None else math.nan
        if r["form"] in MAST_KINDS:
            own = [height[i] for i in same if math.isfinite(height[i])]
            to_mast(same[0] if same else None, r["form"], g, h if math.isfinite(h) else max(own, default=math.nan), r["name"], oid[same[0]] if same else str(r["osm_id"]))
            keep[same] = False
            continue
        if same:
            for i in same:
                form[i] = r["form"]
                if math.isfinite(h):
                    height[i] = h
                elif not math.isfinite(height[i]):
                    height[i] = measured(bg[i])
                if r["roof_shape"]:
                    shape[i] = r["roof_shape"]
            continue
        if r["form"] != "tower" or not MAPPED_AREA[0] <= g.area <= MAPPED_AREA[1]:
            continue
        host = max(share, key=share.get, default=None)      # the building that it stands in, if the map has one
        if not math.isfinite(h):
            h = measured(g)
            least = 1.25 * height[host] if host is not None and math.isfinite(height[host]) else 2.5 * width_of(g)[0]
            h = max(h, least) if math.isfinite(h) else least
        sacred = r["type"] in ("bell_tower", "campanile")
        row = {"osm_id": str(r["osm_id"]), "building": kind[host] if host is not None and kind[host] not in ("", "yes") else "church" if sacred else "tower",
               "name": r["name"] or (name[host] if host is not None else ""), "height": h, "roof_shape": r["roof_shape"] or "pyramidal", "roof_height": r["roof_height"],
               "colour": r["colour"], "material": r["material"], "area_m2": g.area, "part_of": (group[host] or oid[host]) if host is not None else "", "form": "tower", "form_added": 1.0}
        for i in near:
            left = bg[i].difference(g)
            if left.area < 1.0:
                keep[i] = False
            elif share[i] > 0.5:
                parts = [p for p in shapely.get_parts(left) if p.geom_type == "Polygon" and p.area > 0.5]
                bg[i] = shapely.MultiPolygon(parts) if parts else bg[i]
        new.append((g, row))
        report["towers added"] += 1

    # ---- what its shape says
    together = {}
    for i in range(n):
        if keep[i] and kind[i] in CHURCHES:
            together.setdefault(group[i] or oid[i], []).append(i)
    for parts in together.values():
        middle = middle_height([bg[i].area for i in parts], [height[i] for i in parts])
        for i in parts:
            round_ = roundness(bg[i]) > 0.93 and bg[i].area > 30
            if not form[i] and len(parts) > 1 and math.isfinite(height[i]) and not (round_ and bg[i].area > 80) and church_tower(bg[i], height[i], middle):
                form[i] = "tower"
            elif not form[i] and len(parts) > 2 and math.isfinite(height[i]) and round_ and height[i] > middle:
                shape.setdefault(i, "dome")
    for i in range(n):
        if not keep[i] or form[i]:
            continue
        if kind[i] in TOWER_BUILDINGS:
            form[i] = "tower"
        elif kind[i] in PLAIN_BUILDINGS:
            form[i] = "plain"
        elif kind[i] in ("", "yes", "industrial", "chimney") and not name[i] and math.isfinite(height[i]) and (kind[i] == "chimney" or lone_chimney(bg[i], height[i])) \
                and not any(j != i and keep[j] for j in tree.query(bg[i].buffer(1.0), predicate="intersects")):
            to_mast(i, "chimney", bg[i], height[i], "", oid[i])

    roofs = text("roof_shape")
    for i in range(n):
        if form[i] == "tower" and roofs[i].lower() in ("", "flat", "many") and i not in shape and kind[i] in CHURCHES | {"bell_tower", "campanile"}:
            shape[i] = "pyramidal"      # a grid, or a mapper in a hurry, calls it flat
        if i in shape and (roofs[i] in ("", "flat", "many") or shape[i] == "dome"):
            roofs[i] = shape[i]
    report["towers"] = int(sum(f == "tower" and k for f, k in zip(form, keep)))
    report["plain"] = int(sum(f == "plain" and k for f, k in zip(form, keep)))

    cols = {k: np.array(v, copy=True) for k, v in bc.items()}
    cols["height"], cols["form"], cols["form_added"], cols["roof_shape"] = height, form, was_added.astype(float), np.array(roofs, dtype=object)
    cols["area_m2"] = np.array([g.area for g in bg], float)
    cols = {k: list(v[keep]) for k, v in cols.items()}
    geoms = list(bg[keep])
    for g, row in new:
        geoms.append(g)
        for k, v in cols.items():
            v.append(row.get(k, "" if k in TEXT or bc.get(k, np.empty(0)).dtype == object else np.nan))
    return geoms, cols, masts, mc, report


def is_bridge(kind: str, name: str, height: float) -> bool:
    return kind in NO_BUILDINGS or (kind in ("yes", "") and bool(BRIDGE.match(name)) and not height > 2)


def _chord(outline, p, along):
    """(middle, width) of an outline across a direction at a point: metres from the point to the left, and metres; None outside it"""
    n = np.array([-along[1], along[0]])
    cut = outline.intersection(shapely.LineString([p - 60 * n, p + 60 * n]))
    parts = [c for c in shapely.get_parts(cut) if c.length > 0]
    if not parts:
        return None
    c = min(parts, key=lambda c: c.distance(shapely.Point(p)))
    a, b = (float(np.dot(np.array(q) - p, n)) for q in (c.coords[0], c.coords[-1]))
    return (a + b) / 2, abs(b - a)


def bridges(outlines, names, materials, refs, drawn, ways) -> list:
    """What the layer structures draws in place of bridges that the map lists with the buildings: (centre line, {osm_id, name, width, material}).
    drawn: lines of streets and tracks over bridges, which their own layers draw; ways: lines of footpaths over bridges."""
    out = []
    outlines = [shapely.make_valid(g) for g in outlines]
    for whole in shapely.get_parts(shapely.unary_union([g.buffer(0.5) for g in outlines])):
        box = whole.minimum_rotated_rectangle
        c = [np.array(q) for q in box.exterior.coords]
        if np.linalg.norm(c[1] - c[0]) < np.linalg.norm(c[2] - c[1]):
            c = c[1:] + c[1:2]
        long = float(np.linalg.norm(c[1] - c[0]))
        if long < 6 or any(l.intersection(whole).length > 0.5 * long for l in drawn):
            continue
        axis = shapely.LineString([(c[0] + c[3]) / 2, (c[1] + c[2]) / 2])
        way = max(ways, key=lambda l: l.intersection(whole).length, default=None)
        if way is not None and way.intersection(whole).length > 0.5 * long:
            axis = way
        offs, widths = [], []
        for s in np.arange(1.0, max(axis.length - 1, 1.5), 2.0):
            a, b = (np.array(axis.interpolate(t).coords[0]) for t in (s - 0.5, s + 0.5))
            got = _chord(whole, (a + b) / 2, (b - a) / max(float(np.linalg.norm(b - a)), 1e-9))
            if got:
                offs.append(got[0])
                widths.append(got[1])
        if not widths:
            continue
        line = axis.offset_curve(float(np.median(offs)))    # (a path runs along one side; buttresses and stairs make it wider here and there)
        if line.geom_type != "LineString" or line.length < 5:
            line = axis
        mine = [i for i, g in enumerate(outlines) if g.intersects(whole)]
        big = max(mine, key=lambda i: outlines[i].area)
        out.append((line, {"osm_id": refs[big], "name": next((names[i] for i in [big, *mine] if names[i]), ""),
                           "width": round(min(max(float(np.percentile(widths, 25)) - 1.0, 2.0), 40.0), 2),
                           "material": next((materials[i] for i in mine if materials[i]), "")}))
    return out


def deck_heights(s, ground):
    """The deck along a bridge (heights at the metres s) from the ground on its axis: what goes up and down to neither side of a straight
    line between its highest places. It is right whether or not the measured ground has the bridge in it."""
    top = []
    for p in ((float(a), float(z)) for a, z in zip(s, ground) if math.isfinite(z)):
        while len(top) > 1 and (top[-1][0] - top[-2][0]) * (p[1] - top[-2][1]) >= (top[-1][1] - top[-2][1]) * (p[0] - top[-2][0]):
            top.pop()
        top.append(p)
    return np.interp(s, *zip(*top)) if top else np.full(len(s), np.nan)


def open_under(ground, transform, line, width: float, step: float = 2.0):
    """(deck heights along the line, cells lowered). Measured ground often has a bridge in it, as a dam that closes its arches: where
    the land on both sides lies 3 m lower than the deck, the ground (changed in place) goes straight from one side to the other."""
    def z(p):
        c, r = int((p[0] - transform.c) / transform.a), int((transform.f - p[1]) / transform.a)
        return ground[r, c] if 0 <= r < ground.shape[0] and 0 <= c < ground.shape[1] else math.nan
    n = max(2, int(math.ceil(line.length / step)) + 1)
    s = np.linspace(0, line.length, n)
    at = np.array([line.interpolate(v).coords[0] for v in s])
    d = np.gradient(at, axis=0)
    left = np.stack([-d[:, 1], d[:, 0]], 1) / np.maximum(np.hypot(d[:, 0], d[:, 1]), 1e-9)[:, None]
    deck = deck_heights(s, [z(p) for p in at])
    reach = width / 2 + 6.0
    sides = np.array([[min(z(p + k * o * q) for o in (reach, reach + 3)) for k in (1, -1)] for p, q in zip(at, left)])
    low = np.isfinite(deck) & (sides.max(1) < deck - 3.0)
    zone = line.buffer(reach, cap_style="flat")
    x0, y0, x1, y1 = zone.bounds
    lowered = 0
    for r in range(max(0, int((transform.f - y1) / transform.a)), min(ground.shape[0], int((transform.f - y0) / transform.a) + 1)):
        for c in range(max(0, int((x0 - transform.c) / transform.a)), min(ground.shape[1], int((x1 - transform.c) / transform.a) + 1)):
            p = np.array([transform.c + (c + 0.5) * transform.a, transform.f - (r + 0.5) * transform.a])
            if not zone.contains(shapely.Point(p)):
                continue
            k = int(round(line.project(shapely.Point(p)) / line.length * (n - 1)))
            if not low[k]:
                continue
            t = np.clip(float(np.dot(p - at[k], left[k])) / reach, -1, 1) / 2 + 0.5
            want = sides[k][1] + (sides[k][0] - sides[k][1]) * t
            if ground[r, c] > want + 0.3:
                ground[r, c] = want
                lowered += 1
    return deck, lowered


def _bridges_on_the_ground(ws, rows, log):
    """gives each bridge its deck ("deck": ellipsoidal heights, evenly along its line) and takes the bridges out of the ground"""
    paths = ws.norm("dem_orthometric.tif"), ws.norm("dem_ellipsoidal.tif")
    for _, r in rows:
        r["deck"] = ""
    if not rows or not all(p.exists() for p in paths):
        return
    with rasterio.open(paths[0]) as a, rasterio.open(paths[1]) as b:
        orth, ell, transform, crs = a.read(1).astype(float), b.read(1).astype(float), a.transform, a.crs
    none = (orth == NODATA) | (ell == NODATA)
    orth[none] = ell[none] = np.nan
    geoid, cells = ell - orth, 0
    for line, r in rows:
        deck, n = open_under(ell, transform, line, r["width"])
        cells += n
        if np.isfinite(deck).all():
            r["deck"] = " ".join(f"{v:.2f}" for v in deck)
    if cells:
        for p, a in zip(paths, (ell - geoid, ell)):
            write_array_cog(np.where(none, NODATA, a).astype("float32"), p, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3, overview_resampling="average")
        log(f"  {cells * transform.a ** 2:.0f} m2 of bridges taken out of the ground")


def _over_bridges(db):
    """(lines of streets and tracks, lines of paths) that run over bridges"""
    found = {}
    for layer in ("osm_roads", "osm_railways", "osm_paths"):
        g, c = _table(db, layer)
        yes = np.zeros(len(g), bool)
        if "bridge" in c:
            yes = np.array([str(v or "") not in ("", "no", "None") for v in c["bridge"]], bool)
        elif "tags" in c:
            yes = np.array(['"bridge": "' in str(v) and '"bridge": "no"' not in str(v) for v in c["tags"]], bool)
        found[layer] = [x for x in (g[yes] if len(g) else []) if x.geom_type == "LineString"]
    return found["osm_roads"] + found["osm_railways"], found["osm_paths"]


TEXT = {"osm_id", "building", "name", "roof_shape", "part_of", "roof_material", "roof_colour", "material", "colour", "form", "height_source"}


def _array(name, values):
    if name in TEXT or any(isinstance(v, str) for v in values):
        return np.array([v if isinstance(v, str) else "" for v in values], dtype=object)
    return np.array([np.nan if v is None else v for v in values], dtype=float)


def run(ws, log) -> dict:
    db = ws.db_path
    bg, bc = _table(db, "osm_buildings")
    if "whole_id" in bc:        # the step city_roofs divided them, and does so again: start from the buildings as they were
        bg, bc = _table(db, "osm_buildings_whole")
    if not bc:
        log("  no osm_buildings (run build osm first): skipped")
        return {"skipped": "no osm_buildings"}
    towers, tc = _table(db, "osm_towers")
    masts, mc = _table(db, "osm_masts")
    trees, rc = _table(db, "osm_trees")
    if len(trees):
        none, inside = under_trees(bg, np.array([np.nan if v is None else v for v in bc["height"]], float), trees, np.array(["lidar" in str(v) for v in rc["source"]]) if "source" in rc else np.zeros(len(trees), bool))
        bg, bc = bg[~none], {k: v[~none] for k, v in bc.items()}
        if inside.any():
            write_layer(db, "osm_trees", [shapely.to_wkb(g) for g in trees[~inside]], {k: v[~inside] for k, v in rc.items()}, "Point", ws.crs)
    words = {k: [str(v or "") for v in bc[k]] if k in bc else [""] * len(bg) for k in ("osm_id", "building", "name", "material")}
    off = [i for i in range(len(bg)) if is_bridge(words["building"][i], words["name"][i], math.nan if bc["height"][i] is None else float(bc["height"][i]))]
    if off:
        rows = bridges([bg[i] for i in off], *([words[k][i] for i in off] for k in ("name", "material", "osm_id")), *_over_bridges(db))
        _bridges_on_the_ground(ws, rows, log)
        write_layer(db, "bridges", [shapely.to_wkb(g) for g, _ in rows],
                    {k: np.array([r[k] for _, r in rows], dtype=float if k == "width" else object) for k in ("osm_id", "name", "width", "material", "deck")}, "LineString", ws.crs)
    geoms, cols, masts, mc, report = decide(bg, bc, towers, tc, masts, mc, Measured(ws).over)
    if len(trees):
        report |= {"buildings under trees left out": int(none.sum()), "trees in buildings left out": int(inside.sum())}
    write_layer(db, "osm_buildings", [shapely.to_wkb(g) for g in geoms], {k: _array(k, v) for k, v in cols.items()}, "MultiPolygon", ws.crs)
    numeric = ("height", "diameter")
    write_layer(db, "osm_masts", [shapely.to_wkb(p) for p in masts],
                {k: np.array([np.nan if x is None else x for x in v], dtype=float) if k in numeric else np.array([str(x or "") for x in v], dtype=object) for k, v in mc.items()}, "Point", ws.crs)
    log("  no houses: " + ", ".join(f"{v} {k}" for k, v in report.items()))
    return {"database": ws.rel(db), **report}
