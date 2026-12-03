"""Build the building and road texture sets in assets/textures for spain-tiler.

Sources: ambientCG materials (https://ambientcg.com), CC0 1.0. They are downloaded once to a cache folder:
  https://ambientcg.com/get?file=<AssetId>_1K-JPG.zip

Usage (from the repository root, with the project venv):
  .venv\\Scripts\\python tools\\import_textures.py [--cache .cache/ambientcg] [--out assets/textures]

What it does, so the tiler only has to map UVs in metres:
  * bakes the normal map and ambient occlusion into the colour (the Godot loader reads base colour only),
  * scales every material to its real size and tiles it over a canvas of whole metres, so the result repeats seamlessly,
  * composes facades: wall material + windows (recess shadow, frame, glass, roller blinds or shutters, sill) laid out in
    bays and floors, so one texture repeat is `bay_m * bays` wide and `floor_m * floors` tall,
  * writes textures.json: the texture sets, their real sizes and average colours (for the untextured distant boxes), and the
    rules that pick a facade and a roof from the OSM building type and footprint area.
"""
import argparse
import io
import json
import math
import urllib.request
import warnings
import zipfile
from pathlib import Path

import numpy as np
import rasterio
from rasterio.enums import Resampling
from rasterio.errors import NotGeoreferencedWarning
from rasterio.io import MemoryFile

warnings.filterwarnings("ignore", category=NotGeoreferencedWarning)

PPM = 96  # output pixels per metre (facades); a 1 m window is 96 px

# ambientCG materials: real size (metres) covered by one copy of the source texture (width, height).
MATERIALS = {
    "Plaster002": {"size_m": [2.0, 2.0], "use": "whitewashed lime plaster"},
    "Bricks051": {"size_m": [1.0, 1.0], "use": "Spanish exposed brick (24 cm bricks, 6 cm courses)"},
    "Bricks075A": {"size_m": [4.0, 2.0], "use": "granite rubble masonry, Sierra de Guadarrama villages"},
    "CorrugatedSteel005": {"size_m": [2.0, 2.0], "use": "industrial cladding"},
    "RoofingTiles014B": {"size_m": [4.0, 4.0], "use": "clay tiles (teja), weathered"},
    "Concrete034": {"size_m": [4.0, 2.0], "use": "flat concrete roofs, concrete roads, bridge decks"},
    "Asphalt024A": {"size_m": [2.0, 2.0], "use": "asphalt roads"},
    "PavingStones070": {"size_m": [2.0, 2.0], "use": "granite setts: pedestrian streets, village cores"},
    "Ground054": {"size_m": [4.0, 4.0], "use": "granitic sand tracks"},
}

# Facades: wall material, colour multiplier (sRGB, applied to the material), layout, window style.
#   bays x floors windows per texture repeat; each window is centred in its bay.
FACADES = {
    "plaster_white": {"material": "Plaster002", "tint": [1.0, 0.99, 0.96], "bay_m": 4.0, "bays": 2, "floor_m": 3.0, "floors": 2,
                      "window": {"style": "shutters", "w": 1.0, "h": 1.3, "sill": 0.95, "frame": [236, 234, 226],
                                 "shutter": [[62, 92, 62], [105, 72, 44], [62, 92, 62], [70, 88, 110]]}},
    "plaster_cream": {"material": "Plaster002", "tint": [0.98, 0.90, 0.74], "bay_m": 4.0, "bays": 2, "floor_m": 3.0, "floors": 2,
                      "window": {"style": "blinds", "w": 1.2, "h": 1.35, "sill": 0.9, "frame": [238, 238, 236],
                                 "blind": [205, 200, 188], "blind_open": [0.15, 0.55, 0.3, 0.85]}},
    "granite_village": {"material": "Bricks075A", "tint": [1.0, 1.0, 1.0], "bay_m": 4.0, "bays": 2, "floor_m": 3.0, "floors": 2,
                        "window": {"style": "wood", "w": 0.9, "h": 1.15, "sill": 1.0, "frame": [92, 62, 38],
                                   "lintel": [196, 190, 176]}},
    "brick_apartments": {"material": "Bricks051", "tint": [1.0, 1.0, 1.0], "bay_m": 3.5, "bays": 2, "floor_m": 3.0, "floors": 2,
                         "window": {"style": "blinds", "w": 1.5, "h": 1.4, "sill": 0.9, "frame": [200, 202, 204],
                                    "blind": [190, 186, 176], "blind_open": [0.6, 0.2, 0.4, 0.0], "slab": [214, 210, 200]}},
    "metal_industrial": {"material": "CorrugatedSteel005", "tint": [0.95, 0.97, 1.0], "bay_m": 4.0, "bays": 1, "floor_m": 4.0,
                         "floors": 1, "window": None},
    "plaster_plain": {"material": "Plaster002", "tint": [0.97, 0.95, 0.90], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1,
                      "window": None},
    "granite_plain": {"material": "Bricks075A", "tint": [1.0, 1.0, 1.0], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1,
                      "window": None},
}

# Roofs: material, size of one texture repeat, and the roof shapes the tiler builds with it.
#   shapes: weighted list (picked by a hash of osm_id) of flat / gabled / hipped / skillion; OSM roof:shape wins when tagged.
#   pitch_deg: slope of pitched roofs; max_rise_m caps the ridge height on wide buildings (the pitch is lowered instead).
ROOFS = {
    "clay_tile": {"material": "RoofingTiles014B", "size_m": [4.0, 4.0], "tint": [1.0, 0.97, 0.95],
                  "shapes": ["hipped", "gabled", "gabled"], "pitch_deg": 24, "max_rise_m": 5.0},
    "concrete_flat": {"material": "Concrete034", "size_m": [4.0, 4.0], "tint": [0.92, 0.92, 0.92],
                      "shapes": ["flat"], "pitch_deg": 0, "max_rise_m": 0.0},
    "metal_sheet": {"material": "CorrugatedSteel005", "size_m": [4.0, 4.0], "tint": [0.85, 0.87, 0.9],
                    "shapes": ["gabled"], "pitch_deg": 10, "max_rise_m": 3.0},
}
# Road surfaces: textures repeat in metres (u across the road, v along it). Markings are geometry, not texture.
ROAD_SURFACES = {
    "asphalt": {"material": "Asphalt024A", "size_m": [4.0, 4.0], "tint": [0.92, 0.92, 0.93]},
    "setts": {"material": "PavingStones070", "size_m": [4.0, 4.0], "tint": [1.0, 1.0, 1.0]},
    "concrete": {"material": "Concrete034", "size_m": [4.0, 4.0], "tint": [0.9, 0.9, 0.9]},
    "dirt": {"material": "Ground054", "size_m": [4.0, 4.0], "tint": [0.93, 0.92, 0.9]},
}
# First matching rule wins: OSM surface=* when tagged, then highway=*. "*" matches anything.
ROAD_RULES = [
    {"surface": ["paving_stones", "sett", "cobblestone", "unhewn_cobblestone", "paving_stones:30"], "use": "setts"},
    {"surface": ["concrete", "concrete:plates", "concrete:lanes"], "use": "concrete"},
    {"surface": ["unpaved", "dirt", "ground", "compacted", "fine_gravel", "gravel", "sand", "earth", "grass", "mud",
                 "pebblestone", "rock"], "use": "dirt"},
    {"surface": ["asphalt", "paved", "chipseal"], "use": "asphalt"},
    {"highway": ["pedestrian"], "use": "setts"},
    {"highway": ["track", "path", "bridleway"], "use": "dirt"},
    {"highway": ["*"], "use": "asphalt"},
]
# Painted lines (on asphalt and concrete only): edges = solid edge lines, centre = dashed centre line.
ROAD_MARKINGS = {
    "line_width_m": 0.15, "edge_inset_m": 0.3, "dash_m": 3.5, "gap_m": 9.0, "end_trim_m": 5.0,
    "color_linear": [0.80, 0.80, 0.78],
    "by_highway": {"motorway": ["edges", "centre"], "trunk": ["edges", "centre"], "primary": ["edges", "centre"],
                   "secondary": ["edges", "centre"], "tertiary": ["edges", "centre"], "motorway_link": ["edges"],
                   "trunk_link": ["edges"], "primary_link": ["edges"], "secondary_link": ["edges"],
                   "tertiary_link": ["edges"]},
    "min_width_m": 5.0,
}

# Pitched roofs need a roughly rectangular footprint: footprint area / minimum-area-rectangle area at least this.
MIN_RECTANGULARITY = 0.6

# First matching rule wins. A rule matches on the OSM building=* type and the footprint area. facades/roofs are
# weighted lists (repeat an entry to weight it); the tiler picks by a hash of osm_id, so the choice is stable.
# Buildings lower than min_windows_height_m get the facade's plain variant (no half windows on sheds).
RULES = [
    {"types": ["industrial", "warehouse", "factory", "manufacture", "hangar", "transformer_tower", "service"],
     "facades": ["metal_industrial"], "roofs": ["metal_sheet"]},
    {"types": ["apartments", "school", "public", "commercial", "retail", "office", "hospital", "hotel", "civic"],
     "facades": ["brick_apartments", "plaster_cream"], "roofs": ["concrete_flat"]},
    {"types": ["church", "chapel", "cathedral", "ruins", "wall"], "facades": ["granite_plain"], "roofs": ["clay_tile"]},
    {"types": ["shed", "garage", "garages", "barn", "farm_auxiliary", "stable", "hut", "cabin", "roof", "cowshed"],
     "facades": ["granite_plain", "plaster_plain"], "roofs": ["clay_tile", "clay_tile", "metal_sheet"]},
    {"types": ["*"], "min_area_m2": 1500, "facades": ["metal_industrial"], "roofs": ["metal_sheet"]},
    {"types": ["*"], "min_area_m2": 600, "facades": ["brick_apartments", "plaster_cream"], "roofs": ["concrete_flat"]},
    {"types": ["*"], "facades": ["plaster_white", "plaster_white", "plaster_cream", "granite_village"], "roofs": ["clay_tile"]},
]
PLAIN = {"plaster_white": "plaster_plain", "plaster_cream": "plaster_plain", "granite_village": "granite_plain",
         "brick_apartments": "plaster_plain"}
MIN_WINDOWS_HEIGHT_M = 3.5


# --- image helpers (arrays are float32, bands x height x width, sRGB 0..255) -------------------------------------------
def srgb_to_linear(c):
    c = np.asarray(c, dtype=np.float64) / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def resize(img, h, w):
    with MemoryFile() as mem:
        with mem.open(driver="GTiff", width=img.shape[2], height=img.shape[1], count=img.shape[0], dtype="float32") as d:
            d.write(img.astype(np.float32))
        with mem.open() as d:
            return d.read(out_shape=(img.shape[0], h, w), resampling=Resampling.average if h < img.shape[1] else Resampling.bilinear)


def read_jpg(data):
    with MemoryFile(data) as mem, mem.open() as src:
        return src.read().astype(np.float32)


def write_jpg(img, path, quality=88):
    img = np.clip(np.rint(img[:3]), 0, 255).astype(np.uint8)
    with rasterio.open(path, "w", driver="JPEG", width=img.shape[2], height=img.shape[1], count=3, dtype="uint8",
                       quality=quality) as dst:
        dst.write(img)
    for aux in path.parent.glob(path.name + ".aux.xml"):
        aux.unlink()


def download(asset, cache):
    cache.mkdir(parents=True, exist_ok=True)
    z = cache / f"{asset}_1K-JPG.zip"
    if not z.exists():
        url = f"https://ambientcg.com/get?file={asset}_1K-JPG.zip"
        print("download", url)
        req = urllib.request.Request(url, headers={"User-Agent": "spain-tiler-asset-import"})
        with urllib.request.urlopen(req, timeout=120) as r:
            z.write_bytes(r.read())
    return z


def load_material(asset, cache):
    """Colour with the normal map and AO baked in (light from the upper left, like a sunny afternoon facade)."""
    with zipfile.ZipFile(download(asset, cache)) as zf:
        names = zf.namelist()
        pick = lambda suffix: next((n for n in names if n.endswith(suffix)), None)
        col = read_jpg(zf.read(pick("_Color.jpg")))
        nrm = read_jpg(zf.read(pick("_NormalGL.jpg"))) if pick("_NormalGL.jpg") else None
        ao = read_jpg(zf.read(pick("_AmbientOcclusion.jpg"))) if pick("_AmbientOcclusion.jpg") else None
    lin = srgb_to_linear(col)
    shade = np.ones(col.shape[1:], dtype=np.float64)
    if nrm is not None:
        n = nrm / 127.5 - 1.0
        n /= np.maximum(np.linalg.norm(n, axis=0), 1e-6)
        light = np.array([-0.35, 0.45, 0.82])
        light /= np.linalg.norm(light)
        lam = np.clip(np.tensordot(light, n, axes=1), 0, 1)  # NormalGL: +y is up in the image
        shade *= lam / max(lam.mean(), 1e-6)
        shade = 1.0 + 0.6 * (shade - 1.0)  # keep it subtle: the engine lights the wall as a whole
    if ao is not None:
        shade *= (ao[0] / 255.0) ** 0.6
    lin = lin * shade[None]
    out = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * np.power(np.clip(lin, 0, None), 1 / 2.4) - 0.055) * 255.0
    return out.astype(np.float32)


def tiled(src, size_m, canvas_m, ppm, tint):
    """Canvas of canvas_m (w, h) metres at ppm, filled with copies of src (covering size_m each)."""
    for c, s in zip(canvas_m, size_m):
        ratio = c / s
        if abs(ratio - round(ratio)) > 1e-6:
            raise ValueError(f"canvas {canvas_m} m is not a whole number of repeats of {size_m} m")
    tw, th = int(round(size_m[0] * ppm)), int(round(size_m[1] * ppm))
    tile = resize(src, th, tw)
    nx, ny = int(round(canvas_m[0] / size_m[0])), int(round(canvas_m[1] / size_m[1]))
    img = np.tile(tile, (1, ny, nx))
    return img * np.asarray(tint, dtype=np.float32)[:, None, None]


def rect(img, x0, y0, x1, y1, color, alpha=1.0):
    """Fill [x0, x1) x [y0, y1) (pixels, clipped) with a colour, optionally blended."""
    h, w = img.shape[1:]
    x0, x1 = max(0, int(round(x0))), min(w, int(round(x1)))
    y0, y1 = max(0, int(round(y0))), min(h, int(round(y1)))
    if x0 >= x1 or y0 >= y1:
        return
    c = np.asarray(color, dtype=np.float32)[:, None, None]
    img[:3, y0:y1, x0:x1] = img[:3, y0:y1, x0:x1] * (1 - alpha) + c * alpha


def draw_window(img, cx, top, spec, rng, ppm):
    """One window, centred at cx (px), top edge at `top` (px)."""
    m = lambda v: v * ppm
    w, h = m(spec["w"]), m(spec["h"])
    x0, x1, y0, y1 = cx - w / 2, cx + w / 2, top, top + h
    style = spec["style"]
    if style == "wood" and "lintel" in spec:  # granite lintel block above the opening
        rect(img, x0 - m(0.15), y0 - m(0.25), x1 + m(0.15), y0, spec["lintel"], 0.9)
        rect(img, x0 - m(0.15), y0 - m(0.03), x1 + m(0.15), y0, [40, 36, 30], 0.35)
    # opening: the reveal (wall thickness) is in shadow at the top and left
    rect(img, x0, y0, x1, y1, [70, 66, 60])
    rect(img, x0, y0, x1, y0 + m(0.12), [30, 28, 26], 0.7)
    rect(img, x0, y0, x0 + m(0.07), y1, [40, 38, 34], 0.6)
    # frame and glass, set back inside the reveal
    fi = m(0.07)
    fx0, fx1, fy0, fy1 = x0 + fi, x1 - fi * 0.6, y0 + fi * 1.4, y1 - fi * 0.4
    rect(img, fx0, fy0, fx1, fy1, spec["frame"])
    ft = m(0.055)
    gx0, gx1, gy0, gy1 = fx0 + ft, fx1 - ft, fy0 + ft, fy1 - ft
    # glass: dark, slightly blue, with a sky reflection fading down
    gh = int(round(gy1 - gy0))
    for i in range(max(gh, 1)):
        t = i / max(gh - 1, 1)
        rect(img, gx0, gy0 + i, gx1, gy0 + i + 1, [58 - 30 * t, 70 - 34 * t, 84 - 38 * t])
    # diagonal highlight
    for i in range(int(m(0.25))):
        rect(img, gx0 + m(0.1) + i, gy0 + i * 1.6, gx0 + m(0.16) + i, gy0 + i * 1.6 + 2, [150, 165, 180], 0.25)
    mid = (gx0 + gx1) / 2
    rect(img, mid - ft / 2, gy0, mid + ft / 2, gy1, spec["frame"])  # mullion: two casements
    if style == "blinds":
        open_frac = rng.choice(spec["blind_open"])
        bh = (gy1 - gy0) * (1 - open_frac)
        rect(img, gx0, gy0, gx1, gy0 + bh, spec["blind"])
        for y in np.arange(gy0, gy0 + bh, m(0.045)):
            rect(img, gx0, y, gx1, y + 1, [120, 116, 108], 0.5)
        rect(img, gx0, gy0 + bh - 2, gx1, gy0 + bh, [90, 86, 80], 0.8)
        rect(img, fx0, fy0 - m(0.16), fx1, fy0, [160, 156, 148], 0.8)  # blind box
    if style == "shutters":  # two wooden leaves, open against the wall
        c = spec["shutter"][rng.integers(len(spec["shutter"]))]
        sw = (x1 - x0) / 2
        for sx0 in (x0 - sw - m(0.02), x1 + m(0.02)):
            rect(img, sx0 + m(0.04), y0 + m(0.04), sx0 + sw + m(0.04), y1 + m(0.04), [0, 0, 0], 0.25)  # shadow
            rect(img, sx0, y0, sx0 + sw, y1, c)
            for y in np.arange(y0 + m(0.06), y1 - m(0.04), m(0.06)):
                rect(img, sx0 + m(0.04), y, sx0 + sw - m(0.04), y + 2, [c[0] * 0.6, c[1] * 0.6, c[2] * 0.6], 0.7)
    # sill, with its shadow on the wall
    rect(img, x0 - m(0.06), y1, x1 + m(0.06), y1 + m(0.06), [214, 208, 196])
    rect(img, x0 - m(0.06), y1 + m(0.06), x1 + m(0.06), y1 + m(0.12), [0, 0, 0], 0.25)


def make_facade(name, spec, materials, rng):
    canvas = [spec["bay_m"] * spec["bays"], spec["floor_m"] * spec["floors"]]
    mat = MATERIALS[spec["material"]]
    img = tiled(materials[spec["material"]], mat["size_m"], canvas, PPM, spec["tint"])
    win = spec.get("window")
    if win:
        for f in range(spec["floors"]):
            floor_top = (spec["floors"] - 1 - f) * spec["floor_m"] * PPM  # image row 0 is the top
            floor_bottom = floor_top + spec["floor_m"] * PPM
            if "slab" in win:  # floor slab band at the bottom of each floor
                rect(img, 0, floor_bottom - 0.22 * PPM, img.shape[2], floor_bottom, win["slab"], 0.95)
                rect(img, 0, floor_bottom, img.shape[2], floor_bottom + 0.05 * PPM, [0, 0, 0], 0.2)
            for b in range(spec["bays"]):
                cx = (b + 0.5) * spec["bay_m"] * PPM
                top = floor_bottom - (win["sill"] + win["h"]) * PPM
                draw_window(img, cx, top, win, rng, PPM)
    return img, canvas


def average_linear(img):
    return [round(float(v), 4) for v in srgb_to_linear(img[:3].reshape(3, -1).mean(axis=1))]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", default=Path(".cache/ambientcg"), type=Path, help="download cache for the ambientCG zips")
    ap.add_argument("--out", default=Path("assets/textures"), type=Path)
    ap.add_argument("--seed", default=7, type=int)
    args = ap.parse_args()
    out = args.out
    (out / "facades").mkdir(parents=True, exist_ok=True)
    (out / "roofs").mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(args.seed)

    materials = {a: load_material(a, args.cache) for a in MATERIALS}
    manifest = {
        "version": 1,
        "source": {"name": "ambientCG", "url": "https://ambientcg.com", "license": "CC0 1.0 Universal (public domain dedication)",
                   "materials": {a: {"url": f"https://ambientcg.com/a/{a}", **v} for a, v in MATERIALS.items()}},
        "facades": {},
        "roofs": {},
        "plain_variant": PLAIN,
        "min_windows_height_m": MIN_WINDOWS_HEIGHT_M,
        "min_rectangularity": MIN_RECTANGULARITY,
        "rules": RULES,
        "road_surfaces": {},
        "road_rules": ROAD_RULES,
        "road_markings": ROAD_MARKINGS,
    }
    for name, spec in FACADES.items():
        img, canvas = make_facade(name, spec, materials, rng)
        f = out / "facades" / f"{name}.jpg"
        write_jpg(img, f)
        manifest["facades"][name] = {"file": f"facades/{name}.jpg", "size_m": canvas, "bay_m": spec["bay_m"],
                                     "floor_m": spec["floor_m"], "windows": spec.get("window") is not None,
                                     "material": spec["material"], "avg_color_linear": average_linear(img)}
        print(f"facade {name:17s} {img.shape[2]}x{img.shape[1]} px  {canvas[0]:.1f} x {canvas[1]:.1f} m  {f.stat().st_size // 1024} KB")
    roof_ppm = 96
    for name, spec in ROOFS.items():
        mat = MATERIALS[spec["material"]]
        img = tiled(materials[spec["material"]], mat["size_m"], spec["size_m"], roof_ppm, spec["tint"])
        f = out / "roofs" / f"{name}.jpg"
        write_jpg(img, f)
        manifest["roofs"][name] = {"file": f"roofs/{name}.jpg", "size_m": spec["size_m"], "material": spec["material"],
                                   "shapes": spec["shapes"], "pitch_deg": spec["pitch_deg"], "max_rise_m": spec["max_rise_m"],
                                   "avg_color_linear": average_linear(img)}
        print(f"roof   {name:17s} {img.shape[2]}x{img.shape[1]} px  {spec['size_m'][0]:.1f} x {spec['size_m'][1]:.1f} m  {f.stat().st_size // 1024} KB")
    (out / "roads").mkdir(parents=True, exist_ok=True)
    for name, spec in ROAD_SURFACES.items():
        mat = MATERIALS[spec["material"]]
        img = tiled(materials[spec["material"]], mat["size_m"], spec["size_m"], roof_ppm, spec["tint"])
        f = out / "roads" / f"{name}.jpg"
        write_jpg(img, f)
        manifest["road_surfaces"][name] = {"file": f"roads/{name}.jpg", "size_m": spec["size_m"], "material": spec["material"],
                                           "avg_color_linear": average_linear(img)}
        print(f"road   {name:17s} {img.shape[2]}x{img.shape[1]} px  {spec['size_m'][0]:.1f} x {spec['size_m'][1]:.1f} m  {f.stat().st_size // 1024} KB")
    for rule in ROAD_RULES:
        assert rule["use"] in ROAD_SURFACES, rule
    for rule in RULES:
        for k in rule["facades"]:
            assert k in FACADES, k
        for k in rule["roofs"]:
            assert k in ROOFS, k
    (out / "textures.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    (out / "LICENSE.txt").write_text(
        "Building and road textures composed by tools/import_textures.py from ambientCG materials (https://ambientcg.com),\n"
        "licensed CC0 1.0 Universal (public domain dedication). Windows, shutters and blinds are drawn by the script.\n\n"
        + "\n".join(f"  {a}: https://ambientcg.com/a/{a}" for a in MATERIALS) + "\n",
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
