"""Landmarks: hand-made 3D models placed at fixed spots, replacing the generated features in their footprint.

The models and where they go are listed in a YAML file, landmarks/landmarks.yaml in the fetcher's region folder by
default (`<fetcher> build --landmarks FILE` for another). Every workspace takes the landmarks whose anchor lies in its
buffered AOI, so one list serves all areas. An entry:

    - id: bernabeu                      # unique, [a-z0-9_-]
      name: Estadio Santiago Bernabéu
      model: models/bernabeu.glb        # .glb / .gltf as they are; .blend / .fbx / .obj / .dae through Blender;
                                        # .py: a script that draws the model (see modelkit.py)
      variant: este                     # .py only: handed to scripts that draw more than one place
      anchor: {lon: -3.68834, lat: 40.45306}
      heading_deg: 0                    # turns the model clockwise (its +Y, north, points this way)
      scale: 1.0                        # or fit_length_m: 250 (the longest horizontal side, after scaling)
      origin: base_centre               # base_centre: the middle of the model's base goes on the anchor;
                                        # model: the model's own (0, 0, 0)
      ground: terrain                   # terrain | {ortho: 715.0} | {ellipsoidal: 767.2}: height of the origin
      height_offset_m: 0
      replace:
        footprint: auto                 # auto (the model's own footprint, or its outline) | file.geojson (lon/lat polygons)
        buffer_m: 5                     # grows an auto footprint
        drop: [buildings, trees, furniture, roads]   # also barriers, plots, pools
        terrain: flatten                # flatten | none
      visible_from_m: 3000
      license: CC-BY-4.0
      attribution: "Model by ..."

Model axes: glTF as usual (+Y up, -Z north, +X east), which is what Blender's glTF export writes for a scene
modelled with X east, Y north, Z up, in metres.

This step writes:
  norm/landmarks/<id>.glb   the model (copied, or converted with Blender)
  db layer `landmarks`      footprint polygons (workspace CRS) with the placement; the tiler's landmarks layer
                            places the models from it, and its buildings, trees, roads and furniture layers leave out
                            what lies inside a footprint (per `drop`)
  the DEM                   levelled under footprints with terrain: flatten (both DEMs rewritten, like the airport
                            step), so the model neither floats nor sinks
The landcover step then paints the footprints as built-up, so no trees are generated in them.
"""
from __future__ import annotations

import base64
import glob
import hashlib
import json
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import pyogrio.raw as R
import rasterio
import shapely
import yaml
from pyproj import Transformer
from rasterio.features import rasterize

from .. import config
from ..provider import region_path
from . import modelkit
from .airport import NODATA, weight
from .rasters import write_array_cog

DROP_DEFAULT = {"buildings", "trees", "furniture", "roads"}
DROP_LAYERS = DROP_DEFAULT | {"barriers", "plots", "pools"}
BLENDER_FORMATS = {".blend", ".fbx", ".obj", ".dae"}
FLATTEN_MARGIN_M = 30.0     # blend from the levelled footprint back to the natural ground
MAX_FLATTEN_M = 25.0        # a larger change is reported: the anchor or the footprint is probably wrong



# --- configuration --------------------------------------------------------------------------------------------------
def load_config(path: Path) -> list[dict]:
    """The landmark entries of a YAML file (a list, or a mapping with a `landmarks` list), checked and defaulted."""
    doc = yaml.safe_load(Path(path).read_text(encoding="utf-8")) or []
    items = doc.get("landmarks", []) if isinstance(doc, dict) else doc
    out, seen = [], set()
    for e in items or []:
        lid = str(e.get("id", "")).strip()
        if not lid or not all(c.isalnum() or c in "_-" for c in lid):
            raise ValueError(f"landmark id {lid!r}: use letters, digits, _ and -")
        if lid in seen:
            raise ValueError(f"landmark id {lid!r} appears twice")
        seen.add(lid)
        if "model" not in e or "anchor" not in e:
            raise ValueError(f"landmark {lid}: model and anchor are required")
        rep = e.get("replace") or {}
        drop = rep.get("drop", sorted(DROP_DEFAULT))
        if unknown := set(drop) - DROP_LAYERS:
            raise ValueError(f"landmark {lid}: unknown drop {sorted(unknown)}; choose from {sorted(DROP_LAYERS)}")
        ground = e.get("ground", "terrain")
        if not (ground == "terrain" or (isinstance(ground, dict) and len(ground) == 1
                                        and next(iter(ground)) in ("ortho", "ellipsoidal"))):
            raise ValueError(f"landmark {lid}: ground is terrain, {{ortho: m}} or {{ellipsoidal: m}}")
        origin = e.get("origin", "base_centre")
        if origin not in ("base_centre", "model"):
            raise ValueError(f"landmark {lid}: origin is base_centre or model")
        terrain = rep.get("terrain", "flatten")
        if terrain not in ("flatten", "none"):
            raise ValueError(f"landmark {lid}: replace.terrain is flatten or none")
        out.append({
            "id": lid, "name": str(e.get("name", lid)), "model": str(e["model"]), "variant": str(e.get("variant", "")),
            "lon": float(e["anchor"]["lon"]), "lat": float(e["anchor"]["lat"]),
            "heading_deg": float(e.get("heading_deg", 0.0)),
            "scale": float(e["scale"]) if "scale" in e else None,
            "fit_length_m": float(e["fit_length_m"]) if "fit_length_m" in e else None,
            "origin": origin, "ground": ground, "height_offset_m": float(e.get("height_offset_m", 0.0)),
            "footprint": str(rep.get("footprint", "auto")), "buffer_m": float(rep.get("buffer_m", 5.0)),
            "drop": sorted(set(drop)), "terrain": terrain,
            "visible_from_m": float(e.get("visible_from_m", 3000.0)),
            "license": str(e.get("license", "")), "attribution": str(e.get("attribution", "")),
            "source": str(e.get("source", "")), "rope_m": float(e.get("rope_m", "nan")),
        })
    return out


# --- models ---------------------------------------------------------------------------------------------------------
def find_blender() -> str | None:
    """FETCH_BLENDER, blender on PATH, or the newest Blender in Program Files."""
    if os.environ.get("FETCH_BLENDER"):
        return os.environ["FETCH_BLENDER"]
    if exe := shutil.which("blender"):
        return exe
    found = glob.glob(r"C:\Program Files\Blender Foundation\Blender *\blender.exe")
    return sorted(found, key=lambda p: [int(x) if x.isdigit() else x for x in Path(p).parent.name.split()[-1].split(".")])[-1] if found else None


BLENDER_SCRIPT = r"""
import bpy, sys
src, dst = sys.argv[sys.argv.index("--") + 1:][:2]
ext = src.lower().rsplit(".", 1)[-1]
if ext != "blend":
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if ext == "fbx": bpy.ops.import_scene.fbx(filepath=src)
    elif ext == "obj": bpy.ops.wm.obj_import(filepath=src)
    elif ext == "dae": bpy.ops.wm.collada_import(filepath=src)
bpy.ops.export_scene.gltf(filepath=dst, export_format="GLB", export_apply=True, export_yup=True,
                          export_cameras=False, export_lights=False)
"""


def prepare_model(src: Path, dst: Path, log, variant: str = "") -> str:
    """norm/landmarks/<id>.glb from the model file: a copy, a drawing or a Blender export. Skipped when up to date."""
    ext = src.suffix.lower()
    made_from = [src] + ([Path(modelkit.__file__), *src.parent.glob("*.json")] if ext == ".py" else [])
    if dst.exists() and dst.stat().st_mtime >= max(p.stat().st_mtime for p in made_from):
        return "up to date"
    dst.parent.mkdir(parents=True, exist_ok=True)
    if ext == ".py":
        return f"drawn, {modelkit.make(src, dst, variant).triangles} triangles"
    if ext == ".glb":
        shutil.copyfile(src, dst)
        return "copied"
    if ext == ".gltf":  # pack the JSON, its buffers and images into one GLB (the tiler serves single files)
        dst.write_bytes(pack_glb(src))
        return "packed"
    if ext not in BLENDER_FORMATS:
        raise ValueError(f"{src.name}: use .glb, .gltf, .py or one of {sorted(BLENDER_FORMATS)}")
    blender = find_blender()
    if not blender:
        raise RuntimeError(f"{src.name}: Blender is needed to convert {ext} files (install it, or set FETCH_BLENDER)")
    with tempfile.TemporaryDirectory() as td:
        script = Path(td) / "export.py"
        script.write_text(BLENDER_SCRIPT, encoding="utf-8")
        tmp = Path(td) / "model.glb"
        args = [blender, "-b"] + ([str(src)] if ext == ".blend" else ["--factory-startup"])
        args += ["--python", str(script), "--", str(src), str(tmp)]
        log(f"  converting {src.name} with Blender")
        p = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if p.returncode != 0 or not tmp.exists():
            raise RuntimeError(f"Blender could not export {src.name}:\n{(p.stdout + p.stderr)[-2000:]}")
        shutil.copyfile(tmp, dst)
    return "converted with Blender"


def _read_gltf(path: Path) -> tuple[dict, list[bytes]]:
    """The glTF JSON and its buffers, from a .glb or a .gltf (external or data: URIs)."""
    b = Path(path).read_bytes()
    if b[:4] == b"glTF":
        jl = struct.unpack_from("<I", b, 12)[0]
        doc = json.loads(b[20:20 + jl])
        bins, off = [], 20 + jl
        while off + 8 <= len(b):
            cl, ct = struct.unpack_from("<II", b, off)
            if ct == 0x004E4942:
                bins.append(b[off + 8:off + 8 + cl])
            off += 8 + cl
        buffers = []
        for i, buf in enumerate(doc.get("buffers", [])):
            buffers.append(bins[0] if i == 0 and "uri" not in buf and bins else _uri_bytes(path, buf.get("uri", "")))
        return doc, buffers
    doc = json.loads(b)
    return doc, [_uri_bytes(path, buf.get("uri", "")) for buf in doc.get("buffers", [])]


def _uri_bytes(base: Path, uri: str) -> bytes:
    if uri.startswith("data:"):
        return base64.b64decode(uri.split(",", 1)[1])
    from urllib.parse import unquote
    return (Path(base).parent / unquote(uri)).read_bytes()


def pack_glb(path: Path) -> bytes:
    """A .gltf with external files as one GLB: all buffers and images in the binary chunk."""
    doc, buffers = _read_gltf(path)
    blob = bytearray()
    views = []
    for i, data in enumerate(buffers):
        views.append(len(blob))
        blob += data
        blob += b"\0" * (-len(blob) % 4)
    for v in doc.get("bufferViews", []):
        v["byteOffset"] = v.get("byteOffset", 0) + views[v["buffer"]]
        v["buffer"] = 0
    for img in doc.get("images", []):
        if "uri" in img:
            data = _uri_bytes(path, img.pop("uri"))
            doc.setdefault("bufferViews", []).append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
            img["bufferView"] = len(doc["bufferViews"]) - 1
            img.setdefault("mimeType", "image/png" if data[:4] == b"\x89PNG" else "image/jpeg")
            blob += data
            blob += b"\0" * (-len(blob) % 4)
    doc["buffers"] = [{"byteLength": len(blob)}]
    js = json.dumps(doc, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))


_COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
_DTYPES = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}


def _node_matrix(n: dict) -> np.ndarray:
    if "matrix" in n:
        return np.array(n["matrix"], dtype=float).reshape(4, 4).T  # column-major
    t = np.array(n.get("translation", [0, 0, 0]), dtype=float)
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    s = np.array(n.get("scale", [1, 1, 1]), dtype=float)
    m = np.eye(4)
    m[:3, :3] = r * s
    m[:3, 3] = t
    return m


def model_points(path: Path) -> np.ndarray:
    """The model's vertices in its scene (node transforms applied), as (east, north, up): glTF (x, -z, y).
    Compressed geometry (Draco, meshopt) is not decoded: the corners of its accessor bounds stand in."""
    doc, buffers = _read_gltf(path)
    compressed = bool({"KHR_draco_mesh_compression", "EXT_meshopt_compression"} & set(doc.get("extensionsUsed", [])))
    acc, views, nodes, meshes = doc.get("accessors", []), doc.get("bufferViews", []), doc.get("nodes", []), doc.get("meshes", [])

    def positions(ai: int) -> np.ndarray:
        a = acc[ai]
        if compressed or "bufferView" not in a:
            lo, hi = np.array(a["min"], float), np.array(a["max"], float)
            return np.array([[x, y, z] for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])])
        v = views[a["bufferView"]]
        dt = np.dtype(_DTYPES[a["componentType"]])
        n, c = a["count"], _COMPONENTS[a["type"]]
        stride = v.get("byteStride") or dt.itemsize * c
        start = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        raw = np.frombuffer(buffers[v["buffer"]], dtype=np.uint8, count=stride * (n - 1) + dt.itemsize * c, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, shape=(n, dt.itemsize * c), strides=(stride, 1))
        p = np.ascontiguousarray(rows).view(dt).reshape(n, c).astype(float)
        if a.get("normalized") and dt != np.float32:
            p /= np.iinfo(dt).max
        return p

    pts = []

    def walk(ni: int, parent: np.ndarray) -> None:
        n = nodes[ni]
        m = parent @ _node_matrix(n)
        if "mesh" in n:
            for prim in meshes[n["mesh"]]["primitives"]:
                if "POSITION" in prim.get("attributes", {}):
                    p = positions(prim["attributes"]["POSITION"])
                    pts.append(p @ m[:3, :3].T + m[:3, 3])
        for c in n.get("children", []):
            walk(c, m)

    scenes = doc.get("scenes", [])
    roots = scenes[doc.get("scene", 0)]["nodes"] if scenes else range(len(nodes))
    for r in roots:
        walk(r, np.eye(4))
    if not pts:
        raise ValueError(f"{Path(path).name}: no mesh geometry")
    p = np.concatenate(pts)
    return np.column_stack([p[:, 0], -p[:, 2], p[:, 1]])


def placement(e: dict, pts: np.ndarray) -> dict:
    """Origin (model frame, east-north-up before scaling), scale and the model's bounds."""
    lo, hi = pts.min(axis=0), pts.max(axis=0)
    if e["origin"] == "base_centre":
        origin = np.array([(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, lo[2]])
    else:
        origin = np.zeros(3)
    if e["scale"] is not None:
        scale = e["scale"]
    elif e["fit_length_m"] is not None:
        scale = e["fit_length_m"] / max(hi[0] - lo[0], hi[1] - lo[1])
    else:
        scale = 1.0
    return {"origin": origin, "scale": float(scale), "min": lo, "max": hi}


def to_local(e: dict, pl: dict, pts: np.ndarray) -> np.ndarray:
    """Model points -> metres east / north of the anchor (true north) and up from the origin."""
    p = (pts - pl["origin"]) * pl["scale"]
    t = np.radians(e["heading_deg"])
    c, s = np.cos(t), np.sin(t)
    return np.column_stack([p[:, 0] * c + p[:, 1] * s, -p[:, 0] * s + p[:, 1] * c, p[:, 2]])


def model_footprint(path: Path):
    """The ground a model stands on, where its script says so (asset.extras.footprint: polygons of rings), or None."""
    polys = _read_gltf(path)[0].get("asset", {}).get("extras", {}).get("footprint")
    return shapely.MultiPolygon([(p[0], p[1:]) for p in polys]) if polys else None


def footprint(e: dict, pl: dict, pts: np.ndarray, base: Path, crs: str, own=None):
    """The replaced area in the workspace CRS `crs`: the model's own footprint or its outline (convex hull), grown by
    buffer_m, or a GeoJSON file."""
    to_work = Transformer.from_crs(config.GEO_CRS, crs, always_xy=True)
    if e["footprint"] != "auto":
        fc = json.loads((base / e["footprint"]).read_text(encoding="utf-8"))
        feats = fc.get("features", [fc]) if fc.get("type") == "FeatureCollection" else [fc]
        geoms = [shapely.geometry.shape(f.get("geometry", f)) for f in feats]
        g = shapely.union_all(geoms)
        return shapely.transform(g, lambda xy: np.column_stack(to_work.transform(xy[:, 0], xy[:, 1])))
    if own is not None:
        hull = shapely.transform(own, lambda xy: to_local(e, pl, np.column_stack([xy, np.zeros(len(xy))]))[:, :2])
    else:
        hull = shapely.MultiPoint(to_local(e, pl, pts)[:, :2]).convex_hull
    hull = hull.buffer(e["buffer_m"], quad_segs=4)
    # local tangent plane at the anchor (true north) -> lon/lat -> workspace CRS (grid north is not true north)
    aeqd = Transformer.from_crs(f"+proj=aeqd +lat_0={e['lat']} +lon_0={e['lon']} +datum=WGS84", crs,
                                always_xy=True)
    return shapely.transform(hull, lambda xy: np.column_stack(aeqd.transform(xy[:, 0], xy[:, 1])))


# --- the step -------------------------------------------------------------------------------------------------------
def _aoi_buffered(ws):
    fc = json.loads(ws.p("aoi.geojson").read_text(encoding="utf-8"))
    feats = fc["features"]
    f = next((f for f in feats if f.get("properties", {}).get("role") == "buffered"), feats[0])
    return shapely.geometry.shape(f["geometry"])


def config_path(ws) -> Path:
    """The landmarks file: FETCH_LANDMARKS, the one the workspace used last, or the region's default."""
    if os.environ.get("FETCH_LANDMARKS"):
        return Path(os.environ["FETCH_LANDMARKS"])
    last = (ws.manifest.get("build", {}).get("landmarks") or {}).get("config")
    if last and Path(last).exists():
        return Path(last)
    return region_path("landmarks", "landmarks.yaml") or Path("landmarks.yaml")


def flatten(dem: np.ndarray, transform, poly, target: float, margin: float = FLATTEN_MARGIN_M) -> tuple[int, float]:
    """Levels the DEM to `target` inside `poly`, blended back over `margin` metres (smoothstep). In place."""
    res = transform.a
    x0, y0, x1, y1 = poly.buffer(margin).bounds
    c0, c1 = max(0, int((x0 - transform.c) / res)), min(dem.shape[1], int(np.ceil((x1 - transform.c) / res)))
    r0, r1 = max(0, int((transform.f - y1) / res)), min(dem.shape[0], int(np.ceil((transform.f - y0) / res)))
    if c1 <= c0 or r1 <= r0:
        return 0, 0.0
    xs = transform.c + (np.arange(c0, c1) + 0.5) * res
    ys = transform.f - (np.arange(r0, r1) + 0.5) * res
    gx, gy = np.meshgrid(xs, ys)
    d = shapely.distance(shapely.points(gx.ravel(), gy.ravel()), poly).reshape(gx.shape)  # 0 inside
    w = weight(d, 0.0, margin)
    sub = dem[r0:r1, c0:c1]
    before = sub.copy()
    sub[:] = np.where(np.isfinite(sub), sub * (1 - w) + target * w, sub)
    change = np.abs(sub - before)
    return int((w > 0.999).sum()), float(np.nanmax(change)) if np.isfinite(change).any() else 0.0


def run(ws, log) -> dict:
    cfg = config_path(ws)
    if not cfg.exists():
        log(f"  no landmarks file ({cfg}): nothing to place")
        _write_layer(ws, [])
        return {"config": str(cfg), "landmarks": []}
    entries = load_config(cfg)
    aoi = _aoi_buffered(ws)
    to_work = Transformer.from_crs(config.GEO_CRS, ws.crs, always_xy=True)
    to_geo = Transformer.from_crs(ws.crs, config.GEO_CRS, always_xy=True)
    mine = [e for e in entries if aoi.contains(shapely.Point(e["lon"], e["lat"]))]
    log(f"  {len(entries)} landmarks in {cfg.name}, {len(mine)} in this workspace")

    orth_path, ell_path = ws.norm("dem_orthometric.tif"), ws.norm("dem_ellipsoidal.tif")
    with rasterio.open(orth_path) as src:
        orth = src.read(1).astype(float)
        transform, crs = src.transform, src.crs
    with rasterio.open(ell_path) as src:
        ell = src.read(1).astype(float)
    nodata = (orth == NODATA) | (ell == NODATA)
    orth[nodata] = np.nan
    undulation = ell - orth
    flattened = False

    def at(a: np.ndarray, x: float, y: float) -> float:
        c, r = int((x - transform.c) / transform.a), int((transform.f - y) / transform.a)
        return float(a[r, c]) if 0 <= r < a.shape[0] and 0 <= c < a.shape[1] else float("nan")

    rows, report = [], []
    for e in mine:
        src = (cfg.parent / e["model"]).resolve()
        if not src.exists():
            raise FileNotFoundError(f"landmark {e['id']}: model {src} not found")
        glb = ws.norm("landmarks") / f"{e['id']}.glb"
        how = prepare_model(src, glb, log, e["variant"])
        pts = model_points(glb)
        pl = placement(e, pts)
        fp = footprint(e, pl, pts, cfg.parent, ws.crs, model_footprint(glb))
        ax, ay = to_work.transform(e["lon"], e["lat"])
        und = at(undulation, ax, ay)
        if not np.isfinite(und):
            und = float(np.nanmedian(undulation))
        # height of the model's origin
        mask = rasterize([(fp, 1)], out_shape=orth.shape, transform=transform, fill=0, dtype="uint8").astype(bool)
        ground = float(np.nanmedian(orth[mask])) if mask.any() and np.isfinite(orth[mask]).any() else at(orth, ax, ay)
        g = e["ground"]
        if g == "terrain":
            base_ortho = ground if e["terrain"] == "flatten" else at(orth, ax, ay)
        elif "ortho" in g:
            base_ortho = float(g["ortho"])
        else:
            base_ortho = float(g["ellipsoidal"]) - und
        moved, max_dh = 0, 0.0
        if e["terrain"] == "flatten":
            moved, max_dh = flatten(orth, transform, fp, base_ortho)
            flattened = True
            if max_dh > MAX_FLATTEN_M:
                log(f"  WARNING {e['id']}: levelling moves the ground by up to {max_dh:.1f} m (check anchor, ground and footprint)")
        base_ell = base_ortho + und + e["height_offset_m"]
        size = (pl["max"] - pl["min"]) * pl["scale"]
        log(f"  {e['id']}: {how}, {len(pts)} vertices, {size[0]:.0f} x {size[1]:.0f} x {size[2]:.0f} m, "
            f"footprint {fp.area:.0f} m2, base {base_ortho + e['height_offset_m']:.2f} m (orthometric)"
            + (f", ground levelled ({moved * transform.a ** 2:.0f} m2, max |dh| {max_dh:.2f} m)" if e["terrain"] == "flatten" else ""))
        rows.append((e, pl, fp, base_ell, ws.rel(glb)))
        report.append({"id": e["id"], "model": ws.rel(glb), "conversion": how, "size_m": [round(float(v), 1) for v in size],
                       "footprint_m2": round(fp.area, 1), "base_ellipsoidal_m": round(base_ell, 3),
                       "levelled_max_dh_m": round(max_dh, 2)})

    _write_layer(ws, rows)
    if flattened:
        out_orth = np.where(nodata, NODATA, orth).astype("float32")
        out_ell = np.where(nodata, NODATA, orth + undulation).astype("float32")
        write_array_cog(out_orth, orth_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3,
                        overview_resampling="average")
        write_array_cog(out_ell, ell_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3,
                        overview_resampling="average")
    return {"config": str(cfg), "config_sha256": hashlib.sha256(cfg.read_bytes()).hexdigest(), "landmarks": report,
            "outputs": [f"{ws.rel(ws.db_path)}#landmarks"] + [r["model"] for r in report]
                       + (["norm/dem_orthometric.tif", "norm/dem_ellipsoidal.tif"] if flattened else [])}


FIELDS = ["id", "name", "model", "lon", "lat", "heading_deg", "scale", "origin_x", "origin_y", "origin_z",
          "min_x", "min_y", "min_z", "max_x", "max_y", "max_z", "base_ellipsoidal_m", "drop", "visible_from_m",
          "license", "attribution", "source", "rope_m"]


def _write_layer(ws, rows) -> None:
    """db layer `landmarks`: one footprint per landmark with its placement (the model frame is east-north-up
    metres before scaling: origin and bounds)."""
    ws.db_path.parent.mkdir(parents=True, exist_ok=True)
    cols = {k: [] for k in FIELDS}
    geoms = []
    for e, pl, fp, base_ell, model in rows:
        vals = {"id": e["id"], "name": e["name"], "model": model, "lon": e["lon"], "lat": e["lat"],
                "heading_deg": e["heading_deg"], "scale": pl["scale"],
                "origin_x": pl["origin"][0], "origin_y": pl["origin"][1], "origin_z": pl["origin"][2],
                "min_x": pl["min"][0], "min_y": pl["min"][1], "min_z": pl["min"][2],
                "max_x": pl["max"][0], "max_y": pl["max"][1], "max_z": pl["max"][2],
                "base_ellipsoidal_m": base_ell, "drop": ",".join(e["drop"]), "visible_from_m": e["visible_from_m"],
                "license": e["license"], "attribution": e["attribution"], "source": e["source"], "rope_m": e["rope_m"]}
        for k in FIELDS:
            cols[k].append(vals[k])
        geoms.append(shapely.to_wkb(shapely.MultiPolygon([fp]) if fp.geom_type == "Polygon" else fp))
    text = {"id", "name", "model", "drop", "license", "attribution", "source"}
    data = [np.array(cols[k], dtype=object if k in text else float) for k in FIELDS]
    R.write(ws.db_path, geometry=np.array(geoms, dtype=object), field_data=data, fields=FIELDS, layer="landmarks",
            driver="GPKG", geometry_type="MultiPolygon", crs=ws.crs, promote_to_multi=True)


def load_footprints(ws):
    """(footprints, drop lists) from the db layer, for the landcover step."""
    from .rasters import load_layer
    g, f = load_layer(ws.db_path, "landmarks")
    return g, [str(d).split(",") for d in f.get("drop", [])]
