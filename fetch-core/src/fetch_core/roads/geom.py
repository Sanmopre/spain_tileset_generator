"""Lines as arrays of points (n x 2): lengths, offsets, cuts, roundings. Offsets are positive to the left."""
from __future__ import annotations

import numpy as np
import shapely


def clean(p: np.ndarray, tol: float = 0.02) -> np.ndarray:
    """Without points that lie on the one before; both ends stay."""
    p = np.asarray(p, float)
    keep = [0]
    for i in range(1, len(p)):
        if np.hypot(*(p[i] - p[keep[-1]])) > tol:
            keep.append(i)
    if len(keep) == 1:
        return p[[0, -1]]
    keep[-1] = len(p) - 1
    return p[keep]


def stations(p: np.ndarray) -> np.ndarray:
    return np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(p, axis=0).T))])


def length(p: np.ndarray) -> float:
    return float(np.hypot(*np.diff(p, axis=0).T).sum())


def at(p: np.ndarray, s) -> np.ndarray:
    t = stations(p)
    return np.column_stack([np.interp(s, t, p[:, 0]), np.interp(s, t, p[:, 1])])


def cut(p: np.ndarray, a: float, b: float) -> np.ndarray:
    """The part of the line between two distances."""
    t = stations(p)
    inner = (t > a + 1e-3) & (t < b - 1e-3)
    return np.vstack([at(p, [a]), p[inner], at(p, [b])])


def densify(p: np.ndarray, step: float) -> np.ndarray:
    out = [p[:1]]
    for a, b in zip(p[:-1], p[1:]):
        n = max(1, int(np.ceil(np.hypot(*(b - a)) / step)))
        out.append(a + (b - a) * (np.arange(1, n + 1) / n)[:, None])
    return np.vstack(out)


def heading(p: np.ndarray, reach: float = 6.0) -> np.ndarray:
    """Unit vector of the direction in which the line starts, over its first metres."""
    d = at(p, [min(reach, length(p))])[0] - p[0]
    n = np.hypot(*d)
    return d / n if n > 1e-9 else np.array([1.0, 0.0])


def normals(p: np.ndarray) -> np.ndarray:
    """Left normals at the points, longer in bends so that offset lines keep their distance."""
    d = np.diff(p, axis=0)
    d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
    a, b = np.vstack([d[:1], d]), np.vstack([d, d[-1:]])
    t = a + b
    n = np.hypot(*t.T)
    t = np.where(n[:, None] > 1e-6, t / np.maximum(n, 1e-9)[:, None], b)
    m = 1 / np.maximum((t * b).sum(axis=1), 0.6)
    return np.column_stack([-t[:, 1], t[:, 0]]) * m[:, None]


def offset(p: np.ndarray, d: float) -> np.ndarray:
    return p + normals(p) * d


def ribbon(p: np.ndarray, left: float, right: float) -> shapely.Polygon:
    """The ground between `left` metres to the left of the line and `right` metres to its right."""
    n = normals(p)
    g = shapely.Polygon(np.vstack([p - n * right, (p + n * left)[::-1]]))
    return g if g.is_valid else shapely.make_valid(g).buffer(0)


def rounded(p: np.ndarray, deviation: float = 0.6, reach: float = 14.0) -> np.ndarray:
    """The corners of a hand-drawn line as curves that leave it by no more than `deviation` metres; the ends stay."""
    p = clean(shapely.get_coordinates(shapely.LineString(p).simplify(0.12)))
    if len(p) < 3:
        return p
    seg = np.diff(p, axis=0)
    ls = np.hypot(*seg.T)
    u = seg / ls[:, None]
    out = [p[0]]
    for i in range(1, len(p) - 1):
        c = float(np.clip(u[i - 1] @ u[i], -1, 1))
        turn = np.arccos(c)
        if turn < np.radians(2):
            out.append(p[i])
            continue
        d = min(0.48 * ls[i - 1], 0.48 * ls[i], 2 * deviation / max(np.sin(turn / 2), 1e-6), reach)
        a, b = p[i] - u[i - 1] * d, p[i] + u[i] * d
        t = np.linspace(0, 1, int(np.clip(np.degrees(turn) / 7, 2, 12)) + 1)[:, None]
        out.extend((1 - t) ** 2 * a + 2 * t * (1 - t) * p[i] + t ** 2 * b)
    out.append(p[-1])
    return clean(np.array(out))


def bezier(p0, d0, p1, d1, n: int = 0) -> np.ndarray:
    """A smooth way from p0, leaving along d0, to p1, arriving along d1."""
    p0, p1, d0, d1 = (np.asarray(v, float) for v in (p0, p1, d0, d1))
    gap = np.hypot(*(p1 - p0))
    k = gap * (0.36 + 0.12 * (1 - float(np.clip(d0 @ d1, -1, 1))) / 2)
    turn = np.degrees(np.arccos(float(np.clip(d0 @ d1, -1, 1))))
    t = np.linspace(0, 1, (n or int(np.clip(turn / 8, 2, 14))) + 1)[:, None]
    return (1 - t) ** 3 * p0 + 3 * t * (1 - t) ** 2 * (p0 + d0 * k) + 3 * t ** 2 * (1 - t) * (p1 - d1 * k) + t ** 3 * p1


def angle(a, b) -> float:
    """Degrees from direction a to direction b, left positive."""
    return float(np.degrees(np.arctan2(a[0] * b[1] - a[1] * b[0], a[0] * b[0] + a[1] * b[1])))


def polygons(g) -> list:
    if g.geom_type == "Polygon":
        return [] if g.is_empty else [g]
    return [p for q in getattr(g, "geoms", []) for p in polygons(q)]
