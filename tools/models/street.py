"""Street furniture: what stands along Spanish streets and roads (tiler furniture). Front to +y, x to the left of who looks at it."""
import math

from core import TAU, circle

KITS = {}


def kit(f):
    KITS[f.__name__] = f
    return f


def oval(w, h, n, z): return [(math.copysign(abs(math.cos(i * TAU / n)) ** .5, math.cos(i * TAU / n)) * w, z + math.copysign(abs(math.sin(i * TAU / n)) ** .5, math.sin(i * TAU / n)) * h) for i in range(n)]


# ------------------------------------------------------------------ traffic
def post(mk, h, r=.038, foot=True):
    mk.lathe([(r, 0), (r, h), (r * .9, h + .008)], 0, 0, "steel", (14, 10, 8)[mk.lod])
    if foot and mk.lod == 0: mk.lathe([(.11, 0), (.10, .025), (r + .004, .04)], 0, 0, "concrete", 16)


def clamps(mk, z, half, y0=.045):
    if mk.lod: return
    for s in (-1, 1):
        q = z + s * half; mk.box(-.17, .17, y0 - .004, y0 + .012, q - .02, q + .02, "alu", .003); mk.lathe([(.047, -.017), (.047, .017)], 0, 0, "steel", 12, z=q)
        for x in (-.062, .062): mk.box(x - .012, x + .012, -.02, .05, q - .015, q + .015, "steel", .002); mk.bolt(x, -.02, q, .008, .01, axis=(0, -1, 0))


def sign(mk, poly, cell, z, half, h):
    post(mk, h); clamps(mk, z, half); mk.plate(poly, .075, .018, cell)


@kit
def sign_stop(mk): sign(mk, circle(.35 / math.cos(math.pi / 8), 8, 2.35, a0=math.pi / 8), "stop", 2.35, .16, 2.72)


def corner(poly, r, n):
    """polygon with rounded corners"""
    if n < 2: return poly
    out = []
    for i, p in enumerate(poly):
        a, b = poly[i - 1], poly[(i + 1) % len(poly)]; u = [(q[0] - p[0], q[1] - p[1]) for q in (a, b)]; l = [math.hypot(*q) for q in u]; A, B = [(p[0] + q[0] / k * r, p[1] + q[1] / k * r) for q, k in zip(u, l)]
        out += [((1 - t) ** 2 * A[0] + 2 * t * (1 - t) * p[0] + t * t * B[0], (1 - t) ** 2 * A[1] + 2 * t * (1 - t) * p[1] + t * t * B[1]) for t in [k / n for k in range(n + 1)]]
    return out


@kit
def sign_give_way(mk): sign(mk, corner([(-.45, 2.72), (.45, 2.72), (0, 1.94)], .06, (5, 2, 1)[mk.lod]), "give_way", 2.45, .15, 2.75)


@kit
def sign_danger(mk): sign(mk, corner([(-.45, 1.98), (.45, 1.98), (0, 2.76)], .06, (5, 2, 1)[mk.lod]), "danger", 2.25, .15, 2.72)


def round_sign(mk, cell): sign(mk, circle(.3, (36, 20, 12)[mk.lod], 2.38), cell, 2.38, .14, 2.70)


def square_sign(mk, cell): sign(mk, corner([(-.3, 2.08), (.3, 2.08), (.3, 2.68), (-.3, 2.68)], .035, (4, 2, 1)[mk.lod]), cell, 2.38, .16, 2.72)


for _v in (20, 30, 40, 50, 60, 70, 80, 90, 100, 120): KITS[f"sign_limit_{_v}"] = lambda mk, c=f"limit_{_v}": round_sign(mk, c)
for _c in ("no_entry", "no_parking", "ahead"): KITS[f"sign_{_c}"] = lambda mk, c=_c: round_sign(mk, c)
KITS["sign_crossing"] = lambda mk: square_sign(mk, "crossing")


def signal_head(mk, z, y, lens, w=.15, d=.12, step=.24, seg=18, r=.105):
    """traffic light head: housing, door of each lamp, lens and visor. lens: from above"""
    n = len(lens); t = mk.sub(); h = n * step
    t.rbox(w, d / 2, 0, h, .03, "p_black", top=.012); mk.put(t, (0, y, z))
    for i, l in enumerate(lens):
        q = z + h - step * (i + .5); f = y + d / 2
        if mk.lod == 2: mk.plate_flat(circle(r, 8, q), f + .004, l); continue
        mk.turned((0, f, q), (0, f + 1, q), [(r + .018, -.004), (r + .018, .012), (r, .012), (r * .7, .022), (0, .028)][: 5 if mk.lod == 0 else 3] + ([] if mk.lod == 0 else [(0, .015)]), l, seg)
        k = mk.num(12, 6); a = [math.pi * (-.12 + 1.24 * i / k) for i in range(k + 1)]; R = r + .012                    # visor, open below
        vs = [(math.cos(b) * R, f, q + math.sin(b) * R) for b in a] + [(math.cos(b) * R * .97, f + .06 + .13 * max(0, math.sin(b)) ** .8, q + math.sin(b) * R * .97) for b in a]
        fs = [(i, i + 1, k + 2 + i, k + 1 + i) for i in range(k)]; mk.add(vs, fs, "p_black", smooth=True, closed=False); mk.add([(x * .985, yy, q + (zz - q) * .985) for x, yy, zz in vs], [f_[::-1] for f_ in fs], "p_black", smooth=True, closed=False)


@kit
def traffic_signals(mk):
    mk.lathe([(.17, 0), (.17, .02), (.085, .03), (.085, .55), (.07, .62), (.058, 3.15), (.03, 3.19)], 0, 0, "anthracite", (18, 10, 6)[mk.lod])
    if mk.lod == 0:
        for i in range(4): mk.bolt(.135 * math.cos(math.pi / 4 + i * TAU / 4), .135 * math.sin(math.pi / 4 + i * TAU / 4), .02, .014, .03)
        mk.box(-.05, .05, .078, .09, .16, .46, "anthracite", .004)
    signal_head(mk, 2.36, .16, ("signal_red", "signal_amber", "signal_green"))
    for z in (2.5, 2.95): mk.box(-.025, .025, .04, .11, z - .025, z + .025, "steel_dark") if mk.lod < 2 else None
    t = mk.sub(); signal_head(t, 0, .15, ("signal_stop", "signal_walk"), .125, .11, .21, 14, .085); mk.put(t, (0, 0, 2.05), math.pi / 2)              # for those on foot
    if mk.lod == 0: t = mk.sub(); t.rbox(.05, .035, 1.02, 1.24, .02, "yellow", y=.09, top=.01); t.turned((0, .12, 1.10), (0, 1, 1.10), [(.026, 0), (.026, .008), (0, .014)], "p_black", 12); mk.put(t, (0, 0, 0), math.pi / 2)


@kit
def speed_camera(mk):
    mk.rbox(.28, .28, 0, .12, .02, "concrete", top=.01); mk.lathe([(.10, .12), (.10, .16), (.075, .20), (.07, 2.0)], 0, 0, "light_grey", (16, 9, 6)[mk.lod])
    mk.loft([(1.98, .19, .24, .05), (2.02, .23, .28, .05), (2.86, .23, .28, .05), (2.93, .19, .24, .05)], "light_grey")
    if mk.lod < 2: mk.box(-.17, .17, .272, .29, 2.12, 2.42, "glass", .006); mk.box(-.17, .17, .272, .29, 2.50, 2.78, "p_black", .006)
    if mk.lod == 0:
        for x in (-.08, .08): mk.turned((x, .285, 2.64), (x, 1, 2.64), [(.055, 0), (.055, .02), (.045, .02), (.03, .008), (0, .004)], "glass", 16)
        mk.box(-.245, -.228, -.2, .2, 2.10, 2.80, "light_grey", .004); mk.box(-.235, -.215, -.02, .02, 2.40, 2.48, "steel")


# ------------------------------------------------------------------ light
def lamp_head(mk, y, z, tilt=0.0):
    """flat LED road light, 0.62 m long, seen from below with its lenses"""
    t = mk.sub(); t.loft([(0, .13, .30, .05), (.035, .15, .32, .06), (.075, .13, .28, .05), (.095, .07, .16, .04)], "anthracite"); t.box(-.105, .105, -.20, .22, -.006, .001, "bulb")
    if t.lod == 0:
        for i in range(7): t.box(-.10, .10, -.17 + i * .045, -.155 + i * .045, .07, .105, "anthracite")
        for i in range(4):
            for j in range(6): t.lathe([(.012, -.012), (.014, -.006)], -.07 + i * .047, -.16 + j * .066, "glass", 6)
    mk.put(t, (0, y, z))


@kit
def street_lamp(mk):
    """8 m column with one arm over the road (+y)"""
    h, arm = 7.6, 1.35; s = "steel"
    mk.lathe([(.082, .02), (.082, 1.15), (.075, 1.2), (.042, h - .5)], 0, 0, s, (16, 10, 6)[mk.lod])
    k = (7, 4, 2)[mk.lod]; bend = [(0, .55 * (1 - math.cos(i / k * 1.40)), h - .5 + .55 * math.sin(i / k * 1.40)) for i in range(k + 1)]; mk.tube(bend + [(0, arm - .28, h + .13)], .036, s, (10, 8, 8)[mk.lod]); lamp_head(mk, arm, h + .10)
    if mk.lod < 2: mk.box(-.17, .17, -.17, .17, 0, .02, s, .003); mk.box(-.04, .04, .07, .089, .45, .85, "anthracite", .004)
    if mk.lod == 0: [mk.bolt(x, y, .02, .016, .035) for x in (-.125, .125) for y in (-.125, .125)]


@kit
def street_lamp_old(mk):
    """cast-iron lantern of old streets, 4 m"""
    n = (20, 10, 6)[mk.lod]; P = [(.19, 0), (.19, .06), (.15, .10), (.15, .42), (.17, .46), (.10, .54), (.085, .95), (.11, .98), (.11, 1.03), (.065, 1.10), (.045, 2.75), (.075, 2.80), (.075, 2.85), (.04, 2.92), (.035, 3.12), (.09, 3.16), (.13, 3.20)]
    mk.lathe(P if mk.lod < 2 else P[::3] + [P[-1]], 0, 0, "iron", n)
    a, b, z0, z1 = .13, .215, 3.20, 3.68; c = lambda q, z: [(q * x, q * y, z) for x, y in ((1, 1), (-1, 1), (-1, -1), (1, -1))]; lo, hi = c(a, z0), c(b, z1)
    for i in range(4):
        j = (i + 1) % 4
        if mk.lod < 2: mk.rod(lo[i], hi[i], .010, "iron", 5); mk.rod(hi[i], hi[j], .012, "iron", 5); mk.add([lo[i], lo[j], hi[j], hi[i]], [(0, 1, 2, 3)], "pane", closed=False)
    mk.loft([(z1, .235, .235, .01), (z1 + .02, .245, .245, .01), (z1 + .17, .10, .10, .01), (z1 + .20, .07, .07, .01), (z1 + .27, .055, .055, .01), (z1 + .30, .012, .012, .005), (z1 + .38, .005, .005, .003)][: 7 if mk.lod < 2 else 3], "iron", 0, smooth=False)
    mk.lathe([(.035, z0 + .02), (.06, z0 + .10), (.06, z0 + .26), (.03, z0 + .34)], 0, 0, "bulb", (12, 8, 5)[mk.lod])
    if mk.lod == 0:
        for i in range(4): t = i * TAU / 4; mk.tube([(math.cos(t) * r, math.sin(t) * r, z) for r, z in ((.07, 2.83), (.17, 2.90), (.20, 3.02), (.15, 3.10), (.12, 3.18))], .010, "iron", 6)
        for i in range(8): t = i * TAU / 8; mk.rod((.155 * math.cos(t), .155 * math.sin(t), .10), (.155 * math.cos(t), .155 * math.sin(t), .42), .012, "iron", 5)


@kit
def road_lamp(mk):
    """10 m column of main roads and motorways, its arm 2 m out over the road (+y)"""
    h, arm = 9.7, 2.0; s = "steel"
    mk.lathe([(.11, .02), (.11, 1.25), (.10, 1.3), (.05, h - .8)], 0, 0, s, (16, 10, 6)[mk.lod])
    k = (8, 4, 2)[mk.lod]; bend = [(0, .9 * (1 - math.cos(i / k * 1.42)), h - .8 + .9 * math.sin(i / k * 1.42)) for i in range(k + 1)]
    mk.tube(bend + [(0, arm - .28, h + .22)], .042, s, (10, 8, 8)[mk.lod]); lamp_head(mk, arm, h + .19)
    if mk.lod < 2: mk.box(-.21, .21, -.21, .21, 0, .025, s, .003); mk.box(-.05, .05, .098, .118, .5, .95, "anthracite", .004)
    if mk.lod == 0: [mk.bolt(x, y, .025, .02, .04) for x in (-.16, .16) for y in (-.16, .16)]


@kit
def wall_lantern(mk):
    """the lantern of narrow streets, on a cast-iron arm 4 m up on a wall (the wall is at y = 0, the street at +y)"""
    y, z0, z1 = .62, 3.92, 4.40; i_ = "iron"
    mk.box(-.05, .05, 0, .03, 3.95, 4.75, i_, .006 if mk.lod == 0 else 0)
    k = (8, 4, 2)[mk.lod]; mk.tube([(0, .02 + (y - .02) * t / k, 4.62 + .20 * math.sin(math.pi * .72 * t / k)) for t in range(k + 1)], .020, i_, (8, 6, 4)[mk.lod])
    if mk.lod < 2: mk.tube([(0, .02 + .34 * t / k, 4.05 + .62 * math.sin(math.pi / 2 * t / k)) for t in range(k + 1)], .013, i_, 6)
    a, b = .11, .19; c = lambda q, z: [(q * x, y + q * w, z) for x, w in ((1, 1), (-1, 1), (-1, -1), (1, -1))]; lo, hi = c(a, z0), c(b, z1)
    for i in range(4):
        j = (i + 1) % 4
        if mk.lod < 2: mk.rod(lo[i], hi[i], .009, i_, 5); mk.rod(hi[i], hi[j], .011, i_, 5); mk.rod(lo[i], lo[j], .011, i_, 5)
        mk.add([lo[i], lo[j], hi[j], hi[i]], [(0, 1, 2, 3)], "pane", closed=False)
    t = mk.sub(); t.loft([(z1, .21, .21, .01), (z1 + .02, .22, .22, .01), (z1 + .16, .08, .08, .01), (z1 + .24, .03, .03, .01), (z1 + .36, .02, .02, .005)][: 5 if mk.lod < 2 else 3], i_, 0, smooth=False)
    t.lathe([(.03, z0 + .06), (.055, z0 + .12), (.055, z0 + .26), (.03, z0 + .34)], 0, 0, "bulb", (12, 8, 5)[mk.lod]); mk.put(t, (0, y, 0), 0)


# ------------------------------------------------------------------ buses
@kit
def bus_stop(mk):
    mk.lathe([(.042, 0), (.042, 2.95), (.02, 2.97)], 0, 0, "blue", (14, 8, 6)[mk.lod]); mk.lathe([(.12, 0), (.12, .015), (.05, .03)], 0, 0, "steel", 14) if mk.lod < 2 else None
    t = mk.sub(); t.plate(corner([(.06, 2.25), (.50, 2.25), (.50, 2.87), (.06, 2.87)], .03, (3, 1, 1)[mk.lod]), .012, .024, "bus")
    mk.put(t); b = mk.sub(); b.picture(-.50, -.06, 2.25, 2.87, .0125, "bus"); mk.put(b, (0, 0, 0), math.pi)
    if mk.lod < 2: mk.rbox(.17, .025, 1.05, 1.62, .02, "blue", y=.07, top=.006); mk.picture(-.15, .15, 1.09, 1.58, .0965, "timetable")
    if mk.lod == 0: [mk.box(.03, .10, -.018, .018, z - .02, z + .02, "steel", .003) for z in (2.35, 2.75)]


@kit
def bus_shelter(mk):
    """4.4 x 1.7 m: steel frame, glass back wall and side, lit poster case, bench, curved roof with a gutter; open to the road (+y)"""
    f = "anthracite"; w, b, h = 2.05, -.62, 2.42; s = .035
    for x in (-w, -.68, .68, w): mk.rbox(s, s, 0, h, .008, f, x, b)
    for x in (-w, w): mk.rbox(s, s, 0, h, .008, f, x, .42) if x > 0 else None
    k = (8, 4, 2)[mk.lod]; pr = [(-.82 + 1.72 * i / k, h + .02 + .16 * math.sin(math.pi * (.12 + .80 * i / k))) for i in range(k + 1)]
    mk.prism(pr + [(y, z - .045) for y, z in reversed(pr)], -w - .16, w + .16, f, "yz"); mk.box(-w, w, b - .03, b + .03, h - .09, h + .02, f); mk.box(w - .03, w + .03, b, .45, h - .09, h + .02, f)
    for i in range(3):
        x0 = -w + i * 1.37 + .05; g = lambda q: [(x0 + 1.27, b, .22), (x0, b, .22), (x0, b, h - .16), (x0 + 1.27, b, h - .16)]
        P = g(0); mk.add([(x, y + .004, z) for x, y, z in P], [(0, 1, 2, 3)], "pane", closed=False); mk.add([(x, y - .004, z) for x, y, z in P], [(3, 2, 1, 0)], "pane", closed=False)
        if mk.lod < 2:
            for z in (.20, h - .16): mk.box(x0, x0 + 1.27, b - .02, b + .02, z - .02, z + .02, f)
    if mk.lod < 2:
        for sx in (.004, -.004): Q = [(w + sx, b + .06, .22), (w + sx, .36, .22), (w + sx, .36, h - .16), (w + sx, b + .06, h - .16)]; mk.add(Q, [(0, 1, 2, 3) if sx > 0 else (3, 2, 1, 0)], "pane", closed=False)
        mk.box(w - .02, w + .02, b, .42, .18, .22, f); mk.box(-w - .02, w + .02, -.80, -.74, h - .02, h + .05, f)
    t = mk.sub(); t.rbox(.62, .07, .10, 2.12, .03, f, top=.012)                          # poster case at the left end, both sides readable
    for a in (0, math.pi): c = mk.sub(); c.picture(-.53, .53, .30, 1.95, .073, "poster_4" if a else "poster_8"); t.put(c, (0, 0, 0), a)
    mk.put(t, (-w, -.02, 0), math.pi / 2)
    for i in range((5, 1, 1)[mk.lod]): y = -.46 + i * .075 if mk.lod == 0 else -.45; mk.box(-1.05, 1.35, y, y + (.06 if mk.lod == 0 else .37), .43, .46, "slats", .005)
    for x in (-.75, 1.05): mk.box(x - .025, x + .025, -.45, -.10, .39, .43, f); mk.rbox(.025, .025, 0, .40, .005, f, x, -.28)
    if mk.lod < 2: mk.rbox(.32, .02, 1.25, 1.85, .01, "blue", .95, b + .05); mk.picture(.67, 1.23, 1.28, 1.82, b + .0725, "timetable"); mk.box(-.52, .52, .30, .36, h - .10, h + .12, f, .01); mk.picture(-.48, .48, h - .08, h + .08, .3625, "next_bus", "screen")
    if mk.lod == 0: mk.box(-1.2, 1.2, -.12, -.02, h + .055, h + .075, "bulb"); [mk.box(x - .08, x + .08, y - .08, y + .08, 0, .012, "steel", .002) for x, y in ((-w, b), (-.68, b), (.68, b), (w, b), (w, .42))]


# ------------------------------------------------------------------ to sit and to throw away
@kit
def bench(mk):
    """slats on two cast-iron legs; who sits looks to +y"""
    w = .90; rib = (0, 1, 2)[mk.lod]
    seat = [(.27 - i * .098, .445 - .012 * math.sin(i / 4 * 2.6)) for i in range(5)]; back = [(-.215 - .035 * i, .56 + i * .105) for i in range(4)]
    if mk.lod < 2:
        for y, z in seat: mk.box(-w, w, y - .043, y + .043, z - .017, z + .017, "slats", .006)
        for y, z in back: mk.bar((-w, y, z), (w, y, z), [(-.015, -.042), (.015, -.042), (.015, .042), (-.015, .042)], "slats", up=(0, -.33, 1))
    else: mk.box(-w, w, -.16, .31, .43, .46, "slats"); mk.bar((-w, -.27, .71), (w, -.27, .71), [(-.015, -.19), (.015, -.19), (.015, .19), (-.015, .19)], "slats", up=(0, -.33, 1))
    for x in (-.68, .68):
        side = [(.33, 0), (.27, 0), (.235, .10), (.24, .30), (.20, .37), (-.10, .37), (-.15, .30), (-.20, .10), (-.27, 0), (-.33, 0), (-.27, .14), (-.20, .33), (-.20, .52), (-.345, .92), (-.375, .92), (-.255, .55), (-.24, .42), (.29, .425), (.31, .40), (.285, .28)]
        mk.prism([(y, z) for y, z in side][::1 if mk.lod < 2 else 2], x - .02, x + .02, "iron", "yz")
        if mk.lod == 0: mk.tube([(x, -.255, .62), (x, -.12, .665), (x, .10, .665), (x, .27, .65), (x, .315, .59), (x, .28, .43)], .016, "iron", 8)


@kit
def waste_basket(mk):
    n = (22, 12, 7)[mk.lod]; mk.rbox(.03, .03, 0, 1.12, .006, "anthracite", 0, -.23, top=.004)
    t = mk.sub(); t.lathe([(.155, .40), (.165, .42), (.19, .86), (.20, .87), (.20, .895), (.185, .90)], 0, 0, "p_green", n)
    t.lathe([(.205, 1.02), (.205, 1.035), (.16, 1.085), (.05, 1.11)], 0, 0, "p_green", n); t.lathe([(.178, .899), (.178, .902)], 0, 0, "hole", n)
    if mk.lod < 2:
        for a in (0, 1, 2): q = math.pi / 2 + a * TAU / 3 + math.pi; t.rod((.18 * math.cos(q), .18 * math.sin(q), .88), (.18 * math.cos(q), .18 * math.sin(q), 1.03), .012, "p_green", 6)
        mk.box(-.03, .03, -.21, -.17, .50, .56, "anthracite"); mk.box(-.03, .03, -.21, -.17, .80, .86, "anthracite"); mk.box(-.05, .05, .155, .20, .955, .965, "steel")
    if mk.lod == 0:
        for i in range(18): q = i * TAU / 18; t.rod((.171 * math.cos(q), .171 * math.sin(q), .45), (.189 * math.cos(q), .189 * math.sin(q), .83), .007, "p_green", 5, caps=False)
    mk.put(t)


def igloo(mk, color, lab, hole):
    """glass or paper bank: ribbed bell with a lifting ring"""
    n = (28, 14, 8)[mk.lod]; mk.lathe([(.70, 0), (.72, .03), (.72, .10), (.755, .13), (.77, .55), (.735, 1.0), (.62, 1.32), (.40, 1.52), (.16, 1.60), (.10, 1.61)][:: 1 if mk.lod < 2 else 2], 0, 0, color, n)
    if mk.lod < 2: mk.lathe([(.105, 1.60), (.105, 1.66), (.06, 1.68)], 0, 0, "steel", 12); mk.tube([(.085 * math.cos(i * TAU / 10), 0, 1.74 + .085 * math.sin(i * TAU / 10)) for i in range(10)], .013, "steel", 6, closed=True)
    if mk.lod == 0: [mk.lathe([(r, z - .015), (r + .018, z - .008), (r + .018, z + .008), (r, z + .015)], 0, 0, color, n) for z, r in ((.13, .755), (.55, .765), (1.0, .732))]
    for a in (0, math.pi):
        t = mk.sub()
        if hole == "round": t.turned((0, .70, 1.12), (0, 1.7, 1.21), [(.135, -.08), (.135, .05), (.11, .05), (.10, -.01)][: 4 if mk.lod == 0 else 2], "p_black" if mk.lod == 0 else "hole", 18); t.turned((0, .70, 1.12), (0, 1.7, 1.21), [(.108, .0), (0, .001)], "hole", 14) if mk.lod == 0 else None
        else: t.box(-.24, .24, .62, .735, 1.06, 1.22, "p_black", .01); t.box(-.20, .20, .66, .738, 1.10, 1.18, "hole")
        t.box(-.25, .25, .72, .768, .40, .76, color, .008) if mk.lod < 2 else None; t.picture(-.24, .24, .41, .75, .7705, lab); mk.put(t, (0, 0, 0), a)


@kit
def container_glass(mk): igloo(mk, "p_green", "l_glass", "round")


def container(mk, body, lid, lab, slot=False):
    """side-loaded container of 2,400 l, 1.55 x 1.2 m, foot pedal to the pavement (+y)"""
    n = 3; mk.loft([(.10, .64, .44, .08), (.16, .69, .49, .09), (1.12, .765, .575, .10), (1.18, .775, .585, .10)], body, n, caps=(True, False))
    if mk.lod == 0:
        for z in (.45, .80): q = (z - .16) / .96; mk.loft([(z - .02, .69 + .075 * q, .49 + .085 * q, .09), (z - .012, .705 + .075 * q, .505 + .085 * q, .10), (z + .012, .705 + .075 * q, .505 + .085 * q, .10), (z + .02, .69 + .078 * q, .49 + .088 * q, .09)], body, n, caps=(False, False))
        for x in (-.62, -.31, 0, .31, .62): mk.bar((x, -.485, .18), (x * 1.07, -.572, 1.10), [(-.025, 0), (.025, 0), (.015, .022), (-.015, .022)], body, up=(0, -1, 0))
    mk.loft([(1.18, .795, .60, .11), (1.22, .80, .605, .11), (1.36, .77, .55, .13), (1.46, .64, .36, .16), (1.485, .50, .20, .14)][:: 1 if mk.lod < 2 else 2], lid, n, caps=(mk.lod == 0, True))
    for x in (-.80, .80):                                                              # the pins that the lorry grips
        if mk.lod < 2: mk.turned((x * .93, 0, .98), (x * 2, 0, .98), [(.075, 0), (.075, .02), (.035, .02), (.035, .10), (.055, .10), (.055, .115)], "steel", 14); mk.box(min(x, x * .92), max(x, x * .92), -.17, .17, .72, .86, body, .012)
    for x in (-.55, .55): [mk.rbox(.07, .07, 0, .13, .02, "p_black", x, y) for y in (-.32, .32)] if mk.lod < 2 else None
    mk.box(-.42, .42, .53, .60, .08, .13, "steel", .01) if mk.lod < 2 else None
    if mk.lod == 0: [mk.box(x - .02, x + .02, .42, .57, .09, .12, "steel") for x in (-.36, .36)]; mk.box(-.35, .35, .565, .61, 1.20, 1.25, "p_black", .01)
    if slot: mk.box(-.38, .38, .50, .60, 1.255, 1.355, "p_black", .012); mk.box(-.34, .34, .55, .603, 1.275, 1.335, "hole")
    t = mk.sub(); t.picture(-.30, .30, -.21, .21, 0, lab); q = -.088; t.v = [(x, y * math.cos(q) - z * math.sin(q), y * math.sin(q) + z * math.cos(q)) for x, y, z in t.v]; mk.put(t, (0, .548, .69)) if mk.lod else mk.put(t, (0, .5525, .635))


@kit
def container_paper(mk): container(mk, "p_dark", "p_blue", "l_paper", True)
@kit
def container_packaging(mk): container(mk, "p_dark", "p_yellow", "l_pack")
@kit
def container_waste(mk): container(mk, "p_dark", "p_grey", "l_waste")
@kit
def container_bio(mk): container(mk, "p_dark", "p_brown", "l_bio")


@kit
def recycling(mk):
    """island of three: glass, paper, packaging"""
    for x, k in ((1.72, container_glass), (0, container_paper), (-1.75, container_packaging)): t = mk.sub(); k(t); mk.put(t, (x, 0, 0))


# ------------------------------------------------------------------ water
@kit
def drinking_fountain(mk):
    n = (20, 10, 6)[mk.lod]; mk.rbox(.34, .42, 0, .05, .03, "granite", y=.12, top=.008)
    mk.lathe([(.16, .05), (.16, .10), (.125, .14), (.115, .80), (.135, .84), (.135, .90), (.10, .96), (.04, 1.02), (.025, 1.07), (.012, 1.09)], 0, 0, "iron_green", n)
    mk.turned((0, .10, .78), (0, 1, .78), [(.03, 0), (.03, .03), (.016, .035), (.016, .10), (.022, .10), (.022, .12)], "inox", 12); mk.lathe([(.02, .79), (.02, .83), (.03, .835), (.03, .85)], 0, .17, "inox", 10) if mk.lod == 0 else None
    mk.lathe([(.05, .05), (.05, .28), (.15, .40), (.185, .46), (.185, .49), (.165, .49), (.12, .43), (.03, .41)], 0, .24, "iron_green", n)
    if mk.lod == 0: mk.lathe([(.12, .431), (.02, .4315)], 0, .24, "steel_dark", 14); mk.box(-.17, .17, .16, .48, .0495, .052, "steel_dark")


@kit
def fountain(mk):
    """basin of granite with a bowl on a column"""
    n = (40, 20, 10)[mk.lod]
    mk.lathe([(1.60, 0), (1.60, .08), (1.50, .10), (1.50, .40), (1.56, .44), (1.58, .50), (1.55, .54), (1.34, .54), (1.32, .50), (1.32, .30)], 0, 0, "granite", n, smooth=True)
    mk.lathe([(1.33, .40), (1.33, .405)], 0, 0, "ripples", n); k = (24, 12, 7)[mk.lod]
    mk.lathe([(.34, .38), (.34, .52), (.24, .58), (.17, .70), (.15, .95), (.20, 1.06), (.27, 1.12)], 0, 0, "granite", k); mk.lathe([(.12, 1.08), (.42, 1.14), (.64, 1.26), (.68, 1.33), (.67, 1.36), (.61, 1.35), (.40, 1.24), (.10, 1.20)], 0, 0, "granite", k)
    mk.lathe([(.60, 1.315), (.60, 1.32)], 0, 0, "ripples", k); mk.lathe([(.10, 1.20), (.08, 1.42), (.12, 1.48), (.11, 1.55), (.05, 1.62), (.03, 1.70), (.05, 1.74), (.02, 1.80)], 0, 0, "granite", (16, 8, 5)[mk.lod])
    if mk.lod < 2:                                                                                    # water that runs over the rim and one jet at the top
        w = (.014, .022)[mk.lod]
        for i in range(8): a = i * TAU / 8 + .4; mk.tube([(math.cos(a) * r, math.sin(a) * r, z) for r, z in ((.62, 1.34), (.74, 1.32), (.82, 1.18), (.87, .95), (.90, .68), (.92, .41))], w, "jet", (6, 4)[mk.lod])
        for i in range(6): a = i * TAU / 6; mk.tube([(math.cos(a) * r, math.sin(a) * r, z) for r, z in ((.02, 1.79), (.06, 2.10), (.12, 2.24), (.19, 2.22), (.27, 1.98), (.34, 1.60), (.37, 1.34))], w * .7, "jet", (5, 3)[mk.lod])


@kit
def fire_hydrant(mk):
    """pillar hydrant of European towns, 0.9 m"""
    n = (20, 10, 6)[mk.lod]; mk.lathe([(.16, 0), (.16, .03), (.10, .035), (.10, .10), (.085, .12), (.085, .52), (.115, .55), (.115, .74), (.12, .75), (.12, .78), (.10, .82), (.05, .87), (.028, .88), (.028, .93)], 0, 0, "red", n)
    for a, r, z in ((0, .052, .645), (TAU / 4, .042, .66), (-TAU / 4, .042, .66)):
        d = (math.sin(a), math.cos(a)); mk.turned((d[0] * .09, d[1] * .09, z), (d[0], d[1], z), [(r, 0), (r, .05), (r * 1.25, .05), (r * 1.25, .10), (r * .9, .115), (r * .35, .115), (r * .35, .14)], "alu", 14)
    if mk.lod == 0: [mk.bolt(.135 * math.cos(i * TAU / 6), .135 * math.sin(i * TAU / 6), .03, .013, .02) for i in range(6)]; [mk.bolt(.107 * math.cos(i * TAU / 6), .107 * math.sin(i * TAU / 6), .78, .009, .012, "red") for i in range(6)]


# ------------------------------------------------------------------ post, telephone, energy, adverts
@kit
def post_box(mk):
    """yellow pillar box"""
    n = (28, 14, 8)[mk.lod]; c = "correos"; mk.lathe([(.23, 0), (.23, .10), (.215, .12), (.215, 1.12), (.24, 1.15), (.24, 1.20), (.21, 1.25), (.12, 1.31), (.03, 1.33)], 0, 0, c, n); mk.lathe([(.235, 0), (.235, .09)], 0, 0, "black", n) if mk.lod < 2 else None
    t = mk.sub(); t.box(-.15, .15, .14, .245, .98, 1.08, c, .012); t.box(-.12, .12, .235, .247, 1.015, 1.045, "hole"); t.box(-.16, .16, .16, .24, 1.08, 1.10, c, .004) if mk.lod == 0 else None
    k = (10, 5, 3)[mk.lod]; R = .218; u0, v0, u1, v1 = __import__("pictures").cell("post"); a = [(-.5 + i / k) * 1.0 for i in range(k + 1)]                            # the horn, bent around the body
    t.add([(-math.sin(b) * R, math.cos(b) * R, z) for z in (.60, .90) for b in a], [(i + 1, i, k + 1 + i, k + 2 + i) for i in range(k)], "print", uvs=[(u0 + (i / k) * (u1 - u0), v) for v in (v0, v1) for i in range(k + 1)], closed=False, smooth=True); mk.put(t)
    if mk.lod == 0: t = mk.sub(); t.box(-.07, .07, .19, .222, .32, .50, "p_white", .004); t.picture(-.065, .065, .325, .495, .2225, "notice"); t.turned((.12, .21, .55), (.12, 1, .55), [(.012, 0), (.012, .012), (0, .014)], "steel", 10); mk.put(t)


@kit
def telephone(mk):
    """payphone under a hood on a post"""
    mk.rbox(.10, .07, 0, 1.95, .02, "steel_dark", y=-.18); mk.rbox(.16, .14, 0, .015, .02, "steel", y=-.18)
    pr = [(-.24, .95), (-.24, 2.02), (-.18, 2.10), (.26, 2.10), (.30, 2.04), (.22, 1.55), (.10, 1.05), (.0, .95)]
    for x in (-.33, .30): mk.prism(pr, x, x + .03, "blue", "yz")
    mk.box(-.30, .30, -.24, .27, 2.055, 2.095, "blue"); mk.box(-.30, .30, -.24, -.20, .95, 2.06, "blue")
    mk.rbox(.17, .07, 1.12, 1.78, .02, "light_grey", y=-.13, top=.01)
    if mk.lod < 2: mk.picture(-.16, .02, 1.28, 1.44, -.0585, "keys"); mk.box(-.15, .01, -.065, -.055, 1.52, 1.62, "glass"); mk.picture(-.27, .27, 1.84, 2.02, -.198, "phone"); mk.rbox(.028, .035, 1.36, 1.60, .015, "p_black", .10, -.04); [mk.rbox(.034, .045, z, z + .05, .02, "p_black", .10, -.035) for z in (1.35, 1.56)]
    if mk.lod == 0: mk.tube([(.10, -.04, 1.35), (.12, .02, 1.16), (.10, .03, 1.02), (.02, .0, 1.02), (-.02, -.06, 1.14)], .007, "steel", 6); mk.box(.04, .15, -.065, -.055, 1.68, 1.74, "steel"); mk.box(-.10, .06, -.065, -.045, 1.16, 1.22, "steel", .004)
    mk.picture(-.30, .30, 2.10, 2.26, .02, "phone") if mk.lod == 1 else None


@kit
def street_cabinet(mk):
    """distribution cabinet of glass-fibre concrete, two doors"""
    c = "light_grey"; mk.rbox(.36, .19, 0, .12, .01, "concrete"); mk.rbox(.345, .175, .12, 1.28, .015, c); mk.loft([(1.28, .365, .20, .02), (1.315, .37, .205, .02), (1.35, .33, .16, .02)], c)
    if mk.lod < 2: [mk.box(x0, x1, .172, .188, .17, 1.24, c, .006) for x0, x1 in ((-.325, -.004), (.004, .325))]; mk.picture(-.23, -.11, .98, 1.10, .1895, "volt")
    if mk.lod == 0: mk.box(-.045, -.02, .186, .205, .66, .80, "p_black", .004); [mk.box(x - .11, x + .11, .184, .195, z, z + .010, c, .002) for x in (-.17, .17) for z in (.24, .27, .30, .33)]; [mk.rod((x, .185, z), (x, .185, z + .07), .008, "steel", 6) for x in (-.335, .335) for z in (.25, 1.05)]


@kit
def charging_station(mk):
    """post for two electric cars"""
    mk.rbox(.26, .20, 0, .06, .02, "concrete", top=.01); mk.loft([(.06, .165, .115, .04), (1.42, .165, .115, .04), (1.52, .165, .075, .04), (1.54, .15, .06, .03)], "white"); mk.box(-.12, .12, .110, .121, .95, 1.33, "p_black", .004); mk.picture(-.10, .10, 1.04, 1.315, .1218, "ev_screen", "screen")
    if mk.lod < 2: mk.picture(-.13, .13, .28, .54, .1165, "ev"); mk.box(-.168, .168, -.10, .10, 1.42, 1.435, "lens_green")
    for s in (-1, 1):
        if mk.lod == 2: continue
        mk.turned((s * .16, 0, .84), (s, 0, .84), [(.055, 0), (.055, .03), (.04, .035), (.035, .10), (.028, .11), (.022, .16)], "p_black", 12); k = (14, 7)[mk.lod]
        mk.tube([(s * (.31 + .10 * math.sin(math.pi * i / k)), .02 + .07 * math.sin(TAU * i / k), .84 - .70 * math.sin(math.pi * i / k) ** .7 + (-.50 if 0 else 0) * i) for i in range(k)] + [(s * .165, 0, .72)], .014, "cable", 8)


@kit
def advertising_column(mk):
    """poster column, 3.2 m"""
    n = (32, 18, 10)[mk.lod]; mk.lathe([(.66, 0), (.66, .22), (.61, .26), (.60, .30)], 0, 0, "concrete", n); c = "anthracite"
    P = [(.60, 2.62), (.63, 2.64), (.70, 2.70), (.70, 2.76), (.62, 2.80), (.55, 2.95), (.34, 3.10), (.10, 3.16), (.05, 3.26), (.02, 3.34)]; mk.lathe(P if mk.lod < 2 else P[::2] + P[-1:], 0, 0, c, n)
    mk.lathe([(.585, .28), (.585, 2.64)], 0, 0, "light_grey", n); from pictures import cell
    k = (4, 3, 2)[mk.lod]; N = 5 * k                                                   # five posters a round, two rows
    for r in range(2):
        for p in range(5):
            u0, v0, u1, v1 = cell(f"poster_{(p * 3 + r * 5 + r) % 10}"); a0 = (p + .04) * TAU / 5; a1 = (p + .96) * TAU / 5; z0, z1 = .36 + r * 1.13, 1.44 + r * 1.13; A = [a0 + (a1 - a0) * i / k for i in range(k + 1)]; R = .592 / math.cos((a1 - a0) / k / 2) if mk.lod else .5925
            mk.add([(math.cos(b) * R, math.sin(b) * R, z) for z in (z0, z1) for b in A], [(i, i + 1, k + 2 + i, k + 1 + i) for i in range(k)], "print", uvs=[(u0 + i / k * (u1 - u0), v) for v in (v0, v1) for i in range(k + 1)], closed=False, smooth=True)


# ------------------------------------------------------------------ bicycles, bollards, gates
@kit
def bicycle_parking(mk):
    for x in (-1.35, -.45, .45, 1.35):
        k = (6, 3, 2)[mk.lod]; q = [(x, -.36, 0), (x, -.36, .62)] + [(x, -.36 + .14 * (1 - math.cos(i / k * math.pi / 2)), .62 + .14 * math.sin(i / k * math.pi / 2)) for i in range(1, k + 1)]; mk.tube(q + [(x, -y, z) for _, y, z in reversed(q)], .024, "inox", (10, 8, 8)[mk.lod])
        if mk.lod < 2: mk.rod((x, -.36, .42), (x, .36, .42), .016, "inox", 8)
        if mk.lod == 0: [mk.lathe([(.06, 0), (.06, .008), (.026, .012)], x, y, "inox", 14) for y in (-.36, .36)]


@kit
def bollard(mk):
    P = [(.095, 0), (.095, .04), (.075, .07), (.062, .12), (.055, .70), (.072, .72), (.072, .755), (.05, .77), (.05, .80), (.066, .83), (.066, .87), (.045, .915), (.012, .93)]; mk.lathe(P if mk.lod < 2 else P[::4], 0, 0, "iron", (18, 10, 6)[mk.lod])


@kit
def concrete_block(mk):
    """road block of 1 m, with lifting eyes"""
    mk.loft([(0, .50, .30, .02), (.06, .50, .30, .02), (.72, .47, .24, .03), (.78, .44, .21, .03)], "concrete")
    if mk.lod == 0: [mk.tube([(x, y, .75) if z == 0 else (x, y, .75 + z) for y, z in ((-.05, 0), (-.045, .07), (0, .10), (.045, .07), (.05, 0))], .010, "steel_dark", 6) for x in (-.24, .24)]


@kit
def gate(mk):
    """field gate for a track of 4 m: tubes, brace, timber posts; stretched to the width of the road"""
    for x in (-2.12, 2.12): mk.lathe([(.09, 0), (.09, 1.32), (.05, 1.40)], x, 0, "pole_wood", (12, 8, 5)[mk.lod])
    L, R = -1.96, 1.98; H = (.30, .48, .66, .86, 1.06, 1.24) if mk.lod < 2 else (.30, .66, 1.24)
    for z in H: mk.rod((L, 0, z), (R, 0, z), .021 if z in (H[0], H[-1]) else .015, "steel", 8 if z in (H[0], H[-1]) else 6)
    for x in (L, 0, R): mk.rod((x, 0, .28), (x, 0, 1.26), .021, "steel", 8)
    mk.rod((L, 0, .30), (0, 0, 1.24), .016, "steel", 6); mk.rod((0, 0, 1.24), (R, 0, .30), .016, "steel", 6)
    if mk.lod == 0: [mk.box(-2.06, -1.93, -.02, .02, z - .025, z + .025, "steel_dark", .004) for z in (.42, 1.12)]; mk.box(1.94, 2.10, -.012, .012, .92, .96, "steel_dark"); mk.tube([(2.02 + .05 * math.cos(i * TAU / 8), .03 * math.sin(i * TAU / 8), .90 + .06 * math.sin(i * TAU / 8)) for i in range(8)], .006, "steel", 4, closed=True)


@kit
def lift_gate(mk):
    """barrier: machine at the left, striped arm of 4.4 m, rest at the right"""
    x = -2.45; mk.rbox(.24, .20, 0, .06, .02, "concrete", x, 0); mk.rbox(.17, .15, .06, 1.02, .04, "orange", x, 0, top=.02); mk.rbox(.18, .16, 1.0, 1.05, .04, "anthracite", x, 0, top=.015)
    for s in (0, math.pi): t = mk.sub(); t.picture(-2.25, 2.25, -.05, .05, .028, "stripes"); mk.put(t, (.03, 0, .90), s)
    mk.box(-2.65, 2.28, -.026, .026, .845, .955, "white", .01); mk.box(-3.05, -2.62, -.05, .05, .80, 1.0, "anthracite", .01)
    if mk.lod < 2: mk.turned((x, .15, .90), (x, 1, .90), [(.07, 0), (.07, .03), (.03, .035)], "steel", 12); mk.rbox(.045, .045, 0, .80, .008, "anthracite", 2.22, 0); mk.box(2.14, 2.30, -.06, .06, .80, .845, "anthracite", .004); mk.lathe([(.05, 1.05), (.05, 1.12), (.02, 1.15)], x, 0, "lens_amber", 12)
    if mk.lod == 0: mk.box(x - .13, x + .13, .148, .156, .16, .74, "orange", .004); mk.picture(x - .07, x + .07, .42, .56, .1575, "volt"); mk.turned((.9, .029, .90), (.9, 1, .90), [(.10, 0), (.10, .004), (0, .005)], "red", 20)


# ------------------------------------------------------------------ countryside
def log(mk, a, b, r, m="pole_wood", seg=10): mk.rod(a, b, r, m, seg)


@kit
def info_board(mk):
    for x in (-.86, .86): log(mk, (x, 0, 0), (x, 0, 2.05), .065, seg=12)
    mk.box(-.80, .80, -.03, .03, .78, 1.92, "timber", .008); mk.picture(-.74, .74, .84, 1.86, .0325, "map")
    for s in (-1, 1): mk.bar((-1.08, s * .20, 2.05), (1.08, s * .20, 2.05), [(-.235, -.015), (.235, -.015), (.235, .015), (-.235, .015)], "planks", up=(0, s * .45, 1))
    if mk.lod < 2: log(mk, (-1.0, 0, 2.12), (1.0, 0, 2.12), .03, seg=8); [mk.flat((x, -.36, 1.98), (x, .36, 1.98), .06, .07, "timber") for x in (-.86, .86)]


@kit
def guidepost(mk):
    log(mk, (0, 0, 0), (0, 0, 2.45), .065, seg=12); mk.lathe([(.066, 2.45), (.02, 2.51)], 0, 0, "pole_wood", 12) if mk.lod < 2 else None
    for i, (a, z) in enumerate(((0, 2.18), (1.9, 1.96), (3.6, 1.74))):
        t = mk.sub(); w = .84; p = [(.05, -.085), (-w + .10, -.085), (-w, 0), (-w + .10, .085), (.05, .085)]
        t.prism(p, .058, .083, "slats"); b = mk.sub(); b.picture(-.70, .02, -.072, .072, .0845, f"way_{i}"); t.put(b); b = mk.sub(); b.picture(-.02, .70, -.072, .072, -.0565, f"way_{i}"); t.put(b, (0, 0, 0), math.pi); mk.put(t, (0, 0, z), a)


@kit
def picnic_table(mk):
    """table and two benches of planks"""
    b = "slats"
    for i in range(5) if mk.lod < 2 else (2,): y = -.30 + i * .15; w = .068 if mk.lod < 2 else .37; mk.box(-.95, .95, y - w, y + w, .71, .75, b, .006)
    for s in (-1, 1):
        for i in range(2) if mk.lod < 2 else (0,): y = s * (.66 + i * .15) if mk.lod < 2 else s * .735; w = .068 if mk.lod < 2 else .143; mk.box(-.95, .95, y - w, y + w, .41, .45, b, .006)
    for x in (-.68, .68):
        for s in (-1, 1): mk.flat((x, s * .68, 0), (x, s * .24, .71), .045, .10, "timber", up=(0, 1, 0))
        mk.flat((x + .046, -.82, .365), (x + .046, .82, .365), .045, .09, "timber"); mk.flat((x + .046, -.36, .665), (x + .046, .36, .665), .045, .09, "timber") if mk.lod < 2 else None
    if mk.lod == 0: [mk.flat((s * .64, 0, .37), (s * .12, 0, .69), .045, .08, "timber") for s in (-1, 1)]


@kit
def picnic_shelter(mk):
    """open shelter, 3.4 x 3.2 m: posts and beams, tiled roof, table inside"""
    for x in (-1.5, 1.5):
        for y in (-1.3, 1.3):
            mk.box(x - .07, x + .07, y - .07, y + .07, .12, 2.25, "timber", .01); mk.rbox(.12, .12, 0, .14, .01, "concrete", x, y)
            if mk.lod < 2: mk.flat((x, y, 1.72), (x, y - math.copysign(.5, y), 2.24), .07, .09, "timber"); mk.flat((x, y, 1.72), (x - math.copysign(.5, x), y, 2.24), .07, .09, "timber")
    for y in (-1.3, 1.3): mk.box(-1.85, 1.85, y - .06, y + .06, 2.25, 2.41, "timber", .01)
    for x in (-1.5, 0, 1.5): mk.box(x - .05, x + .05, -1.3, 1.3, 2.27, 2.39, "timber", .008) if mk.lod < 2 else None
    e, r, o = 2.36, 3.22, 1.78; t = .05
    for s in (-1, 1):
        P = [(-1.95, s * o, e), (1.95, s * o, e), (1.95, 0, r), (-1.95, 0, r)]; q = [(x, y, z - t) for x, y, z in P]; mk.add(P, [(0, 1, 2, 3)[:: 1 if s < 0 else -1]], "tiles", closed=False); mk.add(q, [(0, 1, 2, 3)[:: -1 if s < 0 else 1]], "planks", closed=False)
        mk.flat((-1.95, s * o, e - .03), (1.95, s * o, e - .03), .03, .10, "timber")
        if mk.lod < 2: [mk.flat((x, s * o, e - .09), (x, s * .03, r - .09), .05, .09, "timber") for x in ((-1.9, -1.27, -.63, 0, .63, 1.27, 1.9) if mk.lod == 0 else (-1.9, 1.9))]
    [mk.flat((x, -1.3, 2.35), (x, 1.3, 2.35), .05, .07, "timber") or mk.flat((x, 0, 2.35), (x, 0, r - .1), .07, .07, "timber") for x in (-1.5, 1.5)]
    mk.lathe([(.075, -1.97), (.075, 1.97)], 0, 0, "tiles", 10) if 0 else mk.rod((-1.97, 0, r), (1.97, 0, r), .08, "tiles", 8); s = mk.sub(); picnic_table(s); mk.put(s)


@kit
def flagpole(mk):
    n = (16, 9, 6)[mk.lod]; mk.rbox(.22, .22, 0, .10, .02, "concrete", top=.015); mk.lathe([(.065, .10), (.065, .30), (.055, .32), (.028, 7.9)], 0, 0, "white", n); mk.lathe([(.02, 7.88), (.055, 7.93), (.055, 7.97), (.01, 8.02)], 0, 0, "alu", 12)
    u0, v0, u1, v1 = __import__("pictures").cell("flag"); a, b = (22, 6, 2)[mk.lod], (6, 2, 1)[mk.lod]; w, h = 1.8, 1.2                    # moves in the wind: folds that grow towards the free end
    P = [(-.035 - w * .94 * i / a, .17 * (i / a) ** .7 * math.sin(i / a * 8.5 + j / b * .8), 7.80 - h * j / b - .16 * (i / a) ** 1.6) for j in range(b + 1) for i in range(a + 1)]; k = a + 1
    U = [(u0 + i / a * (u1 - u0), v1 - j / b * (v1 - v0)) for j in range(b + 1) for i in range(a + 1)]; F = [(j * k + i, j * k + i + 1, (j + 1) * k + i + 1, (j + 1) * k + i) for j in range(b) for i in range(a)]
    mk.add([(x, y - .003, z) for x, y, z in P], F, "flag", uvs=U, smooth=True, closed=False); mk.add([(x, y + .003, z) for x, y, z in P], [f[::-1] for f in F], "flag", uvs=U, smooth=True, closed=False)
    if mk.lod == 0: mk.rod((-.045, 0, 1.2), (-.036, 0, 7.85), .004, "cable", 4); mk.box(-.075, -.05, -.012, .012, 1.15, 1.30, "steel", .003)
