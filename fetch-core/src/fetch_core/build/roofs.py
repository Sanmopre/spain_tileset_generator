"""Roofs as they really are: the colour and the material of every roof from the aerial photo, and a roof over any outline.

Reads raw/pnoa (or another photo of the provider: raw/<photo source>/*.tif) as it was downloaded, and osm_buildings. Writes

  osm_buildings  roof_kind    what the largest part of the roof is covered with (roof_photo.py: clay_tile, slate, metal_sheet, concrete, ...)
                 roof_rgb     its colour, "#rrggbb": that of the photo without the haze
                 roof_eave    metres from the mean ground under the building to the top of its walls
                 roof_rise    metres from there to the highest line of the roof; 0: flat
  roof_faces     the roof as polygons with heights above roof_eave, when it slopes or has more than one colour: osm_id; part: which polygon of the
                 building; role: slope, flat, gable (upright, from the walls up to the roof), under (what hangs out, seen from below); kind, rgb

Whether a roof slopes: as lidar points measured it, else as the map says, else by what it is covered with: tiles and slates slope, and so does a steel
roof over a hall. Under a helicopter deck (osm_helipads) it is flat. The lines of the roof come from the outline (rooflines.py): eaves on the streets and yards, party walls and gables upright.
"""
from __future__ import annotations

import math
import multiprocessing
import os
from concurrent.futures import ProcessPoolExecutor

import numpy as np
import pyogrio
import pyogrio.raw as R
import rasterio
import shapely
from rasterio.features import rasterize, shapes
from rasterio.transform import Affine
from rasterio.windows import from_bounds

from . import rooflines as lines
from . import roof_photo as photo
from .osm import write_layer

BLOCK = 500.0
MARGIN = 130.0             # round a block: the slant of the view needs neighbours
OVERHANG = 0.40
PITCH = {photo.CLAY: 22.0, photo.SLATE: 34.0, photo.METAL: 9.0}
CAP = {photo.CLAY: 4.5, photo.SLATE: 5.0, photo.METAL: 2.6}        # metres: deep blocks are level above that
WELL = 30.0                # m2: smaller yards are holes in the slope, larger ones have eaves of their own
SLOPES = {"gabled", "hipped", "half-hipped", "pyramidal", "skillion", "lean_to", "saltbox", "gambrel", "mansard", "side_hipped", "dome", "round"}
HALLS = {"industrial", "warehouse", "factory", "manufacture", "hangar", "barn", "farm_auxiliary", "cowshed", "stable"}
OPEN = {"ruins", "construction", "greenhouse", "stadium", "grandstand", "wall"}
TEXT = ("roof_kind", "roof_rgb")
SURE = 0.25                # share of a roof in the sun from which on its colour counts


def to_hex(rgb) -> str:
    """the colour that a surface has which looks like `rgb` in the photo: that one shows it in the sun and through haze, paler and greyer than it is
    (the two numbers by eye, in Iris, next to the ground that the photo lies on)"""
    light, colour = .56, 1.35
    c = photo.linear(rgb)
    grey = float(c @ (.2126, .7152, .0722))
    c = np.clip((grey + (c - grey) * colour) * light, 0, 1)
    return "#" + "".join(f"{round(float(v) * 255):02x}" for v in np.where(c <= .0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - .055))


def photo_files(ws) -> list:
    return sorted(ws.p("raw", "pnoa").glob("E*_N*.tif"))


def read_photo(files, box) -> np.ndarray:
    """the photo of a box at PIXEL metres, 0 where there is none"""
    x0, y0, x1, y1 = box
    w, h = int(round((x1 - x0) / photo.PIXEL)), int(round((y1 - y0) / photo.PIXEL))
    out = np.zeros((3, h, w), "uint8")
    for f in files:
        with rasterio.open(f) as ds:
            b = ds.bounds
            if b.left < x1 and b.right > x0 and b.bottom < y1 and b.top > y0:
                part = ds.read(window=from_bounds(x0, y0, x1, y1, ds.transform), boundless=True, fill_value=0, out_shape=(3, h, w))
                out = np.maximum(out, part[:3])
    return out


# ---------------------------------------------------------------------------------------------------------------- shape
def rings_of(p) -> tuple[list, list]:
    """the outline and the large yards as rings for rooflines; the small yards as polygons"""
    p = shapely.geometry.polygon.orient(p)
    wells = [shapely.Polygon(r) for r in p.interiors if shapely.Polygon(r).area < WELL]
    keep = [r for r in p.interiors if shapely.Polygon(r).area >= WELL]
    return [lines.clean(list(r.coords)[:-1]) for r in (p.exterior, *keep)], wells


def eaves_of(rings, tree, polys, tops, mine, top) -> list[list[int]]:
    """per edge: 1 when nothing as high stands behind it"""
    out = []
    for r in rings:
        a = np.array(r, float)
        b = np.roll(a, -1, axis=0)
        d = b - a
        L = np.maximum(np.hypot(d[:, 0], d[:, 1]), 1e-9)
        n = np.column_stack([d[:, 1], -d[:, 0]]) / L[:, None]
        pts = np.concatenate([a + d * f + n * .5 for f in (.25, .5, .75)])
        i, j = tree.query(shapely.points(pts), predicate="within")
        k = (j != mine) & (tops[j] > top - 1.0)
        hit = np.bincount(np.unique(i[k]) % len(a), minlength=len(a))
        out.append([int(h < 2) for h in hit])
    return out


def plane_of(face) -> tuple[float, float, float] | None:
    """z = a x + b y + c through the corners of a face"""
    v = np.array(face, float)
    o = v[0]
    q, _, rank, _ = np.linalg.lstsq(np.column_stack([v[:, 0] - o[0], v[:, 1] - o[1], np.ones(len(v))]), v[:, 2], rcond=None)
    return (float(q[0]), float(q[1]), float(q[2] - q[0] * o[0] - q[1] * o[1])) if rank == 3 else None


def raised(p, plane) -> shapely.Polygon:
    a, b, c = plane
    return shapely.transform(shapely.force_3d(p), lambda v: np.column_stack([v[:, 0], v[:, 1], a * v[:, 0] + b * v[:, 1] + c]), include_z=True)


def parts_of(g, least=0.05) -> list:
    return [q for q in shapely.get_parts(g) if q.geom_type == "Polygon" and q.area > least] if g is not None and not g.is_empty else []


def gables(p, planes) -> list[list[tuple]]:
    """upright pieces from the walls (height 0) up to the roof, along the whole outline -> corners (x, y, z), seen from outside counter-clockwise"""
    out = []
    p = shapely.geometry.polygon.orient(p)
    faces = [f for f, _ in planes]
    tree = shapely.STRtree(faces)
    for ring in (p.exterior, *p.interiors):
        c = list(ring.coords)
        for a, b in zip(c, c[1:]):
            L = math.dist(a, b)
            if L < .02:
                continue
            seg = shapely.LineString([a, b])
            inside = shapely.LineString([(a[0] - (b[1] - a[1]) / L * .01, a[1] + (b[0] - a[0]) / L * .01), (b[0] - (b[1] - a[1]) / L * .01, b[1] + (b[0] - a[0]) / L * .01)])
            for k in tree.query(inside, predicate="intersects"):
                for s in shapely.get_parts(shapely.intersection(inside, faces[k])):
                    if s.geom_type != "LineString" or s.length < .02:
                        continue
                    t0, t1 = sorted((seg.project(shapely.Point(s.coords[0])), seg.project(shapely.Point(s.coords[-1]))))
                    q0, q1 = seg.interpolate(t0), seg.interpolate(t1)
                    A, B, C = planes[k][1]
                    z0, z1 = A * q0.x + B * q0.y + C, A * q1.x + B * q1.y + C
                    if max(z0, z1) > .04:
                        z0, z1 = max(z0, 0.0), max(z1, 0.0)
                        corners = [(q0.x, q0.y, 0.0), (q1.x, q1.y, 0.0), (q1.x, q1.y, z1), (q0.x, q0.y, z0)]
                        out.append([v for n, v in enumerate(corners) if not (n == 2 and z1 < .01) and not (n == 3 and z0 < .01)])
    return [q for q in out if len(q) > 2]


def shape_roof(p, kind, tag, measured, tree, polys, tops, mine, top) -> tuple[list, float] | None:
    """-> [(polygon, plane, kind: slope or flat)] with heights over the top of the walls, highest line"""
    rings, wells = rings_of(p)
    if not rings or len(rings[0]) < 3:
        return None
    free = eaves_of(rings, tree, polys, tops, mine, top)
    if not any(map(any, free)):
        free = [[1] * len(r) for r in rings]          # higher buildings all round it
    shape = tag if tag in SLOPES else None
    if shape in ("gabled", "saltbox", "skillion", "lean_to") or (shape is None and kind == photo.METAL):
        free[0] = lines.gable_edges(rings[0], free[0], "gabled" if shape in (None, "saltbox") else shape)
    pitch, cap = PITCH.get(kind, 22.0), CAP.get(kind, 4.5)
    if measured:
        cap = max(measured, .3)
        pitch = 45.0 if kind != photo.METAL else 30.0
        depth = max(1.0, 2 * p.area / p.length)        # the slope that gets as high as was measured about the middle
        pitch = min(pitch, max(4.0, math.degrees(math.atan(measured / depth))))
    near = [polys[j] for j in tree.query(p.buffer(OVERHANG + .1), predicate="intersects") if j != mine]
    room = p.buffer(OVERHANG + .6, join_style="mitre")
    room = room.difference(shapely.union_all(near)) if near else room
    room = shapely.union_all([room, p])
    r = lines.roof(rings, free, pitch=pitch, over=OVERHANG, cap=cap, shape="mansard" if shape == "mansard" else "hipped")
    if r is None:
        return None
    holes = shapely.union_all(wells) if wells else None
    out = []
    for f in r["faces"]:
        q = plane_of(f["poly"])
        g = shapely.make_valid(shapely.Polygon([v[:2] for v in f["poly"]]))
        if q is None:
            continue
        g = g.intersection(room)
        if holes is not None:
            g = g.difference(holes)
        out += [(s, q, f["kind"]) for s in parts_of(g)]
    return (out, float(r["top"])) if out and r["top"] > .25 else None


# ------------------------------------------------------------------------------------------------------------- one block
def block(job) -> tuple[list, list]:
    """job: the block, files of the photo, and the rows round it -> (row, part, kind, rgb, rise, drop of the eaves, share in the sun), faces"""
    (x0, y0, x1, y1), files, rows = job
    box = (x0 - MARGIN, y0 - MARGIN, x1 + MARGIN, y1 + MARGIN)
    polys, tops, info = [], [], []
    for row, geom, top, height, use, tag, rise, source, fixed in rows:
        for n, p in enumerate(shapely.get_parts(shapely.from_wkb(geom))):
            if p.geom_type == "Polygon" and p.area > 1:
                polys.append(p)
                tops.append(top)
                info.append((row, n, height, use, tag, rise, source, fixed))
    polys, tops = np.array(polys, object), np.array(tops, float)
    c = shapely.centroid(polys)
    cx, cy = shapely.get_x(c), shapely.get_y(c)
    mine = [k for k in np.flatnonzero((cx >= x0) & (cx < x1) & (cy >= y0) & (cy < y1))]
    if not mine:
        return [], []
    rgb = read_photo(files, box)
    heights = np.array([q[2] for q in info], float)
    big = shapely.area(polys) > 25
    lean = photo.Lean(rgb, box[0], box[3], polys[big], heights[big])
    tr = Affine(photo.PIXEL, 0, box[0], 0, -photo.PIXEL, box[3])
    H, W = rgb.shape[1:]
    labels = rasterize([(polys[k].buffer(-.35) if polys[k].area > 20 else polys[k], n + 1) for n, k in enumerate(mine) if not (polys[k].area > 20 and polys[k].buffer(-.35).is_empty)]
                       or [(polys[mine[0]], 1)], out_shape=(H, W), transform=tr, dtype="int32")
    flat = photo.straighten(rgb, labels, [lean.of(polys[k], heights[k]) for k in mine])
    from scipy import ndimage as nd
    found = nd.find_objects(labels, max_label=len(mine))
    seen = {}
    for n, k in enumerate(mine):
        s = found[n]
        if s is None:
            continue
        s = tuple(slice(max(q.start - 1, 0), q.stop + 1) for q in s)
        inside = labels[s] == n + 1
        if inside.sum() >= 12 and flat[:, s[0], s[1]][:, inside].any():
            seen[k] = (s, inside, *photo.patches(flat[:, s[0], s[1]], inside))
    sure = [k for k in seen if seen[k][4] >= SURE and polys[k].area > 20]
    near = shapely.STRtree(polys[sure]) if sure else None
    tree = shapely.STRtree(polys)
    done, faces = [], []
    for k in mine:
        row, n, height, use, tag, rise, source, fixed = info[k]
        p = polys[k]
        if k in seen and seen[k][4] >= SURE or near is None and k in seen:
            s, inside, number, colours, share = seen[k]
        else:                                           # in the shade: as the roof next to it
            share, number = (seen[k][4] if k in seen else 0.0), None
            other = sure[int(near.nearest(p))] if near is not None else None
            colours = [seen[other][3][0]] if other is not None and polys[other].distance(p) < 60 else []
        if not colours:
            continue
        kinds = [photo.kind_of(q) for q in colours]
        if use in HALLS and p.area > 120:
            kinds = [photo.METAL if q != photo.CLAY else q for q in kinds]
        slopes = use not in OPEN and p.area > 8 and fixed.get("form") != "tower" and (     # (the tiler draws the roofs of towers)
            bool(rise and rise > .3) if source == "points" else (tag in SLOPES or (tag != "flat" and kinds[0] in PITCH and not (kinds[0] == photo.SLATE and p.area > 900))))
        if fixed.get("roof_material") in ("roof_tiles", "tile", "tiles") and kinds[0] not in (photo.CLAY, photo.SLATE):
            kinds[0] = photo.CLAY
        cover = kinds[0] if kinds[0] in PITCH or not slopes else photo.CLAY if photo.linear(colours[0])[0] > 1.15 * photo.linear(colours[0])[2] else photo.SLATE
        roof = shape_roof(p, cover, tag, rise if rise and rise > .3 else None, tree, polys, tops, k, tops[k]) if slopes else None
        if roof:
            kinds[0] = cover
        elif kinds[0] == photo.CLAY:                    # a flat roof of this colour is a paved one
            kinds[0] = photo.RED if slopes else photo.CONCRETE
        # patches as polygons: all but the largest
        bits = []
        if number is not None and len(colours) > 1:
            at = tr @ Affine.translation(s[1].start, s[0].start)
            for g, v in shapes(number, mask=number > 1, transform=at, connectivity=4):
                q = shapely.make_valid(shapely.simplify(shapely.geometry.shape(g).buffer(.3, join_style="mitre"), .55))
                kind = kinds[int(v) - 1]
                if kind != photo.SLATE and not (roof and kind == photo.GREEN):      # dark patches are shadows and wells; green ones on tiles trees
                    bits += [(b, int(v) - 1) for b in parts_of(q, 20.0 if roof else 6.0)]
        top = 0.0
        if roof or bits:
            solid, top = roof if roof else ([(p, (0.0, 0.0, 0.0), "flat")], 0.0)
            used = None
            skins = []
            for b, v in bits:
                b = b if used is None else b.difference(used)
                skins += [(q, v) for q in parts_of(b, 4.0)]
                used = b if used is None else shapely.union_all([used, b])
            for g, plane, role in solid:
                rest = g
                for b, v in skins:
                    cut = shapely.intersection(g, b)
                    if cut.area < 1.0:
                        continue
                    for q in parts_of(cut, .3):
                        faces.append((row, n, role, kinds[v], to_hex(colours[v]), raised(q, plane)))
                    rest = shapely.difference(rest, b)
                for q in parts_of(rest):
                    faces.append((row, n, role, kinds[0], to_hex(colours[0]), raised(q, plane)))
                if roof:
                    for q in parts_of(shapely.difference(g, p), .02):
                        faces.append((row, n, "under", "", "", raised(q, plane)))
            if roof:
                for q in gables(p, [(g, plane) for g, plane, _ in solid]):
                    faces.append((row, n, "gable", "", "", q))
        done.append((row, n, kinds[0], to_hex(colours[0]), top, p.area, share))
    return done, [(*f[:5], wkb_of(f[5])) for f in faces]


def wkb_of(g) -> bytes:
    """a polygon, or the corners of an upright one (which shapely would call invalid, so it is not made from it)"""
    return shapely.to_wkb(g if not isinstance(g, list) else shapely.Polygon(g), output_dimension=3)


# ---------------------------------------------------------------------------------------------------------------- step
def eave_height(height, source, rise, measured) -> float:
    """metres above the mean ground where the walls end. source: what the height is of"""
    if not rise:
        return height
    if source == "city":                # the middle of the slope
        return max(height - rise / 2, 2.0)
    if source in ("lidar", "height"):   # the ridge (points, the map) or most of the roof (a coarse grid)
        return max(height - (rise if measured or source == "height" else .6 * rise), 2.0)
    return max(height - .6, 2.0)        # so many floors, and what the tiler adds for a parapet


def under_pads(db, buildings) -> np.ndarray:
    """which buildings carry a place where helicopters land: no roof slopes up through its deck"""
    _, _, wkb, (roof,) = R.read(db, layer="osm_helipads", columns=["roof"])
    pads = shapely.from_wkb(wkb)[np.asarray(roof) > 0]
    pads = np.where(shapely.area(pads) > 0, pads, shapely.buffer(pads, 9.0))       # (the map has only a point of some)
    out = np.zeros(len(buildings), bool)
    if len(pads):
        out[shapely.STRtree(buildings).query(pads, predicate="intersects")[1]] = True
    return out


def run(ws, log) -> dict:
    db = ws.db_path
    files = photo_files(ws)
    layers = {l[0] for l in pyogrio.list_layers(db)} if db.exists() else set()
    if "osm_buildings" not in layers or not files:
        log("  no buildings or no photo: skipped")
        return {"skipped": "no osm_buildings or no raw/pnoa"}
    meta, _, wkb, data = R.read(db, layer="osm_buildings")
    cols = {f: data[i] for i, f in enumerate(meta["fields"]) if f not in ("roof_kind", "roof_rgb", "roof_eave", "roof_rise")}
    n = len(wkb)
    g = shapely.from_wkb(wkb)
    num = lambda k: np.asarray(cols[k], float) if k in cols else np.full(n, np.nan)
    text = lambda k, i: str(cols[k][i]) if k in cols and cols[k][i] not in (None, "") and cols[k][i] == cols[k][i] else ""
    height, levels, mapped_rise = num("height"), num("levels"), num("roof_height")
    source = np.array([text("height_source", i) or ("height" if np.isfinite(height[i]) else "levels") for i in range(n)], object)
    source[source == "map"] = "height"
    h = np.where(np.isfinite(height), height, np.where(np.isfinite(levels), 3 * levels + 1, 7.0))
    ground = np.nan_to_num(num("ground_mean"))
    points = np.isfinite(num("roof_pitch"))             # lidar points saw the shape; grids did not
    flat = under_pads(db, g) if "osm_helipads" in layers else np.zeros(n, bool)
    b = shapely.bounds(g)
    c = np.column_stack([(b[:, 0] + b[:, 2]) / 2, (b[:, 1] + b[:, 3]) / 2])
    x0, y0 = math.floor(b[:, 0].min() / BLOCK) * BLOCK, math.floor(b[:, 1].min() / BLOCK) * BLOCK
    rows = [(i, wkb[i], float(ground[i] + h[i]), float(h[i]), text("building", i), "flat" if flat[i] else text("roof_shape", i).lower(),
             float(mapped_rise[i]) if np.isfinite(mapped_rise[i]) and not flat[i] else 0.0, "points" if points[i] else str(source[i]), {"roof_material": text("roof_material", i).lower(), "form": text("form", i)}) for i in range(n)]
    jobs = []
    for j in range(int((b[:, 3].max() - y0) // BLOCK) + 1):
        for i in range(int((b[:, 2].max() - x0) // BLOCK) + 1):
            q = (x0 + i * BLOCK, y0 + j * BLOCK, x0 + (i + 1) * BLOCK, y0 + (j + 1) * BLOCK)
            near = (b[:, 0] < q[2] + MARGIN) & (b[:, 2] > q[0] - MARGIN) & (b[:, 1] < q[3] + MARGIN) & (b[:, 3] > q[1] - MARGIN)
            if near.any():
                jobs.append((q, files, [rows[k] for k in np.flatnonzero(near)]))
    workers = min(len(jobs), os.cpu_count() or 1, 8)
    if workers > 1:
        with ProcessPoolExecutor(workers, mp_context=multiprocessing.get_context("spawn")) as pool:
            results = list(pool.map(block, jobs))
    else:
        results = [block(q) for q in jobs]

    kind, rgb = np.full(n, "", object), np.full(n, "", object)
    rise, size, lit = np.zeros(n), np.zeros(n), np.zeros(n)
    for done, _ in results:
        for row, _, k, colour, top, area, share in done:
            if area > size[row]:                        # its largest polygon speaks for the building
                size[row], kind[row], rgb[row], lit[row] = area, k, colour, share
            rise[row] = max(rise[row], top)
    eave = np.array([eave_height(h[i], source[i], rise[i], points[i]) for i in range(n)])
    cols.update(roof_kind=kind, roof_rgb=rgb, roof_eave=np.where(size > 0, np.round(eave, 2), np.nan), roof_rise=np.where(size > 0, np.round(rise, 2), np.nan))
    R.write(db, geometry=wkb, field_data=list(cols.values()), fields=list(cols), layer="osm_buildings", driver="GPKG", geometry_type="MultiPolygon", crs=ws.crs, promote_to_multi=True)
    faces = [f for _, fs in results for f in fs]
    ids = cols["osm_id"]
    write_layer(db, "roof_faces", [f[5] for f in faces], {
        "osm_id": np.array([str(ids[f[0]]) for f in faces], object), "part": np.array([f[1] for f in faces], np.int32),
        "role": np.array([f[2] for f in faces], object), "kind": np.array([f[3] for f in faces], object), "rgb": np.array([f[4] for f in faces], object)}, "Polygon Z", ws.crs)
    kinds = {k: int((kind == k).sum()) for k in sorted(set(kind)) if k}
    report = {"buildings": n, "seen": int((size > 0).sum()), "in_the_shade": int(((size > 0) & (lit < SURE)).sum()), "sloping": int((rise > 0).sum()), "kinds": kinds,
              "faces": len(faces), "outputs": [f"{ws.rel(db)}#roof_faces"]}
    log(f"  {report['seen']} of {n} roofs read from the photo, {report['sloping']} slope; {kinds}; {len(faces)} faces")
    return report
