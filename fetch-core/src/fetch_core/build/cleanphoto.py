"""The aerial photo without its own sun and its own traffic -> norm/ortho_clean.tif, what the terrain is painted with.

The photo was taken on a clear day near noon, so it has shadows of buildings and trees in it, and every parked car as a flat
picture. A client lights the ground again, with its own sun, and puts its own cars on it: both would be there twice.

  sun       where it stood, block by block: the direction whose computed shadows (heights of the buildings and trees over the
            ground) lie best on the dark parts of the photo (find_sun)
  shadows   computed from the heights, then fitted to the photo within a few metres: footprints and heights are not that exact
            (shadow_mask). In the shade a surface gets the light of the sky alone, in full sun both. So shaded ground is
            multiplied by one factor for each colour, measured across the edges of the shadows nearby (gains)
  cars      things of the size of cars, other than the pavement round them, on streets, car parks and yards (find_cars), and the
            edges of roofs that lean over the street; the pavement around is drawn on over them, with its own grain (fill)

norm/ortho.tif stays as it is: everything that looks for something in the photo (crops, ships, courts, roofs) reads that one.
Away from buildings, trees and paved ground nothing is changed. All of it works on light, not on the values of the picture.
"""
from __future__ import annotations

import json
import math
import os
from concurrent.futures import ProcessPoolExecutor

import numpy as np
import rasterio
from pyproj import Transformer
from rasterio.features import rasterize
from rasterio.transform import Affine
from rasterio.windows import Window, from_bounds
from scipy import ndimage

from .rasters import load_layer, workspace_grid, write_cog

BLOCK_M, MARGIN_M = 256.0, 48.0     # worked on at a time; what is seen around it
CELL = 1.0                          # metres: the heights that cast shadows
REACH = 150.0                       # metres: the longest shadow that is followed
STOREY, NO_HEIGHT = 3.1, 6.0
PARKED_M = 11.0                     # from the middle of a street, cars may stand side by side
TREE_MIN = 2.5
RIM = 0.8                           # metres on both sides of a shadow's edge that are painted from beside it
SUN_BLOCK_M, SUN_CELL = 500.0, 2.0
SURE_SUN = 0.15                     # correlation of computed shadows and dark ground, from which the sun's place counts
PAVED = (7, 8)                      # land-cover classes (classes.yaml)
GAIN = (5.0, 3.9, 3.0)              # sun and sky against sky alone, where a block has no edge to measure it at
MAX_GAIN = (12.0, 9.5, 7.5)

_TO_LIGHT = ((np.arange(256) / 255.0) ** 2.2).astype(np.float32)


def to_light(rgb: np.ndarray) -> np.ndarray:
    return _TO_LIGHT[rgb]


def to_picture(light: np.ndarray) -> np.ndarray:
    return (np.clip(light, 0, 1) ** (1 / 2.2) * 255 + 0.5).astype(np.uint8)


def brightness(light: np.ndarray) -> np.ndarray:
    return light[0] * 0.3 + light[1] * 0.5 + light[2] * 0.2


def blur(a: np.ndarray, sigma: float) -> np.ndarray:
    """A wide Gaussian, worked out on fewer pixels."""
    k = max(1, int(sigma / 3))
    if k == 1:
        return ndimage.gaussian_filter(a, sigma)
    h, w = a.shape
    p = np.pad(a, ((0, -h % k), (0, -w % k)), mode="edge")
    s = p.reshape(p.shape[0] // k, k, p.shape[1] // k, k).mean((1, 3))
    s = ndimage.gaussian_filter(s, sigma / k)
    return _finer(s, k, h, w)


def _finer(a: np.ndarray, k: int, h: int, w: int) -> np.ndarray:
    """k times as many pixels each way, straight lines between the old ones, cut to h x w."""
    for n in (h, w):        # (rows first, then the turned picture's rows)
        at = np.clip((np.arange(n) + 0.5) / k - 0.5, 0, a.shape[0] - 1)
        i = np.minimum(at.astype(int), max(0, a.shape[0] - 2))
        f = (at - i).astype(np.float32)[:, None]
        a = (a[i] * (1 - f) + a[np.minimum(i + 1, a.shape[0] - 1)] * f).astype(np.float32).T
    return a


def mean_where(values: np.ndarray, weight: np.ndarray, sigma: float) -> tuple[np.ndarray, np.ndarray]:
    """The mean of the values (one picture or several) around every pixel, of those with weight; and how much weight there is."""
    weight = weight.astype(np.float32)
    w = blur(weight, sigma)
    under = np.maximum(w, 1e-6)
    if values.ndim == 3:
        return np.stack([blur((v * weight).astype(np.float32), sigma) / under for v in values]), w
    return blur((values * weight).astype(np.float32), sigma) / under, w


# ------------------------------------------------------------------ sun and shadows
def cast(top: np.ndarray, ground: np.ndarray, azimuth: float, slope: float, cell: float) -> np.ndarray:
    """Where the sun does not reach `ground` past the surface `top` (metres). azimuth: where the sun stands, degrees from
    north; slope: the tangent of its height."""
    tallest = min(REACH, float(np.nanmax(top) - np.nanmin(ground)) / slope)
    dx, dy = math.sin(math.radians(azimuth)), -math.cos(math.radians(azimuth))
    shade = np.zeros(top.shape, bool)
    h, w = top.shape
    for i in range(1, int(tallest / cell) + 1):
        c, r = int(round(dx * i)), int(round(dy * i))
        if abs(c) >= w or abs(r) >= h:
            break
        # the surface i cells towards the sun
        a = (slice(max(0, -r), h - max(0, r)), slice(max(0, -c), w - max(0, c)))
        b = (slice(max(0, r), h - max(0, -r)), slice(max(0, c), w - max(0, -c)))
        shade[a] |= top[b] > ground[a] + slope * i * cell
    return shade


def day_arc(latitude: float, month: int) -> list[tuple[float, float]]:
    """(azimuth, height) of the sun through the middle day of a month, every 20 minutes, while it is high enough to take photos."""
    tilt = math.radians(-23.44 * math.cos(2 * math.pi * (30.4 * (month - 1) + 15 + 10) / 365.25))
    lat, out = math.radians(latitude), []
    for turn in np.arange(-90, 90.1, 5.0):
        h = math.radians(turn)
        up = math.sin(lat) * math.sin(tilt) + math.cos(lat) * math.cos(tilt) * math.cos(h)
        east, north = -math.cos(tilt) * math.sin(h), math.sin(tilt) * math.cos(lat) - math.cos(tilt) * math.sin(lat) * math.cos(h)
        if up > math.sin(math.radians(20)):
            out.append((math.degrees(math.atan2(east, north)) % 360, math.degrees(math.asin(up))))
    return out


def find_sun(dark: np.ndarray, top: np.ndarray, ground: np.ndarray, open_ground: np.ndarray, cell: float, arc=None):
    """-> (azimuth, height, how clear it is), or None. dark: how dark the photo is, on the cells of the heights. arc: the places
    it can have stood at (day_arc), where the month of the flight is known."""
    if (top - ground > 4).sum() < 400 / cell ** 2 or open_ground.sum() < 2000 / cell ** 2:
        return None
    n, mean = open_ground.sum(), np.where(open_ground, dark, 0.0).sum() / open_ground.sum()
    d = np.where(open_ground, dark - mean, 0.0)
    spread = math.sqrt(max(1e-9, (d ** 2).sum() / n))

    def score(az, el):
        s = cast(top, ground, az, math.tan(math.radians(el)), cell) & open_ground
        k = s.sum()
        if k < 50 or k > n - 50:
            return -1.0
        return float(d[s].sum() / k / spread * math.sqrt(k / (n - k)))      # the correlation of the two

    places = arc or [(az, el) for az in range(90, 271, 15) for el in (25, 35, 45, 55, 65, 72)]
    best = max((score(*p), *p) for p in places)
    # (the day of the month is not known: the sun stands up to 5 degrees higher or lower)
    for step_az, step_el in ((3, 2.5), (1.5, 1.2)) if arc else ((7, 5), (3, 2), (1.5, 1)):
        _, az, el = best
        best = max([best] + [(score(az + i * step_az, el + j * step_el), az + i * step_az, el + j * step_el)
                             for i in (-1, 0, 1) for j in (-1, 0, 1) if (i or j) and 12 < el + j * step_el < 80])
    return best[1], best[2], best[0]


def shadow_mask(light: np.ndarray, computed: np.ndarray, green: np.ndarray, res: float) -> np.ndarray:
    """How much in the shade every pixel lies, 0 .. 1: the computed shadow (bool), moved to where the photo has its edge."""
    far = lambda m, metres: ndimage.distance_transform_edt(m) * res > metres
    tone = np.log(ndimage.gaussian_filter(brightness(light), 0.3 / res) + 0.004)
    blue = np.log((ndimage.gaussian_filter(light[2], 0.5 / res) + 0.004) / (ndimage.gaussian_filter(light[0], 0.5 / res) + 0.004))
    sure_shade, sure_sun = far(computed, 1.5) & ~green, far(~computed, 3.0) & ~green
    usual = -1.35
    sun, n_sun = mean_where(tone, sure_sun.astype(np.float32), 12 / res)
    shade, n_shade = mean_where(tone, sure_shade.astype(np.float32), 8 / res)
    sun_blue, _ = mean_where(blue, sure_sun.astype(np.float32), 12 / res)
    sun = np.where(n_sun > 0.01, sun, np.median(tone[sure_sun]) if sure_sun.any() else -1.8)
    sun_blue = np.where(n_sun > 0.01, sun_blue, np.median(blue[sure_sun]) if sure_sun.any() else -0.1)
    shade = np.where(n_shade > 0.01, np.minimum(shade, sun - 0.7), sun + usual)
    # 1 where it is as dark as the shade here, 0 where as bright as the sunny ground; the shade is bluer, too
    like = np.clip((sun - tone) / (sun - shade), -0.5, 1.5) + 0.5 * np.clip(blue - sun_blue - 0.12, -0.3, 0.3)
    inside = ndimage.distance_transform_edt(computed) * res
    outside = ndimage.distance_transform_edt(~computed) * res
    expect = np.clip(0.5 + np.where(computed, inside, -outside) / 6.0, 0.0, 1.0)     # sure from 3 m on
    need = 0.95 - 0.8 * expect                                                      # how dark it has to be to count
    mask = like > need
    mask[outside > 7.0] = False
    mask = ndimage.binary_opening(mask, iterations=max(1, round(0.3 / res)))
    mask = _without_specks(mask, 3.0 / res ** 2)
    mask = ~_without_specks(~mask, 9.0 / res ** 2)     # (a white car in the shade is as bright as the street in the sun)
    # the edge as soft as in the photo: between the two sides, by brightness
    soft = np.clip((sun - tone) / np.maximum(sun - shade, 0.3), 0, 1)
    near = ndimage.gaussian_filter(mask.astype(np.float32), 0.45 / res)
    edge = (near > 0.03) & (near < 0.97)
    return np.where(edge, np.clip(0.5 * near + 0.5 * np.minimum(soft, 1), 0, 1), mask).astype(np.float32)


def _without_specks(mask: np.ndarray, smallest: float) -> np.ndarray:
    lab, n = ndimage.label(mask)
    if not n:
        return mask
    keep = np.bincount(lab.ravel()) >= smallest
    keep[0] = False
    return keep[lab]


def gains(light: np.ndarray, shade: np.ndarray, use: np.ndarray, usual, res: float) -> np.ndarray:
    """(3, h, w): by what the light of the shade has to be multiplied, from both sides of the shadows' edges. use: 0 / 1, ground
    that may be compared (no plants, no roofs).
    usual: the three factors of the area, where no edge is near."""
    dark, lit = shade > 0.97, shade < 0.03
    d_in = ndimage.distance_transform_edt(shade > 0.03) * res
    d_out = ndimage.distance_transform_edt(shade < 0.97) * res
    a = (dark & use & (d_in < 6.0) & (d_in > 0.8)).astype(np.float32)
    b = (lit & use & (d_out < 7.0) & (d_out > 1.0)).astype(np.float32)
    out = np.empty(light.shape, np.float32)
    lum = np.log(brightness(light) + 0.0012)
    for m in (a, b):        # cars are not what the ground looks like
        for limit in (0.7, 0.45):
            usual_lum, _ = mean_where(lum, m, 8 / res)
            m *= np.abs(lum - usual_lum) < limit
    v = np.log(light + 0.0012)
    near_a, wa = mean_where(v, a, 14 / res)
    near_b, wb = mean_where(v, b, 14 / res)
    sure = np.clip(np.minimum(wa, wb) / 0.01, 0, 1)
    for c in range(3):
        whole = math.log(usual[c])
        g = sure * np.clip(near_b[c] - near_a[c], whole - 0.55, whole + 0.55) + (1 - sure) * whole
        out[c] = np.minimum(np.exp(g), MAX_GAIN[c])
    return out


def greenness(light: np.ndarray, res: float) -> np.ndarray:
    """Above 0: plants. Green against red and blue together, which is the same in the sun and in the blue light of the shade."""
    r, g, b = (ndimage.gaussian_filter(light[c], 0.5 / res) + 0.006 for c in range(3))
    return np.log(g * g / (r * b)) - 0.50


def not_shade(light: np.ndarray, shade: np.ndarray, gain: np.ndarray, use: np.ndarray, res: float) -> np.ndarray:
    """The shadow without the places that would come out far brighter than the sunny ground around: the sun shone there.
    (Not things as small as a car: a white one in the shade is as bright.)"""
    now = brightness(light)
    sunny, w = mean_where(now, ((shade < 0.03) & use).astype(np.float32), 10 / res)
    then, _ = mean_where(now * brightness(gain), ((shade > 0.9) & use).astype(np.float32), 0.6 / res)      # (no roof beside it)
    wrong = (shade > 0) & (w > 0.02) & (then > 2.0 * sunny)
    wrong = ndimage.binary_dilation(ndimage.binary_opening(wrong, _disk(1.5, res)), _disk(0.8, res))
    return np.where(wrong, 0, shade).astype(np.float32)


def light_up(light: np.ndarray, shade: np.ndarray, gain: np.ndarray, res: float) -> np.ndarray:
    """The ground as if the sun reached all of it. The shade is mostly noise in its finest grain: that is not multiplied."""
    out = np.empty(light.shape, np.float32)
    for c in range(3):
        calm = ndimage.gaussian_filter(light[c], 0.25 / res)
        calm = calm + np.clip(light[c] - calm, -0.006, 0.006) * 0.6
        # in the half shade part of the sun is there already
        full = 1.0 / (1.0 - shade * (1.0 - 1.0 / gain[c]))
        out[c] = (light[c] * (1 - shade) + calm * shade) * full
    # the picture keeps the colours of the shade coarsely: smooth ones, half way to those of the sunny ground beside it
    deep = shade > 0.5
    lum = np.maximum(brightness(out), 1e-4)
    sunny = (shade < 0.03).astype(np.float32)
    hue = np.clip(out / lum, 0.2, 3.0)
    own, _ = mean_where(hue, deep, 0.6 / res)
    here, _ = mean_where(hue, deep, 5 / res)
    there, w = mean_where(hue, sunny, 5 / res)
    out = np.where(deep, lum * (own + 0.5 * np.clip(w / 0.05, 0, 1) * (there - here)), out)
    # the rim of a shadow is never met exactly: it takes its tone from both sides and keeps its own grain
    inner, outer = ndimage.distance_transform_edt(shade > 0.5) * res, ndimage.distance_transform_edt(shade <= 0.5) * res
    rim = np.maximum(inner, outer)
    sides = ((rim > RIM) & (rim < 4 * RIM)).astype(np.float32)
    mix = np.clip((RIM + 0.25 - rim) / 0.25, 0, 1) * ((shade > 0.5) | (outer < RIM + 0.25))
    tones, w = mean_where(out, sides, 0.9 / res)
    for c in range(3):
        grain = np.clip(out[c] / np.maximum(ndimage.gaussian_filter(out[c], 0.4 / res), 1e-4), 0.85, 1.18)
        m = mix * np.clip(w / 0.02, 0, 1)
        out[c] = out[c] * (1 - m) + tones[c] * grain * m
    return out


# ------------------------------------------------------------------ cars
def _disk(radius: float, res: float) -> np.ndarray:
    k = max(1, int(round(radius / res)))
    return np.hypot(*np.mgrid[-k:k + 1, -k:k + 1]) <= k + 0.3


def _level(tone: np.ndarray, where: np.ndarray, radius: float, res: float, dark_first: bool) -> np.ndarray:
    """The tone without what is brighter or darker and narrower than the disk; only pixels of `where` count."""
    side = 2 * max(1, round(0.89 * radius / res)) + 1        # (a square as large as the disk: many times faster)
    low = lambda a: ndimage.minimum_filter(np.where(where, a, 99.0), side, mode="nearest")
    high = lambda a: ndimage.maximum_filter(np.where(where, a, -99.0), side, mode="nearest")
    return low(high(high(low(tone)))) if not dark_first else high(low(low(high(tone))))


def _halve(a: np.ndarray) -> np.ndarray:
    return a[:a.shape[0] // 2 * 2, :a.shape[1] // 2 * 2].reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2).mean((1, 3))


def tame(light: np.ndarray, shade: np.ndarray, use: np.ndarray, res: float) -> np.ndarray:
    """Flecks of sun between leaves and things that stuck out of the shade are far too bright now: they get the tone around them."""
    lum = brightness(light)
    usual, w = mean_where(np.minimum(lum, 0.6), use.astype(np.float32), 5 / res)
    top = 1.35 * usual
    over = ndimage.gaussian_filter(((lum > top) & (shade > 0.02) & (w > 0.01)).astype(np.float32), 0.3 / res)
    over = np.clip(over * 2.5, 0, 1)
    grain = np.clip(lum / np.maximum(ndimage.gaussian_filter(lum, 0.5 / res), 1e-4), 0.85, 1.15)
    calm = (use & (lum <= top)).astype(np.float32)
    tone, _ = mean_where(light, calm, 2.5 / res)
    return light * (1 - over) + tone * grain * over


def _double(a: np.ndarray, shape) -> np.ndarray:
    return np.pad(a.repeat(2, 0).repeat(2, 1), ((0, shape[0] % 2), (0, shape[1] % 2)), mode="edge")


def find_cars(light: np.ndarray, paved: np.ndarray, shade: np.ndarray, res: float, parking: np.ndarray | None = None) -> tuple[np.ndarray, np.ndarray]:
    """-> (what to paint over, the pavement that shows its own face: where the paint comes from).
    parking: where cars may stand close together, along streets and on car parks (default: everywhere paved)."""
    half = res < 0.4
    tone = [np.log((_halve(c) if half else ndimage.gaussian_filter(c, 0.2 / res)) + 0.015) for c in light]
    small = [(tone[0] + tone[1] + tone[2]) / 3, 1.6 * (tone[0] - tone[1]), 1.6 * (tone[2] - tone[1])]
    where = (_halve(paved.astype(np.float32)) > 0.6) if half else paved
    cell = res * 2 if half else res
    need = 0.34 + 0.14 * (_halve(shade) if half else shade)
    odd = np.zeros(where.shape, bool)
    for radius, longest, widest in ((1.5, 14.0, 3.0), (3.0, 60.0, 6.2)):
        off = np.zeros(where.shape, np.float32)
        for v in small:
            # bright things and dark things: the smaller step of the two orders, so that a border of two pavements is none
            steps = [v - _level(v, where, radius, cell, first) for first in (False, True)]
            off = np.maximum(off, np.where(np.abs(steps[0]) < np.abs(steps[1]), np.abs(steps[0]), np.abs(steps[1])))
        found = where & (off > need)
        found = ndimage.binary_opening(ndimage.binary_closing(found, _disk(0.5, cell)), _disk(0.5, cell))
        edge = np.hypot(ndimage.sobel(small[0], 0), ndimage.sobel(small[0], 1)) / 8 > 0.10
        lab, n = ndimage.label(found)
        keep = np.zeros(n + 1, bool)
        for i, b in enumerate(ndimage.find_objects(lab), 1):
            one = lab[b] == i
            y, x = np.nonzero(one)
            area = len(y) * cell ** 2
            if area < 2.0:
                continue
            spread = np.linalg.eigvalsh(np.cov(np.stack([y, x]).astype(float))) if len(y) > 3 else (0, 0)
            width, length = (math.sqrt(max(0.0, 12 * float(k))) * cell for k in spread)
            busy = edge[b][one].mean()
            if radius < 2:      # one car, or some behind each other
                keep[i] = width < widest and length < longest and (length < 7.5 or busy > 0.3) and width > 0.9 and area < 40
            else:               # rows side by side on a car park: full of edges
                keep[i] = width < widest and length < longest and busy > 0.4 and area > 12
        odd |= keep[lab]
    step = np.hypot(ndimage.sobel(small[0], 0), ndimage.sobel(small[0], 1)) / 8
    # a full car park has no pavement between the cars: it is known by its many strong edges
    lot = where if parking is None else where & (_halve(parking.astype(np.float32)) > 0.5 if half else parking)
    inside = ndimage.uniform_filter(lot.astype(np.float32), round(6 / cell))
    # (measured: three quarters of a full car park, less than half of a busy street)
    full = ndimage.uniform_filter(((step > 0.2) & lot).astype(np.float32), round(6 / cell)) > 0.64 * np.maximum(inside, 0.5)
    full = _without_specks(ndimage.binary_dilation(ndimage.binary_opening(full, _disk(1.5, cell)), _disk(1.0, cell)) & lot, 70 / cell ** 2)
    # the cars at its rim stand half outside the window
    odd |= full | (ndimage.binary_dilation(full, _disk(3.0, cell)) & ndimage.binary_dilation(step > 0.2, _disk(0.8, cell)) & lot)
    rough = step * (0.25 / cell)
    hole = ndimage.binary_dilation(odd, _disk(0.6, cell))
    source = where & ~ndimage.binary_dilation(hole, _disk(0.25, cell)) & (ndimage.uniform_filter(rough, 3) < 0.12)
    if half:
        hole, source = _double(hole, paved.shape), _double(source, paved.shape)
    hole, source = hole & paved, source & paved
    return hole, source


def fill(light: np.ndarray, hole: np.ndarray, source: np.ndarray, res: float, seed: int = 1) -> np.ndarray:
    """Draws the pavement on over the holes: its tone from around, its grain from a place beside where it is whole."""
    if not hole.any():
        return light
    out = light.copy()
    wide, w0 = mean_where(light, source, 9 / res)
    if (hole & (w0 < 0.02)).any():          # a whole car park
        far, w2 = mean_where(light, source, 22 / res)
        wide, w0 = far + np.clip(w0 / 0.02, 0, 1) * (wide - far), np.maximum(w0, w2)
    near, w1 = mean_where(light, source, 1.5 / res)
    tone = wide + np.where(w1 > 1e-3, np.clip(w1 / 0.15, 0, 1), 0) * (near - wide)
    known = w0 > 1e-4
    lum = brightness(light)
    grain = lum / np.maximum(mean_where(lum, source.astype(np.float32), 1.0 / res)[0], 1e-4)
    left = hole & known
    speck = np.ones(lum.shape, np.float32)
    rng = np.random.default_rng(seed)
    order = [(int(d * math.sin(a) / res), int(d * math.cos(a) / res)) for d in (4, 6, 9, 13, 18) for a in rng.uniform(0, 6.283, 6)]
    for dy, dx in order:
        good = np.roll(source, (dy, dx), (0, 1)) & left
        speck[good] = np.roll(grain, (dy, dx), (0, 1))[good]
        left &= ~good
    soft = ndimage.gaussian_filter((hole & known).astype(np.float32), 0.2 / res)
    for c in range(3):
        out[c] = light[c] * (1 - soft) + tone[c] * np.clip(speck, 0.75, 1.3) * soft
    return out


def neutral(light: np.ndarray, paved: np.ndarray, shade: np.ndarray, res: float) -> np.ndarray:
    """Pavement in the shade is lit by the blue sky, and the camera saw little of its red: lit up, it turns blue and
    speckled. Its colour (not its brightness) is taken from the pavement in the sun around it."""
    sunny, dark = (paved & (shade < 0.03)).astype(np.float32), paved & (shade > 0.03)
    if not dark.any() or sunny.sum() * res ** 2 < 100:
        return light
    lum = np.maximum(brightness(light), 1e-4)
    out = light.copy()
    strength = np.where(dark, np.clip(shade * 1.5, 0, 1), 0).astype(np.float32)
    here = [mean_where(light[c] / lum, dark.astype(np.float32), 2.0 / res)[0] for c in range(3)]
    for c in range(3):
        tint = np.clip(light[c] / lum, 0, 4)
        whole = float(np.median(tint[sunny > 0]))
        near, w = mean_where(tint, sunny, 15 / res)
        sun = whole + np.clip(w / 0.1, 0, 1) * (near - whole)
        # what really has another colour (a red cycle path, a tiled square) keeps a part of it
        want = sun + 0.3 * (here[c] - sun) + 0.35 * (tint - here[c])
        out[c] = lum * (tint + strength * (want - tint))
    return np.maximum(out, 0) * (lum / np.maximum(brightness(out), 1e-4))


def roof_edges(light: np.ndarray, roofs: np.ndarray, paved: np.ndarray, res: float) -> np.ndarray:
    """Tiled roofs that lean over the pavement: the red rim along the footprints."""
    near = ndimage.distance_transform_edt(~roofs) * res
    red = np.log((ndimage.gaussian_filter(light[0], 0.3 / res) + 0.01) / (ndimage.gaussian_filter(light[1], 0.3 / res) + 0.01))
    usual, w = mean_where(red, (paved & (near > 3.0)).astype(np.float32), 5 / res)
    rim = paved & (near < 4.5) & (w > 0.01) & (red - usual > 0.28)
    rim = ndimage.binary_propagation(rim & (near < 0.8), mask=rim)
    return ndimage.binary_dilation(rim, _disk(0.5, res)) & paved


# ------------------------------------------------------------------ the step
def _height(height, levels) -> float:
    if height == height and height and height > 0:
        return float(height)
    return float(levels) * STOREY + 0.6 if levels == levels and levels and levels > 0 else NO_HEIGHT


def known_area(path: str, crs):
    """The area that was fetched, in the photo's coordinates. The photo goes on beyond it, the buildings do not:
    a roof out there would pass for a street."""
    import shapely
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as file:
        areas = {q["properties"].get("role"): q["geometry"] for q in json.load(file)["features"]}
    if "buffered" not in areas:
        return None
    move = Transformer.from_crs(4326, crs, always_xy=True).transform
    return shapely.transform(shapely.geometry.shape(areas["buffered"]), lambda p: np.column_stack(move(p[:, 0], p[:, 1])))


def outside(known, box, shape: tuple[int, int], res: float) -> np.ndarray:
    import shapely
    if known is None or shapely.covers(known, shapely.box(*box)):
        return np.zeros(shape, bool)
    return rasterize([(known, 0)], shape, fill=1, dtype="uint8", transform=Affine(res, 0, box[0], 0, -res, box[3])) > 0


class Area:
    """What a worker needs of the workspace: read once in each process."""

    def __init__(self, ws_root: str, db: str):
        import shapely
        norm = lambda name: os.path.join(ws_root, "norm", name)
        self.photo, self.ground = rasterio.open(norm("ortho.tif")), rasterio.open(norm("dem_orthometric.tif"))
        self.cover = rasterio.open(norm("landcover.tif")) if os.path.exists(norm("landcover.tif")) else None
        g, f = load_layer(db, "osm_buildings")
        none = np.full(len(g), np.nan)
        self.roofs, self.tall = g, np.array([_height(a, b) for a, b in zip(f.get("height", none), f.get("levels", none))])
        g, f = load_layer(db, "osm_trees")
        none = np.full(len(g), np.nan)
        high, wide = (np.nan_to_num(np.asarray(f.get(k, none), float), nan=v) for k, v in (("height", 7.0), ("crown_diameter", 4.5)))
        good = high > TREE_MIN
        self.crowns = shapely.buffer(g[good], np.clip(wide[good], 1.5, 16) * 0.45, quad_segs=3) if len(g) else g
        self.high = high[good] if len(g) else high
        g, f = load_layer(db, "osm_land")
        lots = [x for x, tag, more in zip(g, f.get("tag", []), f.get("tags", [])) if tag == "amenity=parking" and not
                any(w in str(more) for w in ("underground", "multi-storey", "rooftop"))]
        g, _ = load_layer(db, "osm_roads")
        self.parking = np.array(lots + list(shapely.buffer(g, PARKED_M, quad_segs=2)), dtype=object)
        self.find_parking, self.ones = shapely.STRtree(self.parking), np.ones(len(self.parking))
        self.find_roofs, self.find_crowns = shapely.STRtree(self.roofs), shapely.STRtree(self.crowns)
        self.res = self.photo.res[0]
        self.known = known_area(os.path.join(ws_root, "aoi.geojson"), self.photo.crs)

    def draw(self, shapes, tree, values, box, cell):
        import shapely
        h, w = round((box[3] - box[1]) / cell), round((box[2] - box[0]) / cell)
        hit = tree.query(shapely.box(*box)) if len(shapes) else []
        out = np.zeros((h, w), np.float32)
        if len(hit):
            hit = hit[np.argsort(values[hit])]      # (the tallest last)
            rasterize(((shapes[i], values[i]) for i in hit), out=out, transform=Affine(cell, 0, box[0], 0, -cell, box[3]))
        return out

    def heights(self, box, cell=CELL):
        """(surface, ground, buildings, crowns) in metres"""
        ground = read(self.ground, box, cell, "bilinear")[0]
        ok = ground > -500
        ground = np.where(ok, ground, ground[ok].min() if ok.any() else 0).astype(np.float32)
        houses = self.draw(self.roofs, self.find_roofs, self.tall, box, cell)
        crowns = self.draw(self.crowns, self.find_crowns, self.high, box, cell)
        return ground + np.maximum(houses, crowns), ground, houses, crowns


def read(ds, box, cell, how="nearest") -> np.ndarray:
    shape = (ds.count, round((box[3] - box[1]) / cell), round((box[2] - box[0]) / cell))
    return ds.read(window=from_bounds(*box, ds.transform), out_shape=shape, boundless=True,
                   fill_value=ds.nodata if ds.nodata is not None else 0, resampling=rasterio.enums.Resampling[how])


_area: Area | None = None


def _start(ws_root, db):
    global _area
    _area = Area(ws_root, db)


def look_at_sun(box, arc=None):
    """-> (azimuth, height, how clear) of a square of SUN_BLOCK_M, or None"""
    top, ground, houses, crowns = _area.heights(box, SUN_CELL)
    light = to_light(read(_area.photo, box, SUN_CELL, "average"))
    open_ground = (houses == 0) & (crowns == 0) & (greenness(light, SUN_CELL) < 0) & (light.max(0) > 0)
    return find_sun(-np.log(brightness(light) + 0.01), top, ground, open_ground, SUN_CELL, arc)


class Block:
    """A block of the photo with MARGIN_M around it. Shadows are looked for on pixels of half a metre: their edges are not sharper."""

    def __init__(self, box, sun):
        res = self.res = _area.res
        m = MARGIN_M
        wide = self.wide = (box[0] - m, box[1] - m, box[2] + m, box[3] + m)
        far = math.ceil(REACH / CELL) * CELL
        self.nothing = True
        self.paved = np.isin(read(_area.cover, wide, res)[0], PAVED) if _area.cover else None
        top, ground, houses, _ = _area.heights((wide[0] - far, wide[1] - far, wide[2] + far, wide[3] + far))
        if not (houses > 0).any() and self.paved is not None and self.paved.mean() < 0.01:
            return
        self.nothing = False
        self.photo = read(_area.photo, wide, res)
        self.light = light = to_light(self.photo)
        if self.paved is None:
            self.paved = np.ones(light.shape[1:], bool)
        roofs = self.roofs = _area.draw(_area.roofs, _area.find_roofs, _area.tall, wide, res) > 0
        self.empty = light.max(0) == 0
        self.empty |= outside(_area.known, wide, roofs.shape, res)
        n = self.coarser = 2 if res < 0.4 else 1
        cell = self.cell = res * n
        small = self.small = np.stack([_halve(c) for c in light]) if n == 2 else light
        covered = _halve((roofs | self.empty).astype(np.float32)) > 0.25 if n == 2 else roofs | self.empty
        crowns = _area.draw(_area.crowns, _area.find_crowns, _area.high, wide, cell) > 0
        green = ndimage.binary_opening(greenness(small, cell) > np.where(crowns, -0.2, 0.0), _disk(0.5, cell))
        use = self.use_small = ~green & ~covered
        self.use = (_double(~green, roofs.shape) if n == 2 else ~green) & ~roofs & ~self.empty
        self.inner = use & ~ndimage.binary_dilation(covered, _disk(0.75, cell))
        self.shade = np.zeros(use.shape, np.float32)
        if sun:
            k = round(far / CELL)
            computed = cast(top, ground, sun[0], math.tan(math.radians(sun[1])), CELL)[k:-k, k:-k].astype(np.float32)
            computed = _finer(ndimage.gaussian_filter(computed, 0.5), round(CELL / cell), *use.shape) > 0.5
            if (computed & use).any():
                self.shade = shadow_mask(small, computed & ~covered, ~use, cell) * use


def measure(box, sun):
    """-> the three gains across the edges of the shadows of a block, or None where there are too few"""
    b = Block(box, sun)
    if b.nothing or not b.shade.any():
        return None
    within, out = (ndimage.distance_transform_edt(m) * b.cell for m in (b.shade > 0.03, b.shade < 0.97))
    dark, lit = b.inner & (b.shade > 0.97) & (within < 6) & (within > 0.8), b.inner & (b.shade < 0.03) & (out < 7) & (out > 1)
    if min(dark.sum(), lit.sum()) * b.cell ** 2 < 300:
        return None
    return [float(np.exp(np.median(np.log(c[lit] + 0.0012)) - np.median(np.log(c[dark] + 0.0012)))) for c in b.small]


def clean(box, sun, usual):
    """The photo of a block -> (3, h, w) 8 bit, or None: nothing to do; and the shares of it that were shade and cars."""
    b = Block(box, sun)
    if b.nothing:
        return None, (0, 0)
    photo, light, roofs, paved, use, empty, res, shade = b.photo, b.light, b.roofs, b.paved, b.use, b.empty, b.res, b.shade
    out = light
    if shade.any():
        gain = gains(b.small, shade, b.inner, usual, b.cell)
        shade = not_shade(b.small, shade, gain, b.inner, b.cell)
        if b.coarser > 1:
            shade, gain = _finer(shade, b.coarser, *use.shape), np.stack([_finer(g, b.coarser, *use.shape) for g in gain])
        out = light_up(light, shade, gain, res)
        out[:, ~use] = light[:, ~use]
    else:
        shade = np.zeros(use.shape, np.float32)
    street = paved & use
    parking = _area.draw(_area.parking, _area.find_parking, _area.ones, b.wide, res) > 0
    out = neutral(out, street, shade, res)
    cars, source = find_cars(out, street, shade, res, parking)
    cars |= roof_edges(out, roofs, street, res)
    out = fill(out, cars, source & ~cars, res)
    if shade.any():
        out = tame(out, shade, use, res)
    out[:, roofs | empty] = light[:, roofs | empty]
    k = round(MARGIN_M / res)
    cut = lambda a: a[..., k:-k, k:-k]
    same = np.abs(out - light).max(0) < 1e-6
    done = np.where(cut(same), cut(photo), to_picture(cut(out)))
    return done, (float(cut(shade).mean()), float(cut(cars).mean()))


def run(ws, log) -> dict:
    source, result = ws.norm("ortho.tif"), ws.norm("ortho_clean.tif")
    if not source.exists():
        raise RuntimeError("no norm/ortho.tif; run build ortho first")
    with rasterio.open(source) as ds:
        res, profile, bounds = ds.res[0], ds.profile, ds.bounds
    if res > 0.6:
        result.unlink(missing_ok=True)
        log(f"  a photo of {res:g} m shows neither cars nor the edges of shadows: left as it is")
        return {"skipped": "coarse photo"}
    size = max(1, round(BLOCK_M / res / 256)) * 256 * res
    blocks = [(bounds.left + i * size, bounds.top - (j + 1) * size, bounds.left + (i + 1) * size, bounds.top - j * size)
              for j in range(math.ceil((bounds.top - bounds.bottom) / size - 1e-6)) for i in range(math.ceil((bounds.right - bounds.left) / size - 1e-6))]
    workers = max(1, min(os.cpu_count() or 1, _memory_gb() // 2 or 1, 16))
    tmp = result.with_name("ortho_clean.tmp.tif")
    with ProcessPoolExecutor(workers, initializer=_start, initargs=(str(ws.root), str(ws.db_path))) as pool:
        squares = [(x, y, x + SUN_BLOCK_M, y + SUN_BLOCK_M) for x in np.arange(bounds.left, bounds.right, SUN_BLOCK_M)
                   for y in np.arange(bounds.bottom, bounds.top, SUN_BLOCK_M)]
        arcs = [_arc(ws, (q[0] + SUN_BLOCK_M / 2, q[1] + SUN_BLOCK_M / 2)) for q in squares]
        seen = [(q, s) for q, s in zip(squares, pool.map(look_at_sun, squares, arcs)) if s and s[2] > SURE_SUN]
        if seen:
            log(f"  sun: azimuth {min(s[0] for _, s in seen):.0f} to {max(s[0] for _, s in seen):.0f}°, height {min(s[1] for _, s in seen):.0f} "
                f"to {max(s[1] for _, s in seen):.0f}° (seen in {len(seen)} of {len(squares)} squares)")
        else:
            log("  no clear shadows of buildings in the photo: only cars are painted over")
        suns = [_sun_at(seen, ((b[0] + b[2]) / 2, (b[1] + b[3]) / 2)) for b in blocks]
        some = range(0, len(blocks), max(1, len(blocks) // 48)) if seen else []
        measured = [g for g in pool.map(measure, [blocks[i] for i in some], [suns[i] for i in some]) if g]
        usual = np.clip(np.median(measured, 0) if measured else GAIN, np.array(GAIN) / 2, MAX_GAIN)
        profile.update(driver="GTiff", compress="LZW", tiled=True, blockxsize=512, blockysize=512, BIGTIFF="IF_SAFER", photometric="RGB")
        for k in ("interleave", "jpeg_quality"):
            profile.pop(k, None)
        shade = cars = changed = 0
        with rasterio.open(source) as src, rasterio.open(tmp, "w", **profile) as dst:
            for n, (box, (picture, did)) in enumerate(zip(blocks, pool.map(clean, blocks, suns, [usual] * len(blocks)))):
                col, row = round((box[0] - bounds.left) / res), round((bounds.top - box[3]) / res)
                window = Window(col, row, min(round(size / res), src.width - col), min(round(size / res), src.height - row))
                dst.write(src.read(window=window) if picture is None else picture[:, :window.height, :window.width], window=window)
                changed += picture is not None
                shade, cars = shade + did[0] * size ** 2, cars + did[1] * size ** 2
                if n % 50 == 49:
                    log(f"  {n + 1} of {len(blocks)} blocks")
    write_cog(tmp, result, compress="JPEG", quality=88, blocksize=512, overview_resampling="average", BIGTIFF="IF_SAFER", num_threads="ALL_CPUS")
    tmp.unlink()
    log(f"  {shade / 1e4:.1f} ha of shadows lit up, {cars / 1e4:.1f} ha of cars and roof edges painted over, in {changed} of {len(blocks)} blocks")
    return {"sun": [dict(zip(("x", "y", "azimuth", "height", "clear"), (q[0], q[1], *(round(float(v), 2) for v in s[:3])))) for q, s in seen],
            "gain": [round(float(v), 2) for v in usual], "shade_m2": round(shade), "painted_m2": round(cars),
            "outputs": ["norm/ortho_clean.tif"]}


def _arc(ws, place):
    """The day of the sun in the month the photo was taken at a place, where the fetcher wrote that down (files[].flight.date)."""
    for c in ws.chunks:
        x0, y0, x1, y1 = c.bounds()
        if x0 <= place[0] < x1 and y0 <= place[1] < y1:
            for e in ws.manifest.get("files", {}).values():
                date = str((e.get("flight") or {}).get("date") or "") if e.get("chunk") == c.id else ""
                if len(date) >= 7 and date[4] == "-" and date[5:7].isdigit():
                    lat = Transformer.from_crs(ws.crs, 4326, always_xy=True).transform(*place)[1]
                    return day_arc(lat, int(date[5:7])) or None
    return None


def _sun_at(seen, place):
    """Where the sun stood over a place. Strips flown in the morning and in the afternoon lie beside each other, so the squares around
    vote and no mean is taken: the one that agrees best with the others, near ones and clear ones first."""
    if not seen:
        return None
    near = sorted((math.hypot(q[0] + SUN_BLOCK_M / 2 - place[0], q[1] + SUN_BLOCK_M / 2 - place[1]), s) for q, s in seen)[:5]
    votes = [(s[2] / (100 + away), s) for away, s in near]
    best = max(votes, key=lambda v: sum(w for w, t in votes if abs(t[0] - v[1][0]) < 15) + 1e-3 * v[0])[1]
    with_it = [s for _, s in votes if abs(s[0] - best[0]) < 15]
    return float(np.median([s[0] for s in with_it])), float(np.median([s[1] for s in with_it]))


def _memory_gb() -> int:
    try:
        return int(os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / 2 ** 30)
    except (ValueError, OSError, AttributeError):
        return 8
