"""Where the sea meets the land, and what colour it has: the sea floor rises to the coast (into the elevation models), the sand that low
tide bares looks like wet sand (into the photo), and norm/sea/sea.json with a picture of the water's own colour for clients
(tools/pipeline.py puts the folder into the tileset; docs/guide/water.md).

  floor     The elevation models end at the coastline, and the bathymetry (115 m) knows nothing of the last hundred metres. Off a beach the
            floor falls slowly (BEACH_SLOPE), off rocks steeply, in front of quays and moles at once. Never above what the land beside it has.
  photo     The aerial photo shows the water over that sand. What lies above LOW_TIDE_M gets the colour of the beach behind it, wet.
  colours   The photo again (the area's, and around it the satellite's in the same tone), without surf, boats and glitter: it shows
            sand, rock and seagrass through the shallows and the brown water of rivers.
"""
from __future__ import annotations

import json
import shutil

import numpy as np
import pyproj
import rasterio
from PIL import Image
from rasterio.features import rasterize
from rasterio.transform import Affine
from rasterio.warp import Resampling, reproject
from rasterio.windows import Window
from scipy import ndimage

from .. import config
from .horizon import GAMMA, TONE
from .plane import plane_grid
from .rasters import build_vrt, write_array_cog, write_cog
from .sea import load_sea

BEACH_SLOPE = 0.02          # Iris' surf breaks over the same slope (ocean.gdshader, beach_slope)
ROCK_SLOPE = 0.22
SAND, BUILT, ROAD, WATER = 10, 7, 8, 1
NODATA = -9999.0
LOW_TIDE_M = -2.6           # the lowest spring tides of the Atlantic coast, a little lower
PAINT_CELL_M = 1.0
COLOUR_CELL_M = 3.0
AROUND_M = 3500.0           # the picture goes on past the area
BEYOND_COAST_M = 60.0       # the water's colour goes on under the land's edge


def coast_profile(away: np.ndarray, top: np.ndarray, sand: np.ndarray, wall: np.ndarray, floor: np.ndarray) -> np.ndarray:
    """Height of the sea floor `away` metres off the coast, where the land is `top` high. sand, wall: 0..1, what the coast is made of
    (the rest is rock). floor: what is known of the floor; nothing is lower, and quays stand in that depth."""
    edge = np.clip(top, -0.3, 1.5)
    beach = edge * np.exp(-away / 12.0) - BEACH_SLOPE * away
    rock = np.minimum(edge, 0.6) * np.exp(-away / 3.0) - ROCK_SLOPE * away
    natural = sand * beach + (1.0 - sand) * rock
    # beyond the slope the known floor takes over softly
    natural = np.maximum(natural, floor)
    return np.where(wall > 0.5, floor, natural).astype("float32")


def without_bright(rgb: np.ndarray, sea: np.ndarray, cell: float) -> np.ndarray:
    """The water's colour without what floats on it or breaks: surf, boats and their wakes, glitter. rgb: (3, h, w) 0..255, sea: bool."""
    light = rgb.max(axis=0)
    white = rgb.min(axis=0)
    # (the water around, from every third cell: a fine picture would take minutes)
    few = np.where(sea, light, 255)[::3, ::3]
    usual = ndimage.percentile_filter(few, 25, size=max(3, int(round(15.0 / cell)) | 1))
    usual = np.repeat(np.repeat(usual, 3, axis=0), 3, axis=1)[:light.shape[0], :light.shape[1]]
    # white and grey things: much lighter than the water around, or hardly any colour and light
    odd = sea & ((light > usual + 26) | ((white > 140) & (light - white < 40)))
    odd = ndimage.binary_dilation(odd, iterations=max(1, int(round(3.0 / cell)))) & sea
    # the cells along the edge show the quay as well
    inside = ndimage.binary_erosion(sea, iterations=max(1, int(round(5.0 / cell))), border_value=1)
    return spread_over(rgb, inside & ~odd, sea, 6.0 / cell)


def broad(a: np.ndarray, sigma: float) -> np.ndarray:
    """A wide gaussian blur, worked out on a coarser picture."""
    step = max(1, int(sigma // 8))
    if step == 1:
        return ndimage.gaussian_filter(a, sigma)
    h, w = a.shape
    padded = np.pad(a, ((0, -h % step), (0, -w % step)), mode="edge")
    small = padded.reshape(padded.shape[0] // step, step, padded.shape[1] // step, step).mean(axis=(1, 3))
    return ndimage.zoom(ndimage.gaussian_filter(small, sigma / step), step, order=1, grid_mode=True, mode="nearest")[:h, :w]


def spread_over(rgb: np.ndarray, known: np.ndarray, wanted: np.ndarray, sigma: float) -> np.ndarray:
    """Fills `wanted` cells that are not `known` with the colours around them."""
    out = rgb.astype("float32").copy()
    if not known.any():
        return out
    todo = wanted & ~known
    near = ndimage.distance_transform_edt(~known, return_distances=False, return_indices=True)
    for c in range(out.shape[0]):
        filled = out[c][tuple(near)]
        out[c] = np.where(todo, ndimage.gaussian_filter(filled, max(sigma, 1.0)), out[c])
    return out


def _floor(ws, sea, log) -> tuple[dict, np.ndarray]:
    orth_path, ell_path = ws.norm("dem_orthometric.tif"), ws.norm("dem_ellipsoidal.tif")
    with rasterio.open(orth_path) as ds:
        orth, transform, crs, px = ds.read(1), ds.transform, ds.crs, ds.res[0]
    with rasterio.open(ell_path) as ds:
        ell = ds.read(1)
    known = (orth != NODATA) & (ell != NODATA)
    wet = rasterize(((g, 1) for g in sea), out_shape=orth.shape, transform=transform, dtype="uint8") > 0
    wet &= known
    # cells on the coastline that lie half way down to the sea's flat floor: left alone they are pits along the old water line
    wet |= known & (orth < -0.3) & ndimage.binary_dilation(wet, iterations=2)
    land = known & ~wet
    if not land.any():
        return {"coast": 0}, wet
    classes = np.zeros(orth.shape, "uint8")
    with rasterio.open(ws.norm("landcover.tif")) as lc:
        reproject(rasterio.band(lc, 1), classes, dst_transform=transform, dst_crs=crs, resampling=Resampling.mode)
    away, (iy, ix) = ndimage.distance_transform_edt(~land, sampling=px, return_indices=True)
    near = wet & (away < 400.0)
    # what the coast is made of within a few cells, not in one
    share = lambda mask: np.divide(ndimage.uniform_filter((mask & land).astype("float32"), 5), np.maximum(ndimage.uniform_filter(land.astype("float32"), 5), 1e-3))
    sand, wall = share(classes == SAND)[iy, ix], share(np.isin(classes, (BUILT, ROAD)))[iy, ix]
    # (a ramp or a hut on a beach makes no quay of it)
    along = ndimage.gaussian_filter(np.where(near, sand, 0.0), 60.0 / px) / np.maximum(ndimage.gaussian_filter(near.astype("float32"), 60.0 / px), 1e-3)
    sand = np.where(near, np.clip(np.maximum(sand, along * 1.6 - 0.15), 0, 1), 0.0)
    wall = np.where(sand > 0.35, 0.0, wall)
    top = ndimage.minimum_filter(np.where(land, orth, 99.0), 3)[iy, ix]
    before = np.minimum(orth, config.SEA_FLOOR_MAX_M)
    made = np.where(near, coast_profile(away - px / 2, top, sand, wall, before), orth)
    made = np.where(near, np.minimum(made, np.maximum(top, -0.3)), made)
    ell = np.where(near, ell + (made - orth), ell)
    for a, path in ((made, orth_path), (ell, ell_path)):
        write_array_cog(np.where(known, a, NODATA).astype("float32"), path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3,
                        overview_resampling="average")
    bared = near & (made > LOW_TIDE_M)
    log(f"  sea floor up to the coast: {float(bared.sum()) * px * px / 1e4:.1f} ha between high and low water, {float((bared & (sand > 0.5)).sum()) * px * px / 1e4:.1f} of sand")
    # what of the photo may be painted: also the beach beside that water, where its surf lay that day
    beside, (sy, sx) = ndimage.distance_transform_edt(~wet, sampling=px, return_indices=True)
    paint = np.where(land & (beside < 90.0) & (orth < 3.0) & (classes != BUILT) & (classes != ROAD), sand[sy, sx], np.where(bared, sand, 0.0))
    return {"bared_ha": round(float(bared.sum()) * px * px / 1e4, 2), "sand_ha": round(float((bared & (sand > 0.5)).sum()) * px * px / 1e4, 2),
            "_sand": (paint.astype("float32"), made.astype("float32"), (classes == SAND) & land, beside < 45.0, transform)}, wet


def _paint(ws, what: tuple, path, log) -> int:
    """Wet sand for a photo of what low tide bares."""
    sand, height, dry, by_water, grid = what
    if not (sand > 0.3).any() or not dry.any():
        return 0
    patches = []
    folder = ws.norm("sea_paint")
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir()
    with rasterio.open(path) as photo:
        px, crs = photo.res[0], photo.crs
        # the beach's own colour, place by place
        small = np.zeros((3, *dry.shape), "float32")
        for c in range(3):
            reproject(rasterio.band(photo, c + 1), small[c], dst_transform=grid, dst_crs=crs, resampling=Resampling.average)
        sandy = dry & (small[0] - small[2] > 24.0) # (no surf, no water: white or bluish, as no sand is)
        if sandy.sum() < 20:
            sandy = dry
        usual = np.median(small[:, sandy], axis=1)

        def around(where, otherwise):
            """The colour there, place by place; `otherwise` far from any of it."""
            total, weight = np.zeros_like(small), np.zeros(dry.shape, "float32")
            for sigma, part in ((12.0, 1.0), (40.0, 0.02)):
                weight += part * ndimage.gaussian_filter(where.astype("float32"), sigma)
                total += part * np.stack([ndimage.gaussian_filter(np.where(where, s, 0.0), sigma) for s in small])
            return np.where(weight > 1e-5, total / np.maximum(weight, 1e-5), otherwise)
        beach = around(sandy, usual[:, None, None])
        # a photo taken at low tide has wet sand beside the water already: nothing farther down may be lighter
        edge = around(sandy & by_water, beach)
        k = int(round(512 * max(1.0, 0.25 / px)))
        cells = k * px / grid.a
        for r in range(0, photo.height, k):
            for c in range(0, photo.width, k):
                box = (int(r * px / grid.a), int((r + k) * px / grid.a) + 1, int(c * px / grid.a), int((c + k) * px / grid.a) + 1)
                if not (sand[box[0]:box[1], box[2]:box[3]] > 0.05).any():
                    continue
                win = Window(c, r, min(k, photo.width - c), min(k, photo.height - r))
                img = photo.read(window=win).astype("float32")
                tr = photo.transform @ Affine.translation(c, r)
                fine = lambda a: reproject(a, np.zeros(img.shape[1:], "float32"), src_transform=grid, src_crs=crs, dst_transform=tr, dst_crs=crs, resampling=Resampling.bilinear)[0]
                s, z = fine(sand), fine(height)
                colour = np.stack([fine(b) for b in beach])
                light = img.mean(axis=0)
                rough = np.clip((light - ndimage.gaussian_filter(light, 3.0 / px)) / 60.0, -0.25, 0.1)     # a little of the photo's own grain
                # dark and wet below the mean water line; thin films of water lie in the hollows
                wet = np.interp(z, [-2.0, -0.2, 0.8], [0.84, 0.88, 1.0])
                made = colour * wet
                wettest = np.stack([fine(b) for b in edge]) * np.interp(z, [-2.0, 0.5], [0.95, 1.0])
                darker = np.clip((made.mean(axis=0) - wettest.mean(axis=0)) / 8.0 + 0.5, 0, 1)
                made = (made + (wettest - made) * darker) * (1.0 + 0.5 * rough)
                made[2] *= np.interp(z, [-2.0, 0.5], [0.95, 1.0])
                # higher up only what the photo shows as surf or a film of water: white or bluish, as no sand is
                watery = np.clip((26.0 - ndimage.gaussian_filter(img[0] - img[2], 1.0 / px)) / 12.0, 0, 1)
                watery = ndimage.gaussian_filter(watery, 1.5 / px)
                above = np.clip(watery * 1.5, 0, 1) * np.interp(z, [2.0, 3.0], [1.0, 0.0])
                keep = np.clip(s * 1.6, 0, 1) * np.interp(z, [LOW_TIDE_M - 0.4, LOW_TIDE_M + 0.6], [0.0, 1.0])
                keep *= np.maximum(np.interp(z, [0.3, 0.8], [1.0, 0.0]), above)
                out = np.clip(img * (1 - keep) + made * keep, 0, 255).astype("uint8")
                f = folder / f"{r}_{c}.tif"
                with rasterio.open(f, "w", driver="GTiff", width=win.width, height=win.height, count=3, dtype="uint8", crs=crs, transform=tr, compress="DEFLATE") as dst:
                    dst.write(out)
                patches.append(f)
        size = (photo.width, photo.height, photo.transform, crs)
    if patches:
        vrt = build_vrt([path, *patches], ws.norm("ortho_shore.vrt"), size[2], size[0], size[1], size[3].to_wkt(), "uint8", 3, color_interp=["Red", "Green", "Blue"])
        write_cog(vrt, path, compress="JPEG", quality=90, blocksize=512, overview_resampling="average", BIGTIFF="IF_SAFER", num_threads="ALL_CPUS")
        vrt.unlink()
    shutil.rmtree(folder, ignore_errors=True)
    log(f"  wet sand painted into {len(patches)} pieces of {path.name}")
    return len(patches)


def satellite_sea(rgb: np.ndarray, wet: np.ndarray, cell: float) -> tuple[np.ndarray, np.ndarray]:
    """The satellite's sea without its edges: nothing where the picture was empty but the sea around it, softly, and no traces of masked
    clouds off the coast, where only broad changes of colour are the water's. Also: where it really had seen something."""
    seen = np.isfinite(rgb).all(axis=0)
    sea = seen & wet
    if not sea.any():
        return rgb, seen
    usual = np.median(rgb[:, sea], axis=1)
    weight, thin = broad(sea.astype("float32"), 350.0 / cell), broad(sea.astype("float32"), 1500.0 / cell)
    off = np.clip((ndimage.distance_transform_edt(ndimage.binary_closing(np.pad(wet, 8, mode="edge"), iterations=6)[8:-8, 8:-8], sampling=cell) - 600.0) / 900.0, 0, 1)
    near = np.clip(ndimage.distance_transform_edt(seen, sampling=cell) / 400.0, 0, 1)    # the edge of what it has seen
    out = rgb.copy()
    for c in range(3):
        light = np.where(sea, rgb[c], 0.0)
        widest = (broad(light, 1500.0 / cell) + 0.05 * usual[c]) / (thin + 0.05)
        low = (broad(light, 350.0 / cell) + 0.05 * widest) / (weight + 0.05)
        mine = np.where(seen, rgb[c] * (1 - off) + low * off, low)
        out[c] = np.where(wet, mine * near + low * (1 - near), rgb[c])
    return out, seen


def painted_over(rgb: np.ndarray, cell: float) -> np.ndarray:
    """Where a photo has one flat colour instead of water: map makers fill the open sea so, with a soft edge."""
    flat = np.ones(rgb.shape[1:], bool)
    for c in rgb:
        flat &= ndimage.maximum_filter(c, 9) - ndimage.minimum_filter(c, 9) <= 2.0
    flat = ndimage.binary_opening(flat, iterations=max(1, int(round(40.0 / cell))))
    return ndimage.distance_transform_edt(~flat, sampling=cell) < 90.0 if flat.any() else flat


def _tag(path) -> str:
    with rasterio.open(path) as ds:
        return ds.tags().get("photo", "")


def _colours(ws, sea, out, log) -> dict:
    plane = plane_grid(ws, COLOUR_CELL_M, AROUND_M)
    shape, cell = (plane.height, plane.width), plane.transform.a
    rgb = np.full((3, *shape), np.nan, "float32")
    # the photo as it was taken: the painted sand would show through the water
    first = ws.norm("sea_photo.tif")
    stamp = ws.manifest["build"].get("ortho", {}).get("built_at", "")
    around = ws.raw("horizon") / "0_photo.tif"      # as the satellite measured it: the horizon's photo takes up the tone of the land here
    if around.exists():
        with rasterio.open(around) as ds:
            refl = ds.read().astype("float32") / 10000.0
            refl[:, refl.max(axis=0) <= 0] = np.nan
            for c in range(3):
                reproject(TONE[c, 0] + TONE[c, 1] * np.clip(refl[c], 0, 1) ** GAMMA, rgb[c], src_transform=ds.transform, src_crs=ds.crs, src_nodata=np.nan,
                          dst_transform=plane.transform, dst_crs=plane.crs, dst_nodata=np.nan, resampling=Resampling.bilinear)
    if not first.exists() or _tag(first) != stamp:
        own = np.zeros((4, *shape), "float32")
        with rasterio.open(ws.norm("ortho.tif")) as ds:
            for c in range(3):
                reproject(rasterio.band(ds, c + 1), own[c], dst_transform=plane.transform, dst_crs=plane.crs, resampling=Resampling.average)
            covered = np.full((16, 16), 255.0, "float32")
            b = ds.bounds
            reproject(covered, own[3], src_transform=Affine((b.right - b.left) / 16, 0, b.left, 0, -(b.top - b.bottom) / 16, b.top), src_crs=ds.crs,
                      dst_transform=plane.transform, dst_crs=plane.crs, resampling=Resampling.nearest)
        with rasterio.open(first, "w", driver="GTiff", width=shape[1], height=shape[0], count=4, dtype="uint8", crs=plane.crs, transform=plane.transform, compress="DEFLATE") as dst:
            dst.write(np.clip(own, 0, 255).astype("uint8"))
            dst.update_tags(photo=stamp)
    with rasterio.open(first) as ds:
        own = ds.read().astype("float32")
    inside = own[3] > 127
    blank = (np.abs(own[:3] - np.array(config.SEA_RGB, "float32")[:, None, None]).max(axis=0) < 3) | (own[:3].max(axis=0) < 1)     # where the photo had nothing
    inside &= ~ndimage.binary_dilation(blank, iterations=2) & ~painted_over(own[:3], cell)
    to_plane = pyproj.Transformer.from_crs(ws.crs, plane.crs, always_xy=True)
    import shapely
    flat = [shapely.transform(g, lambda a: np.column_stack(to_plane.transform(a[:, 0], a[:, 1]))) for g in sea]
    wet = rasterize(((g, 1) for g in flat), out_shape=shape, transform=plane.transform, dtype="uint8") > 0
    far_water = ws.norm("horizon") / "0_water.tif"
    if far_water.exists():     # the sea around the area
        w = np.zeros(shape, "uint8")
        with rasterio.open(far_water) as ds:
            reproject(rasterio.band(ds, 1), w, dst_transform=plane.transform, dst_crs=plane.crs, resampling=Resampling.nearest)
        box = np.zeros(shape, bool)
        box |= own[3] > 127
        wet |= (w == 1) & ~box
    rgb, known = satellite_sea(rgb, wet, cell)
    both = wet & known & inside
    off_coast = ndimage.distance_transform_edt(wet, sampling=cell)
    if both.sum() > 1000:
        # the satellite's water in the tone of the photo's, by what both show off the coast
        where = both & (off_coast > min(250.0, 0.5 * float(off_coast[both].max())))
        rgb += (np.median(own[:3][:, where], axis=1) - np.median(rgb[:, where], axis=1))[:, None, None]
        both = wet & inside & np.isfinite(rgb).all(axis=0)      # also where the satellite's colour is guessed from around
        # Flights of other days meet in the photo, with another light on the water: off the coast the broad colour is the satellite's,
        # and the photo has the detail
        wide = 180.0 / cell
        weight = np.maximum(broad(both.astype("float32"), wide), 1e-3)
        far = np.clip((off_coast - 150.0) / 450.0, 0, 1)
        for c in range(3):
            low = broad(np.where(both, own[c], 0.0), wide) / weight
            sat = broad(np.where(both, rgb[c], 0.0), wide) / weight
            own[c] = np.where(both, np.maximum(own[c] + (sat - low) * far, 0.8 * np.minimum(rgb[c], own[c])), own[c])
    blend = np.clip(ndimage.distance_transform_edt(inside, sampling=cell) / 250.0, 0, 1)
    rgb = np.where(inside, own[:3] * blend + np.where(np.isfinite(rgb).all(axis=0), rgb, own[:3]) * (1 - blend), rgb)
    seen = wet & np.isfinite(rgb).all(axis=0)
    if not seen.any():
        return {}
    clean = without_bright(np.nan_to_num(rgb), seen, cell)
    reach = ndimage.distance_transform_edt(~seen, sampling=cell)
    clean = spread_over(clean, seen, reach < BEYOND_COAST_M + 30, 2.0)
    clean = np.stack([ndimage.gaussian_filter(c, 0.6) for c in clean])
    alpha = np.clip((BEYOND_COAST_M + 20 - reach) / 20, 0, 1)
    deep = seen & (ndimage.distance_transform_edt(wet, sampling=cell) > 800)
    far = np.median(clean[:, deep if deep.sum() > 500 else seen], axis=1)
    picture = np.concatenate([np.where(alpha > 0, clean, far[:, None, None]), alpha[None] * 255])
    Image.fromarray(np.clip(np.round(picture), 0, 255).astype("uint8").transpose(1, 2, 0), "RGBA").save(out / "colours.png", compress_level=7)
    log(f"  the water's colour: {shape[1]}x{shape[0]} cells of {cell:.1f} m, far out {[int(v) for v in far]}")
    return {"colours": "colours.png", "far_color": [round(float(v) / 255, 4) for v in far], "middle": plane.middle, "size_m": plane.size_m}


def run(ws, log) -> dict:
    out = ws.norm("sea")
    shutil.rmtree(out, ignore_errors=True)
    sea = load_sea(ws)
    if not sea:
        log("  no sea here")
        return {"sea": False}
    out.mkdir()
    said = _colours(ws, sea, out, log)
    floor, _ = _floor(ws, sea, log)
    # the photo as it was taken, and the one without shadows and cars that the terrain wears (clean_photo)
    photos = [p for p in (ws.norm("ortho.tif"), ws.norm("ortho_clean.tif")) if p.exists()]
    what = floor.pop("_sand", None)
    painted = [_paint(ws, what, p, log) for p in photos][0] if what and photos else 0
    if "middle" not in said:
        plane = plane_grid(ws, COLOUR_CELL_M)
        said |= {"middle": plane.middle, "size_m": plane.size_m}
    (out / "sea.json").write_text(json.dumps({
        "version": 1, "about": "The sea of this area: its own colour (colours.png, alpha: how much is known) and whether the sea floor rises to the "
        "coast, so that a tide can fall. East is right, north is up, in the plane that touches the Earth in the middle.",
        "foreshore": True, **said}, indent=1), encoding="utf-8")
    return {"sea": True, "painted": painted, **floor, "outputs": ["norm/sea/sea.json", "norm/dem_orthometric.tif", "norm/dem_ellipsoidal.tif", *(f"norm/{p.name}" for p in photos)]}
