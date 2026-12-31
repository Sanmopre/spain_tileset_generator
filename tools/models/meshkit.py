"""Small mesh builder for the kit pieces that are too intricate for node primitives (mouldings, turned balusters,
wrought iron, arches). Kits are plain meshes: blender/build.py makes each one once per level of detail and the
Geometry Nodes trees only instance them.

Faces without explicit UVs get box-projected ones at the metre scale of their material, like SB_PlanarUV.
"""
import math, os
import bpy
import numpy as np

FONTS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'assets', 'fonts')


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def unit(a):
    l = math.sqrt(dot(a, a)) or 1.0
    return (a[0] / l, a[1] / l, a[2] / l)


class Mesh:
    def __init__(self, lod=0, mid=False):
        """lod: 0 close, 1 lighter, 2 flat shapes. mid: of the flat ones, the richer set that stands on the wall in front of the pane"""
        self.lod, self.mid = lod, mid
        self.v, self.f, self.m, self.uv, self.s, self.n = [], [], [], [], [], []       # n: normals per corner of a face or None

    # ------------------------------------------------------------ raw
    def add(self, vs, fs, mat, uvs=None, smooth=False, closed=True, normals=None):
        """uvs: one (u, v) per vertex; closed solids are turned outside out"""
        if closed:
            vol = 0.0
            for f in fs:
                a = vs[f[0]]
                for i in range(1, len(f) - 1):
                    vol += dot(a, cross(vs[f[i]], vs[f[i + 1]]))
            if vol < 0:
                fs = [tuple(reversed(f)) for f in fs]
        b = len(self.v)
        self.v += vs
        for f in fs:
            self.f.append(tuple(b + i for i in f)); self.m.append(mat); self.s.append(smooth)
            self.uv.append([uvs[i] for i in f] if uvs else None); self.n.append([normals[i] for i in f] if normals else None)

    def merge(self, other, t=(0, 0, 0), yaw=0.0, s=1.0):
        c, q = math.cos(yaw), math.sin(yaw)
        b = len(self.v)
        self.v += [((x * c - y * q) * s + t[0], (x * q + y * c) * s + t[1], z * s + t[2]) for x, y, z in other.v]
        self.f += [tuple(b + i for i in f) for f in other.f]
        self.m += other.m; self.uv += other.uv; self.s += other.s
        self.n += [n and [(a * c - b_ * q, a * q + b_ * c, d) for a, b_, d in n] for n in other.n]

    # ------------------------------------------------------------ solids
    def box(self, x0, x1, y0, y1, z0, z1, mat, c=0.0):
        """axis-aligned box, optionally with chamfered edges (c metres, only in the closest level)"""
        x0, x1 = min(x0, x1), max(x0, x1); y0, y1 = min(y0, y1), max(y0, y1); z0, z1 = min(z0, z1), max(z0, z1)
        c = min(c, (x1 - x0) * .45, (y1 - y0) * .45, (z1 - z0) * .45) if self.lod == 0 else 0.0
        if c <= 0:
            vs = [(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
            fs = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)]
            self.add(vs, fs, mat)
            return
        X, Y, Z = (x0, x1), (y0, y1), (z0, z1)
        vs, ix = [], {}
        for i in (0, 1):
            for j in (0, 1):
                for k in (0, 1):
                    p = (X[i], Y[j], Z[k]); s = (c if i == 0 else -c, c if j == 0 else -c, c if k == 0 else -c)
                    for ax in range(3):                      # vertex on the face normal to `ax`
                        ix[i, j, k, ax] = len(vs)
                        vs.append(tuple(p[a] + (0 if a == ax else s[a]) for a in range(3)))
        g = lambda *a: ix[a]
        fs = [(g(0, 0, 0, 0), g(0, 0, 1, 0), g(0, 1, 1, 0), g(0, 1, 0, 0)), (g(1, 0, 0, 0), g(1, 1, 0, 0), g(1, 1, 1, 0), g(1, 0, 1, 0)),
              (g(0, 0, 0, 1), g(1, 0, 0, 1), g(1, 0, 1, 1), g(0, 0, 1, 1)), (g(0, 1, 0, 1), g(0, 1, 1, 1), g(1, 1, 1, 1), g(1, 1, 0, 1)),
              (g(0, 0, 0, 2), g(0, 1, 0, 2), g(1, 1, 0, 2), g(1, 0, 0, 2)), (g(0, 0, 1, 2), g(1, 0, 1, 2), g(1, 1, 1, 2), g(0, 1, 1, 2))]
        ctr = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)

        def out(f):
            n = cross(sub(vs[f[1]], vs[f[0]]), sub(vs[f[2]], vs[f[0]]))
            return f if dot(n, sub(vs[f[0]], ctr)) > 0 else tuple(reversed(f))
        for a in (0, 1):
            for b in (0, 1):
                fs.append((g(a, b, 0, 0), g(a, b, 1, 0), g(a, b, 1, 1), g(a, b, 0, 1)))
                fs.append((g(a, 0, b, 0), g(a, 1, b, 0), g(a, 1, b, 2), g(a, 0, b, 2)))
                fs.append((g(0, a, b, 1), g(1, a, b, 1), g(1, a, b, 2), g(0, a, b, 2)))
                for k in (0, 1):
                    fs.append((g(a, b, k, 0), g(a, b, k, 1), g(a, b, k, 2)))
        self.add(vs, [out(f) for f in fs], mat, closed=False)

    def prism(self, poly, y0, y1, mat, plane='xz'):
        """polygon in the XZ plane (or 'xy' / 'yz') extruded along the third axis"""
        n = len(poly)
        P = {'xz': lambda a, b, t: (a, t, b), 'xy': lambda a, b, t: (a, b, t), 'yz': lambda a, b, t: (t, a, b)}[plane]
        vs = [P(a, b, y0) for a, b in poly] + [P(a, b, y1) for a, b in poly]
        fs = [tuple(range(n)), tuple(reversed(range(n, 2 * n)))] + [(i, n + i, n + (i + 1) % n, (i + 1) % n) for i in range(n)]
        self.add(vs, fs, mat)

    def sweep(self, path, prof, mat, normal=(0, 1, 0), ccw=False, closed=False, smooth=False, caps=True):
        """closed profile [(side, up)] along a path lying in the plane of `normal`; corners are mitred.
        side points out of the path; ccw: it runs counter-clockwise seen from the normal's tip (the outlines of
        facade openings run clockwise)"""
        n, k = len(path), len(prof)
        vs = []
        for i, p in enumerate(path):
            t0 = unit(sub(p, path[i - 1])) if (i > 0 or closed) else None
            t1 = unit(sub(path[(i + 1) % n], p)) if (i < n - 1 or closed) else None
            t0 = t0 or t1; t1 = t1 or t0
            s0, s1 = unit(cross(t0, normal)), unit(cross(t1, normal))
            if not ccw:
                s0, s1 = tuple(-c for c in s0), tuple(-c for c in s1)
            s = unit((s0[0] + s1[0], s0[1] + s1[1], s0[2] + s1[2]))
            q = 1.0 / max(dot(s, s0), 0.35)
            vs += [(p[0] + s[0] * a * q + normal[0] * b, p[1] + s[1] * a * q + normal[1] * b, p[2] + s[2] * a * q + normal[2] * b)
                   for a, b in prof]
        fs = []
        for i in range(n if closed else n - 1):
            j = (i + 1) % n
            fs += [(i * k + a, i * k + (a + 1) % k, j * k + (a + 1) % k, j * k + a) for a in range(k)]
        if not closed and caps:
            fs += [tuple(reversed(range(k))), tuple((n - 1) * k + a for a in range(k))]
        self.add(vs, fs, mat, smooth=smooth)

    def tube(self, path, r, mat, res=8, closed=False):
        """round bar along any 3D path"""
        if self.lod:
            res = max(3, res // 2)
        n = len(path); vs, up = [], None
        for i, p in enumerate(path):
            a = path[i - 1] if (i > 0 or closed) else p
            b = path[(i + 1) % n] if (i < n - 1 or closed) else p
            t = unit(sub(b, a))
            if up is None:
                up = (0, 0, 1) if abs(t[2]) < .9 else (1, 0, 0)
            s = unit(cross(t, up)); up = cross(s, t)
            for k in range(res):
                q = (k + .5) * math.tau / res
                c, d = math.cos(q) * r, math.sin(q) * r
                vs.append((p[0] + s[0] * c + up[0] * d, p[1] + s[1] * c + up[1] * d, p[2] + s[2] * c + up[2] * d))
        fs = []
        for i in range(n if closed else n - 1):
            j = (i + 1) % n
            fs += [(i * res + a, i * res + (a + 1) % res, j * res + (a + 1) % res, j * res + a) for a in range(res)]
        if not closed:
            fs += [tuple(reversed(range(res))), tuple((n - 1) * res + a for a in range(res))]
        self.add(vs, fs, mat, smooth=res > 4)

    def lathe(self, prof, x, y, mat, seg=12, z=0.0, axis='z', smooth=True):
        """turned solid: prof = [(radius, height)] from bottom to top"""
        if self.lod:
            seg = max(5, seg // 2)
        vs, fs = [], []
        P = (lambda a, b, h: (x + a, y + b, z + h)) if axis == 'z' else (lambda a, b, h: (x + a, y + h, z + b))
        for r, h in prof:
            vs += [P(r * math.cos(k * math.tau / seg), r * math.sin(k * math.tau / seg), h) for k in range(seg)]
        for i in range(len(prof) - 1):
            fs += [(i * seg + k, i * seg + (k + 1) % seg, (i + 1) * seg + (k + 1) % seg, (i + 1) * seg + k) for k in range(seg)]
        fs += [tuple(reversed(range(seg))), tuple((len(prof) - 1) * seg + k for k in range(seg))]
        self.add(vs, fs, mat, smooth=smooth)

    def card(self, p0, p1, p2, p3, mat, uv=(0, 0, 1, 1), n=None):
        """textured quad p0 (u0, v0) -> p1 (u1, v0) -> p2 (u1, v1) -> p3 (u0, v1); its front is counter-clockwise"""
        u0, v0, u1, v1 = uv
        self.add([p0, p1, p2, p3], [(0, 1, 2, 3)], mat, uvs=[(u0, v0), (u1, v0), (u1, v1), (u0, v1)], closed=False, normals=n)

    def text(self, s, size, mat, x=0.0, y=0.0, z=0.0, depth=0.02, maxw=None, font=None, space=1.0):
        """raised lettering on a wall, centred at (x, z), readable from +Y (outside). font: a file of assets/fonts"""
        cu = bpy.data.curves.new('t', 'FONT')
        if font:
            cu.font = bpy.data.fonts.load(os.path.join(FONTS, font + '.ttf'), check_existing=True); cu.space_character = space
        cu.body = s; cu.size = size; cu.align_x = 'CENTER'; cu.align_y = 'CENTER'
        flat = self.lod > 0 or size < .15 and depth < .012     # small print: the edges would cost more than all the rest and nobody sees them
        cu.extrude = 0 if flat else depth / 2
        cu.resolution_u = 3 if self.lod == 0 else 1
        ob = bpy.data.objects.new('t', cu)
        me = bpy.data.meshes.new_from_object(ob)
        co = [tuple(v.co) for v in me.vertices]
        if co:
            w = max(c[0] for c in co) - min(c[0] for c in co)
            q = min(1.0, maxw / w) if maxw else 1.0
            zc = (max(c[1] for c in co) + min(c[1] for c in co)) / 2
            self.add([(x - a * q, y + b + (depth if flat and self.lod == 0 else depth / 2), z + (h - zc) * q) for a, h, b in co],
                     [tuple(p.vertices) for p in me.polygons if flat or p.normal.z > -.9], mat, closed=False)      # (the back lies on the board)
        bpy.data.objects.remove(ob); bpy.data.curves.remove(cu); bpy.data.meshes.remove(me)

    # ------------------------------------------------------------ result
    def to_mesh(self, name, uv_scale):
        me = bpy.data.meshes.new(name)
        me.from_pydata(self.v, [], self.f)
        mats = []
        idx = []
        for m in self.m:
            if m not in mats:
                mats.append(m)
            idx.append(mats.index(m))
        for m in mats:
            me.materials.append(m)
        if self.f:
            me.polygons.foreach_set('material_index', idx)
            me.polygons.foreach_set('use_smooth', self.s)
            uv = []
            for f, m, given in zip(self.f, self.m, self.uv):
                if given:
                    uv += given
                    continue
                a, b, c = (self.v[i] for i in f[:3])
                n = unit(cross(sub(b, a), sub(c, a)))
                t = cross((0, 0, 1), n)
                t = unit(t) if dot(t, t) > .0025 else (1, 0, 0)
                bt = cross(n, t); k = max(uv_scale.get(m.name, 1.0), .1)
                uv += [(dot(self.v[i], t) / k, dot(self.v[i], bt) / k) for i in f]
            me.uv_layers.new(name='UVMap').data.foreach_set('uv', np.array(uv, np.float32).ravel())
        me.update(calc_edges=True)
        if any(self.n):                                                 # leaves shaded as one soft volume; (0, 0, 0) = the normal of the face
            me.normals_split_custom_set([v for f, n in zip(self.f, self.n) for v in (n or [(0, 0, 0)] * len(f))])
        return me
