"""Reads how a field is planted off the orthophoto: every tree (place and crown), and every vine row or hedge (its line).

No learning involved. Crowns and rows are darker than the ground between them, so
  * trees are round dark spots: maxima of a Laplacian of Gaussian over several sizes, the crown measured by the dark
    pixels that belong to it (find_trees);
  * rows are a wave: in windows of 32 m the strongest frequency gives their direction and spacing (row_windows). Windows
    that agree are one planting (blocks), whose wave is fitted as a whole; what is left between the wave and the photo
    changes slowly and bends the rows as they bend on the ground (trace_rows).
Arrays: row 0 is north, `res` metres per pixel; places are (column, row) in pixels until to_map().
"""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np
from scipy import fft, ndimage
from scipy.spatial import cKDTree

WIN_M, STRIDE_M = 32.0, 8.0
SPACING_M = (1.7, 8.0)          # of rows that are looked for
ROW_SHARE = 0.30                # of a window's energy in one wave: rows
LATTICE = 0.55                  # a second wave across the first one this strong: single plants on a grid


def luminance(rgb: np.ndarray) -> np.ndarray:
    return rgb[0] * 0.30 + rgb[1] * 0.45 + rgb[2] * 0.25


def darkness(rgb: np.ndarray, res: float) -> np.ndarray:
    """0 .. 1: how much darker a pixel is than the open ground around it."""
    lum = ndimage.gaussian_filter(luminance(rgb.astype(np.float32)), 0.35 / res)
    n = max(3, int(round(7.0 / res)) | 1)
    small = ndimage.maximum_filter(lum[::2, ::2], max(3, (n // 2) | 1))        # (half size: four times faster)
    ground = ndimage.gaussian_filter(small, 3.0 / res / 2)
    ground = np.repeat(np.repeat(ground, 2, 0), 2, 1)[:lum.shape[0], :lum.shape[1]]
    return np.clip(1 - lum / np.maximum(ground, 20), 0, 1)


def otsu(v: np.ndarray, lo: float, hi: float) -> float:
    """The value that parts dark from bright best, kept between lo and hi."""
    h, e = np.histogram(v, bins=64, range=(0, 0.8))
    p = h / max(1, h.sum())
    c = (e[1:] + e[:-1]) / 2
    w, m = np.cumsum(p), np.cumsum(p * c)
    with np.errstate(divide="ignore", invalid="ignore"):
        s = (m[-1] * w - m) ** 2 / (w * (1 - w))
    return float(np.clip(c[int(np.nanargmax(np.where(np.isfinite(s), s, -1)))], lo, hi))


# ------------------------------------------------------------------ trees
def find_trees(dark: np.ndarray, where: np.ndarray, radius: tuple[float, float], res: float):
    """-> places (n, 2) as column, row; crown radii in metres; how clear each one is (0 .. 1)."""
    none = np.zeros((0, 2)), np.zeros(0), np.zeros(0)
    if where.sum() < 20:
        return none
    # (a bush of a metre is two pixels wide: it never gets as dark as a tree)
    low = 0.09 if radius[0] < 0.7 else 0.13
    thr = otsu(dark[where], low, 0.34 if radius[0] >= 0.7 else 0.16)
    sizes = np.geomspace(radius[0], radius[1], max(4, int(np.ceil(np.log(radius[1] / radius[0]) / np.log(1.32))) + 1))
    best = np.zeros(dark.shape, np.float32)
    size = np.zeros(dark.shape, np.float32)
    for r in sizes:
        s = r / np.sqrt(2) / res
        v = -ndimage.gaussian_laplace(dark, s) * s * s
        m = v > best
        best[m], size[m] = v[m], r
    top = (ndimage.maximum_filter(best, 3) == best) & where & (best > 0.30 * thr)
    y, x = np.nonzero(top)
    if not len(x):
        return none
    r, v = size[y, x], best[y, x]
    core = ndimage.gaussian_filter(dark, 0.4 / res)[y, x]
    ok = core > thr * 0.8
    x, y, r, v = x[ok], y[ok], r[ok], v[ok]
    if not len(x):
        return none
    # the clearest first; the ones inside a crown that is already taken go
    order = np.argsort(-v)
    pts = np.stack([x, y], 1).astype(float)
    tree = cKDTree(pts)
    alive = np.ones(len(x), bool)
    keep = []
    for i in order:
        if not alive[i]:
            continue
        keep.append(i)
        reach = 1.7 * r[i] / res + 2
        for j in tree.query_ball_point(pts[i], reach):
            if j != i and np.hypot(*(pts[j] - pts[i])) * res < max(0.95 * r[i], 0.62 * (r[i] + r[j])):
                alive[j] = False
    keep = np.array(keep)
    pts, r, v = pts[keep], r[keep], v[keep]
    # crown: the dark pixels nearest to this tree; its place: their centre
    ys, xs = np.nonzero((dark > thr) & ndimage.binary_dilation(where, iterations=2))
    d, i = cKDTree(pts).query(np.stack([xs, ys], 1), distance_upper_bound=1.5 * radius[1] / res)
    m = np.isfinite(d)
    m[m] &= d[m] * res < 1.5 * r[i[m]]
    xs, ys, i = xs[m], ys[m], i[m]
    n = np.bincount(i, minlength=len(pts))
    cx, cy = (np.bincount(i, a, len(pts)) / np.maximum(n, 1) for a in (xs, ys))
    crown = np.sqrt(n * res * res / np.pi)
    ok = crown > 0.55 * radius[0]
    pts = np.stack([cx, cy], 1)
    return pts[ok], np.clip(crown, *radius)[ok], np.clip(v / thr, 0, 1)[ok]


# ------------------------------------------------------------------ rows
@dataclass
class Windows:
    """What the photo looks like in every window; x, y: its centre in pixels."""
    x: np.ndarray
    y: np.ndarray
    k: np.ndarray        # (ny, nx, 2) the strongest wave, in cycles per metre (column, row)
    share: np.ndarray    # of the energy that is in it
    across: np.ndarray   # the strongest wave across it, against it
    inside: np.ndarray   # share of the window that is field


def row_windows(dark: np.ndarray, where: np.ndarray, res: float, pad: int = 2) -> Windows:
    n, st = int(round(WIN_M / res)), int(round(STRIDE_M / res))
    h, w = dark.shape
    ys, xs = np.arange(0, h - n + 1, st), np.arange(0, w - n + 1, st)
    out = Windows(xs + (n - 1) / 2, ys + (n - 1) / 2, np.zeros((len(ys), len(xs), 2)), np.zeros((len(ys), len(xs))),
                  np.zeros((len(ys), len(xs))), np.zeros((len(ys), len(xs))))
    hann = np.hanning(n + 2)[1:-1]
    win = np.outer(hann, hann).astype(np.float32)
    m = n * pad
    fx, fy = fft.rfftfreq(m, res), fft.fftfreq(m, res)
    FX, FY = np.meshgrid(fx, fy)
    F = np.hypot(FX, FY)
    band = (F > 1 / SPACING_M[1]) & (F < 1 / SPACING_M[0])
    df = fx[1]
    todo = []
    for j, y in enumerate(ys):
        for i, x in enumerate(xs):
            c = where[y:y + n:4, x:x + n:4].mean()
            out.inside[j, i] = c
            if c > 0.30:
                todo.append((j, i))
    B = np.nonzero(band)
    bx, by = FX[B], FY[B]
    for a in range(0, len(todo), 256):
        part = todo[a:a + 256]
        S = np.stack([dark[ys[j]:ys[j] + n, xs[i]:xs[i] + n] for j, i in part])
        M = np.stack([where[ys[j]:ys[j] + n, xs[i]:xs[i] + n] for j, i in part]).astype(np.float32) * win
        S = (S - ((S * M).sum((1, 2)) / np.maximum(M.sum((1, 2)), 1e-6))[:, None, None]) * M
        P = np.abs(fft.rfft2(S, s=(m, m), workers=-1)) ** 2
        for (j, i), p in zip(part, P):
            q = p[B]
            t = q.sum()
            if t <= 0:
                continue
            at = int(np.argmax(q))
            # the middle of the peak, between the bins
            near = (np.hypot(bx - bx[at], by - by[at]) < 1.6 * df)
            g = q * near
            kx, ky = (g * bx).sum() / g.sum(), (g * by).sum() / g.sum()
            lobe = np.hypot(bx - kx, by - ky) < 1.3 / WIN_M * 1.6
            f = np.hypot(kx, ky)
            cross = np.abs(bx * ky - by * kx) / np.maximum(np.hypot(bx, by) * f, 1e-9)      # sine of the angle between
            side = cross > 0.6
            out.k[j, i] = kx, ky
            out.share[j, i] = q[lobe].sum() / t
            out.across[j, i] = q[side].max() / q[at] if side.any() else 0
    return out


def blocks(W: Windows, rows: np.ndarray, tol: float = 0.018) -> tuple[np.ndarray, int]:
    """Labels the row windows that carry the same wave as their neighbours (0: none)."""
    lab = np.zeros(rows.shape, np.int32)
    n = 0
    for s in zip(*np.nonzero(rows)):
        if lab[s]:
            continue
        n += 1
        lab[s] = n
        todo = [s]
        while todo:
            j, i = todo.pop()
            for a, b in ((j - 1, i), (j + 1, i), (j, i - 1), (j, i + 1)):
                if 0 <= a < rows.shape[0] and 0 <= b < rows.shape[1] and rows[a, b] and not lab[a, b]:
                    k, q = W.k[j, i], W.k[a, b]
                    if min(np.hypot(*(k - q)), np.hypot(*(k + q))) < tol:
                        lab[a, b] = n
                        todo.append((a, b))
    return lab, n


def fit_wave(dark: np.ndarray, mask: np.ndarray, k: np.ndarray, res: float) -> np.ndarray:
    """The frequency that fits the whole block: tried finer and finer around the one of the windows."""
    y, x = np.nonzero(mask)
    if len(x) > 60000:
        s = np.random.default_rng(1).choice(len(x), 60000, replace=False)
        x, y = x[s], y[s]
    v = dark[y, x] - dark[y, x].mean()
    X, Y = (x - x.mean()) * res, (y - y.mean()) * res
    size = max(np.ptp(X), np.ptp(Y), WIN_M)
    # (not over the whole block at once: rows bend, and then the best single wave fits one corner only)
    step = 0.012
    k = np.array(k, float)
    while step > 0.15 / min(size, 120.0):
        g = np.arange(-2, 3) * step / 2
        c = [(kx, ky) for kx in k[0] + g for ky in k[1] + g]
        near = np.exp(-(X * X + Y * Y) / (2 * (0.12 / step) ** 2)) * v
        e = [abs((near * np.exp(-2j * np.pi * (kx * X + ky * Y))).sum()) for kx, ky in c]
        k = np.array(c[int(np.argmax(e))])
        step /= 2
    return k


def trace_rows(dark: np.ndarray, mask: np.ndarray, k: np.ndarray, res: float, step_m: float = 4.0, min_m: float = 6.0):
    """Lines (lists of (column, row)) along the rows of one block. mask: where it is; k: its wave (fit_wave)."""
    y0, x0 = (int(a.min()) for a in np.nonzero(mask))
    y1, x1 = (int(a.max()) + 1 for a in np.nonzero(mask))
    m = mask[y0:y1, x0:x1]
    d = dark[y0:y1, x0:x1]
    h, w = d.shape
    X, Y = np.arange(w) * res, np.arange(h) * res
    # what the wave leaves: a phase that changes slowly over the block
    carrier = np.exp(-2j * np.pi * k[0] * X)[None] * np.exp(-2j * np.pi * k[1] * Y)[:, None]
    f = ndimage.binary_dilation(m, iterations=int(3 / res))
    mean = d[m].mean()
    z = (d - mean) * f * carrier
    s = 9.0 / res
    zr, zi = (ndimage.gaussian_filter(a.astype(np.float32), s, truncate=2.5) for a in (z.real, z.imag))
    phase = np.arctan2(zi, zr) / (2 * np.pi)          # dark where k . x + ... : cos(2 pi (k.x) + 2 pi phase)
    f = float(np.hypot(*k))
    u = np.array([-k[1], k[0]]) / f                    # along the rows
    nn = k / f
    cx = np.array([[0, 0], [w * res, 0], [0, h * res], [w * res, h * res]])
    a, b = cx @ nn, cx @ u
    t = np.arange(b.min(), b.max() + step_m, step_m)
    rows = []
    for i in range(int(np.floor(a.min() * f)) - 1, int(np.ceil(a.max() * f)) + 2):
        shift = 0.0
        line = []
        for tt in t:
            base = nn * (i / f) + u * tt
            for _ in range(2):                         # the place depends on the phase there
                p = base - nn * (shift / f)
                c, r = p[0] / res, p[1] / res
                ci, ri = int(round(c)), int(round(r))
                if not (0 <= ci < w and 0 <= ri < h):
                    break
                q = phase[ri, ci]
                shift = q + round(shift - q)           # the turn nearest to the one before
            p = base - nn * (shift / f)
            c, r = p[0] / res, p[1] / res
            ci, ri = int(round(c)), int(round(r))
            if 0 <= ci < w and 0 <= ri < h and m[ri, ci]:
                line.append((c + x0, r + y0))
            else:
                if len(line) > 1:
                    rows.append(line)
                line = []
        if len(line) > 1:
            rows.append(line)
    rows = [part for p in rows for part in planted(d, p, (x0, y0), mean, res, step_m)]
    long = lambda p: np.hypot(*np.diff(np.array(p), axis=0).T).sum() * res
    return [p for p in rows if long(p) >= min_m]


def planted(d, line, at, mean, res, step_m) -> list:
    """The parts of a row where the photo shows plants: not across tracks, nor where a stretch has been pulled out."""
    p = np.array(line) - at
    s = np.r_[0, np.cumsum(np.hypot(*np.diff(p, axis=0).T))] * res
    t = np.arange(0, s[-1] + 0.5, 1.0)                  # a look every metre
    q = np.stack([np.interp(t, s, p[:, 0]), np.interp(t, s, p[:, 1])], 1)
    u = np.gradient(q, axis=0)
    n = np.stack([-u[:, 1], u[:, 0]], 1) / np.maximum(np.hypot(u[:, 0], u[:, 1]), 1e-6)[:, None]
    dark = np.max([ndimage.map_coordinates(d, (q + n * off / res).T[::-1], order=1, mode="nearest")
                   for off in (-0.5, 0.0, 0.5)], axis=0)
    there = dark > 0.6 * mean
    there = ndimage.binary_closing(np.pad(there, 3), np.ones(4))[3:-3]             # a missing vine or two is no gap
    there = ndimage.binary_opening(np.pad(there, 6), np.ones(4))[6:-6]
    out = []
    lab, m = ndimage.label(there)
    for sl, in ndimage.find_objects(lab):
        i = np.unique(np.r_[np.arange(sl.start, sl.stop - 1, int(step_m)), sl.stop - 1])
        if len(i) > 1:
            out.append([(a + at[0], b + at[1]) for a, b in q[i]])
    return out


def to_map(p, x0: float, y1: float, res: float) -> np.ndarray:
    p = np.asarray(p, float)
    return np.stack([x0 + (p[..., 0] + 0.5) * res, y1 - (p[..., 1] + 0.5) * res], -1)
