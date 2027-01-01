"""A small kit for modelling landmarks in Python: walls with real openings, roofs, domes, columns, mouldings.

A landmark's `model` may be a .py file next to landmarks.yaml. It has a function `make(m)`, which draws into a Model;
the build step landmarks runs it and gets a GLB. So the repository keeps the plan of a building, not a large file.

Coordinates are metres: x to the right, y to the back, z up. A model with `heading_deg: 0` has x east and y north.
Walls run from a point to the next one with the outside on the right hand (rings turn counterclockwise).
Pictures come from assets/textures (CC0, see its LICENSE.txt), recoloured to the colour asked for.
"""
from __future__ import annotations

import io
import json
import math
import struct
from contextlib import contextmanager
from pathlib import Path

import numpy as np
import shapely
from PIL import Image

PICTURES = Path(__file__).resolve().parents[4] / "assets" / "textures"
SHARP = math.cos(math.radians(32))

# name -> picture, its size in metres, mean colour (sRGB, None: as it is), roughness, metal, surface material, contrast
MATERIALS = {
    "stone": ("facades/stone_plain", 4.0, (203, 189, 164), 0.92, 0, "stone", 0.75),
    "white_stone": ("facades/stone_plain", 4.0, (214, 207, 193), 0.9, 0, "stone", 0.6),
    "carved": ("facades/plaster_plain", 4.0, (206, 193, 168), 0.92, 0, "stone", 1.0),
    "granite": ("facades/granite_plain", 4.0, (170, 163, 152), 0.94, 0, "stone", 0.8),
    "brick": ("facades/brick_plain", 4.0, None, 0.93, 0, "brick", 1.0),
    "pale_brick": ("facades/brick_pale_plain", 4.0, None, 0.93, 0, "brick", 1.0),
    "plaster": ("facades/plaster_plain", 4.0, (226, 219, 203), 0.92, 0, "plaster", 1.0),
    "concrete": ("roofs/concrete_flat", 4.0, (172, 169, 163), 0.93, 0, "concrete", 0.8),
    "paving": ("roads/sidewalk", 4.0, (178, 170, 156), 0.92, 0, "stone_paving", 0.8),
    "tile": ("roofs/clay_tile", 4.0, None, 0.92, 0, "roof_tile", 1.0),
    "slate": ("roofs/slate", 4.0, None, 0.8, 0, "roof_tile", 1.0),
    "lead": ("roofs/metal_sheet", 4.0, (120, 126, 129), 0.62, 0.3, "metal_sheet", 0.8),
    "white_metal": ("facades/metal_white", 4.0, (224, 226, 227), 0.45, 0.2, "painted_metal", 0.6),
    "grass": ("sports/turf", 4.0, (86, 118, 56), 0.98, 0, "grass", 1.0),
    "grass_dark": ("sports/turf", 4.0, (74, 102, 48), 0.98, 0, "grass", 1.0),
    "sand": ("sports/sand", 4.0, None, 0.98, 0, "sand", 1.0),
    # plain colours: linear (r, g, b)
    "steel": (None, 1.0, (0.50, 0.52, 0.54), 0.34, 0.85, "steel", 1.0),
    "dark_metal": (None, 1.0, (0.035, 0.037, 0.04), 0.5, 0.3, "painted_metal", 1.0),
    "gold": (None, 1.0, (0.83, 0.60, 0.22), 0.3, 1.0, "steel", 1.0),
    "bronze": (None, 1.0, (0.10, 0.13, 0.10), 0.5, 0.6, "steel", 1.0),
    "glass": (None, 1.0, (0.018, 0.024, 0.03), 0.05, 0, "glass", 1.0),
    "wood": (None, 1.0, (0.10, 0.055, 0.028), 0.7, 0, "wood", 1.0),
    "white_paint": (None, 1.0, (0.72, 0.71, 0.68), 0.6, 0, "wood", 1.0),
    "line": (None, 1.0, (0.78, 0.78, 0.76), 0.9, 0, "road_paint", 1.0),
    "shadow": (None, 1.0, (0.012, 0.011, 0.01), 0.95, 0, "stone", 1.0),
}


def linear(c):
    c = np.asarray(c, float)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def srgb(c):
    c = np.clip(np.asarray(c, float), 0, 1)
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - 0.055)


def picture(name: str, colour=None, contrast=1.0, side=512) -> bytes:
    """A JPEG of assets/textures/<name>.jpg, moved to a mean colour (sRGB, 0 to 255)."""
    im = Image.open(PICTURES / f"{name}.jpg").convert("RGB")
    if max(im.size) > side:
        im = im.resize((side, side), Image.LANCZOS)
    if colour is not None or contrast != 1:
        a = linear(np.asarray(im) / 255.0)
        mean = a.reshape(-1, 3).mean(0)
        want = mean if colour is None else linear(np.array(colour[:3]) / 255.0)
        a = np.maximum(1 + (a / mean - 1) * contrast, 0.05) * want
        im = Image.fromarray((srgb(a) * 255 + 0.5).astype(np.uint8))
    out = io.BytesIO()
    im.save(out, "JPEG", quality=86)
    return out.getvalue()


# --- plane shapes ----------------------------------------------------------------------------------------------------
def ccw(ring) -> np.ndarray:
    r = np.asarray(ring, float)
    if len(r) > 1 and np.allclose(r[0], r[-1]):
        r = r[:-1]
    x, y = r[:, 0], r[:, 1]
    return r if (x * np.roll(y, -1) - np.roll(x, -1) * y).sum() > 0 else r[::-1]


def rounded(w, d, r, n=8, x=0.0, y=0.0) -> np.ndarray:
    """A rectangle with round corners: 4 x (n + 1) points, counterclockwise."""
    out = []
    for k, (cx, cy) in enumerate(((w / 2 - r, d / 2 - r), (r - w / 2, d / 2 - r), (r - w / 2, r - d / 2), (w / 2 - r, r - d / 2))):
        a = np.linspace(k * np.pi / 2, (k + 1) * np.pi / 2, n + 1)
        out.append(np.column_stack([x + cx + r * np.cos(a), y + cy + r * np.sin(a)]))
    return np.vstack(out)


def even(outline, n: int, start=None) -> np.ndarray:
    """n points at equal steps along a ring, counterclockwise, the first at the angle `start` (degrees) seen from its centre."""
    line = shapely.LinearRing(ccw(np.array(polygon(outline).exterior.coords)))
    if start is not None:
        c = shapely.Polygon(line).centroid
        a = math.radians(start)
        ray = shapely.LineString([(c.x, c.y), (c.x + 1e3 * math.cos(a), c.y + 1e3 * math.sin(a))])
        s0 = line.project(shapely.Point(shapely.get_coordinates(line.intersection(ray))[0]))
    else:
        s0 = 0.0
    return np.array([line.interpolate((s0 + line.length * i / n) % line.length).coords[0] for i in range(n)])


def polygon(outline) -> shapely.Polygon:
    """From a ring, a list of rings (the first is the outer one) or a shapely polygon."""
    if isinstance(outline, shapely.Polygon):
        p = outline
    elif np.ndim(outline[0][0]) == 0:
        p = shapely.Polygon(outline)
    else:
        p = shapely.Polygon(outline[0], outline[1:])
    return shapely.orient_polygons(shapely.make_valid(p) if not p.is_valid else p)


def rectangle(x, y, w, d, turn=0.0) -> shapely.Polygon:
    a = math.radians(turn)
    c, s = math.cos(a), math.sin(a)
    return shapely.Polygon([(x + u * c - v * s, y + u * s + v * c)
                            for u, v in ((-w / 2, -d / 2), (w / 2, -d / 2), (w / 2, d / 2), (-w / 2, d / 2))])


def circle(x, y, r, n=32, turn=0.0) -> shapely.Polygon:
    a = np.radians(turn) + np.arange(n) * 2 * np.pi / n
    return shapely.Polygon(np.column_stack([x + r * np.cos(a), y + r * np.sin(a)]))


def head(kind: str, w: float, h: float) -> list:
    """The outline of an opening: (u, z) from the middle of its foot, counterclockwise."""
    r = w / 2
    if kind == "round":  # half circle
        a = np.linspace(0, np.pi, 11)
        top = [(r * math.cos(t), h - r + r * math.sin(t)) for t in a]
    elif kind == "segment":
        rise = w * 0.16
        a = np.linspace(1, -1, 7)
        top = [(r * t, h - rise * t * t) for t in a]
    elif kind == "pointed":  # two arcs around the opposite springing points
        t = np.linspace(0, np.pi / 3, 6)
        rise = w * math.sin(np.pi / 3)
        right = [(-r + w * math.cos(k), h - rise + w * math.sin(k)) for k in t]
        top = right + [(-x, z) for x, z in right[-2::-1]]
    elif kind == "horseshoe":
        a = np.linspace(-0.45, np.pi + 0.45, 13)
        k = r * 1.12
        top = [(r * 0.86, h - k * 1.0 - k * math.sin(0.45))] + [(k * math.cos(t), h - k + k * math.sin(t)) for t in a] \
            + [(-r * 0.86, h - k * 1.0 - k * math.sin(0.45))]
        r *= 0.86
    elif kind == "circle":
        a = np.linspace(0, 2 * np.pi, 17)[:-1] - np.pi / 2
        return [(r * math.cos(t), r + r * math.sin(t)) for t in a]
    else:
        top = [(r, h), (-r, h)]
    return [(-r, 0.0), (r, 0.0)] + top


class Part:
    """Triangles by material. Everything is drawn through the current placement (see `at`)."""

    def __init__(self):
        self.data: dict[str, list] = {}
        self.stack = [np.eye(4)]

    # --- placement --------------------------------------------------------------------------------------------------
    @contextmanager
    def at(self, x=0.0, y=0.0, z=0.0, turn=0.0, scale=1.0, mirror=False):
        """Draw at a place, turned counterclockwise by `turn` degrees; mirror flips x."""
        self.stack.append(self.stack[-1] @ placing(x, y, z, turn, scale, mirror))
        try:
            yield self
        finally:
            self.stack.pop()

    def add(self, mat: str, v, n, uv, f) -> None:
        """v, n: k x 3; uv: k x 2 in metres (v upwards); f: triangles."""
        v, n, uv, f = np.asarray(v, float), np.asarray(n, float), np.asarray(uv, float), np.asarray(f, np.int64)
        if not len(f):
            return
        t = self.stack[-1]
        if len(self.stack) > 1:
            v = v @ t[:3, :3].T + t[:3, 3]
            s = np.cbrt(abs(np.linalg.det(t[:3, :3])))
            n = n @ t[:3, :3].T / s
            uv = uv * s
            if np.linalg.det(t[:3, :3]) < 0:
                f = f[:, ::-1]
        self.data.setdefault(mat, []).append((v, n, uv, f))

    def put(self, part: "Part", x=0.0, y=0.0, z=0.0, turn=0.0, scale=1.0, mirror=False) -> None:
        """Another part, drawn here."""
        with self.at(x, y, z, turn, scale, mirror):
            for mat, pieces in part.data.items():
                for piece in pieces:
                    self.add(mat, *piece)

    # --- raw shapes -------------------------------------------------------------------------------------------------
    def faces(self, mat: str, v, f) -> None:
        """Flat triangles; the picture lies along the slope of each."""
        v, f = np.asarray(v, float), np.asarray(f, int)
        if not len(f):
            return
        p = v[f]
        n = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
        size = np.linalg.norm(n, axis=1)
        ok = size > 1e-9
        p, n = p[ok], n[ok] / size[ok, None]
        flat = np.abs(n[:, 2]) > 0.995
        t = np.column_stack([-n[:, 1], n[:, 0], np.zeros(len(n))])
        t[flat] = (1, 0, 0)
        t /= np.linalg.norm(t, axis=1)[:, None]
        b = np.cross(n, t)
        uv = np.stack([np.einsum("kij,kj->ki", p, t), np.einsum("kij,kj->ki", p, b)], axis=2)
        self.add(mat, p.reshape(-1, 3), np.repeat(n, 3, axis=0), uv.reshape(-1, 2), np.arange(len(p) * 3).reshape(-1, 3))

    def grid(self, mat: str, p, smooth=True, close=False, uv=None) -> None:
        """A surface through rows x columns of points. Columns to the right and rows upwards, seen from outside."""
        p = np.asarray(p, float)
        if close:
            p = np.concatenate([p, p[:, :1]], axis=1)
        r, c = p.shape[:2]
        if uv is None:
            du = np.linalg.norm(np.diff(p, axis=1), axis=2).max(0)
            dv = np.linalg.norm(np.diff(p, axis=0), axis=2).max(1)
            u, w = np.concatenate([[0], du.cumsum()]), np.concatenate([[p[0, :, 2].mean()], dv.cumsum() + p[0, :, 2].mean()])
            uv = np.stack(np.broadcast_arrays(u[None, :], w[:, None]), axis=2)
        i, j = np.meshgrid(np.arange(r - 1), np.arange(c - 1), indexing="ij")
        a, b = (i * c + j).ravel(), ((i + 1) * c + j).ravel()
        quad = np.cross(p[1:, 1:] - p[:-1, :-1], p[1:, :-1] - p[:-1, 1:])
        if smooth:
            n = np.zeros_like(p)
            n[:-1, :-1] += quad; n[1:, :-1] += quad; n[:-1, 1:] += quad; n[1:, 1:] += quad
            if close:
                n[:, 0] = n[:, -1] = n[:, 0] + n[:, -1]
            n /= np.maximum(np.linalg.norm(n, axis=2), 1e-12)[:, :, None]
            f = np.concatenate([np.column_stack([a, a + 1, b + 1]), np.column_stack([a, b + 1, b])])
            v = p.reshape(-1, 3)
            t = v[f]
            f = f[np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1) > 1e-9]
            self.add(mat, v, n.reshape(-1, 3), uv.reshape(-1, 2), f)
        else:
            k = np.column_stack([a, a + 1, b + 1, b])
            n = quad.reshape(-1, 3)
            n = n / np.maximum(np.linalg.norm(n, axis=1), 1e-12)[:, None]
            q = np.arange(len(k)) * 4
            self.add(mat, p.reshape(-1, 3)[k].reshape(-1, 3), np.repeat(n, 4, axis=0), uv.reshape(-1, 2)[k].reshape(-1, 2),
                     np.concatenate([np.column_stack([q, q + 1, q + 2]), np.column_stack([q, q + 2, q + 3])]))

    def cap(self, mat: str, outline, z, up=True) -> None:
        """A level (or, with z a function of x and y, curved) area."""
        for p in shapely.get_parts(polygon(outline) if not isinstance(outline, shapely.MultiPolygon) else outline):
            if p.geom_type != "Polygon" or p.area < 1e-4:
                continue
            tri = np.array([shapely.get_coordinates(t)[:3] for t in shapely.get_parts(shapely.constrained_delaunay_triangles(p))])
            if not len(tri):
                continue
            a = tri[:, 1] - tri[:, 0]
            b = tri[:, 2] - tri[:, 0]
            turn = a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0] < 0
            tri[turn] = tri[turn][:, ::-1]
            if not up:
                tri = tri[:, ::-1]
            xy = tri.reshape(-1, 2)
            h = np.array([z(*q) for q in xy]) if callable(z) else np.full(len(xy), float(z))
            self.faces(mat, np.column_stack([xy, h]), np.arange(len(xy)).reshape(-1, 3))

    # --- solids -----------------------------------------------------------------------------------------------------
    def walls(self, mat: str, outline, z0: float, z1: float) -> None:
        p = polygon(outline)
        for ring in (p.exterior, *p.interiors):
            r = np.array(ring.coords)
            self.grid(mat, np.stack([np.column_stack([r, np.full(len(r), z)]) for z in (z0, z1)]), smooth=False)

    def prism(self, mat: str, outline, z0: float, z1: float, top: str | None = "", bottom=False) -> None:
        """Walls and a flat top (of `top`, or of the same material; None: open)."""
        self.walls(mat, outline, z0, z1)
        if top is not None:
            self.cap(top or mat, outline, z1)
        if bottom:
            self.cap(mat, outline, z0, up=False)

    def box(self, mat: str, x, y, z, w, d, h, turn=0.0, bottom=True) -> None:
        """A box by the middle of its foot."""
        self.prism(mat, rectangle(x, y, w, d, turn), z, z + h, bottom=bottom)

    def beam(self, mat: str, a, b, w: float, h: float | None = None, ends=True) -> None:
        """A bar of square section between two points."""
        a, b = np.asarray(a, float), np.asarray(b, float)
        h = h or w
        d = b - a
        d /= max(np.linalg.norm(d), 1e-9)
        s = np.cross(d, (0, 0, 1.0))
        s = np.array([1.0, 0, 0]) if np.linalg.norm(s) < 1e-3 else s / np.linalg.norm(s)
        t = np.cross(s, d)
        k = [s * w / 2 * i + t * h / 2 * j for i, j in ((-1, -1), (-1, 1), (1, 1), (1, -1))]
        self.grid(mat, np.stack([[a + q for q in k], [b + q for q in k]]), smooth=False, close=True)
        if ends:
            self.faces(mat, [a + q for q in k] + [b + q for q in k], [(0, 2, 1), (0, 3, 2), (4, 5, 6), (4, 6, 7)])

    def tube(self, mat: str, points, r, n=8) -> None:
        """A round bar along points; r may be a list."""
        p = np.asarray(points, float)
        r = np.broadcast_to(np.asarray(r, float), len(p))
        d = np.gradient(p, axis=0)
        d /= np.maximum(np.linalg.norm(d, axis=1), 1e-9)[:, None]
        ref = np.array([0, 0, 1.0]) if abs(d[:, 2]).max() < 0.95 else np.array([1.0, 0.13, 0])
        s = np.cross(d, ref)
        s /= np.maximum(np.linalg.norm(s, axis=1), 1e-9)[:, None]
        t = np.cross(s, d)
        a = -np.arange(n) * 2 * np.pi / n
        self.grid(mat, p[:, None] + (s[:, None] * np.cos(a)[None, :, None] + t[:, None] * np.sin(a)[None, :, None]) * r[:, None, None],
                  close=True)

    def lathe(self, mat: str, x, y, profile, n=24, turn=0.0, smooth=True, arc=360.0) -> None:
        """A profile of (radius, z) from the foot upwards, turned around the axis. Sharp corners stay sharp."""
        q = np.asarray(profile, float)
        whole = arc >= 360
        a = np.radians(turn + np.arange(n if whole else n + 1) * arc / n)
        d = np.diff(q, axis=0)
        d /= np.maximum(np.linalg.norm(d, axis=1), 1e-9)[:, None]
        cuts = [0] + [i for i in range(1, len(d)) if d[i] @ d[i - 1] < SHARP] + [len(q) - 1]
        for i, j in zip(cuts, cuts[1:]):
            r, z = q[i:j + 1, 0], q[i:j + 1, 1]
            self.grid(mat, np.stack([x + r[:, None] * np.cos(a), y + r[:, None] * np.sin(a),
                                     np.broadcast_to(z[:, None], (len(r), len(a)))], axis=2), smooth=smooth, close=whole)

    def dome(self, mat: str, x, y, z, r, h=None, n=32, ribs=0, rib=None, top=0.0, turn=0.0) -> None:
        """Half an ellipsoid, open above at radius `top`; ribs of another material."""
        h = h or r
        t = np.linspace(0, math.acos(min(top / r, 1.0)), 13)
        q = np.column_stack([r * np.cos(t), z + h * np.sin(t)])
        self.lathe(mat, x, y, q, n, turn)
        for k in range(ribs):
            a = math.radians(turn) + 2 * math.pi * k / ribs
            self.tube(rib or mat, [(x + (u + 0.02 * r) * math.cos(a), y + (u + 0.02 * r) * math.sin(a), w) for u, w in q], 0.022 * r, 6)

    def sweep(self, mat: str, path, profile, close=True) -> None:
        """A moulding along a ring or line: profile of (outwards, z), from below upwards."""
        p = np.asarray(path, float)
        if close:
            p = ccw(p)
        k = len(p)
        if k < 2:
            return
        e = (np.roll(p, -1, axis=0) - p) if close else np.diff(p, axis=0)
        e = e / np.maximum(np.linalg.norm(e, axis=1), 1e-9)[:, None]
        side = np.column_stack([e[:, 1], -e[:, 0]])
        before = np.roll(side, 1, axis=0) if close else np.vstack([side[:1], side])
        after = side if close else np.vstack([side, side[-1:]])
        m = before + after
        m /= np.maximum((m * after).sum(1), 0.35)[:, None]  # the mitre, kept short at very sharp corners
        q = np.asarray(profile, float)
        rows = np.stack([np.column_stack([p + m * o, np.full(k, z)]) for o, z in q])
        for i in range(len(q) - 1):
            self.grid(mat, rows[i:i + 2], smooth=False, close=close)

    # --- roofs ------------------------------------------------------------------------------------------------------
    def pitched(self, mat: str, outline, z: float, pitch: float, rise=1e9, step=0.75, eaves=0.0, flat: str | None = None) -> float:
        """A hipped roof over any outline, cut off level at `rise`. Returns the height of its top."""
        p = polygon(outline)
        if eaves:
            p = polygon(p.buffer(eaves, join_style="mitre", mitre_limit=2.5))
        k = math.tan(math.radians(pitch))
        z -= eaves * k
        rise += eaves * k
        d, now = 0.0, p
        while True:
            e = min(d + step, rise / k)
            inner = p.buffer(-e, join_style="mitre", mitre_limit=2.5)
            lines = p.exterior if not p.interiors else p.boundary
            height = lambda x, y: z + min(k * lines.distance(shapely.Point(x, y)), rise)
            if inner.is_empty and e - d > 0.02:  # the ridge lies between: walk up to just below it
                lo, hi = d, e
                while hi - lo > 0.01:
                    mid = (lo + hi) / 2
                    lo, hi = (lo, mid) if p.buffer(-mid, join_style="mitre", mitre_limit=2.5).is_empty else (mid, hi)
                e, inner = lo, p.buffer(-lo, join_style="mitre", mitre_limit=2.5)
            if inner.is_empty or e - d < 1e-9:
                self.cap(flat or mat, now, height)
                return z + min(k * e, rise)
            band = now.difference(inner)
            self.cap(mat, band if band.geom_type == "MultiPolygon" else band, height)
            d, now = e, inner
            if d >= rise / k - 1e-6:
                self.cap(flat or mat, inner, z + rise)
                return z + rise

    def gable(self, mat: str, x, y, z, w, d, rise, turn=0.0, wall: str | None = None, eaves=0.3) -> None:
        """Two slopes over a w x d rectangle, the ridge along its depth d."""
        with self.at(x, y, z, turn):
            a, b, drop = w / 2 + eaves, d / 2 + eaves, rise * eaves / (w / 2)
            for s in (1, -1):
                q = [(s * a, -s * b, -drop), (s * a, s * b, -drop), (0, s * b, rise), (0, -s * b, rise)]
                self.faces(mat, q, [(0, 1, 2), (0, 2, 3)])
                self.faces(mat, [(u, v, t - 0.02) for u, v, t in q], [(2, 1, 0), (3, 2, 0)])
                if wall:
                    self.faces(wall, [(-w / 2 * s, -d / 2 * s, 0), (w / 2 * s, -d / 2 * s, 0), (0, -d / 2 * s, rise)], [(0, 1, 2)])

    def spire(self, mat: str, outline, z: float, h: float, x=None, y=None) -> None:
        """Straight sides from an outline to a point."""
        r = ccw(np.array(polygon(outline).exterior.coords))
        c = (np.mean(r[:, 0]) if x is None else x, np.mean(r[:, 1]) if y is None else y, z + h)
        k = len(r)
        self.faces(mat, np.vstack([np.column_stack([r, np.full(k, z)]), c]), [(i, (i + 1) % k, k) for i in range(k)])

    def loft(self, mat: str, rings, smooth=False, top: str | None = None) -> None:
        """Between rings of the same number of points, each a list of (x, y, z)."""
        self.grid(mat, np.asarray(rings, float), smooth=smooth, close=True)
        if top:
            r = np.asarray(rings[-1], float)
            self.cap(top, r[:, :2], float(r[:, 2].mean()))

    # --- walls with openings ----------------------------------------------------------------------------------------
    def wall(self, mat: str, a, b, z0: float, z1: float, openings=()) -> None:
        """A wall from a to b. openings: (u from a, z of the foot, Window or list of (u, z) outline)."""
        a, b = np.asarray(a, float), np.asarray(b, float)
        length = float(np.linalg.norm(b - a))
        turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
        face = shapely.box(0, z0, length, z1)
        holes = []
        with self.at(a[0], a[1], 0, turn):
            for u, z, w in openings:
                if w.hole:
                    holes.append(shapely.Polygon([(u + x, z + y) for x, y in w.hole]))
                self.put(w, u, 0, z)
            if holes:
                face = face.difference(shapely.union_all(holes))
            for p in shapely.get_parts(face):
                if p.geom_type != "Polygon" or p.area < 1e-3:
                    continue
                t = np.array([shapely.get_coordinates(k)[:3] for k in shapely.get_parts(shapely.constrained_delaunay_triangles(p))])
                d, e = t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
                flip = d[:, 0] * e[:, 1] - d[:, 1] * e[:, 0] < 0
                t[flip] = t[flip][:, ::-1]
                q = t.reshape(-1, 2)
                v = np.column_stack([q[:, 0], np.zeros(len(q)), q[:, 1]])
                self.add(mat, v, np.tile((0.0, -1.0, 0.0), (len(q), 1)), q, np.arange(len(q)).reshape(-1, 3))

    def porch(self, mat: str, x, y, z, w, d, h, openings=(), turn=0.0, top: str | None = "") -> None:
        """A block by the middle of its foot with real openings in its front: (u from the middle, z above its foot, Window).
        For portals and gables in front of a wall; the windows have to be less deep than the block."""
        with self.at(x, y, z, turn):
            a, b = w / 2, d / 2
            self.wall(mat, (-a, -b), (a, -b), 0, h, [(u + a, v, o) for u, v, o in openings])
            for p, q in (((a, -b), (a, b)), ((a, b), (-a, b)), ((-a, b), (-a, -b))):
                self.wall(mat, p, q, 0, h)
            if top is not None:
                self.cap(top or mat, rectangle(0, 0, w, d), h)

    def front(self, mat: str, a, b, z0: float, z1: float, rows, extra=()) -> None:
        """A wall with rows of windows. A row: (z, Window, spacing in metres or a whole number of windows[, margin])."""
        length = math.dist(a, b)
        found = list(extra)
        for z, w, every, *rest in rows:
            margin = rest[0] if rest else 0.0
            free = length - 2 * margin
            n = every if isinstance(every, int) else int(free / every + 0.35)
            if n > 0 and free / n >= w.width:
                found += [(margin + free * (i + 0.5) / n, z, w) for i in range(n)]
        self.wall(mat, a, b, z0, z1, found)

    def fronts(self, mat: str, outline, z0: float, z1: float, rows, least=2.5, holes=True) -> None:
        """Every side of an outline as a front; sides shorter than `least` stay plain."""
        p = polygon(outline)
        for ring in (p.exterior, *(p.interiors if holes else ())):
            r = np.array(ring.coords)
            for a, b in zip(r, r[1:]):
                self.front(mat, a, b, z0, z1, rows if math.dist(a, b) >= least else ())

    # --- pieces -----------------------------------------------------------------------------------------------------
    def column(self, mat: str, x, y, z, h, r, n=12, base=True) -> None:
        k = r if base else 0
        if base:
            self.box(mat, x, y, z, 2.7 * r, 2.7 * r, 0.5 * r)
            self.box(mat, x, y, z + h - 0.35 * r, 2.8 * r, 2.8 * r, 0.35 * r)
        self.lathe(mat, x, y, [(1.3 * r, z + 0.5 * k), (1.3 * r, z + 0.8 * k), (r, z + 1.0 * k), (0.98 * r, z + h * 0.4),
                               (0.84 * r, z + h - 2.0 * k), (0.95 * r, z + h - 1.9 * k), (0.88 * r, z + h - 1.7 * k),
                               (1.25 * r, z + h - 0.35 * k)], n)

    def pilasters(self, mat: str, a, b, z0, z1, every, w=0.8, out=0.25, margin=0.4, ends=True) -> None:
        a, b = np.asarray(a, float), np.asarray(b, float)
        length = math.dist(a, b)
        n = max(1, round((length - 2 * margin) / every)) if not isinstance(every, int) else every
        turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
        p = Part()
        h = z1 - z0
        p.box(mat, 0, -out / 2, 0, w, out, h)
        p.box(mat, 0, -out * 0.65, 0, w * 1.25, out * 1.3, min(0.6, h * 0.08))
        p.box(mat, 0, -out * 0.65, h - min(0.9, h * 0.1), w * 1.3, out * 1.3, min(0.9, h * 0.1))
        for i in range(n + 1):
            if not ends and i in (0, n):
                continue
            q = a + (b - a) / length * (margin + (length - 2 * margin) * i / n)
            self.put(p, q[0], q[1], z0, turn)

    def balustrade(self, mat: str, path, z, h=1.1, close=True, urn: str | None = None, every=4.0, pier=0.55) -> None:
        """A stone parapet with balusters, piers and, if asked, a statue or a vase on each pier."""
        p = ccw(path) if close else np.asarray(path, float)
        bal = Part()
        bal.lathe(mat, 0, 0, [(0.07, 0), (0.12, 0.28 * h), (0.05, 0.58 * h), (0.09, 0.7 * h)], 5)
        post = Part()
        post.box(mat, 0, 0, 0, pier, pier, h * 1.02)
        post.box(mat, 0, 0, h * 1.02, pier * 1.25, pier * 1.25, 0.12)
        if urn == "vase":
            post.lathe(mat, 0, 0, [(0.18, h + 0.1), (0.1, h + 0.3), (0.32, h + 0.7), (0.36, h + 0.95), (0.2, h + 1.05), (0.22, h + 1.15), (0.02, h + 1.6)], 10)
        elif urn == "ball":
            post.lathe(mat, 0, 0, [(0.12, h + 0.1), (0.1, h + 0.25), (0.26, h + 0.45), (0.28, h + 0.6), (0.18, h + 0.78), (0.01, h + 0.9)], 10)
        elif urn == "statue":
            post.statue(mat, 0, 0, h + 0.1, 2.6)
        ends = np.vstack([p, p[:1]]) if close else p
        for a, b in zip(ends, ends[1:]):
            length = math.dist(a, b)
            if length < 0.05:
                continue
            turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            with self.at(a[0], a[1], z, turn):
                self.box(mat, length / 2, 0, 0, length, 0.32, 0.18 * h)
                self.box(mat, length / 2, 0, 0.7 * h, length, 0.36, 0.22 * h)
                n = max(1, round(length / every))
                for i in range(n if close else n + 1):
                    self.put(post, length * i / n)
                for i in range(n):
                    k = int((length / n - pier) / 0.42)
                    for j in range(k):
                        self.put(bal, length * i / n + pier / 2 + (length / n - pier) * (j + 0.5) / k, 0, 0.18 * h * 0.99)

    def statue(self, mat: str, x, y, z, h, turn=0.0) -> None:
        """A standing, robed figure."""
        with self.at(x, y, z, turn, h / 1.8):
            t = np.arange(12) * np.pi / 6
            rows = []
            for zz, rx, ry, sway in ((0, .26, .24, 0), (.25, .22, .20, .02), (.6, .20, .17, .03), (.95, .20, .15, .01), (1.15, .19, .13, 0),
                                     (1.38, .25, .14, -.01), (1.46, .20, .12, 0), (1.5, .07, .07, 0), (1.54, .06, .06, 0)):
                fold = 1 + 0.10 * np.cos(4 * t + zz * 2) * (zz < 1.0)
                rows.append(np.column_stack([sway + rx * fold * np.cos(t), ry * fold * np.sin(t), np.full(12, zz)]))
            self.grid(mat, rows, close=True)
            self.lathe(mat, 0, -0.01, [(.05, 1.52), (.095, 1.58), (.105, 1.67), (.08, 1.76), (.01, 1.8)], 10)
            self.tube(mat, [(.24, 0, 1.4), (.31, -.03, 1.15), (.2, -.17, 1.02)], [.06, .055, .04], 6)
            self.tube(mat, [(-.24, 0, 1.4), (-.33, -.05, 1.15), (-.28, -.24, 1.25)], [.06, .055, .04], 6)

    def merlons(self, mat: str, path, z, w=0.9, gap=0.8, h=1.1, thick=0.5, point=0.0, close=True) -> None:
        p = ccw(path) if close else np.asarray(path, float)
        one = Part()
        one.box(mat, 0, 0, 0, w, thick, h, bottom=False)
        if point:
            one.spire(mat, rectangle(0, 0, w, thick), h, point)
        ends = np.vstack([p, p[:1]]) if close else p
        for a, b in zip(ends, ends[1:]):
            length = math.dist(a, b)
            n = max(1, round(length / (w + gap)))
            turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            for i in range(n):
                t = (i + 0.5) / n
                self.put(one, a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, z, turn)

    def pinnacle(self, mat: str, x, y, z, h, w=0.8, turn=0.0) -> None:
        """A gothic pinnacle: a square shaft with a tall pointed top and a knob."""
        with self.at(x, y, z, turn):
            self.box(mat, 0, 0, 0, w, w, h * 0.45, bottom=False)
            self.box(mat, 0, 0, h * 0.45, w * 1.3, w * 1.3, h * 0.04)
            self.spire(mat, rectangle(0, 0, w * 0.95, w * 0.95), h * 0.49, h * 0.5)
            for k in range(4):
                a = math.radians(45 + 90 * k)
                self.spire(mat, rectangle(w * 0.6 * math.cos(a), w * 0.6 * math.sin(a), w * 0.3, w * 0.3), h * 0.45, h * 0.2)

    def buttresses(self, mat: str, path, z0, z1, every, w=1.2, out=2.2, top=0.0, close=True, margin=0.0) -> None:
        """Piers that step back once on their way up, along a ring or line; top: height of the pinnacle on each."""
        p = ccw(path) if close else np.asarray(path, float)
        ends = np.vstack([p, p[:1]]) if close else p
        h = z1 - z0
        one = Part()
        for lo, hi, o in ((0, 0.55, out), (0.55, 0.9, out * 0.7)):
            one.box(mat, 0, -o / 2, lo * h, w, o, (hi - lo) * h, bottom=False)
            one.faces(mat, [(-w / 2, -o, hi * h), (w / 2, -o, hi * h), (w / 2, -o * 0.55, (hi + 0.08) * h), (-w / 2, -o * 0.55, (hi + 0.08) * h)], [(0, 1, 2), (0, 2, 3)])
        if top:
            one.pinnacle(mat, 0, -out * 0.35, h * 0.9, top, w * 0.8)
        for a, b in zip(ends, ends[1:]):
            length = math.dist(a, b)
            if length < every * 0.6:
                continue
            n = max(1, round((length - 2 * margin) / every))
            turn = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            for i in range(n + 1):
                t = (margin + (length - 2 * margin) * i / n) / length
                self.put(one, a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, z0, turn)

    def steps(self, mat: str, x, y, z, w, d, h, n=6, turn=0.0) -> None:
        """Steps going down towards the front (-y) from a landing at height z + h."""
        with self.at(x, y, z, turn):
            for i in range(n):
                self.box(mat, 0, -d * (i + 0.5) / n, 0, w, d / n, h * (n - i) / (n + 1), bottom=False)

    def bowl(self, mat: str, rings, step=0.42) -> None:
        """Rows of seats between two rings of the same points (inner and low, outer and high), each a list of (x, y, z)."""
        a, b = (np.asarray(r, float)[::-1] for r in rings)
        n = max(2, round((b[:, 2].mean() - a[:, 2].mean()) / step))
        rows = []
        for i in range(n):
            p, q = a + (b - a) * (i / n), a + (b - a) * ((i + 1) / n)
            rows += [p, np.column_stack([p[:, :2], q[:, 2]])]
        rows.append(b)
        for i in range(len(rows) - 1):
            self.grid(mat, rows[i:i + 2], smooth=False, close=True)

    def football(self, x=0.0, y=0.0, z=0.05, turn=0.0, length=105.0, width=68.0) -> None:
        """A football pitch along y with mown stripes, lines and goals. Needs the materials grass, grass_dark and line."""
        with self.at(x, y, z, turn):
            L, W = length / 2, width / 2
            self.cap("grass", rectangle(0, 0, width + 9, length + 11), -0.02)
            n = 18
            for i in range(0, n, 2):
                self.cap("grass_dark", rectangle(0, -L + length * (i + 0.5) / n, width, length / n), 0.0)
            t = 0.12
            bar = lambda cx, cy, w, d: self.cap("line", rectangle(cx, cy, w, d), 0.02)
            for s in (-1, 1):
                bar(s * W, 0, t, length)
                bar(0, s * L, width, t)
                for w, d in ((40.32, 16.5), (18.32, 5.5)):
                    bar(0, s * (L - d), w, t)
                    for k in (-1, 1):
                        bar(k * w / 2, s * (L - d / 2), t, d)
                for k in (-1, 1):
                    self.tube("white_paint", [(k * 3.66, s * L, 0), (k * 3.66, s * L, 2.44)], 0.06, 8)
                    self.tube("dark_metal", [(k * 3.66, s * L, 2.44), (k * 3.66, s * (L + 1.0), 2.3), (k * 3.66, s * (L + 2.0), 0)], 0.03, 5)
                self.tube("white_paint", [(-3.7, s * L, 2.44), (3.7, s * L, 2.44)], 0.06, 8)
                arc = [(9.15 * math.cos(a), s * (L - 11 - 9.15 * math.sin(a))) for a in np.linspace(math.radians(37), math.radians(143), 20)]
                self.cap("line", shapely.LineString(arc).buffer(t / 2), 0.02)
                self.cap("line", circle(0, s * (L - 11), 0.12, 8), 0.02)
            bar(0, 0, width, t)
            self.cap("line", shapely.LinearRing(circle(0, 0, 9.15, 48).exterior.coords).buffer(t / 2), 0.02)

    def cross(self, mat: str, x, y, z, h, turn=0.0) -> None:
        with self.at(x, y, z, turn):
            self.lathe(mat, 0, 0, [(0.16 * h, 0), (0.17 * h, 0.1 * h), (0.02 * h, 0.24 * h)], 10)
            self.box(mat, 0, 0, 0.2 * h, 0.07 * h, 0.05 * h, 0.8 * h)
            self.box(mat, 0, 0, 0.62 * h, 0.42 * h, 0.05 * h, 0.07 * h)


def placing(x, y, z, turn, scale, mirror) -> np.ndarray:
    a = math.radians(turn)
    c, s = math.cos(a) * scale, math.sin(a) * scale
    k = -1 if mirror else 1
    return np.array([[c * k, -s, 0, x], [s * k, c, 0, y], [0, 0, scale, z], [0, 0, 0, 1.0]])


class Window(Part):
    """An opening with its reveal, glass, bars, frame and trimmings; the wall's outside is towards -y.

    fill: a material behind the opening, or None for a real hole. bars: panes across and up. trim: the moulding around
    it (width, how far it stands out). hood: "", "cornice", "pediment" or "arch". balcony: how far it stands out."""

    def __init__(self, w: float, h: float, kind="flat", depth=0.35, fill="glass", bars=(2, 3), bar="white_paint",
                 reveal="stone", trim=(0.18, 0.08), trim_mat=None, hood="", sill=True, balcony=0.0, rail="dark_metal", width=None):
        super().__init__()
        self.hole = head(kind, w, h)
        t = trim_mat or reveal
        self.width = width or w + (trim[0] * 2 if trim else 0) + 0.1
        ring = np.array(self.hole)
        k = len(ring)
        nxt = np.roll(np.arange(k), -1)
        out = np.column_stack([ring[:, 0], np.zeros(k), ring[:, 1]])
        back = out + (0, depth, 0)
        # reveals look into the opening
        self.faces(reveal, np.vstack([out, back]), [x for i in range(k) for x in ((i, i + k, nxt[i] + k), (i, nxt[i] + k, nxt[i]))])
        if fill:
            poly = shapely.Polygon(self.hole)
            c = Part()
            c.cap(fill, poly, 0.0)
            for v, n, uv, f in c.data.get(fill, ()):
                self.add(fill, np.column_stack([v[:, 0], np.full(len(v), depth), v[:, 1]]), np.tile((0.0, -1.0, 0.0), (len(v), 1)), v[:, :2], f)
            if bars:
                y, q = depth - 0.04, 0.07 if w < 2.5 else 0.12
                lo, hi = ring.min(0), ring.max(0)
                for i in range(bars[0] + 1):
                    x = lo[0] + (hi[0] - lo[0]) * i / bars[0]
                    x = min(max(x, lo[0] + q / 2), hi[0] - q / 2)
                    line = poly.intersection(shapely.LineString([(x, lo[1] - 1), (x, hi[1] + 1)]))
                    if not line.is_empty:
                        b = line.bounds
                        self.beam(bar, (x, y, b[1]), (x, y, b[3]), q, 0.06, ends=False)
                for j in range(bars[1] + 1):
                    z = lo[1] + (hi[1] - lo[1]) * j / bars[1]
                    z = min(max(z, lo[1] + q / 2), hi[1] - q / 2)
                    line = poly.intersection(shapely.LineString([(lo[0] - 1, z), (hi[0] + 1, z)]))
                    if not line.is_empty:
                        b = line.bounds
                        self.beam(bar, (b[0], y, z), (b[2], y, z), 0.06, q, ends=False)
        if trim:
            wide, deep = trim
            closed = kind == "circle"
            line = ring if closed else np.vstack([ring[1:], ring[:1]])  # up the right side, over, down the left
            e = np.diff(np.vstack([line, line[:1]]) if closed else line, axis=0)
            e /= np.maximum(np.linalg.norm(e, axis=1), 1e-9)[:, None]
            side = np.column_stack([e[:, 1], -e[:, 0]])
            a = np.roll(side, 1, axis=0) if closed else np.vstack([side[:1], side])
            b = side if closed else np.vstack([side, side[-1:]])
            m = a + b
            m /= np.maximum((m * b).sum(1), 0.4)[:, None]
            outer = line + m * wide
            p3 = lambda q, y: np.column_stack([q[:, 0], np.full(len(q), y), q[:, 1]])
            self.grid(t, [p3(line, 0.0), p3(line, -deep)][::-1], smooth=False, close=closed)
            self.grid(t, [p3(outer, -deep), p3(line, -deep)], smooth=False, close=closed)
            self.grid(t, [p3(outer, 0.0), p3(outer, -deep)], smooth=False, close=closed)
            r = w / 2 + wide
            if hood in ("cornice", "pediment", "arch"):
                top = h + wide
                self.box(t, 0, -0.14, top, 2 * r + 0.3, 0.28, 0.16)
                if hood == "pediment":
                    rise = 0.24 * (2 * r)
                    q = [(-r - 0.2, top + 0.16), (r + 0.2, top + 0.16), (0, top + 0.16 + rise)]
                    self.faces(t, [(x, -0.22, z) for x, z in q] + [(x, 0, z) for x, z in q],
                               [(0, 1, 2), (1, 4, 5), (1, 5, 2), (2, 5, 3), (2, 3, 0)])
                elif hood == "arch":
                    c = np.linspace(0, np.pi, 9)
                    q = [((r + 0.2) * math.cos(x), top + 0.16 + 0.5 * r * math.sin(x)) for x in c]
                    f = [(0, i, i + 1) for i in range(1, 8)]
                    self.faces(t, [(x, -0.22, z) for x, z in q], f)
                    self.grid(t, [[(x, -0.22, z) for x, z in q], [(x, 0, z) for x, z in q]][::-1], smooth=False)
        if sill and kind != "circle":
            self.box(t, 0, -0.1, -0.16, w + 0.4, 0.3, 0.16)
        if balcony:
            r = w / 2 + 0.35
            self.box(t, 0, -balcony / 2, -0.2, 2 * r, balcony, 0.2)
            for x in (-r + 0.2, r - 0.2):
                self.box(t, x, -balcony * 0.35, -0.6, 0.22, balcony * 0.7, 0.4)
            path = [(-r + 0.05, 0.0), (-r + 0.05, -balcony + 0.05), (r - 0.05, -balcony + 0.05), (r - 0.05, 0.0)]
            for a, b in zip(path, path[1:]):
                self.beam(rail, (*a, 1.02), (*b, 1.02), 0.06)
                self.beam(rail, (*a, 0.08), (*b, 0.08), 0.04)
                n = max(1, round(math.dist(a, b) / 0.2))
                for i in range(n + 1):
                    x, y = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
                    self.beam(rail, (x, y, 0.05), (x, y, 1.0), 0.026, ends=False)


class Model(Part):
    """A landmark being drawn, with its materials; `write` saves it as a GLB."""

    def __init__(self, here: Path | None = None):
        super().__init__()
        self.here = here
        self.footprint = None  # the ground it stands on, when that is not simply its outline
        self.materials: dict[str, dict] = {k: dict(zip(("picture", "size", "colour", "rough", "metal", "surface", "contrast"), v))
                                           for k, v in MATERIALS.items()}

    def material(self, name: str, like: str, **changes) -> str:
        """A new material made from another: colour, picture, size, rough, metal, surface, contrast, glow, window, sides."""
        self.materials[name] = self.materials[like] | changes
        return name

    def curtain(self, name: str, facade="office_glass", colour=None, contrast=1.0, side=1024) -> str:
        """A wall of windows from the façade pictures; clients put rooms behind its glass and light it at night."""
        f = json.loads((PICTURES / "textures.json").read_text(encoding="utf-8"))["facades"][facade]
        self.materials[name] = {"picture": f"facades/{facade}", "size": f["size_m"], "colour": colour, "rough": 0.12 if f.get("surface") == "glass" else 0.8,
                                "metal": 0, "surface": f.get("surface", "stone"), "contrast": contrast, "window": [*f["window"], *f["size_m"], f.get("rooms", 0)], "side": side}
        return name

    def outline(self, name: str) -> dict:
        """The outlines of OpenStreetMap kept for this landmark (models/outlines.json)."""
        return json.loads((self.here / "outlines.json").read_text(encoding="utf-8"))[name]

    def plan(self, name: str) -> dict:
        """The same outlines as polygons, by their id in OpenStreetMap; the footprint of the model becomes all of them."""
        plan = {p["id"]: polygon(p["rings"]) for p in self.outline(name)["parts"]}
        self.footprint = shapely.union_all(list(plan.values())).buffer(0.5).buffer(-0.3)
        return plan

    @property
    def triangles(self) -> int:
        return sum(len(p[3]) for d in self.data.values() for p in d)

    def write(self, path: Path) -> None:
        blob, views, access, images, textures, mats, prims, seen = bytearray(), [], [], [], [], [], [], {}

        def view(data: bytes, target=None) -> int:
            views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)} | ({"target": target} if target else {}))
            blob.extend(data + b"\0" * (-len(data) % 4))
            return len(views) - 1

        def texture(key, data) -> int:
            if key not in seen:
                images.append({"bufferView": view(data()), "mimeType": "image/jpeg"})
                textures.append({"source": len(images) - 1, "sampler": 0})
                seen[key] = len(textures) - 1
            return seen[key]

        for name, pieces in self.data.items():
            m = self.materials[name]
            v = np.concatenate([p[0] for p in pieces])
            n = np.concatenate([p[1] for p in pieces])
            uv = np.concatenate([p[2] for p in pieces])
            shift = np.cumsum([0] + [len(p[0]) for p in pieces[:-1]])
            f = np.concatenate([p[3] + s for p, s in zip(pieces, shift)])
            size = np.broadcast_to(np.asarray(m["size"], float), 2)
            uv = np.column_stack([uv[:, 0] / size[0], 1 - uv[:, 1] / size[1]])
            # glTF: y up
            v, n = np.column_stack([v[:, 0], v[:, 2], -v[:, 1]]), np.column_stack([n[:, 0], n[:, 2], -n[:, 1]])
            n = unit(n, v, f)
            rows = [v.astype("<f4"), np.round(n, 3).astype("<f4")] + ([uv.astype("<f4")] if m["picture"] else [])
            if m["picture"]:
                rows.append(tangents(v, n, uv, f).astype("<f4"))
            # the same corner once
            _, first, back = np.unique(np.column_stack([np.round(r, 4) for r in rows]), axis=0, return_index=True, return_inverse=True)
            rows, f = [r[first] for r in rows], back.reshape(-1)[f]
            f = f[(f[:, 0] != f[:, 1]) & (f[:, 1] != f[:, 2]) & (f[:, 0] != f[:, 2])]
            attributes = {}
            for key, r in zip(("POSITION", "NORMAL", "TEXCOORD_0", "TANGENT"), rows):
                a = {"bufferView": view(r.tobytes(), 34962), "componentType": 5126, "count": len(r), "type": f"VEC{r.shape[1]}"}
                if key == "POSITION":
                    a |= {"min": r.min(0).tolist(), "max": r.max(0).tolist()}
                access.append(a)
                attributes[key] = len(access) - 1
            small = len(rows[0]) < 65536
            access.append({"bufferView": view(f.astype("<u2" if small else "<u4").tobytes(), 34963),
                           "componentType": 5123 if small else 5125, "count": f.size, "type": "SCALAR"})
            pbr = {"metallicFactor": m["metal"], "roughnessFactor": m["rough"]}
            out = {"name": name, "pbrMetallicRoughness": pbr, "extras": {"surface_material": m["surface"]}}
            if m["picture"]:
                key = (m["picture"], m["colour"], m["contrast"])
                pbr["baseColorTexture"] = {"index": texture(key, lambda: picture(m["picture"], m["colour"], m["contrast"], m.get("side", 512)))}
                if (PICTURES / f"{m['picture']}_n.jpg").exists():
                    out["normalTexture"] = {"index": texture((m["picture"], "n"), lambda: picture(m["picture"] + "_n", side=m.get("side", 512)))}
            else:
                pbr["baseColorFactor"] = [*m["colour"], 1.0]
            if m.get("glow"):
                out["emissiveFactor"] = list(m["glow"])
            if m.get("window"):
                out["extras"]["facade"] = m["window"]
            if m.get("sides") == 2:
                out["doubleSided"] = True
            mats.append(out)
            prims.append({"attributes": attributes, "indices": len(access) - 1, "material": len(mats) - 1})
        extras = {}
        if self.footprint is not None:
            extras = {"extras": {"footprint": [[np.round(shapely.get_coordinates(r), 2).tolist() for r in (p.exterior, *p.interiors)]
                                               for p in shapely.get_parts(self.footprint.simplify(0.1)) if p.area > 1]}}
        doc = {"asset": {"version": "2.0", "generator": "fetch_core.build.modelkit"} | extras, "scene": 0, "scenes": [{"nodes": [0]}],
               "nodes": [{"mesh": 0}], "meshes": [{"primitives": prims}], "materials": mats, "accessors": access, "bufferViews": views,
               "buffers": [{"byteLength": len(blob)}]}
        if images:
            doc |= {"images": images, "textures": textures,
                    "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]}
        js = json.dumps(doc, separators=(",", ":")).encode()
        js += b" " * (-len(js) % 4)
        Path(path).write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(blob)) + struct.pack("<II", len(js), 0x4E4F534A) + js
                               + struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))


def unit(n, v, f) -> np.ndarray:
    """Normals of length 1, as glTF wants them. Where a shape has none (it shrinks to a point or a line): its triangles', or up."""
    size = np.linalg.norm(n, axis=1)
    n = np.where(size[:, None] > 1e-6, n / np.maximum(size, 1e-12)[:, None], 0.0)
    if (none := size <= 1e-6).any():
        own = np.zeros_like(v)
        across = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
        for i in range(3):
            np.add.at(own, f[:, i], across)
        size = np.linalg.norm(own, axis=1)
        n[none] = np.where(size[:, None] > 1e-12, own / np.maximum(size, 1e-12)[:, None], (0.0, 1.0, 0.0))[none]
    return n


def tangents(v, n, uv, f) -> np.ndarray:
    a, b, c = v[f[:, 0]], v[f[:, 1]], v[f[:, 2]]
    s, t = uv[f[:, 1]] - uv[f[:, 0]], uv[f[:, 2]] - uv[f[:, 0]]
    k = s[:, 0] * t[:, 1] - s[:, 1] * t[:, 0]
    k = np.where(np.abs(k) < 1e-12, 1e-12, k)
    d = ((b - a) * t[:, 1:2] - (c - a) * s[:, 1:2]) / k[:, None]
    d /= np.maximum(np.linalg.norm(d, axis=1), 1e-12)[:, None]
    e = ((c - a) * s[:, 0:1] - (b - a) * t[:, 0:1]) / k[:, None]
    total, up = np.zeros_like(v), np.zeros_like(v)
    for i in range(3):
        np.add.at(total, f[:, i], d)
        np.add.at(up, f[:, i], e)
    total -= n * (total * n).sum(1)[:, None]
    size = np.linalg.norm(total, axis=1)
    spare = np.cross(n, np.where(np.abs(n[:, :1]) > 0.9, (0, 1.0, 0), (1.0, 0, 0)))
    spare /= np.linalg.norm(spare, axis=1)[:, None]
    total = np.where(size[:, None] > 1e-6, total / np.maximum(size, 1e-12)[:, None], spare)
    # the picture's v runs down, so its upward direction is -up
    hand = np.where((np.cross(n, total) * -up).sum(1) < 0, -1.0, 1.0)
    return np.column_stack([np.round(total, 3), hand])


def make(script: Path, out: Path, variant: str = "") -> Model:
    """Runs a model script and writes its GLB. `variant` goes to scripts that model more than one place."""
    m = Model(Path(script).parent)
    scope = {"__file__": str(script), "__name__": "landmark"}
    exec(compile(Path(script).read_text(encoding="utf-8"), str(script), "exec"), scope)
    scope["make"](*((m, variant) if variant else (m,)))
    m.write(out)
    return m
