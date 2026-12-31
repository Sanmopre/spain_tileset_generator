"""The workshop of tools/make_model_assets.py: a mesh builder (that of the Blender generator, with a few more shapes), the shading
and clean-up of a finished model, and the files the tiler reads.

A model is a function build(mk, M): it draws into mk (metres, z up, origin on the ground, front to +y) with mk.lod = 0 (seen from
close by), 1 or 2 (from far away). Materials are names of pictures.MATERIALS.
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

ROOT = Path(__file__).resolve().parents[2]
GEN = ROOT / "external" / "blender_procedural_generation"
sys.path.insert(0, str(GEN / "blender"))
import meshkit                           # noqa: E402
import pictures                          # noqa: E402
from files import weld, write_level, triangles, dump          # noqa: E402, F401

V = np.array
TAU = math.tau


class Mesh(meshkit.Mesh):
    """meshkit.Mesh with rounded bodies, steel sections and things that point anywhere"""

    def num(self, close, mid=None, far=None):
        """a number per level: sides of a round body, copies of something small"""
        mid = max(3, close // 2) if mid is None else mid
        return (close, mid, max(3, mid // 2) if far is None else far)[self.lod]

    def _around(self, f0, b, rows, mat):
        """texture coordinates of a round body, unrolled: rows = [(first vertex, sides, girth, metres along)]"""
        if len(self.v) == b: return                                     # (too small for this level)
        size = pictures.MATERIALS[mat]["size"]; at = {}
        for v, k, g, h in rows:
            for i in range(k): at[b + v + i] = (i, k, g, h)
        end = at[max(at)]                                                    # (the caps of a tube have points of their own)
        for f in range(f0, len(self.f)):
            c = [at.get(i, end) for i in self.f[f]]
            if len({q[3] for q in c}) < 2 and len(c) != 4: continue          # a cap
            last = any(i == k - 1 and k > 1 for i, k, _, _ in c); full = max(k for _, k, _, _ in c); g = max(q[2] for q in c); mid = [((i or k) if last else i) / k for i, k, _, _ in c if k > 1]
            self.uv[f] = [((((i or k) if last else i) / k if k > 1 else sum(mid) / len(mid)) * g / size, h / size) for i, k, _, h in c]

    def lathe(self, prof, x, y, mat, seg=12, z=0.0, axis="z", smooth=True):
        """turned solid: prof = [(radius, height)] from bottom to top (with one row of points for each, as the unrolled picture needs)"""
        if self.lod: seg = max(5, seg // 2)
        f0, b, n = len(self.f), len(self.v), len(prof); P = (lambda a, q, h: (x + a, y + q, z + h)) if axis == "z" else (lambda a, q, h: (x + a, y + h, z + q))
        vs = [P(r * math.cos(k * TAU / seg), r * math.sin(k * TAU / seg), h) for r, h in prof for k in range(seg)]
        fs = [(i * seg + k, i * seg + (k + 1) % seg, (i + 1) * seg + (k + 1) % seg, (i + 1) * seg + k) for i in range(n - 1) for k in range(seg)]
        self.add(vs, fs + [tuple(reversed(range(seg))), tuple((n - 1) * seg + k for k in range(seg))], mat, smooth=smooth); h, rows = 0.0, []
        for i, (r, q) in enumerate(prof):
            if i: h += math.hypot(r - prof[i - 1][0], q - prof[i - 1][1])
            rows.append((i * seg, seg, TAU * max(p[0] for p in prof), h))
        self._around(f0, b, rows, mat)

    def tube(self, path, r, mat, res=8, closed=False):
        """round bar along a line of points"""
        if self.lod: res = max(3, res // 2)
        f0, b, n = len(self.f), len(self.v), len(path); vs, up = [], None
        for i, p in enumerate(path):
            t = V(path[(i + 1) % n] if i < n - 1 or closed else p, float) - V(path[i - 1] if i or closed else p, float); t /= max(np.linalg.norm(t), 1e-12)
            if up is None: up = V([0, 0, 1.] if abs(t[2]) < .9 else [1., 0, 0])
            s = np.cross(t, up); s /= max(np.linalg.norm(s), 1e-12); up = np.cross(s, t)
            vs += [tuple(p + (s * math.cos((k + .5) * TAU / res) + up * math.sin((k + .5) * TAU / res)) * r) for k in range(res)]
        fs = [(i * res + a, i * res + (a + 1) % res, (i + 1) % n * res + (a + 1) % res, (i + 1) % n * res + a) for i in range(n if closed else n - 1) for a in range(res)]
        if not closed: fs += [tuple(reversed(range(res))), tuple((n - 1) * res + a for a in range(res))]
        self.add(vs, fs, mat, smooth=res > 4); h, rows = 0.0, []
        for i, p in enumerate(path):
            if i: h += math.dist(p, path[i - 1])
            rows.append((i * res, res, TAU * r, h))
        if not closed: self._around(f0, b, rows, mat)

    def loft(self, rings, mat, seg=3, caps=(True, True), smooth=True):
        """body of rounded rectangles, one above the other: rings = [(z, half x, half y, radius[, x, y])]"""
        seg = (seg, 1, 0)[self.lod] if seg else 0
        k = 4 * (seg + 1); vs = []
        for z, hx, hy, r, *o in rings:
            ox, oy = o or (0, 0); r = min(r, hx, hy)
            for q, (sx, sy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
                for i in range(seg + 1):
                    a = (q + (i / seg if seg else .5)) * math.pi / 2
                    c, s = (math.cos(a), math.sin(a)) if seg else (sx, sy)
                    vs.append((ox + sx * (hx - r) + c * r, oy + sy * (hy - r) + s * r, z))
        fs = [(i * k + a, i * k + (a + 1) % k, (i + 1) * k + (a + 1) % k, (i + 1) * k + a) for i in range(len(rings) - 1) for a in range(k)]
        if caps[0]: fs.append(tuple(reversed(range(k))))
        if caps[1]: fs.append(tuple((len(rings) - 1) * k + a for a in range(k)))
        self.add(vs, fs, mat, smooth=smooth, closed=all(caps))
        return self

    def rbox(self, hx, hy, z0, z1, r, mat, x=0.0, y=0.0, top=.0, seg=3):
        """standing box with rounded upright edges; top: chamfer of the upper edge"""
        t = top if self.lod == 0 else 0
        rings = [(z0, hx, hy, r, x, y), (z1 - t, hx, hy, r, x, y)] + ([(z1, hx - t, hy - t, max(r - t, .001), x, y)] if t else [])
        return self.loft(rings, mat, seg)

    def frame(self, a, b, up=(0, 0, 1)):
        a, b = V(a, float), V(b, float); t = b - a; L = np.linalg.norm(t); t = t / max(L, 1e-9); up = V(up, float)
        if abs(np.dot(up, t)) > .98: up = V([1., 0, 0]) if abs(t[0]) < .9 else V([0., 1, 0])
        s = np.cross(t, up); s /= np.linalg.norm(s); return a, b, t, s, np.cross(s, t)

    def bar(self, a, b, prof, mat, up=(0, 0, 1), prof2=None, smooth=False, caps=True):
        """section prof = [(sideways, up)] from a to b (prof2 at b)"""
        a, b, t, s, u = self.frame(a, b, up); k = len(prof)
        vs = [tuple(a + s * p + u * q) for p, q in prof] + [tuple(b + s * p + u * q) for p, q in (prof2 or prof)]
        fs = [(i, (i + 1) % k, k + (i + 1) % k, k + i) for i in range(k)]
        if caps: fs += [tuple(reversed(range(k))), tuple(range(k, 2 * k))]
        self.add(vs, fs, mat, smooth=smooth, closed=caps)

    def flat(self, a, b, w, h, mat, up=(0, 0, 1)):
        """rectangular bar, w across and h up"""
        self.bar(a, b, [(-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)], mat, up)

    def angle(self, a, b, w, t, mat, up=(0, 0, 1), flip=1):
        """steel angle (L); from far away a flat strip"""
        if self.lod == 2: return self.bar(a, b, [(-w / 2, 0), (w / 2, 0), (w * .2, w * .5)], mat, up, caps=False)
        f = flip; self.bar(a, b, [(0, 0), (f * w, 0), (f * w, t), (f * t, t), (f * t, w), (0, w)][::f], mat, up)

    def ibeam(self, a, b, w, h, mat, t=None, up=(0, 0, 1)):
        t = t or h * .07; w /= 2; h /= 2; q = t * .4
        if self.lod == 2: return self.flat(a, b, w * 2, h * 2, mat, up)
        self.bar(a, b, [(-w, -h), (w, -h), (w, -h + t), (q, -h + t), (q, h - t), (w, h - t), (w, h), (-w, h), (-w, h - t), (-q, h - t), (-q, -h + t), (-w, -h + t)], mat, up)

    def rod(self, a, b, r, mat, seg=8, r2=None, caps=True):
        f0, v0 = len(self.f), len(self.v); seg = self.num(seg); p = lambda q: [(math.cos((i + .5) * TAU / seg) * q, math.sin((i + .5) * TAU / seg) * q) for i in range(seg)]
        self.bar(a, b, p(r), mat, prof2=p(r if r2 is None else r2), smooth=seg > 4, caps=caps)
        self._around(f0, v0, [(0, seg, TAU * r, 0.0), (seg, seg, TAU * r, math.dist(a, b))], mat)

    def spun(self, a, b, prof, mat, seg=12, caps=True):
        """turned body along any axis: prof = [(radius, distance from a)]; a radius of 0 closes it; caps=False: open ends stay open"""
        seg = self.num(seg); a, b, t, s, u = self.frame(a, b); vs, fs, rows, un = [], [], [], []; f0, v0 = len(self.f), len(self.v); run, last = 0.0, None
        for r, h in prof:
            run += math.hypot(r - last[0], h - last[1]) if last else 0; last = (r, h); un.append((len(vs), 1 if r < 1e-6 else seg, TAU * max(q[0] for q in prof), run))
            c = a + t * h
            if r < 1e-6: rows.append([len(vs)]); vs.append(tuple(c)); continue
            rows.append(list(range(len(vs), len(vs) + seg)))
            vs += [tuple(c + (s * math.cos(i * TAU / seg) + u * math.sin(i * TAU / seg)) * r) for i in range(seg)]
        for p, q in zip(rows, rows[1:]):
            for i in range(seg):
                j = (i + 1) % seg; f = (p[i % len(p)], p[j % len(p)], q[j % len(q)], q[i % len(q)]); f = tuple(dict.fromkeys(f))
                if len(f) > 2: fs.append(f)
        for r in (rows[0], rows[-1]):
            if caps and len(r) > 1: fs.append(tuple(reversed(r)) if r is rows[0] else tuple(r))
        self.add(vs, fs, mat, smooth=True); self._around(f0, v0, un, mat)

    def bolt(self, x, y, z, r=.012, h=.012, mat="steel", axis=(0, 0, 1)):
        if self.lod: return
        a = V([x, y, z], float); self.bar(a, a + V(axis, float) * h, [(math.cos(i * TAU / 6) * r, math.sin(i * TAU / 6) * r) for i in range(6)], mat)

    def picture(self, x0, x1, z0, z1, y, cell, mat="print"):
        """picture that faces +y, readable from there. cell: name in the atlas of pictures.py"""
        u0, v0, u1, v1 = pictures.cell(cell)
        self.card((x1, y, z0), (x0, y, z0), (x0, y, z1), (x1, y, z1), mat, (u0, v0, u1, v1))

    def plate(self, poly, y, thick, cell, mat="print", back="steel", rim=None):
        """sign: polygon [(x, z)] with a picture on its front (+y) at y, its back and edge of sheet metal"""
        u0, v0, u1, v1 = pictures.cell(cell); xs, zs = [p[0] for p in poly], [p[1] for p in poly]
        x0, x1, z0, z1 = min(xs), max(xs), min(zs), max(zs); n = len(poly)
        area = sum(poly[i][0] * poly[(i + 1) % n][1] - poly[(i + 1) % n][0] * poly[i][1] for i in range(n))
        if area > 0: poly = poly[::-1]                                  # clockwise in (x, z) is counter-clockwise seen from +y
        self.add([(x, y, z) for x, z in poly], [tuple(range(n))], mat, uvs=[(u0 + (x1 - x) / (x1 - x0) * (u1 - u0), v0 + (z - z0) / (z1 - z0) * (v1 - v0)) for x, z in poly], closed=False)
        vs = [(x, y, z) for x, z in poly] + [(x, y - thick, z) for x, z in poly]
        self.add(vs, [tuple(reversed(range(n, 2 * n)))] + ([(i, n + i, n + (i + 1) % n, (i + 1) % n) for i in range(n)] if self.lod < 2 else []), back, closed=False)

    def plate_flat(self, poly, y, mat):
        self.add([(x, y, z) for x, z in reversed(poly)], [tuple(range(len(poly)))], mat, closed=False)

    def sub(self):
        return Mesh(self.lod)

    def put(self, other, t=(0, 0, 0), yaw=0.0, s=1.0):
        self.merge(other, t, yaw, s); return self


def circle(r, n, z=0.0, x=0.0, a0=0.0):
    return [(x + r * math.cos(a0 + i * TAU / n), z + r * math.sin(a0 + i * TAU / n)) for i in range(n)]


# ------------------------------------------------------------------ from the drawing to triangles
DIRS = []
for _i in range(96):
    _z = 1 - (2 * _i + 1) / 96; _a = _i * math.pi * (3 - 5 ** .5)
    DIRS.append(Vector((math.cos(_a) * math.sqrt(1 - _z * _z), math.sin(_a) * math.sqrt(1 - _z * _z), _z)))


def _bvh(me):
    return BVHTree.FromPolygons([v.co[:] for v in me.vertices], [p.vertices[:] for p in me.polygons])


def grain(mk):
    """boards, beams and poles: the picture (its fibres run up) lies along each piece, and every piece shows another part of it"""
    root = list(range(len(mk.v)))
    def find(i):
        while root[i] != i: root[i] = i = root[root[i]]
        return i
    for f in mk.f:
        for i in f[1:]: root[find(i)] = find(f[0])
    piece = {}
    for i in range(len(mk.v)): piece.setdefault(find(i), []).append(i)
    axis = {}
    for f, m, k in zip(mk.f, mk.m, range(len(mk.f))):
        if not pictures.MATERIALS.get(m, {}).get("fibres"): continue
        r = find(f[0])
        if mk.uv[k]:                                                    # (a round pole is unrolled already)
            mk.uv[k] = [(u + r * .377 % 1, v + r * .619 % 1) for u, v in mk.uv[k]]; continue
        if r not in axis:
            p = V([mk.v[i] for i in piece[r]]); p0 = p.mean(0); axis[r] = np.linalg.svd(p - p0, full_matrices=False)[2][0], p0, (len(axis) * .377 % 1, len(axis) * .619 % 1)
        a, p0, o = axis[r]; P = V([mk.v[i] for i in f]) - p0; n = np.cross(P[1] - P[0], P[2] - P[0]); s = np.cross(n, a); l = np.linalg.norm(s); size = pictures.MATERIALS[m]["size"]
        if l < 1e-9 or l < .3 * np.linalg.norm(n): mk.uv[k] = [((q[0] + q[1]) / size + o[0], q[2] / size + o[1]) for q in P]; continue        # sawn end
        s /= l; mk.uv[k] = [(float(q @ s) / size + o[0], float(q @ a) / size + o[1]) for q in P]


def finish(mk, sizes, stands=True, prune=True, sharp=38.0, shade=1.0, dirt=1.0):
    """mk -> {material: dict(p, n, uv, c, tri)}. Faces that nobody can see are dropped, edges are sharp where they are, and the vertex
    colours hold the shade in corners and under lids, and the dirt that splashes up from the ground."""
    me = mk if isinstance(mk, bpy.types.Mesh) else None
    if me is None:
        grain(mk); slots = {}
        for m in mk.m: slots.setdefault(m, bpy.data.materials.get(m) or bpy.data.materials.new(m))
        mk.m = [slots[m] for m in mk.m]; me = mk.to_mesh("t", sizes)
    if not len(me.polygons): return {}, 0
    bvh = _bvh(me); keep = np.ones(len(me.polygons), bool); eps = 4e-4
    if prune:
        for f in me.polygons:
            n = f.normal; c = f.center; pts = [c] + [c.lerp(me.vertices[i].co, .85) for i in f.vertices]
            if stands and c.z < .02 and n.z < -.9: keep[f.index] = False; continue
            dirs = [d for d in DIRS if d.dot(n) > .02 and (d.z > -.35 or not stands)]
            keep[f.index] = any(bvh.ray_cast(p + n * eps, d)[0] is None for d in dirs for p in pts)
    hidden = int(sum(len(p.vertices) - 2 for p in me.polygons if not keep[p.index]))
    me.set_sharp_from_angle(angle=math.radians(sharp)); me.calc_loop_triangles()
    nl = len(me.loops); cn = np.zeros(nl * 3, np.float32); me.corner_normals.foreach_get("vector", cn); cn = cn.reshape(-1, 3).astype(float)
    uv = np.zeros(nl * 2, np.float32); me.uv_layers[0].data.foreach_get("uv", uv); uv = uv.reshape(-1, 2)
    li = np.zeros(nl, np.int32); me.loops.foreach_get("vertex_index", li); co = np.zeros(len(me.vertices) * 3, np.float32); me.vertices.foreach_get("co", co); co = co.reshape(-1, 3)
    p = co[li]
    # shade of the sky at each corner
    key = np.round(np.concatenate([p * 2000, cn * 20], 1)).astype(np.int64); _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True); inv = inv.ravel()
    size = float(np.ptp(co, axis=0).max()); reach = min(1.2, max(.25, size * .35)); ao = np.ones(len(first))
    mid = np.zeros((nl, 3))
    for f in me.polygons: mid[list(f.loop_indices)] = f.center
    if shade:
        for k, i in enumerate(first):
            n = Vector(cn[i]); o = Vector(p[i]) * .985 + Vector(mid[i]) * .015 + n * .004; hit = tot = 0.0
            for d in DIRS[::2]:
                w = d.dot(n)
                if w < .05: continue
                tot += w; h = bvh.ray_cast(o, d, reach)
                if h[0] is not None: hit += w * (1 - .6 * h[3] / reach)
                elif stands and d.z < 0 and o.z / -d.z < reach: hit += w * .45 * (1 - o.z / -d.z / reach)
            ao[k] = 1 - .62 * shade * hit / max(tot, 1e-6)
    ao = ao[inv]; c = np.repeat(ao[:, None], 3, 1)
    if stands and dirt:
        g = np.clip(1 - p[:, 2] / .35, 0, 1)[:, None] ** 1.5 * .38 * dirt; c = c * (1 - g * V([.55, .75, 1.0]))
    tri = np.zeros(len(me.loop_triangles) * 3, np.int32); me.loop_triangles.foreach_get("loops", tri); tri = tri.reshape(-1, 3)
    pi = np.zeros(len(me.loop_triangles), np.int32); me.loop_triangles.foreach_get("polygon_index", pi)
    mi = np.zeros(len(me.polygons), np.int32); me.polygons.foreach_get("material_index", mi); names = [m.name for m in me.materials]
    out = {}
    for m in np.unique(mi):
        t = tri[(mi[pi] == m) & keep[pi]]
        if len(t): out[names[m]] = weld(p, cn, uv, c, t)
    bpy.data.meshes.remove(me)
    return out, hidden
