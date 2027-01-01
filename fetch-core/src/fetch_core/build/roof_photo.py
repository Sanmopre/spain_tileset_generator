"""What the aerial photo shows of every roof: where it lies in the picture, its colours, and what it is covered with.

A photo is flat only on the ground: a roof stands away from its outline on the map, by its height times the slant of the view (Lean). On a true
orthophoto that is nothing; on others it grows with the distance from the camera and jumps where two pictures meet. It is measured, by moving the
outlines until they lie on edges in the photo. Then every roof is read at its own place, without its shadows, and divided into patches of one colour.
"""
from __future__ import annotations

import numpy as np
import shapely

PIXEL = 0.25               # metres: how fine the photo is read
CELL = 125.0               # metres: one slant of the view each
REACH = 210.0              # metres round the middle of a cell: the roofs that are asked for it
MAX_LEAN = 0.30            # metres to the side per metre of height
MIN_POINTS = 500           # points on outlines; fewer say nothing
GAIN = 1.05                # a slant has to fit this much better than none
SHADOW = 58                # brightness (0..255) under which a pixel lies in the shade
PATCH = 10.0               # m2: smaller patches belong to what is round them
MAX_PATCHES = 4

# kinds: what a roof is covered with
CLAY, SLATE, METAL, CONCRETE, GRAVEL, RED, WHITE, GREEN = "clay_tile", "slate", "metal_sheet", "concrete", "gravel", "red_terrace", "white", "green"
FLAT = (CONCRETE, GRAVEL, RED, WHITE, GREEN)


# ----------------------------------------------------------------------------------------------------------------- lean
def edges_of(rgb) -> tuple[np.ndarray, np.ndarray]:
    """how much the photo changes to the east and to the north, strong edges not much more than weak ones"""
    from scipy import ndimage as nd
    a = nd.gaussian_filter(rgb.mean(0).astype("float32"), 1.0)
    gy, gx = np.gradient(a)
    m = np.hypot(gx, gy)
    s = 1 / (m + 6)
    return gx * s, -gy * s


def outline_points(outlines, heights, step=1.0):
    """points along the outlines -> x, y, direction across the outline, height"""
    at, across, h = [], [], []
    for g, z in zip(outlines, heights):
        for p in shapely.get_parts(g):
            if p.geom_type != "Polygon":
                continue
            r = shapely.get_coordinates(p.exterior)
            d = np.diff(r, axis=0)
            for a, v, L in zip(r, d, np.hypot(d[:, 0], d[:, 1])):
                if L >= 2:
                    k = np.arange(step / 2, L, step)
                    at.append(a + v / L * k[:, None])
                    across.append(np.tile((v[1] / L, -v[0] / L), (len(k), 1)))
                    h.append(np.full(len(k), z))
    if not at:
        return np.empty((0, 2)), np.empty((0, 2)), np.empty(0)
    return np.concatenate(at), np.concatenate(across), np.concatenate(h)


class Lean:
    """the slant of the view over an area: lean(x, y, points of an outline) -> metres east and north per metre of height"""

    def __init__(self, rgb, x0, y1, outlines, heights, cell=CELL):
        self.gx, self.gy = edges_of(rgb)
        self.x0, self.y1 = x0, y1
        self.p, self.n, self.h = outline_points(outlines, heights)
        self.cell = cell
        H, W = self.gx.shape
        self.nx, self.ny = max(1, round(W * PIXEL / cell)), max(1, round(H * PIXEL / cell))
        self.v = np.zeros((self.ny, self.nx, 2))
        if not len(self.p):
            return
        for j in range(self.ny):
            for i in range(self.nx):
                cx, cy = x0 + (i + .5) * cell, y1 - (j + .5) * cell
                near = np.flatnonzero((np.abs(self.p[:, 0] - cx) < REACH / 2 + cell / 2) & (np.abs(self.p[:, 1] - cy) < REACH / 2 + cell / 2) & (self.h > 4))
                if len(near) >= MIN_POINTS:
                    self.v[j, i] = self._best(near[::max(1, len(near) // 6000)])
        self._steady()

    def score(self, v, k, off=(0.0, 0.0)) -> float:
        x = self.p[k, 0] + self.h[k] * v[0] + off[0]
        y = self.p[k, 1] + self.h[k] * v[1] + off[1]
        c = ((x - self.x0) / PIXEL).astype(int).clip(0, self.gx.shape[1] - 1)
        r = ((self.y1 - y) / PIXEL).astype(int).clip(0, self.gx.shape[0] - 1)
        return float(np.abs(self.gx[r, c] * self.n[k, 0] + self.gy[r, c] * self.n[k, 1]).mean())

    def _best(self, k):
        none = self.score((0, 0), k)
        best = (none, 0.0, 0.0)
        for step, n in ((.04, int(round(MAX_LEAN / .04))), (.01, 4)):
            _, a, b = best
            best = max([(self.score((a + i * step, b + j * step), k), a + i * step, b + j * step) for i in range(-n, n + 1) for j in range(-n, n + 1)])
        return (best[1], best[2]) if best[0] > GAIN * none else (0.0, 0.0)

    def _steady(self):
        """a cell that agrees with none of its neighbours takes their middle (on both sides of a seam there are some that agree)"""
        v = self.v.copy()
        for j in range(self.ny):
            for i in range(self.nx):
                near = v[max(j - 1, 0):j + 2, max(i - 1, 0):i + 2].reshape(-1, 2)
                d = np.hypot(*(near - v[j, i]).T)
                if (d < .04).sum() < min(3, len(near)):
                    self.v[j, i] = np.median(near, axis=0)

    def of(self, outline, height) -> tuple[float, float]:
        """how far the roof of this building stands from its outline (metres east, north): the slant of its cell or of a neighbour, where a picture
        ends between them, whichever fits it best"""
        c = outline.centroid
        i = int(np.clip((c.x - self.x0) // self.cell, 0, self.nx - 1))
        j = int(np.clip((self.y1 - c.y) // self.cell, 0, self.ny - 1))
        own = self.v[j, i]
        tries = [own] + [w for w in self.v[max(j - 1, 0):j + 2, max(i - 1, 0):i + 2].reshape(-1, 2) if np.hypot(*(w - own)) > .05]
        if len(tries) > 1:
            p, n, h = outline_points([outline], [height], .5)
            if len(p) > 20:
                was = self.p, self.n, self.h
                self.p, self.n, self.h = p, n, h
                k = np.arange(len(p))
                s = [self.score(w, k) * (1.08 if q == 0 else 1) for q, w in enumerate(tries)]
                self.p, self.n, self.h = was
                own = tries[int(np.argmax(s))]
        return float(own[0] * height), float(own[1] * height)


def straighten(rgb, labels, shifts) -> np.ndarray:
    """the photo with every roof moved back onto its outline. labels: number of the roof per pixel (0: none), shifts: metres east, north per number"""
    H, W = labels.shape
    s = np.vstack([(0.0, 0.0), shifts]) / PIXEL
    r, c = np.nonzero(labels)
    k = labels[r, c]
    rr = (r - np.round(s[k, 1]).astype(int)).clip(0, H - 1)
    cc = (c + np.round(s[k, 0]).astype(int)).clip(0, W - 1)
    out = np.zeros_like(rgb)
    out[:, r, c] = rgb[:, rr, cc]
    return out


# --------------------------------------------------------------------------------------------------------------- colours
def linear(rgb):
    v = np.asarray(rgb, float) / 255
    return np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055) ** 2.4)


def lab(rgb) -> np.ndarray:
    """(..., 3) sRGB 0..255 -> L, a, b"""
    xyz = linear(rgb) @ np.array([[.4124, .2126, .0193], [.3576, .7152, .1192], [.1805, .0722, .9505]]) / np.array([.9505, 1.0, 1.089])
    f = np.where(xyz > .008856, np.cbrt(xyz), 7.787 * xyz + 16 / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def unlike(a, b) -> np.ndarray:
    """difference of two colours, as far as it says that the material differs: light and shade on a coloured roof say little"""
    d = a - b
    rich = np.hypot(b[..., 1], b[..., 2]) > 12
    return np.sqrt((np.where(rich, .35, .6) * d[..., 0]) ** 2 + d[..., 1] ** 2 + d[..., 2] ** 2)


def kind_of(rgb) -> str:
    """what a roof of this colour is most likely covered with"""
    L, a, b = lab(np.asarray(rgb, float))
    rich, hue = float(np.hypot(a, b)), float(np.degrees(np.arctan2(b, a)))
    if rich > 11 and -25 < hue < 36:
        return RED                       # painted or paved terraces are redder than old tiles
    if 36 <= hue < 80 and (10 < rich and L < 78 or 6.3 < rich and 44 < L < 66):
        return CLAY                      # old tiles are brown to beige and much paler where the photo has haze
    if rich > 10 and 36 <= hue < 80:
        return CONCRETE
    if rich > 11 and 95 < hue < 185:
        return GREEN
    if L > 84:
        return WHITE
    if L < 44:
        return CLAY if rich > 5 and 30 < hue < 80 else SLATE      # (dark and brown: tiles in half a shade)
    return GRAVEL if L < 66 else CONCRETE


def patches(rgb, inside) -> tuple[np.ndarray, list[tuple], float]:
    """rgb: the straightened photo (3, h, w) round one roof, inside: its pixels -> number of the patch per pixel (0: outside), the colour of every
    patch (sRGB 0..255), share of the roof that is in the sun. The first patch is the largest"""
    from scipy import ndimage as nd
    lit = inside & (rgb.mean(0) > SHADOW)
    n, full = int(lit.sum()), int(inside.sum())
    share = n / max(full, 1)
    if n < 24:
        return inside.astype("uint8"), [tuple(float(np.median(c[inside])) for c in rgb)] if full else [(128.0, 128.0, 128.0)], share
    px = rgb[:, lit].T.astype(float)
    v = lab(px)
    centres, left = [], np.ones(n, bool)
    least = max(PATCH / PIXEL ** 2, .08 * n)
    while len(centres) < MAX_PATCHES and left.sum() > (least if centres else 0):
        q = np.round(v[left] / (9, 6, 6)).astype(int)
        keys, count = np.unique(q, axis=0, return_counts=True)
        c = keys[np.argmax(count)] * (9.0, 6.0, 6.0)
        for _ in range(3):
            near = left & (unlike(v, c) < 11)
            if not near.any():
                break
            c = np.median(v[near], axis=0)
        near = left & (unlike(v, c) < 11)
        if not near.any() or (centres and near.sum() < least):
            break
        centres.append(c)
        left &= ~(unlike(v, c) < 13)
    best = np.argmin([unlike(v, c) for c in centres], axis=0) if len(centres) > 1 else np.zeros(n, int)
    lab_ = np.zeros(inside.shape, "uint8")
    lab_[lit] = best + 1
    if len(centres) > 1:                  # calm: every pixel goes with most of its neighbours, small islands with what is round them
        votes = np.stack([nd.uniform_filter((lab_ == k + 1).astype("float32"), 9, mode="constant") for k in range(len(centres))])
        lab_ = np.where(lit, votes.argmax(0) + 1, 0).astype("uint8")
        for k in range(len(centres)):
            parts, m = nd.label(lab_ == k + 1)
            size = np.bincount(parts.ravel(), minlength=m + 1)
            lab_[(size < PATCH / PIXEL ** 2)[parts] & (parts > 0)] = 0
        if not (lab_ > 0).any():
            lab_[lit] = 1
    gaps = inside & (lab_ == 0)
    if gaps.any():                        # shade and islands: as the nearest patch
        _, (r, c) = nd.distance_transform_edt(lab_ == 0, return_indices=True)
        lab_ = np.where(gaps, lab_[r, c], lab_)
    lab_[~inside] = 0
    size = np.bincount(lab_.ravel(), minlength=len(centres) + 1)[1:]
    order = [k for k in np.argsort(-size, kind="stable") if size[k]]
    new = np.zeros(len(centres) + 1, "uint8")
    colours = []
    for q, k in enumerate(order):
        new[k + 1] = q + 1
        m = lit & (lab_ == k + 1)
        colours.append(tuple(float(np.median(c[m if m.any() else lab_ == k + 1])) for c in rgb))
    return new[lab_], colours, share
