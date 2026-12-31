// The shapes of refineries and chemical works. Equipment stands in places of kPlaceX x kPlaceY metres on both sides of the pipe rack of a
// unit: x runs along the rack, y towards it (the rack begins half a place away, at y = kPlaceY / 2). Every place keeps to its ground.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "industry_pen.hpp"

namespace st::industry {

namespace {

const Rgb kPipe{0.60f, 0.61f, 0.60f}, kRustRed{0.36f, 0.16f, 0.09f}, kBrick{0.50f, 0.42f, 0.33f}, kGrey{0.42f, 0.43f, 0.43f}, kFire{0.50f, 0.05f, 0.03f},
    kGas{0.62f, 0.45f, 0.05f}, kGreenPipe{0.10f, 0.26f, 0.14f};

Rgb steelPaint(const Thing& t) {  // of the frames, the same in a whole unit
    static const Rgb kSet[] = {{0.40f, 0.41f, 0.41f}, {0.30f, 0.34f, 0.31f}, {0.46f, 0.42f, 0.34f}, {0.33f, 0.36f, 0.40f}};
    return kSet[int(t.groupPart(31) * 3.999)];
}
Rgb pipeColour(uint32_t h) {
    static const Rgb kSet[] = {kPipe, kPipe, kGalvanised, kRustRed, kPipe, kGas, kGreenPipe, {0.50f, 0.47f, 0.40f}, kPipe, kFire};
    return kSet[h % 10];
}

// Lamps like those on every platform of a refinery: they glow, and are seen from afar.
void lamp(Pen& p, const V3& q) { p.box(kPlantLamp, q[0], q[1], q[2], 0.26, 0.26, 0.2, {1, 1, 1}); }

// A round platform about an upright vessel of radius r, from angle a over `turn`, with its railing and brackets.
void platform(Pen& near, double cx, double cy, double r, double z, double a, double turn, double wide = 1.0) {
    const int n = std::max(4, int(turn * r * 1.2));
    auto at = [&](double q, double w, double h) { return V3{cx + q * std::cos(w), cy + q * std::sin(w), h}; };
    std::vector<V3> edge;
    for (int i = 0; i < n; ++i) {
        const double u = a + turn * i / n, v = a + turn * (i + 1) / n;
        near.face("steel", at(r, u, z), at(r + wide, u, z), at(r + wide, v, z), at(r, v, z), kGalvanised);
        near.face("steel", at(r, v, z - 0.12), at(r + wide, v, z - 0.12), at(r + wide, u, z - 0.12), at(r, u, z - 0.12), tint(kGalvanised, 0.7));
        near.face("steel", at(r + wide, u, z - 0.12), at(r + wide, v, z - 0.12), at(r + wide, v, z), at(r + wide, u, z), kYellow);
        if (i % 2 == 0) near.rod("steel", at(r, u, z - 0.9), at(r + wide * 0.9, u, z - 0.1), 0.04, kGalvanised, 3);
        edge.push_back(at(r + wide - 0.04, u, z));
    }
    edge.push_back(at(r + wide - 0.04, a + turn, z));
    near.railing(edge, kYellow, 1.6);
}

// A distillation column: skirt, shell with bands, platforms and ladders between them, and the vapour line that comes down from its head.
void column(Pen& far, Pen& near, const Thing& t, int salt, double cx, double cy, double r, double H, bool narrow) {
    static const Rgb kShells[] = {{0.70f, 0.71f, 0.71f}, {0.62f, 0.63f, 0.63f}, {0.76f, 0.75f, 0.70f}};
    const Rgb shell = kShells[int(t.part(salt) * 2.999)];
    const int sides = sidesOf(r);
    far.lathe("concrete", cx, cy, {{r + 0.5, -0.6}, {r + 0.5, 0.4}, {r + 0.1, 0.4}}, kConcrete, sides);
    far.lathe(kPaint, cx, cy, {{r + 0.25, 0.3}, {r, 3.4}}, kGrey, sides);
    const double neck = narrow ? H * (0.45 + 0.15 * t.part(salt + 1)) : H, rt = narrow ? r * 0.72 : r;
    std::vector<Pt> prof{{r, 3.4}, {r, neck - (narrow ? r : 0) - 0.5 * r}};
    if (narrow) { prof.push_back({rt, neck}); prof.push_back({rt, H - 0.5 * rt}); }
    prof.push_back({rt * 0.87, H - 0.24 * rt}); prof.push_back({rt * 0.5, H - 0.05 * rt}); prof.push_back({0, H});
    far.lathe(kClad, cx, cy, {prof.begin(), prof.end() - 3}, shell, sides);
    far.lathe(kClad, cx, cy, {prof.end() - 4, prof.end()}, shell, sides, true);
    auto radius = [&](double z) { return narrow && z > neck - r ? rt : r; };
    for (double z = 5; z < H - 2; z += 4.2) near.lathe(kClad, cx, cy, {{radius(z) + 0.02, z}, {radius(z) + 0.04, z + 0.06}, {radius(z) + 0.02, z + 0.12}}, tint(shell, 0.75), sides);
    // platforms wind around, each a part of a circle, with the ladder to the next one
    const double a0 = t.part(salt + 2) * 6.28;
    double a = a0, last = 0.3;
    int k = 0;
    for (double z = 6.5; z < H - 1.0; z += 6.6, ++k) {
        const double q = radius(z), turn = z + 6.6 >= H - 1.0 ? 6.28 : 2.6;
        platform(near, cx, cy, q, z, a, turn);
        far.lathe("steel", cx, cy, {{q + 0.98, z - 0.1}, {q + 0.98, z}, {q, z}}, tint(kGalvanised, 0.8), 14);
        const double w = a + 0.35, e = q + 0.35;
        near.ladder({cx + e * std::cos(w), cy + e * std::sin(w), last}, {cx + e * std::cos(w), cy + e * std::sin(w), z + 1.0}, {-std::sin(w), std::cos(w), 0}, {std::cos(w), std::sin(w), 0}, kYellow, true);
        for (double s : {0.3, 2.2}) lamp(far, {cx + (q + 0.9) * std::cos(a + s), cy + (q + 0.9) * std::sin(a + s), z + 1.9});
        last = z;
        a += 1.7;
    }
    // the overhead line: up over the head, down the side of the rack, onto it
    const double b = std::clamp(rt * 0.28, 0.14, 0.6), x = cx + (cx > 0 ? -1 : 1) * (r + b + 0.25);
    far.tube(kClad, {{cx, cy, H - 0.1}, {cx, cy, H + 1.2 + b}, {x, cy, H + 1.2 + b}, {x, cy, 11.6}, {x, kPlaceY / 2 + 1.2, 11.6}}, b, kPipe, 10);
    // smaller lines down the shell
    for (int i = 0; i < 4; ++i) {
        const double w = a0 + 3.0 + 0.33 * i, q = r + 0.28, z = H * (0.4 + 0.13 * i);
        near.tube(kClad, {{cx + r * std::cos(w), cy + r * std::sin(w), z}, {cx + q * std::cos(w), cy + q * std::sin(w), z}, {cx + q * std::cos(w), cy + q * std::sin(w), 0.8}}, 0.07 + 0.03 * i, pipeColour(uint32_t(i * 3 + 1)), 6);
    }
}

// A heat exchanger on its two saddles, along y, its channel to the rack.
void exchanger(Pen& far, Pen& near, double cx, double z, double y0, double y1, double r, const Rgb& col) {
    far.vessel(kClad, {cx, y0, z}, {cx, y1 - 0.5, z}, r, col, 16, 0.45);
    far.wheel(kPaint, {cx, y1 - 1.5, z}, {cx, y1, z}, r * 1.02, tint(col, 0.8), 16);
    for (double y : {y1 - 1.5, y1 - 0.75}) near.wheel(kPaint, {cx, y - 0.07, z}, {cx, y + 0.07, z}, r * 1.2, kGrey, 18);
    for (double e : {-1.0, 1.0}) near.tube(kClad, {{cx, y1 - 0.4, z + e * r * 0.9}, {cx, y1 - 0.4, z + e * (r + 0.45)}, {cx, y1 + 0.4, z + e * (r + 0.45)}}, r * 0.3, pipeColour(uint32_t(3 + e)), 8);
}
void saddle(Pen& far, double cx, double y, double z, double r) { far.box("concrete", cx, y, -0.4, r * 1.7, 0.4, z - r * 0.6 + 0.4, kConcrete, false); }

// A steel frame of `levels` floors with braces, floors of grating, railings and a stair up its side.
void frame(Pen& far, Pen& near, double x0, double x1, double y0, double y1, double step, int levels, const Rgb& col, bool stair) {
    const double H = step * levels;
    for (double x : {x0, x1}) for (double y : {y0, y1}) far.bar(kPaint, {x, y, 0}, {x, y, H}, 0.34, 0.34, col, {0, 1, 0});
    for (int i = 1; i <= levels; ++i) {
        const double z = i * step;
        for (double x : {x0, x1}) far.bar(kPaint, {x, y0, z - 0.18}, {x, y1, z - 0.18}, 0.2, 0.36, col);
        for (double y : {y0, y1}) far.bar(kPaint, {x0, y, z - 0.18}, {x1, y, z - 0.18}, 0.2, 0.36, col);
        far.box("steel", (x0 + x1) / 2, (y0 + y1) / 2, z, x1 - x0 + 0.5, y1 - y0 + 0.5, 0.05, tint(kGalvanised, 0.55));
        near.railing({{x0 - 0.2, y0 - 0.2, z + 0.05}, {x1 + 0.2, y0 - 0.2, z + 0.05}, {x1 + 0.2, y1 + 0.2, z + 0.05}, {x0 - 0.2, y1 + 0.2, z + 0.05}, {x0 - 0.2, y0 - 0.2, z + 0.05}}, kYellow, 1.7);
        for (double x : {x0, x1}) far.rod(kPaint, {x, i % 2 ? y0 : y1, z - step}, {x, i % 2 ? y1 : y0, z - 0.3}, 0.09, col, 4);
        for (double x : {x0 + 0.3, x1 - 0.3}) lamp(far, {x, y0 + 0.3, z - 0.55});
        if (stair) {
            const double a = i % 2 ? x0 + 0.6 : x1 - 0.6, b = i % 2 ? x1 - 0.6 : x0 + 0.6;
            near.stairs({a, y0 - 0.75, z - step + 0.05}, {b, y0 - 0.75, z + 0.05}, {0, 1, 0}, 0.75, kGalvanised);
        }
    }
    // The floodlight at the top that lights the ground around it
    far.bar(kPaint, {x1 + 0.2, y0 - 0.2, H}, {x1 + 0.2, y0 - 0.2, H + 2.6}, 0.12, 0.12, kGalvanised, {0, 1, 0});
    far.flood({x1 + 0.45, y0 - 0.45, H + 2.5}, {0.5, -0.6, -1}, 0.62, kPlantFlood);
}

void pump(Pen& far, Pen& near, double cx, double cy, const Rgb& col) {  // its shaft along y
    far.box("concrete", cx, cy, -0.3, 0.9, 2.6, 0.65, kConcrete, false);
    far.wheel(kPaint, {cx, cy + 0.35, 0.85}, {cx, cy + 0.85, 0.85}, 0.38, col, 12);
    far.wheel(kPaint, {cx, cy - 1.1, 0.8}, {cx, cy - 0.1, 0.8}, 0.30, {0.05f, 0.14f, 0.32f}, 12);
    near.rod("steel", {cx, cy - 0.1, 0.8}, {cx, cy + 0.35, 0.8}, 0.07, kGalvanised, 6);
    near.tube(kClad, {{cx, cy + 0.6, 1.2}, {cx, cy + 0.6, 2.3}, {cx, cy + 1.6, 2.3}}, 0.1, kPipe, 6);
    near.wheel(kPaint, {cx - 0.12, cy + 0.6, 1.75}, {cx + 0.12, cy + 0.6, 1.75}, 0.22, kFire, 10);
}

// Lines from a place onto the rack, at its lower level.
void branches(Pen& far, Pen& near, const Thing& t, double x0, double x1, double y, double z) {
    const int n = 3 + int(t.part(70) * 3);
    for (int i = 0; i < n; ++i) {
        const double x = x0 + (x1 - x0) * (i + 0.5) / n, b = 0.07 + 0.11 * t.part(71 + i), up = 5.7 + 0.25 * (i % 2);
        (b > 0.12 ? far : near).tube(kClad, {{x, y, z}, {x, y, up}, {x, kPlaceY / 2 + 1.0, up}}, b, pipeColour(uint32_t(t.part(80 + i) * 1000)), b > 0.12 ? 8 : 6);
        near.wheel(kPaint, {x, y, z + 1.3}, {x, y, z + 1.6}, b * 1.9, {0.05f, 0.14f, 0.32f}, 10);
    }
}

void furnace(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {  // a box heater: burners below, the convection part and the stack above
    const double H = 13 + 3 * t.part(1), top = t.height;
    const Rgb wall = t.groupPart(32) < 0.5 ? kGrey : Rgb{0.50f, 0.47f, 0.42f};
    for (double x : {-4.2, 0.0, 4.2}) for (double y : {-5.2, 2.4}) far.bar(kPaint, {x, y, 0}, {x, y, H}, 0.4, 0.4, steel, {0, 1, 0});
    far.box(kContainer, 0, -1.4, 2.4, 8.8, 8.0, H - 2.4, wall);
    // a hip to the narrow convection part
    const double z1 = H + 2.2, z2 = H + 7;
    auto ring = [&](double hx, double hy, double z) { return std::array<V3, 4>{V3{-hx, -1.4 - hy, z}, {hx, -1.4 - hy, z}, {hx, -1.4 + hy, z}, {-hx, -1.4 + hy, z}}; };
    const auto a = ring(4.4, 4.0, H), b = ring(3.4, 1.5, z1);
    for (size_t i = 0; i < 4; ++i) far.face(kPaint, a[i], a[(i + 1) % 4], b[(i + 1) % 4], b[i], tint(wall, 0.9));
    far.box(kContainer, 0, -1.4, z1, 6.8, 3.0, z2 - z1, wall);
    far.lathe(kPaint, 0, -1.4, {{1.5, z2}, {0.95, z2 + 2.4}, {0.9, top}, {0.7, top}, {0.7, top - 1.5}}, kGrey, 18);
    platform(near, 0, -1.4, 0.95, top - 4, 0, 6.28);
    near.ladder({1.25, -1.4, z2 + 1}, {1.25, -1.4, top - 3}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
    for (double z : {2.4, H * 0.5, H}) {  // galleries around the box
        near.box("steel", 0, -5.95, z, 9.6, 1.0, 0.06, kGalvanised);
        near.railing({{-4.8, -6.4, z}, {4.8, -6.4, z}}, kYellow);
        for (double x : {-4.4, 4.4}) lamp(far, {x, -6.0, z + 2.0});
    }
    near.stairs({-4.6, -6.9, 0.1}, {0.5, -6.9, 2.46}, {0, 1, 0}, 0.7, kGalvanised);
    near.ladder({4.9, -5.9, 2.4}, {4.9, -5.9, H + 1}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
    for (double x : {-2.8, -0.9, 0.9, 2.8}) for (double y : {-3.2, 0.4}) near.column(kPaint, {x, y, 1.4}, {x, y, 2.4}, 0.35, 0.35, kDark, 10);
    for (double x : {-3.6, -1.2, 1.2, 3.6}) near.box("glass", x, -5.43, H * 0.35, 0.3, 0.06, 0.4, {0.6f, 0.2f, 0.03f});
    far.tube(kClad, {{-3.4, 1.0, z2 - 1}, {-3.9, 3.6, z2 - 1}, {-3.9, 3.6, 7.0}, {-3.9, kPlaceY / 2 + 1.0, 7.0}}, 0.28, kPipe, 8);
    far.tube(kClad, {{3.6, 2.5, 4.0}, {3.6, 4.6, 4.0}, {3.6, 4.6, 7.4}, {3.6, kPlaceY / 2 + 1.0, 7.4}}, 0.34, kPipe, 8);
}

void roundHeater(Pen& far, Pen& near, const Thing& t) {  // an upright round heater, its stack on top
    const double r = 3.0, H = 15, top = t.height;
    for (int i = 0; i < 8; ++i) far.column(kPaint, add(polar(r - 0.2, i * kPi / 4, 0), {0, -1.5, 0}), add(polar(r - 0.2, i * kPi / 4, 2.5), {0, -1.5, 0}), 0.2, 0.2, kGrey, 8);
    far.lathe(kPaint, 0, -1.5, {{0, 2.4}, {r, 2.4}, {r, H}, {1.5, H + 2.2}, {1.5, H + 5}, {0.8, H + 6.5}, {0.75, top}, {0.6, top}, {0.6, top - 1}}, {0.52f, 0.52f, 0.50f}, 24);
    for (double z : {2.5, H - 0.2, H + 5.0}) platform(near, 0, -1.5, z > H ? 1.5 : r, z, 0, 6.28);
    for (int i = 0; i < 4; ++i) lamp(far, add(polar(r + 0.9, i * kPi / 2 + 0.3, 4.4), {0, -1.5, 0}));
    near.ladder({r + 0.3, -1.5, 0.2}, {r + 0.3, -1.5, H + 0.8}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
    for (double z = 5; z < H; z += 2.5) near.lathe(kPaint, 0, -1.5, {{r, z}, {r + 0.12, z + 0.05}, {r, z + 0.1}}, kGrey, 24);
    far.tube(kClad, {{-1.2, -1.5, H + 4}, {-2.4, 0, H + 4}, {-2.4, 4.5, H + 4}, {-2.4, 4.5, 7.0}, {-2.4, kPlaceY / 2 + 1.0, 7.0}}, 0.25, kPipe, 8);
    for (int i = 0; i < 3; ++i) pump(far, near, 4.6, -4.5 + 3.2 * i, kGrey);
}

void reactors(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {  // two heavy vessels in a tall frame
    const double H = t.height, step = 5.0;
    const int levels = std::max(3, int((H - 4) / step));
    frame(far, near, -5.0, 5.0, -5.2, 3.6, step, levels, steel, true);
    for (double x : {-2.4, 2.4}) {
        const double r = 1.45 + 0.35 * t.part(3);
        far.lathe(kPaint, x, -0.8, {{r + 0.2, 0}, {r, 3.0}}, kGrey, 20);
        far.vessel(kClad, {x, -0.8, 2.6}, {x, -0.8, H - 2}, r, {0.66f, 0.66f, 0.64f}, 22, 0.8);
        far.tube(kClad, {{x, -0.8, H - 2.2}, {x, -0.8, H - 0.4}, {x + (x > 0 ? 1.9 : -1.9), -0.8, H - 0.4}, {x + (x > 0 ? 1.9 : -1.9), 4.4, H - 0.4}, {x + (x > 0 ? 1.9 : -1.9), 4.4, 7.4}, {x + (x > 0 ? 1.9 : -1.9), kPlaceY / 2 + 1.0, 7.4}}, 0.26, kPipe, 8);
    }
    far.bar(kPaint, {-5.2, -0.8, H + 0.4}, {5.2, -0.8, H + 0.4}, 0.35, 0.7, kYellow);  // the lifting beam
    for (double x : {-4.6, 4.6}) far.bar(kPaint, {x, -0.8, levels * step}, {x, -0.8, H + 0.1}, 0.3, 0.3, kYellow, {0, 1, 0});
}

void structure(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {  // drums and exchangers on the floors of a frame
    const double step = 4.6;
    const int levels = std::clamp(int(t.height / step), 2, 6);
    frame(far, near, -5.0, 5.0, -5.4, 4.6, step, levels, steel, true);
    for (int i = 0; i <= levels; ++i) {
        const double z = i * step + 0.05;
        const double r = 0.75 + 0.5 * t.part(40 + i), q = t.part(50 + i);
        if (q < 0.45 && i) {  // a drum across the floor
            far.vessel(kClad, {-4.0, -0.5, z + r + 0.5}, {4.0, -0.5, z + r + 0.5}, std::min(r, 1.25), {0.72f, 0.72f, 0.70f}, 20);
            for (double x : {-2.4, 2.4}) far.box(kPaint, x, -0.5, z, 0.3, r * 1.7, r * 0.8 + 0.3, kGrey);
        } else {
            for (double x : {-3.2, 0.0, 3.2}) {
                exchanger(far, near, x, z + 1.15, -4.6, 4.0, 0.55 + 0.15 * q, {0.70f, 0.70f, 0.67f});
                for (double y : {-3.0, 1.6}) far.box(i ? kPaint : "concrete", x, y, z - (i ? 0 : 0.3), 0.95, 0.35, i ? 0.7 : 1.0, i ? kGrey : kConcrete, false);
            }
        }
    }
    for (double x : {-3.9, 1.5}) far.tube(kClad, {{x, 5.1, 1.0}, {x, 5.1, levels * step + 1.6}, {x, 0.5, levels * step + 1.6}}, 0.2, kPipe, 8);
    branches(far, near, t, -4.5, 4.5, 5.6, 0.6);
}

void drums(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {  // a drum on concrete legs, pumps under it
    const double z = 6.6, r = 1.15 + 0.6 * t.part(1);
    for (double x : {-3.2, 3.2}) {
        for (double y : {-3.0, 1.0}) far.box("concrete", x, y, -0.4, 0.6, 0.6, z + 0.4, kConcrete, false);
        far.box("concrete", x, -1.0, z, 0.7, 4.8, 0.7, kConcrete);
    }
    far.vessel(kClad, {-5.4, -1.0, z + 0.9 + r}, {5.4, -1.0, z + 0.9 + r}, r, {0.73f, 0.73f, 0.71f}, 24);
    near.box("steel", 0, -1.0, z + 1.0 + 2 * r, 7, 1.0, 0.06, kGalvanised);
    for (double y : {-1.5, -0.5}) near.railing({{-3.5, y, z + 1.06 + 2 * r}, {3.5, y, z + 1.06 + 2 * r}}, kYellow);
    near.ladder({0.6, -1.3 - r, 0.2}, {0.6, -1.3 - r, z + 2.0 + 2 * r}, {1, 0, 0}, {0, -1, 0}, kYellow, true);
    for (int i = 0; i < 4; ++i) pump(far, near, -4.2 + 2.8 * i, -4.6, i % 2 ? kGrey : kGreenPipe);
    for (int i = 0; i < 2; ++i) pump(far, near, -1.4 + 2.8 * i, 0.4, kGrey);
    for (double x : {-4.4, 4.4}) lamp(far, {x, -3.2, z + 0.4});
    far.bar(kPaint, {-3.2, 1.0, z + 0.3}, {3.2, 1.0, z + 0.3}, 0.25, 0.4, steel);
    branches(far, near, t, -4.8, 4.8, 4.4, 0.5);
}

void exchangers(Pen& far, Pen& near, const Thing& t) {  // a row of them, two high
    for (int i = 0; i < 4; ++i) {
        const double x = -4.2 + 2.8 * i, r = 0.52 + 0.22 * t.part(10 + i);
        const Rgb col = t.part(20 + i) < 0.7 ? Rgb{0.70f, 0.70f, 0.68f} : kRustRed;
        exchanger(far, near, x, 1.6, -5.8, 2.6, r, col);
        for (double y : {-4.2, 0.4}) saddle(far, x, y, 1.6, r);
        if (t.part(30 + i) < 0.7) {
            exchanger(far, near, x, 1.6 + 2.3 * r + 0.2, -5.8, 2.6, r, col);
            for (double y : {-4.2, 0.4}) far.box(kPaint, x, y, 1.6 + 0.7 * r, r * 1.6, 0.25, 0.9 * r + 0.2, kGrey);
        }
    }
    near.railing({{-5.6, -7.0, 0.05}, {5.6, -7.0, 0.05}}, kYellow);
    for (double x : {-5.7, 5.7}) { far.column(kPaint, {x, 3.6, 0}, {x, 3.6, 5.0}, 0.07, 0.05, kGalvanised, 6); lamp(far, {x, 3.6, 5.0}); }
    branches(far, near, t, -4.6, 4.6, 4.4, 1.0);
}

void compressor(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {  // machines on a table under a roof
    for (double x : {-5.2, 0.0, 5.2}) for (double y : {-6.0, 4.0}) far.bar(kPaint, {x, y, 0}, {x, y, y < 0 ? 9.0 : 10.4}, 0.35, 0.35, steel, {0, 1, 0});
    const V3 a{-5.8, -6.8, 8.9}, b{5.8, -6.8, 8.9}, c{5.8, 5.0, 10.5}, d{-5.8, 5.0, 10.5};
    far.face(kCorrugated, a, b, c, d, {0.66f, 0.67f, 0.66f});
    far.face(kCorrugated, add(d, {0, 0, -0.08}), add(c, {0, 0, -0.08}), add(b, {0, 0, -0.08}), add(a, {0, 0, -0.08}), {0.45f, 0.45f, 0.44f});
    far.box(kCorrugated, 0, -6.35, 4.5, 11.0, 0.08, 4.4, {0.30f, 0.40f, 0.48f});
    far.box("concrete", 0, -1.0, -0.4, 9.4, 4.6, 3.6, kConcrete, false);
    far.wheel(kPaint, {-2.6, -1.0, 4.6}, {-0.2, -1.0, 4.6}, 1.2, kGreenPipe, 20);
    far.wheel(kPaint, {0.8, -1.0, 4.4}, {4.0, -1.0, 4.4}, 1.0, {0.05f, 0.14f, 0.32f}, 20);
    near.rod("steel", {-0.2, -1.0, 4.4}, {0.8, -1.0, 4.4}, 0.18, kGalvanised, 8);
    near.box("steel", 0, -1.0, 3.2, 11, 7.0, 0.06, kGalvanised);
    near.railing({{-5.5, -4.5, 3.26}, {5.5, -4.5, 3.26}, {5.5, 2.5, 3.26}, {-5.5, 2.5, 3.26}, {-5.5, -4.5, 3.26}}, kYellow);
    near.stairs({-4.6, -5.2, 0.1}, {-1.0, -5.2, 3.2}, {0, 1, 0}, 0.8, kGalvanised);
    for (double x : {-1.8, 2.4}) far.tube(kClad, {{x, -1.0, 5.4}, {x, -1.0, 7.0}, {x, kPlaceY / 2 + 1.0, 7.0}}, 0.34, kPipe, 10);
    for (double x : {-3.0, 3.0}) lamp(far, {x, -3.0, 8.6});
    (void)t;
}

// The cracking unit: a wide regenerator, the slim reactor beside it, a frame around both. Two places long.
void catCracker(Pen& far, Pen& near, const Thing& t, const Rgb& steel) {
    const double H = t.height, r = 4.6;
    frame(far, near, -10.8, 2.0, -6.2, 5.2, 6.0, int((H - 14) / 6.0), steel, true);
    far.lathe(kPaint, -4.4, -0.6, {{2.6, 6}, {r, 12}, {r, H - 14}, {r * 0.86, H - 11.7}, {r * 0.5, H - 10.2}, {0, H - 9.6}}, {0.60f, 0.59f, 0.55f}, 32);
    far.lathe(kPaint, -4.4, -0.6, {{0, 3.2}, {1.2, 3.2}, {2.6, 6}}, kGrey, 32);
    far.vessel(kClad, {6.2, -0.6, H * 0.42}, {6.2, -0.6, H - 6}, 2.5, {0.68f, 0.68f, 0.66f}, 26, 0.7);
    far.column(kPaint, {6.2, -0.6, 4.0}, {6.2, -0.6, H * 0.43}, 0.8, 0.8, kGrey, 16);                                   // the riser
    for (double x : {3.6, 8.8}) for (double y : {-3.4, 2.2}) far.bar(kPaint, {x, y, 0}, {x, y, H * 0.5}, 0.4, 0.4, steel, {0, 1, 0});
    for (double z : {H * 0.17, H * 0.34, H * 0.5}) {
        for (double y : {-3.4, 2.2}) far.bar(kPaint, {3.6, y, z}, {8.8, y, z}, 0.25, 0.4, steel);
        for (double x : {3.6, 8.8}) far.bar(kPaint, {x, -3.4, z}, {x, 2.2, z}, 0.25, 0.4, steel);
    }
    far.tube(kPaint, {{5.0, -0.6, H * 0.46}, {0.6, -0.6, H * 0.30}, {-2.6, -0.6, H * 0.22}}, 0.75, kGrey, 14);            // spent catalyst goes down
    far.tube(kPaint, {{-4.4, -0.6, 4.0}, {1.0, -0.6, 5.6}, {6.2, -0.6, 5.0}}, 0.7, kGrey, 14);
    far.tube(kPaint, {{-4.4, -0.6, H - 10}, {-4.4, -0.6, H - 6.5}, {-10.2, -0.6, H - 6.5}, {-10.2, -0.6, 4}, {-10.2, 4.0, 4}}, 0.95, kGrey, 14);  // flue gas
    far.tube(kClad, {{6.2, -0.6, H - 6.2}, {6.2, -0.6, H - 3.8}, {10.4, -0.6, H - 3.8}, {10.4, -0.6, 11.6}, {10.4, kPlaceY / 2 + 1.2, 11.6}}, 0.65, kPipe, 14);
    for (double z : {H * 0.55, H * 0.7, H - 8}) { platform(near, 6.2, -0.6, 2.5, z, 0, 6.28); lamp(far, {6.2, -3.9, z + 1.8}); }
    near.ladder({9.0, -0.6, H * 0.5}, {9.0, -0.6, H - 7}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
}

void flare(Pen& far, Pen& near, const Thing& t) {
    const double H = t.height, foot = std::max(3.0, H * 0.055), r = 0.55;
    const Rgb red{0.50f, 0.05f, 0.03f};
    // three legs that close in upwards, with rings and crossed braces; red and white in seven bands
    auto leg = [&](int k, double z) { const double q = foot + (1.5 - foot) * z / (H - 4); return polar(q, 2 * kPi * k / 3 + 0.5, z); };
    const int n = std::max(8, int(H / 6.5));
    for (int i = 0; i < n; ++i) {
        const double z0 = (H - 4) * i / n, z1 = (H - 4) * (i + 1) / n;
        const Rgb col = int(7.0 * i / n) % 2 ? kWhite : red;
        for (int k = 0; k < 3; ++k) {
            const int e = (k + 1) % 3;
            far.tube(kPaint, {leg(k, z0), leg(k, z1)}, 0.17, col, 6);
            far.rod(kPaint, leg(k, z1), leg(e, z1), 0.07, col, 4);
            far.rod(kPaint, leg(k, z0), leg(e, z1), 0.06, col, 4);
            far.rod(kPaint, leg(e, z0), leg(k, z1), 0.06, col, 4);
            if (i == 0) far.box("concrete", leg(k, 0)[0], leg(k, 0)[1], -0.8, 1.5, 1.5, 1.1, kConcrete, false);
        }
    }
    far.lathe(kPaint, 0, 0, {{r, 1.5}, {r, H - 3}, {r + 0.25, H - 2.6}, {r + 0.25, H}, {r, H}, {r, H - 1.5}}, kGrey, 16);
    platform(near, 0, 0, r + 0.1, H - 4, 0, 6.28, 1.3);
    near.ladder({0.95, 0, 1}, {0.95, 0, H - 4}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
    for (int k = 0; k < 3; ++k) near.tube("steel", {polar(r + 0.5, k * 2.1, H - 4), polar(r + 0.5, k * 2.1, H + 0.3), polar(r + 0.2, k * 2.1, H + 0.6)}, 0.05, kGalvanised, 5);
    // the drum at its foot that catches liquids, and the line from the works
    far.vessel(kClad, {-4.5, -foot - 4.5, 2.6}, {4.5, -foot - 4.5, 2.6}, 1.5, {0.72f, 0.72f, 0.70f}, 22);
    for (double x : {-2.6, 2.6}) far.box("concrete", x, -foot - 4.5, -0.4, 0.5, 2.6, 2.2, kConcrete, false);
    far.tube(kClad, {{0, -foot - 4.5, 4.0}, {0, -foot - 4.5, 4.9}, {0, 0, 4.9}}, 0.45, kPipe, 12);
    // the flame: a body that sways, one hull inside another; the wind bends it
    const double L = 7.0 + 5.0 * t.part(2), mark = 1 - std::floor(31 * t.part(4)) / 255, bend = 2.4 * (t.part(3) - 0.5) + 1.2;
    for (int hull = 0; hull < 2; ++hull) {
        obj::Part& p = far.m.part(kFlame);
        const double k = hull ? 0.55 : 1.0, len = L * (hull ? 0.62 : 1.0);
        const int rings = 9, sides = 12;
        const uint32_t base = uint32_t(p.pos.size());
        for (int i = 0; i <= rings; ++i) {
            const double f = double(i) / rings, w = k * (0.62 + 2.3 * f * std::sqrt(std::max(0.0, 1 - f)) * (1 - 0.35 * f)) * (i == rings ? 0.02 : 1.0) * (1 - 0.6 * f * f);
            const double cx = bend * f * f * k * 2, cy = 0.5 * std::sin(f * 5.0) * f;
            for (int j = 0; j <= sides; ++j) {
                const double a = 2 * kPi * j / sides, q = w * (1 + 0.18 * std::sin(3 * a + 7 * f + hull));
                const Rgb c = hull ? Rgb{float(mark), float(0.80 - 0.25 * f), float(0.38 - 0.3 * f)} : Rgb{float(mark), float(0.52 - 0.32 * f), float(0.12 * (1 - f))};
                far.m.vert(p, far.at(cx + q * std::cos(a), cy + q * std::sin(a), H + 0.1 + len * f), unit(far.dir({std::cos(a), std::sin(a), 0.2})), c, {double(j) / sides, f});
            }
        }
        for (int i = 0; i < rings; ++i)
            for (int j = 0; j < sides; ++j) {
                const uint32_t a = base + uint32_t(i * (sides + 1) + j), b = a + 1, c = a + uint32_t(sides) + 1, d = c + 1;
                p.idx.insert(p.idx.end(), {a, b, d, a, d, c});
            }
    }
}

void chimney(Pen& far, Pen& near, const Thing& t) {  // a tall one of concrete, red and white at the top
    const double H = t.height, r = t.radius, top = r * 0.6;
    auto at = [&](double z) { return r + (top - r) * z / H; };
    std::vector<Pt> body;
    for (int i = 0; i <= 8; ++i) body.push_back({at(H * 0.55 * i / 8), H * 0.55 * i / 8});
    far.lathe("concrete", 0, 0, {{r + 1.2, -0.8}, {r + 1.2, 0.4}, {r, 0.4}}, kConcrete, 32);
    far.lathe(kShell, 0, 0, body, kConcrete, 32);
    for (int i = 0; i < 5; ++i) {
        const double a = H * (0.55 + 0.09 * i), b = H * (0.55 + 0.09 * (i + 1));
        far.lathe(kPaint, 0, 0, {{at(a), a}, {at(b), b}}, i % 2 ? kWhite : Rgb{0.50f, 0.05f, 0.03f}, 32);
    }
    far.lathe(kPaint, 0, 0, {{top, H}, {top - 0.35, H}, {top - 0.35, H - 4}, {0, H - 4}}, kDark, 32);
    far.flue("concrete#smoke", 0, 0, H - 3.98, top * 0.6, top - 0.35, 3.98);
    for (double z : {H * 0.5, H * 0.75, H - 3}) platform(near, 0, 0, at(z), z, 0, 6.28);
    near.ladder({r + 0.25, 0, 2}, {top + 0.35, 0, H - 2}, {0, 1, 0}, {1, 0, 0}, kGalvanised, true);
}

void coolingCells(Pen& far, Pen& near, const Thing& t) {  // a row of fans over a basin; x along the row
    const int n = std::max(1, int(std::lround(t.length / 10)));
    const double L = n * 10.0, W = 10.5, H = 8.6;
    far.box("concrete", 0, 0, -0.5, L + 1.4, W + 1.4, 1.5, kConcrete, false);
    far.box("water", 0, 0, 1.0, L + 0.6, W + 0.6, 0.03, {0.05f, 0.08f, 0.08f}, false);
    for (int i = 0; i < n; ++i) {
        const double x = -L / 2 + 5 + 10 * i;
        far.box(kCorrugated, x, 0, 4.2, 9.9, W, H - 4.2, {0.62f, 0.63f, 0.60f});
        for (double y : {-1.0, 1.0}) for (int k = 0; k < 6; ++k) far.bar(kPaint, {x - 4.9, y * (W / 2 - 0.1), 1.3 + 0.48 * k}, {x + 4.9, y * (W / 2 - 0.1), 1.3 + 0.48 * k}, 0.35, 0.05, {0.45f, 0.47f, 0.46f}, {0, y * 0.7, 1});
        for (double y : {-W / 2 + 0.2, W / 2 - 0.2}) for (double e : {-4.8, 4.8}) far.bar(kPaint, {x + e, y, 0.8}, {x + e, y, 4.3}, 0.25, 0.25, kGrey, {0, 1, 0});
        far.lathe(kPaint, x, 0, {{3.9, H}, {3.55, H + 1.0}, {3.75, H + 2.6}}, {0.70f, 0.70f, 0.66f}, 28, true);
        far.lathe(kPaint, x, 0, {{3.75, H + 2.6}, {3.65, H + 2.6}, {3.45, H + 1.0}, {3.45, H + 0.3}, {0, H + 0.3}}, kDark, 28);
        far.flue("concrete#steam", x, 0, H + 0.32, 1.0, 3.5, 2.3);
        for (int k = 0; k < 6; ++k) far.bar("aluminium", {x, 0, H + 1.3}, add(V3{x, 0, 0}, polar(3.35, k * kPi / 3 + i, H + 1.3)), 0.55, 0.06, kGalvanised, {0.25, 0.1, 1});
        far.wheel(kPaint, {x, 0, H + 1.1}, {x, 0, H + 1.55}, 0.5, kGrey, 12);
        lamp(far, {x + 4.6, -W / 2 + 0.3, H + 1.2});
    }
    near.railing({{-L / 2, -W / 2, H}, {L / 2, -W / 2, H}, {L / 2, W / 2, H}, {-L / 2, W / 2, H}, {-L / 2, -W / 2, H}}, kYellow, 2.0);
    near.stairs({L / 2 + 1.3, -W / 2 + 0.4, 0.1}, {L / 2 + 1.3, W / 2 - 0.6, H}, {1, 0, 0}, 0.8, kGalvanised);
}

}  // namespace

bool emitPlant(Mesh& farMesh, Mesh& nearMesh, const Thing& t) {
    // the y of a place looks to its rack, which is `heading`; flares and the like have no such side
    Pen far(farMesh, t.p, t.ground + 0.17, t.heading), near(nearMesh, t.p, t.ground + 0.17, t.heading);
    const Rgb steel = steelPaint(t);
    const std::string& d = t.design;
    if (d == "flare" || d == "chimney") { far.o[2] = near.o[2] = t.ground; d == "flare" ? flare(far, near, t) : chimney(far, near, t); }
    else if (d == "cooling_cells") { Pen a(farMesh, t.p, t.ground, t.heading - 90), b(nearMesh, t.p, t.ground, t.heading - 90); a.x = far.y; a.y = {-far.y[1], far.y[0]}; b.x = a.x; b.y = a.y; coolingCells(a, b, t); }
    else if (d == "column") {
        const double r = std::clamp(t.radius, 1.0, 3.6);
        column(far, near, t, 100, -1.6, -1.8, r, t.height, t.part(4) < 0.4);
        for (int i = 0; i < 3; ++i) pump(far, near, 4.4, -5.2 + 3.0 * i, i % 2 ? kGrey : kGreenPipe);
        branches(far, near, t, 1.8, 5.2, 5.0, 0.6);
    } else if (d == "columns") {
        column(far, near, t, 100, -3.4, -2.6, std::clamp(t.radius * 0.6, 0.7, 1.7), t.height, false);
        column(far, near, t, 120, 3.0, -1.4, std::clamp(t.radius * 0.5, 0.6, 1.5), t.height * 0.78, false);
        branches(far, near, t, -2.0, 2.0, 5.0, 0.6);
    } else if (d == "furnace") furnace(far, near, t, steel);
    else if (d == "round_heater") roundHeater(far, near, t);
    else if (d == "reactors") reactors(far, near, t, steel);
    else if (d == "structure") structure(far, near, t, steel);
    else if (d == "drums") drums(far, near, t, steel);
    else if (d == "exchangers") exchangers(far, near, t);
    else if (d == "compressor") compressor(far, near, t, steel);
    else if (d == "cat_cracker") catCracker(far, near, t, steel);
    else return false;
    return true;
}

std::vector<V3> flareTip(const Thing& t) {
    Mesh none;
    const Pen p(none, t.p, t.ground, t.heading);
    std::vector<V3> out;
    for (int k = 0; k < 3; ++k) out.push_back(p.at(polar(2.0, 2 * kPi * k / 3 + 0.5, t.height - 3.6)));
    return out;
}

// The pipe rack: portals every 6 m, pipes on two floors (`content` = "coolers": fin-fan coolers with their fans on top), lamps below.
void emitRack(Mesh& farMesh, Mesh& nearMesh, const Line& l) {
    Rgb steel;
    { Thing t; t.group = l.group; steel = steelPaint(t); }
    const double W = l.width, z1 = 5.2, z2 = 7.8, top = 10.6;
    for (size_t i = 0; i + 1 < l.p.size(); ++i) {
        const Pt d{l.p[i + 1][0] - l.p[i][0], l.p[i + 1][1] - l.p[i][1]};
        const double len = std::hypot(d[0], d[1]);
        if (len < 1) continue;
        const double head = std::atan2(d[0], d[1]) * 180 / kPi, z = std::max(l.ground[i], l.ground[i + 1]) + 0.17;
        Pen far(farMesh, l.p[i], z, head), near(nearMesh, l.p[i], z, head);  // y along the rack
        const int n = std::max(1, int(std::lround(len / 6)));
        const bool coolers = l.content == "coolers";
        for (int k = 0; k <= n; ++k) {
            const double y = len * k / n;
            for (double x : {-W / 2, W / 2}) {
                far.bar(kPaint, {x, y, -0.8}, {x, y, coolers ? top : z2 + 0.2}, 0.32, 0.32, steel, {0, 1, 0});
                near.box("concrete", x, y, -0.6, 0.8, 0.8, 0.85, kConcrete, false);
            }
            for (double h : {z1, z2}) far.bar(kPaint, {-W / 2, y, h - 0.2}, {W / 2, y, h - 0.2}, 0.22, 0.36, steel);
            if (coolers) far.bar(kPaint, {-W / 2, y, top - 0.2}, {W / 2, y, top - 0.2}, 0.22, 0.36, steel);
            if (k % 2 == 0) lamp(far, {-W / 2 + 0.3, y, z1 - 0.7});
            if (k % 4 == 0 && k < n) for (double x : {-W / 2, W / 2}) far.rod(kPaint, {x, y, 0.3}, {x, y + len / n, z1 - 0.4}, 0.07, steel, 4);
        }
        for (double x : {-W / 2, W / 2}) for (double h : {z1, z2}) far.bar(kPaint, {x, 0, h + 0.05}, {x, len, h + 0.05}, 0.16, 0.26, steel);
        for (int f = 0; f < 2; ++f) {
            const double h = f ? z2 : z1;
            double x = -W / 2 + 0.55;
            for (int k = 0; x < W / 2 - 0.55; ++k) {
                const uint32_t q = hashOf(l.group, k * 7 + f * 101);
                const double r = 0.06 + 0.24 * std::pow(double(q % 997) / 997, 2.2);
                if (q % 11) (r > 0.11 ? far : near).tube(kClad, {{x + r, 0, h + r + 0.02}, {x + r, len, h + r + 0.02}}, r, pipeColour(q >> 8), r > 0.15 ? 8 : 6);
                x += 2 * r + 0.16;
            }
        }
        if (coolers)
            for (int k = 0; k < n; ++k) {
                if (hashOf(l.group, 900 + k / 3) % 100 < 18) continue;
                const double y = len * (k + 0.5) / n, w = len / n - 0.25;
                far.box(kClad, 0, y, top, W - 0.4, w, 0.75, {0.50f, 0.51f, 0.50f});
                far.box("steel", 0, y, top + 0.76, W - 0.7, w - 0.3, 0.02, {0.13f, 0.13f, 0.13f}, false);  // the fins, seen from above
                for (double x : {-W / 4, W / 4}) {
                    const double r = std::min(w * 0.44, W * 0.22);
                    far.lathe(kPaint, x, y, {{r, top + 0.76}, {r + 0.12, top + 1.35}}, {0.62f, 0.63f, 0.61f}, 20);
                    far.lathe(kPaint, x, y, {{r + 0.12, top + 1.35}, {r - 0.02, top + 0.95}, {0, top + 0.95}}, kDark, 20);
                    for (int b = 0; b < 4; ++b) near.bar("aluminium", {x, y, top + 1.12}, add(V3{x, y, 0}, polar(r - 0.1, b * kPi / 2 + k, top + 1.12)), 0.3, 0.04, kGalvanised, {0.2, 0.1, 1});
                }
                for (double e : {-1.0, 1.0}) far.box(kPaint, e * (W / 2 - 0.02), y, top - 0.05, 0.42, w, 0.85, steel);
            }
        if (coolers) for (double e : {-1.0, 1.0}) {
            near.box("steel", e * (W / 2 + 0.5), len / 2, top - 0.1, 0.62, len, 0.06, kGalvanised);
            near.railing({{e * (W / 2 + 0.78), 0, top - 0.04}, {e * (W / 2 + 0.78), len, top - 0.04}}, kYellow, 2.0);
        }
    }
}

}  // namespace st::industry
