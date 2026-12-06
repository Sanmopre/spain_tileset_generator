"""Airports: grade the DEM under runways, taxiways and aprons (OSM aeroway=*, from the osm step).

MDT05 is a 5 m grid with LiDAR noise of a few decimetres, so pavement draped on it is bumpy, and the tiler's
runway markings would wave. Real pavement is graded: a runway rises or falls by well under 1 % along its length
and is level across it. This step replaces the DEM under the pavement with that shape:

* runways (with stopways and displaced thresholds) and taxiways: a longitudinal profile sampled along the
  centreline and smoothed (Gaussian, RUNWAY_SIGMA_M / TAXIWAY_SIGMA_M), the same height across the width;
* aprons and helipads: the DEM smoothed in 2D (APRON_SIGMA_M).

Runways drawn in overrides/aeroways/*.geojson can ask for a straight grade instead ("grade": "straight"): one
constant slope from end to end, level across, with no limit on the change, so no bump of the DEM survives. The ends
sit on the ground (median of the first / last END_SAMPLE_M of the centreline) unless "ele:start" / "ele:end" give
their orthometric heights in metres (start: the line's first vertex). These options are read from the override
file at this step, so changing them needs only `spain-fetch build --steps airport`.

Each piece moves the ground by at most MAX_CHANGE_M and is blended back into the untouched DEM over a margin (smoothstep), painted aprons -> taxiways ->
runways so runways win where they meet. Both DEMs are rewritten (the ellipsoidal one keeps its geoid undulation),
so the terrain, the airport layer and building ground heights all use the graded surface. Running it again
changes almost nothing (the graded surface is already smooth).
"""
from __future__ import annotations

import json

import numpy as np
import rasterio
import shapely

from .landcover import _load
from .rasters import write_array_cog

NODATA = -9999.0
RUNWAY_SIGMA_M = 150.0   # longitudinal smoothing of runway profiles
TAXIWAY_SIGMA_M = 15.0   # short: taxiways climb ramps and cross bridges
# Grading only removes noise: it never moves the ground by more than this (a bridge deck in the DEM, a road
# cutting past a runway end or a taxiway ramp keep their shape beyond it).
MAX_CHANGE_M = 2.0
APRON_SIGMA_M = 25.0
PROFILE_STEP_M = 5.0
END_SAMPLE_M = 60.0      # straight grade: the ground height of each end is the median over this much centreline
# (fully graded beyond the half width, blend to the natural ground) in metres
RUNWAY_MARGIN = (20.0, 50.0)   # the graded runway strip
TAXIWAY_MARGIN = (8.0, 25.0)
APRON_MARGIN = (5.0, 25.0)


def _gauss_kernel(sigma_px: float) -> np.ndarray:
    r = max(1, int(np.ceil(3 * sigma_px)))
    x = np.arange(-r, r + 1, dtype=float)
    k = np.exp(-0.5 * (x / sigma_px) ** 2)
    return k / k.sum()


def smooth1d(y: np.ndarray, sigma_px: float) -> np.ndarray:
    """Gaussian smoothing with mirrored ends (the profile keeps its slope at the runway ends)."""
    k = _gauss_kernel(sigma_px)
    r = len(k) // 2
    if len(y) < 2:
        return y.copy()
    pad = np.pad(y, r, mode="reflect" if len(y) > r else "edge")
    return np.convolve(pad, k, mode="valid")


def smooth2d(a: np.ndarray, sigma_px: float) -> np.ndarray:
    """Separable Gaussian over finite cells (NaN-aware: normalised by the weight of valid cells)."""
    k = _gauss_kernel(sigma_px)
    r = len(k) // 2
    valid = np.isfinite(a)
    v = np.where(valid, a, 0.0)
    w = valid.astype(float)
    for axis in (0, 1):
        v = np.apply_along_axis(lambda x: np.convolve(np.pad(x, r, mode="edge"), k, mode="valid"), axis, v)
        w = np.apply_along_axis(lambda x: np.convolve(np.pad(x, r, mode="edge"), k, mode="valid"), axis, w)
    with np.errstate(invalid="ignore", divide="ignore"):
        return np.where(w > 1e-6, v / w, np.nan)


def weight(d: np.ndarray, core: float, blend: float) -> np.ndarray:
    """1 within `core` of the pavement, smoothstep to 0 at core + blend."""
    t = np.clip((d - core) / blend, 0.0, 1.0)
    return 1.0 - t * t * (3 - 2 * t)


class Grid:
    def __init__(self, transform, shape):
        self.x0, self.y1, self.res = transform.c, transform.f, transform.a
        self.h, self.w = shape

    def window(self, bounds, pad):
        """Row/col slices covering bounds + pad (clipped to the grid)."""
        c0 = max(0, int(np.floor((bounds[0] - pad - self.x0) / self.res)))
        c1 = min(self.w, int(np.ceil((bounds[2] + pad - self.x0) / self.res)))
        r0 = max(0, int(np.floor((self.y1 - bounds[3] - pad) / self.res)))
        r1 = min(self.h, int(np.ceil((self.y1 - bounds[1] + pad) / self.res)))
        return slice(r0, r1), slice(c0, c1)

    def centres(self, rs, cs):
        cols = np.arange(cs.start, cs.stop)
        rows = np.arange(rs.start, rs.stop)
        xx, yy = np.meshgrid(self.x0 + (cols + 0.5) * self.res, self.y1 - (rows + 0.5) * self.res)
        return xx, yy

    def bilinear(self, a, x, y):
        fx = (np.asarray(x) - self.x0) / self.res - 0.5
        fy = (self.y1 - np.asarray(y)) / self.res - 0.5
        c = np.clip(np.floor(fx).astype(int), 0, self.w - 2)
        r = np.clip(np.floor(fy).astype(int), 0, self.h - 2)
        tx, ty = np.clip(fx - c, 0, 1), np.clip(fy - r, 0, 1)
        return (a[r, c] * (1 - tx) * (1 - ty) + a[r, c + 1] * tx * (1 - ty) +
                a[r + 1, c] * (1 - tx) * ty + a[r + 1, c + 1] * tx * ty)


def profile(grid: Grid, orig: np.ndarray, line, sigma_m: float):
    """Smoothed centreline heights: (distances, heights), or None where the DEM has no data."""
    n = max(2, int(np.ceil(line.length / PROFILE_STEP_M)) + 1)
    s = np.linspace(0.0, line.length, n)
    pts = shapely.line_interpolate_point(line, s)
    h = grid.bilinear(orig, shapely.get_x(pts), shapely.get_y(pts))
    ok = np.isfinite(h)
    if ok.sum() < 2:
        return None
    h = np.interp(s, s[ok], h[ok])
    # a running median first, so a single bad cell (a bridge, a filled hole) does not dent the profile
    k = 5
    padded = np.pad(h, k // 2, mode="edge")
    h = np.median(np.lib.stride_tricks.sliding_window_view(padded, k), axis=1)
    return s, smooth1d(h, sigma_m / PROFILE_STEP_M)


def chains(geoms, widths):
    """Merge lines that meet end to end; each chain gets the largest width of the lines it was made of."""
    merged = shapely.line_merge(shapely.MultiLineString(list(geoms)))
    parts = list(merged.geoms) if hasattr(merged, "geoms") else [merged]
    tree = shapely.STRtree(geoms)
    out = []
    for p in parts:
        idx = tree.query(p, predicate="dwithin", distance=0.5)
        w = max((widths[i] for i in idx if shapely.covers(shapely.buffer(p, 0.5), geoms[i])), default=0.0)
        out.append((p, w if w > 0 else max(widths[i] for i in idx)))
    return out


def straight_profile(grid: Grid, orig: np.ndarray, line, ele_start=None, ele_end=None):
    """A constant slope between the two ends: given heights, or the median ground over END_SAMPLE_M at each end."""
    n = max(2, int(np.ceil(line.length / PROFILE_STEP_M)) + 1)
    s = np.linspace(0.0, line.length, n)
    pts = shapely.line_interpolate_point(line, s)
    h = grid.bilinear(orig, shapely.get_x(pts), shapely.get_y(pts))
    span = min(END_SAMPLE_M, line.length / 4)

    def end(given, m):
        if given is not None and np.isfinite(given):
            return float(given)
        v = h[m & np.isfinite(h)]
        return float(np.median(v)) if len(v) else None

    h0, h1 = end(ele_start, s <= span), end(ele_end, s >= line.length - span)
    if h0 is None or h1 is None:
        return None
    return np.array([0.0, line.length]), np.array([h0, h1])


def grade_band(grid, dem, orig, line, half, margin, sigma_m, prof=None, max_change=MAX_CHANGE_M) -> int:
    prof = prof or profile(grid, orig, line, sigma_m)
    if prof is None:
        return 0
    core, blend = half + margin[0], margin[1]
    rs, cs = grid.window(line.bounds, core + blend)
    if rs.stop <= rs.start or cs.stop <= cs.start:
        return 0
    xx, yy = grid.centres(rs, cs)
    pts = shapely.points(xx.ravel(), yy.ravel())
    d = shapely.distance(pts, line)
    sel = d < core + blend
    sub = dem[rs, cs].ravel()
    ok = sel & np.isfinite(sub)
    if not ok.any():
        return 0
    s = shapely.line_locate_point(line, pts[ok])
    target = np.interp(s, *prof)
    w = weight(d[ok], core, blend)
    if max_change is not None:
        o = orig[rs, cs].ravel()[ok]
        target = np.clip(target, o - max_change, o + max_change)
    sub[ok] = sub[ok] * (1 - w) + target * w
    dem[rs, cs] = sub.reshape(dem[rs, cs].shape)
    return int((w > 0.999).sum())


def grade_area(grid, dem, orig, poly, margin) -> int:
    core, blend = margin
    pad = core + blend + 4 * APRON_SIGMA_M
    rs, cs = grid.window(poly.bounds, pad)
    if rs.stop <= rs.start or cs.stop <= cs.start:
        return 0
    target = smooth2d(orig[rs, cs].astype(float), APRON_SIGMA_M / grid.res).ravel()
    xx, yy = grid.centres(rs, cs)
    pts = shapely.points(xx.ravel(), yy.ravel())
    d = shapely.distance(pts, poly)
    sub = dem[rs, cs].ravel()
    ok = (d < core + blend) & np.isfinite(sub) & np.isfinite(target)
    w = weight(d[ok], core, blend)
    o = orig[rs, cs].ravel()[ok]
    sub[ok] = sub[ok] * (1 - w) + np.clip(target[ok], o - MAX_CHANGE_M, o + MAX_CHANGE_M) * w
    dem[rs, cs] = sub.reshape(dem[rs, cs].shape)
    return int((w > 0.999).sum())


def override_grades(osm_ids, kinds, log) -> dict[int, dict]:
    """{row: options} for the runway rows that came from an override feature with "grade": "straight"."""
    from . import aeroway_overrides
    files: dict[str, list] = {}
    out = {}
    for row, oid in enumerate(osm_ids):
        if not str(oid).startswith("override:") or kinds[row] not in ("runway", "stopway"):
            continue
        _, stem, idx = str(oid).split(":")
        if stem not in files:
            f = aeroway_overrides.overrides_dir() / f"{stem}.geojson"
            files[stem] = json.loads(f.read_text(encoding="utf-8")).get("features", []) if f.exists() else []
        feats = files[stem]
        p = (feats[int(idx)].get("properties") or {}) if int(idx) < len(feats) else {}
        if p.get("aeroway") != kinds[row]:
            log(f"  {oid}: the override file changed since the osm step (run spain-fetch build --steps osm)")
            continue
        grade = p.get("grade", "smooth")
        if grade == "straight":
            out[row] = {k: float(p[k]) for k in ("ele:start", "ele:end") if p.get(k) not in (None, "")}
        elif grade != "smooth":
            raise ValueError(f"{stem}.geojson feature {idx}: grade {grade!r}, use 'smooth' or 'straight'")
    return out


def run(ws, log) -> dict:
    db = ws.db_path
    lg, lf = _load(db, "osm_aeroways")
    ag, af = _load(db, "osm_aeroway_areas")
    if not len(lg) and not len(ag):
        log("  no airport in the workspace (no OSM aeroway features)")
        return {"runways": 0, "taxiways": 0, "aprons": 0}

    orth_path, ell_path = ws.norm("dem_orthometric.tif"), ws.norm("dem_ellipsoidal.tif")
    with rasterio.open(orth_path) as src:
        orth = src.read(1).astype(float)
        transform, crs = src.transform, src.crs
    with rasterio.open(ell_path) as src:
        ell = src.read(1).astype(float)
    nodata = (orth == NODATA) | (ell == NODATA)
    orth[nodata] = np.nan
    undulation = ell - orth
    grid = Grid(transform, orth.shape)
    orig = orth.copy()
    dem = orth  # graded in place
    graded_px = 0

    kinds = np.asarray(lf.get("aeroway", []), dtype=object)
    widths = np.asarray(lf.get("width", []), dtype=float)
    # aprons and helipads first, then taxiways, then runways on top
    n_aprons = 0
    if len(ag):
        akinds = np.asarray(af["aeroway"], dtype=object)
        for g in ag[np.isin(akinds, ["apron", "helipad", "runway", "taxiway"])]:
            graded_px += grade_area(grid, dem, orig, g, APRON_MARGIN)
            n_aprons += 1
    taxi = np.isin(kinds, ["taxiway", "taxilane"])
    taxi_chains = chains(lg[taxi], widths[taxi]) if taxi.any() else []
    for line, w in taxi_chains:
        graded_px += grade_band(grid, dem, orig, line, w / 2, TAXIWAY_MARGIN, TAXIWAY_SIGMA_M)
    # runways with a straight grade from their override file, graded on their own
    opts = override_grades(np.asarray(lf.get("osm_id", []), dtype=object), kinds, log)
    rw = np.isin(kinds, ["runway", "stopway"])
    straight = np.array([i in opts for i in range(len(kinds))], dtype=bool)
    rw_chains = chains(lg[rw & ~straight], widths[rw & ~straight]) if (rw & ~straight).any() else []
    for line, w in rw_chains:
        graded_px += grade_band(grid, dem, orig, line, w / 2, RUNWAY_MARGIN, RUNWAY_SIGMA_M)
    straight_report = []
    for i, o in opts.items():
        prof = straight_profile(grid, orig, lg[i], o.get("ele:start"), o.get("ele:end"))
        if prof is None:
            continue
        graded_px += grade_band(grid, dem, orig, lg[i], widths[i] / 2, RUNWAY_MARGIN, 0, prof=prof, max_change=None)
        (h0, h1), L = prof[1], float(lg[i].length)
        straight_report.append({"osm_id": str(lf["osm_id"][i]), "length_m": round(L), "ele_start": round(h0, 2),
                                "ele_end": round(h1, 2), "slope_pct": round(100 * (h1 - h0) / L, 3)})
        log(f"  straight grade {lf['osm_id'][i]}: {h0:.2f} m -> {h1:.2f} m over {L:.0f} m "
            f"({100 * (h1 - h0) / L:+.2f} %)")
        rw_chains.append((lg[i], widths[i]))

    change = dem - orig
    changed = np.isfinite(change) & (np.abs(change) > 1e-6)
    stats = {"mean_abs_m": round(float(np.abs(change[changed]).mean()), 3) if changed.any() else 0.0,
             "max_abs_m": round(float(np.abs(change[changed]).max()), 3) if changed.any() else 0.0}
    res = grid.res
    log(f"  graded {len(rw_chains)} runways, {len(taxi_chains)} taxiway chains, {n_aprons} aprons/helipads: "
        f"{graded_px * res * res / 1e6:.2f} km2 fully graded, {changed.sum() * res * res / 1e6:.2f} km2 changed, "
        f"mean |dh| {stats['mean_abs_m']} m, max {stats['max_abs_m']} m")

    out_orth = np.where(nodata, NODATA, dem).astype("float32")
    out_ell = np.where(nodata, NODATA, dem + undulation).astype("float32")
    write_array_cog(out_orth, orth_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3,
                    overview_resampling="average")
    write_array_cog(out_ell, ell_path, transform, crs, nodata=NODATA, compress="DEFLATE", predictor=3,
                    overview_resampling="average")
    return {"runways": len(rw_chains), "taxiway_chains": len(taxi_chains), "aprons": n_aprons,
            "graded_km2": round(graded_px * res * res / 1e6, 3),
            "changed_km2": round(float(changed.sum()) * res * res / 1e6, 3), "dh": stats,
            **({"straight_grade": straight_report} if straight_report else {}),
            "outputs": ["norm/dem_orthometric.tif", "norm/dem_ellipsoidal.tif"]}
