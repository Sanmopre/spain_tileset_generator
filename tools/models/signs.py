"""Plates of Spanish traffic signs without their post, for cities that list every sign (fetcher city_objects): several hang on one post.
Each plate is a model of its own, its middle at the origin, the front to +y; `sign_post` is a metre of post. Their pictures share signs.jpg."""
import math

from PIL import Image, ImageDraw

import pictures
from core import circle
from pictures import BLACK, RED, SIGN_BLUE, WHITE

KITS = {}
N = 196                                                                 # pixels of a picture
SMALL = 300                                                             # they are drawn in this size


def new(back): im = Image.new("RGB", (SMALL, SMALL), back); return im, ImageDraw.Draw(im)


def arrow(d, pts, color, w=34, head=46):
    """a bent arrow along points, its head at the last one"""
    for a, b in zip(pts, pts[1:]): d.line([a, b], fill=color, width=w)
    for p in pts[1:-1]: d.ellipse([p[0] - w / 2, p[1] - w / 2, p[0] + w / 2, p[1] + w / 2], fill=color)
    (x0, y0), (x1, y1) = pts[-2:]; l = math.hypot(x1 - x0, y1 - y0); u, v = (x1 - x0) / l, (y1 - y0) / l
    d.polygon([(x1 + u * head, y1 + v * head), (x1 - v * head, y1 + u * head), (x1 + v * head, y1 - u * head)], fill=color)


def person(d, x, y, h, color):
    """walking; (x, y) the feet"""
    k = h / 100; p = lambda a, b: (x + a * k, y - b * k)
    d.ellipse([*p(-8, 100), *p(8, 84)], fill=color); d.line([p(0, 82), p(-2, 42)], fill=color, width=int(17 * k)); w = max(3, int(9 * k))
    for a in ([p(-2, 44), p(12, 22), p(20, 0)], [p(-2, 44), p(-10, 20), p(-24, 0)], [p(2, 78), p(18, 58), p(30, 52)], [p(-2, 78), p(-16, 60), p(-22, 44)]): d.line(a, fill=color, width=w, joint="curve")


def bike(d, x, y, s, color, w=8):
    for c in (-.55, .55): d.ellipse([x + c * s - .38 * s, y - .38 * s, x + c * s + .38 * s, y + .38 * s], outline=color, width=w)
    q = lambda a, b: (x + a * s, y + b * s)
    d.line([q(-.55, 0), q(-.2, -.5), q(.35, -.5), q(0, 0), q(-.55, 0)], fill=color, width=w); d.line([q(0, 0), q(-.24, -.62)], fill=color, width=w); d.line([q(.55, 0), q(.3, -.72), q(.12, -.72)], fill=color, width=w); d.line([q(-.36, -.62), q(-.12, -.62)], fill=color, width=w)


def car(d, x, y, s, color):
    d.rounded_rectangle([x - s, y - .5 * s, x + s, y + .12 * s], int(.14 * s), fill=color); d.polygon([(x - .62 * s, y - .45 * s), (x - .4 * s, y - .95 * s), (x + .4 * s, y - .95 * s), (x + .62 * s, y - .45 * s)], fill=color)
    for c in (-.55, .55): d.ellipse([x + c * s - .2 * s, y - .08 * s, x + c * s + .2 * s, y + .32 * s], fill=color)


def motorbike(d, x, y, s, color):
    for c in (-.6, .6): d.ellipse([x + c * s - .3 * s, y - .3 * s, x + c * s + .3 * s, y + .3 * s], outline=color, width=int(.12 * s))
    d.polygon([(x - .62 * s, y - .05 * s), (x - .7 * s, y - .45 * s), (x - .1 * s, y - .42 * s), (x + .3 * s, y - .6 * s), (x + .42 * s, y - .3 * s), (x + .1 * s, y + .05 * s)], fill=color); d.line([(x + .6 * s, y), (x + .32 * s, y - .8 * s), (x + .1 * s, y - .8 * s)], fill=color, width=int(.11 * s))


def wheelchair(d, x, y, s, color):
    w = int(.14 * s); d.ellipse([x - .2 * s, y - 1.0 * s, x + .06 * s, y - .74 * s], fill=color); d.line([(x - .06 * s, y - .7 * s), (x - .02 * s, y - .22 * s), (x + .4 * s, y - .22 * s), (x + .56 * s, y + .22 * s)], fill=color, width=w, joint="curve"); d.line([(x - .04 * s, y - .5 * s), (x + .34 * s, y - .5 * s)], fill=color, width=int(w * .8)); d.arc([x - .5 * s, y - .44 * s, x + .36 * s, y + .42 * s], 20, 262, fill=color, width=w)


def danger():
    im, d = new(RED); d.polygon([(150, 62), (44, 256), (256, 256)], fill=WHITE); return im, d


def blue(): im, d = new(SIGN_BLUE); d.rectangle([7, 7, 292, 292], outline=WHITE, width=5); return im, d
def round_blue(): im, d = new(WHITE); d.ellipse([10, 10, 290, 290], fill=SIGN_BLUE); return im, d


def forbidden(): return pictures.ring()
def bar(d): d.line([72, 72, 228, 228], fill=RED, width=26)


def pages():
    """name -> (picture, shape of the plate)"""
    P = {}; F = pictures.fit
    def put(name, im, shape): P[name] = (im, shape)
    for v in (10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 120): put(f"limit_{v}", pictures.ring(str(v))[0], "round")
    old = pictures.drawn()
    for n, s in (("no_entry", "round"), ("no_parking", "round"), ("ahead", "round"), ("crossing", "square"), ("stop", "octagon"), ("give_way", "down"), ("danger", "up")): put(n, old[n].resize((SMALL, SMALL), Image.LANCZOS), s)
    im, d = new(RED); d.ellipse([34, 34, 266, 266], fill=SIGN_BLUE); d.line([72, 72, 228, 228], fill=RED, width=30); d.line([228, 72, 72, 228], fill=RED, width=30); put("no_stopping", im, "round")
    im, d = forbidden(); put("closed", im, "round")
    im, d = forbidden(); arrow(d, [(178, 222), (178, 140), (112, 140)], BLACK, 24, 34); bar(d); put("no_left", im, "round")
    im, d = forbidden(); arrow(d, [(122, 222), (122, 140), (188, 140)], BLACK, 24, 34); bar(d); put("no_right", im, "round")
    im, d = forbidden(); d.arc([104, 82, 196, 174], 180, 360, fill=BLACK, width=24); d.line([184, 128, 184, 224], fill=BLACK, width=24); arrow(d, [(116, 128), (116, 176)], BLACK, 24, 32); bar(d); put("no_u_turn", im, "round")
    im, d = forbidden(); car(d, 103, 170, 42, RED); car(d, 197, 170, 42, BLACK); put("no_overtaking", im, "round")
    im, d = forbidden(); person(d, 150, 232, 160, BLACK); put("no_pedestrians", im, "round")
    im, d = forbidden(); bike(d, 150, 170, 82, BLACK, 9); put("no_bikes", im, "round")
    im, d = forbidden(); d.rectangle([64, 112, 168, 180], fill=BLACK); d.polygon([(172, 132), (204, 132), (232, 156), (232, 180), (172, 180)], fill=BLACK); [d.ellipse([c - 15, 166, c + 15, 196], fill=BLACK) for c in (92, 146, 204)]; put("no_lorries", im, "round")
    im, d = round_blue(); arrow(d, [(62, 150), (196, 150)], WHITE, 42, 56); put("go_right", im, "round")
    im, d = round_blue(); arrow(d, [(238, 150), (104, 150)], WHITE, 42, 56); put("go_left", im, "round")
    im, d = round_blue(); arrow(d, [(114, 246), (114, 134), (184, 134)], WHITE, 38, 52); put("turn_right", im, "round")
    im, d = round_blue(); arrow(d, [(186, 246), (186, 134), (116, 134)], WHITE, 38, 52); put("turn_left", im, "round")
    im, d = round_blue(); arrow(d, [(84, 84), (186, 186)], WHITE, 42, 56); put("keep_right", im, "round")
    im, d = round_blue(); arrow(d, [(216, 84), (114, 186)], WHITE, 42, 56); put("keep_left", im, "round")
    im, d = round_blue(); arrow(d, [(138, 92), (86, 190)], WHITE, 32, 42); arrow(d, [(162, 92), (214, 190)], WHITE, 32, 42); put("keep_either", im, "round")
    im, d = round_blue(); arrow(d, [(118, 250), (118, 100)], WHITE, 32, 44); arrow(d, [(118, 196), (202, 196)], WHITE, 32, 42); put("ahead_right", im, "round")
    im, d = round_blue(); arrow(d, [(182, 250), (182, 100)], WHITE, 32, 44); arrow(d, [(182, 196), (98, 196)], WHITE, 32, 42); put("ahead_left", im, "round")
    im, d = round_blue(); d.line([150, 250, 150, 160], fill=WHITE, width=32); arrow(d, [(150, 150), (210, 150)], WHITE, 32, 42); arrow(d, [(150, 150), (90, 150)], WHITE, 32, 42); put("left_right", im, "round")
    im, d = round_blue()
    for k in range(3):
        a = k * 120 - 90; d.arc([68, 68, 232, 232], a + 12, a + 82, fill=WHITE, width=28); t = math.radians(a + 84); x, y = 150 + 68 * math.cos(t), 150 + 68 * math.sin(t); q = t + math.pi / 2
        d.polygon([(x + 44 * math.cos(q), y + 44 * math.sin(q)), (x + 34 * math.cos(t), y + 34 * math.sin(t)), (x - 34 * math.cos(t), y - 34 * math.sin(t))], fill=WHITE)
    put("roundabout", im, "round")
    im, d = round_blue(); bike(d, 150, 176, 92, WHITE, 11); put("cycle_way", im, "round")
    im, d = round_blue(); person(d, 104, 236, 150, WHITE); bike(d, 200, 190, 52, WHITE, 8); put("cycle_foot_way", im, "round")
    im, d = round_blue(); person(d, 150, 246, 190, WHITE); put("footway", im, "round")
    im, d = danger(); d.polygon([(82, 236), (112, 206), (188, 206), (218, 236)], fill=BLACK); put("bump", im, "up")
    im, d = danger(); person(d, 128, 238, 92, BLACK); person(d, 172, 238, 78, BLACK); put("children", im, "up")
    im, d = danger(); person(d, 150, 240, 118, BLACK); put("pedestrians", im, "up")
    im, d = danger(); bike(d, 150, 212, 44, BLACK, 6); put("bikes", im, "up")
    im, d = danger(); arrow(d, [(128, 176), (128, 218)], BLACK, 15, 22); arrow(d, [(172, 232), (172, 184)], BLACK, 15, 22); put("two_way", im, "up")
    im, d = danger()
    for k in range(3): a = k * 120 - 90; d.arc([114, 164, 186, 236], a, a + 80, fill=BLACK, width=13); t = math.radians(a + 88); x, y = 150 + 30 * math.cos(t), 200 + 30 * math.sin(t); d.polygon([(x - 20 * math.sin(t), y + 20 * math.cos(t)), (x + 15 * math.cos(t), y + 15 * math.sin(t)), (x - 15 * math.cos(t), y - 15 * math.sin(t))], fill=BLACK)
    put("roundabout_ahead", im, "up")
    im, d = danger(); d.rectangle([134, 128, 166, 240], outline=BLACK, width=5); [d.ellipse([139, 133 + i * 36, 161, 155 + i * 36], fill=c) for i, c in enumerate(((210, 30, 26), (240, 170, 20), (30, 150, 70)))]; put("signals_ahead", im, "up")
    im, d = blue(); arrow(d, [(150, 262), (150, 96)], WHITE, 54, 62); put("one_way", im, "square")
    im, d = blue(); d.rectangle([128, 110, 172, 282], fill=WHITE); d.rectangle([64, 60, 236, 112], fill=RED); put("dead_end", im, "square")
    im, d = blue(); F(d, (80, 40, 220, 260), "P", "montserrat", WHITE); put("parking", im, "square")
    for n, sides in (("disabled", ""), ("disabled_left", "l"), ("disabled_right", "r"), ("disabled_both", "lr")):
        im, d = blue(); F(d, (34, 34, 124, 158), "P", "montserrat", WHITE); wheelchair(d, 206, 128, 96, WHITE); y = 246
        if sides: d.line([(70 if "l" in sides else 60, y), (230 if "r" in sides else 240, y)], fill=WHITE, width=12)
        if "l" in sides: d.polygon([(40, y), (76, y - 24), (76, y + 24)], fill=WHITE)
        if "r" in sides: d.polygon([(260, y), (224, y - 24), (224, y + 24)], fill=WHITE)
        put(f"parking_{n}", im, "square")
    for n, text in (("taxi", "TAXI"), ("parking_bikes", "BICI")):
        im, d = blue(); F(d, (90, 30, 210, 170), "P", "montserrat", WHITE); F(d, (40, 196, 260, 262), text, "montserrat", WHITE); put(n, im, "square")
    for n, end in (("residential", 0), ("residential_end", 1)):
        im, d = blue(); d.polygon([(178, 150), (226, 104), (272, 150), (272, 262), (178, 262)], fill=WHITE); d.rectangle([204, 206, 234, 262], fill=SIGN_BLUE); person(d, 78, 256, 128, WHITE); person(d, 134, 256, 84, WHITE); car(d, 88, 88, 48, WHITE)
        if end: d.line([24, 276, 276, 24], fill=RED, width=22)
        put(n, im, "square")
    im, d = blue(); person(d, 92, 250, 150, WHITE); bike(d, 200, 200, 60, WHITE, 9); d.polygon([(150, 16), (176, 62), (124, 62)], fill=WHITE); put("crossing_bikes", im, "square")
    im, d = blue(); d.rounded_rectangle([56, 54, 244, 176], 14, fill=WHITE); d.rectangle([72, 72, 228, 120], fill=SIGN_BLUE); [d.ellipse([c - 17, 156, c + 17, 190], fill=WHITE) for c in (94, 206)]; F(d, (34, 208, 266, 264), "BUS TAXI", "montserrat", WHITE); put("bus_lane", im, "square")
    for n, t, icon in (("loading", "CARGA Y DESCARGA", "van"), ("motorbikes", "RESERVADO MOTOS", "moto"), ("scooters", "BICIS Y VMP", "bike")):
        im, d = new(WHITE); d.rectangle([6, 6, 293, 293], outline=RED, width=10); d.ellipse([88, 26, 212, 150], fill=RED); d.ellipse([101, 39, 199, 137], fill=SIGN_BLUE); d.line([116, 54, 184, 122], fill=RED, width=13); F(d, (22, 156, 278, 188), "EXCEPTO", "montserrat", BLACK); F(d, (22, 194, 278, 226), t, "montserrat", BLACK)
        if icon == "van": d.rectangle([104, 238, 166, 274], fill=BLACK); d.polygon([(168, 248), (186, 248), (200, 262), (200, 274), (168, 274)], fill=BLACK); [d.ellipse([c - 8, 266, c + 8, 282], fill=BLACK) for c in (122, 184)]
        elif icon == "moto": motorbike(d, 150, 268, 34, BLACK)
        else: bike(d, 150, 266, 34, BLACK, 5)
        put(n, im, "panel")
    im, d = new(WHITE); d.rectangle([6, 6, 293, 293], outline=SIGN_BLUE, width=10); F(d, (30, 26, 270, 84), "ZONA", "montserrat", SIGN_BLUE); d.rounded_rectangle([98, 96, 202, 200], 10, fill=SIGN_BLUE); F(d, (122, 108, 178, 188), "P", "montserrat", WHITE); F(d, (24, 214, 276, 250), "ESTACIONAMIENTO", "montserrat", BLACK); F(d, (24, 256, 276, 282), "REGULADO", "montserrat", BLACK); put("parking_zone", im, "panel")
    im, d = new(WHITE); d.rectangle([6, 6, 293, 293], outline=RED, width=10); F(d, (30, 40, 270, 110), "NO BLOQUEAR", "montserrat", RED); F(d, (30, 126, 270, 186), "ACCESO DE", "montserrat", BLACK); F(d, (30, 196, 270, 256), "EMERGENCIAS", "montserrat", BLACK); put("keep_clear", im, "panel")
    im, d = new((20, 110, 66)); F(d, (26, 40, 274, 96), "MADRID LIMPIO", "montserrat", WHITE); [d.line([40, 140 + 30 * i, 260 - 30 * (i % 2), 140 + 30 * i], fill=WHITE, width=9) for i in range(4)]; put("notice", im, "panel")
    im, d = new(WHITE); d.rectangle([4, 14, 295, 285], outline=BLACK, width=7); F(d, (30, 60, 270, 150), "L-V 8-20 h", "montserrat", BLACK); F(d, (30, 170, 270, 240), "S 9-14 h", "montserrat", BLACK); put("hours", im, "strip")
    im, d = new((18, 18, 18)); [d.polygon([(x, 20), (x + 52, 20), (x + 92, 150), (x + 52, 280), (x, 280), (x + 40, 150)], fill=WHITE) for x in (14, 104, 194)]; put("bend_right", im, "chevron"); put("bend_left", im.transpose(Image.FLIP_LEFT_RIGHT), "chevron")
    return P


SHAPES = {                                                              # polygon around the origin; half the distance of the clamps
    "round": (lambda l: circle(.3, (36, 20, 12)[l]), .14), "octagon": (lambda l: circle(.3 / math.cos(math.pi / 8), 8, a0=math.pi / 8), .14),
    "square": (lambda l: [(-.3, -.3), (.3, -.3), (.3, .3), (-.3, .3)], .16), "panel": (lambda l: [(-.25, -.3), (.25, -.3), (.25, .3), (-.25, .3)], .16),
    "strip": (lambda l: [(-.3, -.1), (.3, -.1), (.3, .1), (-.3, .1)], 0), "chevron": (lambda l: [(-.4, -.2), (.4, -.2), (.4, .2), (-.4, .2)], .1),
    "up": (lambda l: rounded([(-.35, -.3), (.35, -.3), (0, .31)], l), .14), "down": (lambda l: rounded([(-.35, .3), (.35, .3), (0, -.31)], l), .14),
}


def rounded(p, lod):
    from street import corner
    return corner(p, .045, (5, 2, 1)[lod])


def kit(name, shape):
    def make(mk):
        from street import clamps
        poly, half = SHAPES[shape][0](mk.lod), SHAPES[shape][1]
        if mk.lod == 0: clamps(mk, 0, half) if half else None
        mk.plate(poly, .075, .018, "s_" + name, mat="signs")
    return make


def sign_post(mk):
    mk.lathe([(.038, 0), (.038, 1)], 0, 0, "steel", (16, 8, 5)[mk.lod])


_shapes = {}


def shapes():
    if not _shapes: _shapes.update({n: s for n, (_, s) in pages().items()})
    return _shapes


KITS.update({f"plate_{n}": kit(n, s) for n, s in shapes().items()})
KITS["sign_post"] = sign_post


def atlas(out=None):
    """all pictures on one sheet; tells pictures.CELLS where"""
    S = pictures.S; im = Image.new("RGB", (S, S), (128, 128, 128)); x = y = 0
    for n, (p, _) in pages().items():
        p = p.resize((N, N), Image.LANCZOS)
        if y + N + 8 > S: raise SystemExit("signs.jpg is full")
        im.paste(p.resize((N + 8, N + 8)), (x, y)); im.paste(p, (x + 4, y + 4)); pictures.CELLS["s_" + n] = (x + 4, y + 4, N, N); x += N + 8
        if x + N + 8 > S: x, y = 0, y + N + 8
    if out: im.save(out, quality=91, subsampling=0)
