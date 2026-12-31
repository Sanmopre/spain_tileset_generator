// The shapes of the industry layer. Everything is built in the frame of the thing itself: x along its long side (for cranes along the
// quay), y to the left of it or, for cranes, the way the jib points; z above its foot.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

#include "industry_pen.hpp"

namespace st::industry {

namespace {

// The paint of a tank: that of its owner, a colour of the map, or by what it holds.
Rgb named(const std::string& c, const Rgb& fallback) {
    static const std::pair<const char*, Rgb> kNames[] = {
        {"white", kWhite}, {"grey", {0.50f, 0.51f, 0.52f}}, {"gray", {0.50f, 0.51f, 0.52f}}, {"silver", {0.62f, 0.63f, 0.64f}}, {"green", {0.12f, 0.27f, 0.14f}},
        {"blue", {0.08f, 0.20f, 0.42f}}, {"red", {0.45f, 0.06f, 0.04f}}, {"brown", {0.22f, 0.13f, 0.08f}}, {"black", {0.05f, 0.05f, 0.05f}},
        {"yellow", {0.75f, 0.55f, 0.08f}}, {"beige", {0.68f, 0.58f, 0.42f}}, {"orange", {0.70f, 0.25f, 0.04f}}};
    for (const auto& [n, rgb] : kNames) if (c == n) return rgb;
    if (c.size() == 7 && c[0] == '#' && c.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) {
        const unsigned long v = std::stoul(c.substr(1), nullptr, 16);
        auto lin = [](unsigned long b) { return float(std::pow(double(b & 255) / 255.0, 2.2)); };
        return {lin(v >> 16), lin(v >> 8), lin(v)};
    }
    return fallback;
}
Rgb tankPaint(const Thing& t) {
    static const Rgb kSet[] = {kWhite, {0.80f, 0.80f, 0.74f}, kWhite, {0.66f, 0.68f, 0.68f}, {0.76f, 0.70f, 0.56f}, {0.62f, 0.72f, 0.66f}};
    return tint(named(t.colour, kSet[int(t.groupPart(1) * 5.999)]), 0.94 + 0.08 * t.part(1));
}

// The steps that wind up a tank, with their landing; returns the angle where they arrive.
double spiral(Pen& pen, double r, double h, double start, const Rgb& col, double rise = 0.72) {
    Pen p = pen.fine();
    const double out = r + 0.55, turn = h / rise / out;  // the slope of the flight: rise over run
    const int n = std::max(3, int(h / 0.24));
    for (int i = 0; i < n; ++i) {
        const double a = start + turn * (i + 0.5) / n, z = h * (i + 0.5) / n;
        p.bar("steel", polar(r + 0.12, a, z), polar(r + 0.95, a, z), 0.28, 0.035, col, {0, 0, 1});
        if (i % 6 == 0) p.rod("steel", polar(r, a, z - 0.6), polar(r + 0.9, a, z - 0.05), 0.03, col, 3);
    }
    auto edge = arc(r + 0.95, start, start + turn, 0, h);
    p.railing(edge, col, 1.4);
    for (size_t i = 0; i + 1 < edge.size(); ++i) pen.bar("steel", edge[i], edge[i + 1], 0.04, 0.22, col);  // (this is what is seen of it from afar)
    // the landing at the top
    const double a = start + turn + 0.7 / out;
    p.bar("steel", polar(r - 0.1, a, h), polar(r + 1.0, a, h), 1.4, 0.06, col, {0, 0, 1});
    p.railing({polar(r + 1.0, a - 0.7 / out, h + 0.03), polar(r + 1.0, a + 0.7 / out, h + 0.03), polar(r + 0.05, a + 0.7 / out, h + 0.03)}, col);
    return a;
}

// A pipe that leaves the shell at the foot, with its valve and a hand wheel.
void outlet(Pen& pen, double r, double a, double bore, const Rgb& col, double reach) {
    Pen p = pen.fine();
    const double z = 0.45 + bore;
    p.column(kPaint, polar(r - 0.05, a, z), polar(r + 0.12, a, z), bore * 1.7, bore * 1.7, tint(col, 0.8), 14);
    p.tube(kPaint, {polar(r, a, z), polar(r + reach, a, z)}, bore, col, 10);
    const V3 v = polar(r + reach * 0.45, a, z);
    p.wheel(kPaint, polar(r + reach * 0.45 - 0.25, a, z), polar(r + reach * 0.45 + 0.25, a, z), bore * 1.5, {0.05f, 0.14f, 0.32f}, 12);
    p.rod("steel", v, {v[0], v[1], z + bore + 0.75}, 0.035, kGalvanised, 5);
    p.column(kPaint, {v[0], v[1], z + bore + 0.75}, {v[0], v[1], z + bore + 0.80}, 0.24, 0.24, {0.50f, 0.05f, 0.03f}, 12);
    p.box("concrete", (v[0] + polar(r + reach * 0.9, a, 0)[0]) / 2, (v[1] + polar(r + reach * 0.9, a, 0)[1]) / 2, -0.3, 0.4, 0.4, z - bore + 0.3, kConcrete, false);
}
void manway(Pen& pen, double r, double a, double z, const Rgb& col) {
    Pen p = pen.fine();
    p.column(kPaint, polar(r - 0.05, a, z), polar(r + 0.22, a, z), 0.40, 0.40, col, 16);
    p.column(kPaint, polar(r + 0.18, a, z), polar(r + 0.25, a, z), 0.50, 0.50, tint(col, 0.85), 16);
}
// Vents, gauges and hatches on a roof of rise f at the middle.
void roofFittings(Pen& pen, const Thing& t, double h, double rise, const Rgb& col) {
    Pen p = pen.fine();
    const double r = t.radius;
    auto roof = [&](double q) { return h + rise * (1 - q * q); };
    p.column(kPaint, {0, 0, roof(0) - 0.1}, {0, 0, roof(0) + 0.5}, 0.22, 0.22, col, 10);
    p.column(kPaint, {0, 0, roof(0) + 0.5}, {0, 0, roof(0) + 0.62}, 0.42, 0.42, col, 12);
    const int n = 3 + int(t.part(5) * 3);
    for (int i = 0; i < n; ++i) {
        const double a = t.part(6) * 6.28 + i * 0.9, q = 0.45 + 0.4 * t.part(20 + i), s = 0.12 + 0.2 * t.part(30 + i);
        const V3 b = polar(r * q, a, roof(q) - 0.15);
        p.column(kPaint, b, {b[0], b[1], roof(q) + 0.35}, s, s, col, 10);
        p.column(kPaint, {b[0], b[1], roof(q) + 0.35}, {b[0], b[1], roof(q) + 0.42}, s * 1.5, s * 1.5, tint(col, 0.8), 10);
    }
}

void steelTank(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, dome = t.design == "steel_dome" ? 0.16 * r : 0.0, cone = t.design == "steel_cone" ? 0.09 * r : 0.0;
    const bool open = t.design == "floating_roof";
    const double h = open ? t.height : std::max(1.5, t.height - dome - cone);
    const int n = sidesOf(r);
    const Rgb paint = tankPaint(t);
    const double blotch = t.part(3) * 6.28;
    // the shell is darker at its foot and on its weather side
    auto weather = [&](double a, double z) {
        const double k = std::min(1.0, z / 2.5), g = 0.97 + 0.03 * std::sin(a + blotch);
        return Rgb{float(paint[0] * g * (0.86 + 0.14 * k)), float(paint[1] * g * (0.81 + 0.19 * k)), float(paint[2] * g * (0.74 + 0.26 * k))};
    };
    std::vector<Pt> shell;
    for (double z : {0.0, std::min(2.5, h * 0.3), h}) shell.push_back({r, z});
    far.lathe("concrete", 0, 0, {{r + 0.45, -1.2}, {r + 0.45, 0.02}, {r, 0.12}}, kConcrete, n);
    far.lathe(kTank, 0, 0, shell, paint, n, false, weather);
    if (open) {
        // the roof lies on the liquid, somewhere between empty and full
        const double z = h * (0.30 + 0.55 * t.part(4)), in = r - 0.05;
        far.lathe(kTank, 0, 0, {{in, h}, {in, z}}, tint(paint, 0.75), n);                             // the inside of the shell
        far.lathe(kTank, 0, 0, {{in, h}, {r, h}}, paint, n);
        far.lathe("rubber", 0, 0, {{in, z + 0.05}, {in - 0.3, z + 0.35}}, kDark, n);
        far.lathe(kTank, 0, 0, {{in - 0.3, z + 0.35}, {in - 2.6, z + 0.38}, {in - 2.6, z}, {0, z - 0.12}}, tint(paint, 0.86), n);
        far.lathe(kPaint, 0, 0, {{r, h - 1.35}, {r + 0.95, h - 1.3}, {r + 0.95, h - 1.16}, {r, h - 1.15}}, tint(paint, 0.9), n);  // wind girder, a walkway too
        const double a = t.part(5) * 6.28;
        const V3 foot = add(polar(r - 0.4, a, h + 0.1), {0, 0, 0}), end = polar(-r * 0.35, a, z + 0.5);
        const V3 side{-std::sin(a), std::cos(a), 0};
        for (double e : {-0.45, 0.45}) far.bar("steel", add(foot, mul(side, e)), add(end, mul(side, e)), 0.08, 0.35, kGalvanised);  // the ladder that rolls on the roof
        near.stairs(foot, end, side, 0.8, kGalvanised);
        near.railing(arc(r + 0.92, a + 0.12, a + 6.2, h - 1.15, h - 1.15), kGalvanised, 2.2);
        const int legs = int(r * 1.2);
        for (int i = 0; i < legs; ++i) {
            const V3 q = polar(i % 2 ? r * 0.45 : r * 0.72, 2 * kPi * i / legs, z);
            near.column("steel", {q[0], q[1], z}, {q[0], q[1], z + 1.0}, 0.06, 0.06, kGalvanised, 6);
        }
        near.column(kPaint, {0, 0, z - 0.1}, {0, 0, z + 0.25}, 0.8, 0.8, kDark, 14);
        for (int i = 0, k = std::max(4, int(r * 0.35)); i < k; ++i) {  // foam pourers over the rim
            const double b = 2 * kPi * (i + 0.5) / k;
            near.bar(kPaint, polar(r + 0.1, b, h - 0.2), polar(r + 0.1, b, h + 0.75), 0.9, 0.05, {0.50f, 0.05f, 0.03f}, polar(1, b, 0));
            near.rod(kPaint, polar(r + 0.12, b, 0.8), polar(r + 0.12, b, h - 0.1), 0.05, {0.50f, 0.05f, 0.03f}, 5);
        }
        spiral(near, r, h - 1.15, a - (h - 1.15) / 0.72 / (r + 0.55) - 0.7 / (r + 0.55), kGalvanised);
    } else {
        const double rise = dome + cone;
        std::vector<Pt> roof{{r + 0.06, h - 0.12}, {r + 0.06, h}};
        if (dome > 0) for (int i = 1; i <= 6; ++i) roof.push_back({r * (1 - i / 6.0), h + rise * (1 - std::pow(1 - i / 6.0, 2))});
        else roof.push_back({0, h + rise});
        far.lathe(kTank, 0, 0, {roof[0], roof[1]}, tint(paint, 0.92), n);
        far.lathe(kTank, 0, 0, {roof.begin() + 1, roof.end()}, tint(paint, 1.02), n, dome > 0);
        if (dome > 0 && r > 4)  // the ribs of the dome
            for (int i = 0, k = std::max(8, int(r * 1.6)); i < k; ++i) {
                std::vector<V3> rib;
                for (int j = 0; j <= 5; ++j) rib.push_back(polar(r * (1 - j / 6.0), 2 * kPi * i / k, h + rise * (1 - std::pow(1 - j / 6.0, 2)) + 0.03));
                near.tube(kPaint, rib, 0.05, tint(paint, 0.9), 4);
            }
        roofFittings(near, t, h, rise, tint(paint, 0.95));
        const double a0 = t.groupPart(7) * 6.28;
        double up;
        if (r >= 3.2) up = spiral(near, r, h, a0, kGalvanised);
        else {
            up = a0;
            near.ladder(polar(r + 0.2, a0, 0.2), polar(r + 0.2, a0, h + 1.0), {-std::sin(a0), std::cos(a0), 0}, polar(1, a0, 0), kGalvanised, true);
        }
        const double gap = 0.75 / r;
        near.railing(arc(r - 0.08, up + gap, up + 2 * kPi - gap, h + 0.02, h + 0.02), kGalvanised, 2.0);
        if (r > 6) {  // cooling water: a pipe up the shell and a ring under the roof
            const double b = a0 + 2.6;
            near.tube(kPaint, {polar(r + 1.6, b, 0.3), polar(r + 0.3, b, 0.3), polar(r + 0.3, b, h - 0.5)}, 0.06, {0.50f, 0.05f, 0.03f}, 6);
            auto ring = arc(r + 0.3, 0, 2 * kPi, h - 0.5, h - 0.5);
            near.tube(kPaint, ring, 0.05, {0.50f, 0.05f, 0.03f}, 5);
        }
    }
    const double a = t.groupPart(8) * 6.28;
    if (r > 3.2 && h > 5) {  // its number, read from two sides, and the sign for what burns
        const std::string number = "T" + std::to_string(10 + int(t.part(40) * 89));
        const double size = std::clamp(0.17 * h, 1.0, 2.4);
        for (double b : {a + 0.9, a + 0.9 + kPi}) near.textAround(number, r, b, h * 0.68, size, kInk);
        if (t.content != "water" && t.content != "sewage") near.fine().mark(kDiamond, polar(r + 0.03, a + 0.9, 1.9), {-std::sin(a + 0.9), std::cos(a + 0.9), 0}, {0, 0, 1}, 0.7, {0.55f, 0.05f, 0.03f});
    }
    const int pipes = r > 9 ? 3 : r > 4 ? 2 : 1;
    for (int i = 0; i < pipes; ++i) outlet(near, r, a + i * 1.1 / r, r > 9 && i == 0 ? 0.24 : 0.12, i == 1 ? Rgb{0.62f, 0.45f, 0.05f} : kGalvanised, 1.1);
    manway(near, r, a + 2.4 / r + 0.4, 0.9, tint(paint, 0.93));
    manway(near, r, a + 3.4, 0.9, tint(paint, 0.93));
}

void sphere(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, c = t.height - r;  // the middle
    const Rgb paint = tankPaint(t);
    std::vector<Pt> ball;
    for (int i = 0; i <= 18; ++i) ball.push_back({std::max(0.0, r * std::sin(kPi * i / 18)), c - r * std::cos(kPi * i / 18)});
    far.lathe(kTank, 0, 0, ball, paint, 40, true, [&](double, double z) { return tint(paint, 0.84 + 0.16 * (z - c + r) / (2 * r)); });
    far.lathe(kPaint, 0, 0, {{r + 0.03, c - 0.25}, {r + 0.03, c + 0.25}}, {0.55f, 0.10f, 0.04f}, 40);
    const int n = std::max(6, int(std::lround(r * 1.1)));
    for (int i = 0; i < n; ++i) {
        const double a = 2 * kPi * i / n, b = 2 * kPi * (i + 1) / n, e = r - 0.05;
        far.column(kPaint, polar(e, a, -0.5), polar(e, a, c + 0.4), 0.30, 0.30, paint, 12);
        far.box("concrete", polar(e, a, 0)[0], polar(e, a, 0)[1], -0.8, 1.0, 1.0, 1.15, kConcrete, false);
        near.rod("steel", polar(e, a, 0.6), polar(e, b, c - 0.8), 0.05, paint, 5);
        near.rod("steel", polar(e, b, 0.6), polar(e, a, c - 0.8), 0.05, paint, 5);
    }
    // the stairs: around the lower half to the belt, then up over the ball to the platform on top
    const double turn = c / 0.75 / (r + 1.0), a0 = t.part(2) * 6.28;
    spiral(near, r + 0.45, c, a0, kGalvanised, 0.75);
    std::vector<V3> up;
    for (int i = 0; i <= 16; ++i) {
        const double e = kPi / 2 * i / 16 * 0.93;
        up.push_back(polar((r + 0.35) * std::cos(e), a0 + turn + 0.2 + 0.5 * i / 16, c + (r + 0.35) * std::sin(e)));
    }
    for (size_t i = 0; i + 1 < up.size(); ++i) {
        const double a = std::atan2(up[i][1], up[i][0]);
        near.stairs(up[i], up[i + 1], {-std::sin(a), std::cos(a), 0}, 0.8, kGalvanised, false);
    }
    near.railing(up, kGalvanised, 1.6);
    near.lathe("steel", 0, 0, {{0.01, t.height + 0.3}, {1.9, t.height + 0.3}, {1.9, t.height + 0.4}, {0, t.height + 0.4}}, kGalvanised, 16);
    near.railing(arc(1.85, 0, 2 * kPi, t.height + 0.4, t.height + 0.4), kGalvanised, 1.2);
    for (int i = 0; i < 4; ++i) near.column(kPaint, polar(0.9, i * 1.57, t.height - 0.2), polar(0.9, i * 1.57, t.height + 1.5 + 0.4 * (i % 2)), 0.12, 0.12, {0.62f, 0.45f, 0.05f}, 8);
    near.tube(kPaint, {{0, 0, c - r}, {0, 0, 0.9}, {r + 3.0, 0, 0.9}}, 0.16, {0.62f, 0.45f, 0.05f}, 8);
}

// A tank on its side, on two saddles; the pen's y is its long side.
void bullet(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, L = t.length, z = t.height - r, end = L / 2;
    const Rgb paint = tankPaint(t);
    obj::Part& p = far.m.part(kTank);
    const int sides = 28;
    std::vector<Pt> prof;  // (y, radius) from the pole of one dished end to that of the other
    for (int i = 0; i < 5; ++i) { const double e = kPi / 2 * i / 4; prof.push_back({-end + 0.5 * r - 0.5 * r * std::cos(e), r * std::sin(e)}); }
    for (int i = 4; i >= 0; --i) { const double e = kPi / 2 * i / 4; prof.push_back({end - 0.5 * r + 0.5 * r * std::cos(e), r * std::sin(e)}); }
    const uint32_t base = uint32_t(p.pos.size());
    for (size_t i = 0; i < prof.size(); ++i) {
        const Pt a = prof[i ? i - 1 : 0], b = prof[std::min(i + 1, prof.size() - 1)];
        const double dy = b[0] - a[0], dr = b[1] - a[1];
        for (int k = 0; k <= sides; ++k) {
            const double s = 2 * kPi * k / sides;
            far.m.vert(p, far.at(prof[i][1] * std::cos(s), prof[i][0], z + prof[i][1] * std::sin(s)), unit(far.dir({std::cos(s) * dy, -dr, std::sin(s) * dy})),
                       tint(paint, 0.9 + 0.1 * std::sin(s)), {prof[i][0], s * r});
        }
    }
    for (uint32_t i = 0; i + 1 < prof.size(); ++i)
        for (uint32_t k = 0; k < uint32_t(sides); ++k) {
            const uint32_t a0 = base + i * (sides + 1) + k, a1 = a0 + 1, b0 = a0 + sides + 1, b1 = b0 + 1;
            p.idx.insert(p.idx.end(), {a0, b1, a1, a0, b0, b1});
        }
    for (double y : {-0.28 * L, 0.28 * L}) far.box("concrete", 0, y, -0.8, 1.7 * r, 0.5, z - 0.75 * r + 0.8 + 0.25 * r, kConcrete, false);
    near.bar("steel", {0, -0.32 * L, z + r + 0.35}, {0, 0.32 * L, z + r + 0.35}, 1.0, 0.05, kGalvanised);
    for (double x : {-0.5, 0.5}) near.railing({{x, -0.32 * L, z + r + 0.38}, {x, 0.32 * L, z + r + 0.38}}, kGalvanised);
    near.ladder({0.0, -0.32 * L - 0.1, 0.1}, {0.0, -0.32 * L - 0.1, z + r + 1.3}, {1, 0, 0}, {0, -1, 0}, kGalvanised, false);
    for (int i = 0; i < 3; ++i) near.column(kPaint, {0, (i - 1) * 0.18 * L, z + r - 0.05}, {0, (i - 1) * 0.18 * L, z + r + 0.75}, 0.11, 0.11, {0.62f, 0.45f, 0.05f}, 8);
    near.tube(kPaint, {{0, 0.1 * L, z - r}, {0, 0.1 * L, 0.35}, {r + 1.6, 0.1 * L, 0.35}}, 0.08, {0.62f, 0.45f, 0.05f}, 6);
}

void lngTank(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, rise = 0.27 * r, h = t.height - rise;
    std::vector<Pt> roof{{r + 0.5, h - 0.8}, {r + 0.5, h + 0.2}};
    for (int i = 1; i <= 8; ++i) roof.push_back({r * (1 - i / 8.0), h + 0.2 + rise * (1 - std::pow(1 - i / 8.0, 2))});
    far.lathe(kShell, 0, 0, {{r + 1.0, -1.0}, {r + 1.0, 0.8}, {r, 0.8}, {r, h - 0.8}, {r + 0.5, h - 0.8}}, kConcrete, 72);
    far.lathe(kShell, 0, 0, {roof[0], roof[1]}, kConcrete, 72);
    far.lathe(kShell, 0, 0, {roof.begin() + 1, roof.end()}, tint(kConcrete, 1.05), 72, true);
    for (int i = 0; i < 4; ++i) {  // the ribs that hold the cables
        const double a = kPi / 4 + i * kPi / 2;
        far.bar("concrete", polar(r + 0.4, a, 0), polar(r + 0.4, a, h), 3.0, 1.0, tint(kConcrete, 0.97), polar(1, a, 0));
    }
    // platform and pipes on the roof, and the tower they come up
    const double top = t.height + 2.0;
    far.box(kPaint, r * 0.45, 0, top, 16, 12, 0.4, kGalvanised);
    for (double x : {-7.0, 0.0, 7.0}) for (double y : {-5.0, 5.0}) far.rod("steel", {r * 0.45 + x, y, h}, {r * 0.45 + x, y, top}, 0.18, kGalvanised, 6);
    far.lattice({r + 5, 0, 0}, {r + 5, 0, top + 3}, 4.5, 4.5, 1.0, 0.25, kGalvanised);
    far.lattice({r + 5, 0, top - 0.6}, {r * 0.45 + 8, 0, top - 0.6}, 3.0, 1.6, 1.0, 0.18, kGalvanised);
    for (int i = 0; i < 3; ++i) {
        const double y = -1.0 + i;
        far.tube("aluminium", {{r + 9, y, 1.5}, {r + 3.4, y, 1.5}, {r + 3.4, y, top + 0.8}, {r * 0.45, y, top + 0.8}}, 0.4, {0.75f, 0.76f, 0.77f}, 10);
    }
    near.railing({{r * 0.45 - 8, -6, top + 0.4}, {r * 0.45 + 8, -6, top + 0.4}, {r * 0.45 + 8, 6, top + 0.4}, {r * 0.45 - 8, 6, top + 0.4}, {r * 0.45 - 8, -6, top + 0.4}}, kYellow);
    for (int i = 0; i < 5; ++i) near.column(kPaint, {r * 0.45 - 5 + 2.4 * i, 2.5, top + 0.4}, {r * 0.45 - 5 + 2.4 * i, 2.5, top + 2.6}, 0.35, 0.25, kWhite, 10);
    near.railing(arc(r + 0.3, 0, 2 * kPi, h + 0.2, h + 0.2), kGalvanised, 2.5);
    const int flights = std::max(2, int(top / 3.6));
    for (int i = 0; i < flights; ++i) {
        const double z0 = top * i / flights, z1 = top * (i + 1) / flights, s = i % 2 ? 1 : -1;
        near.stairs({r + 5 + (i % 2 ? 0.7 : -0.7), -1.6 * s, z0}, {r + 5 + (i % 2 ? 0.7 : -0.7), 1.6 * s, z1}, {1, 0, 0}, 0.9, kGalvanised);
    }
}

// Town gas of old: bells that slide up between iron columns.
void gasHolder(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, h = t.height, full = h * (0.45 + 0.4 * t.part(3));
    const Rgb paint = named(t.colour, {0.30f, 0.38f, 0.36f});
    far.lathe("brick", 0, 0, {{r + 1.2, -1.0}, {r + 1.2, 1.6}, {r, 1.6}}, {0.42f, 0.22f, 0.15f}, 48);
    far.lathe(kTank, 0, 0, {{r - 0.3, 1.0}, {r - 0.3, full * 0.55}, {r - 0.9, full * 0.55}, {r - 0.9, full}, {r * 0.5, full + 0.06 * r}, {0, full + 0.08 * r}}, paint, 48);
    const int n = std::max(10, int(r * 0.9));
    for (int i = 0; i < n; ++i) {
        const double a = 2 * kPi * i / n, b = 2 * kPi * (i + 1) / n;
        far.bar("steel", polar(r + 0.7, a, 1.0), polar(r + 0.7, a, h), 0.4, 0.4, tint(paint, 0.7), polar(1, a, 0));
        for (double z : {h, h * 0.66, h * 0.33}) {
            far.bar("steel", polar(r + 0.7, a, z - 0.2), polar(r + 0.7, b, z - 0.2), 0.2, 0.4, tint(paint, 0.7));
            near.rod("steel", polar(r + 0.7, a, z - h * 0.33 + 0.2), polar(r + 0.7, b, z - 0.4), 0.05, tint(paint, 0.7), 4);
            near.rod("steel", polar(r + 0.7, b, z - h * 0.33 + 0.2), polar(r + 0.7, a, z - 0.4), 0.05, tint(paint, 0.7), 4);
        }
    }
}

void membrane(Pen far, Pen near, const Thing& t) {  // a digester or gas store: a low wall under a round skin
    const double r = t.radius, wall = std::min(t.height * 0.5, 6.0), rise = t.height - wall;
    static const Rgb kSkins[] = {{0.80f, 0.82f, 0.80f}, {0.16f, 0.30f, 0.17f}, {0.55f, 0.58f, 0.58f}};
    far.lathe(t.part(2) < 0.5 ? kShell : kCorrugated, 0, 0, {{r, -0.8}, {r, wall}}, t.part(2) < 0.5 ? kConcrete : Rgb{0.12f, 0.24f, 0.14f}, 48);
    std::vector<Pt> skin{{r + 0.1, wall - 0.3}};
    for (int i = 0; i <= 8; ++i) skin.push_back({(r + 0.1) * std::cos(kPi / 2 * i / 8), wall + rise * std::sin(kPi / 2 * i / 8)});
    far.lathe("plastic", 0, 0, skin, kSkins[int(t.part(4) * 2.999)], 48, true);
    near.stairs({r + 0.8, -2, 0}, {r + 0.8, 1.2, wall}, {1, 0, 0}, 0.8, kGalvanised);
    near.tube(kPaint, {{-r - 0.4, 0, 0}, {-r - 0.4, 0, wall + 0.4}, {-r + 0.4, 0, wall + 0.6}}, 0.12, {0.75f, 0.55f, 0.08f}, 8);
    outlet(near, r, 2.0, 0.12, kGalvanised, 1.2);
}

void waterTank(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, h = t.height;
    const int n = sidesOf(r);
    auto stain = [&](double a, double z) { return tint(kConcrete, 0.86 + 0.12 * std::min(1.0, z / h) + 0.03 * std::sin(5 * a + 6 * t.part(1))); };
    if (t.design == "open") {
        const double w = 0.35, water = h - 0.7;
        far.lathe(kShell, 0, 0, {{r, -1.0}, {r, h}, {r - w, h}, {r - w, water}}, kConcrete, n, false, stain);
        far.lathe("water", 0, 0, {{r - w, water}, {0, water}}, t.content == "slurry" || t.content == "manure" ? Rgb{0.07f, 0.05f, 0.03f} : Rgb{0.06f, 0.08f, 0.06f}, n);
        if (r > 4.5) {  // the bridge that turns around and scrapes the floor
            const double a = t.part(3) * 6.28;
            const V3 side{-std::sin(a), std::cos(a), 0};
            far.bar("steel", {0, 0, h + 0.35}, polar(r, a, h + 0.35), 1.1, 0.3, kGalvanised);
            far.column("concrete", {0, 0, 0}, {0, 0, h + 0.2}, 0.7, 0.7, kConcrete, 14);
            for (double e : {-0.5, 0.5}) near.railing({mul(side, e), add(polar(r, a, 0), mul(side, e))}, kGalvanised);
            for (V3 q : {polar(r - 0.2, a, h)}) near.box(kPaint, q[0], q[1], h, 0.9, 0.9, 0.35, {0.08f, 0.20f, 0.42f});
            near.lathe("steel", 0, 0, {{r - w - 0.6, water + 0.15}, {r - w - 0.6, water - 0.1}}, kGalvanised, n);
        }
        return;
    }
    if (t.design == "stainless") {
        const Rgb steel{0.70f, 0.71f, 0.72f};
        const double foot = std::min(0.8, 0.15 * h), cone = 0.25 * r;
        far.lathe("steel", 0, 0, {{0.05, foot * 0.6}, {r, foot}, {r, h - cone}, {0.3, h}, {0, h}}, steel, n);
        for (int i = 0, k = std::max(4, int(r * 2.4)); i < k; ++i) far.column("steel", polar(r - 0.1, 2 * kPi * i / k, -0.3), polar(r - 0.1, 2 * kPi * i / k, foot + 0.2), 0.08, 0.08, steel, 6);
        for (double z : {0.35, 0.62}) near.lathe("steel", 0, 0, {{r, h * z - 0.3}, {r + 0.05, h * z - 0.25}, {r + 0.05, h * z + 0.25}, {r, h * z + 0.3}}, tint(steel, 0.93), n);
        near.ladder({r + 0.18, 0, 0.1}, {r + 0.18, 0, h - cone + 0.9}, {0, 1, 0}, {1, 0, 0}, kGalvanised, h > 5);
        near.column("steel", {0, 0, h - 0.05}, {0, 0, h + 0.18}, 0.32, 0.32, steel, 14);
        manway(near, r, 0.9, foot + 0.7, steel);
        return;
    }
    far.lathe(kShell, 0, 0, {{r, -1.0}, {r, h}}, kConcrete, n, false, stain);
    far.lathe(kShell, 0, 0, {{r, h - 0.25}, {r + 0.18, h - 0.25}, {r + 0.18, h}, {0, h + 0.05 * r}}, tint(kConcrete, 1.03), n);
    near.ladder({r + 0.2, 0, 0.1}, {r + 0.2, 0, h + 0.9}, {0, 1, 0}, {1, 0, 0}, kGalvanised, h > 3.5);
    near.box("steel", r * 0.6, 0.0, h, 0.9, 0.9, 0.35, kGalvanised);
    near.column("steel", {0, 0, h}, {0, 0, h + 0.05 * r + 0.5}, 0.12, 0.12, kGalvanised, 8);
    outlet(near, r, 2.4, std::min(0.14, 0.06 + 0.01 * r), {0.08f, 0.20f, 0.42f}, 0.9);
}

void steelSilo(Pen far, Pen near, const Thing& t) {
    const bool hopper = t.design == "hopper_silo";
    const double r = t.radius, cone = std::min(0.36 * r, 0.3 * t.height), under = hopper ? std::min(1.25 * r + 0.8, 0.45 * t.height) : 0.35, top = t.height - (hopper ? cone : 0.0);
    const int n = sidesOf(r);
    const Rgb zinc = named(t.colour, tint(Rgb{0.70f, 0.72f, 0.73f}, 0.92 + 0.12 * t.groupPart(2)));
    auto weather = [&](double a, double z) { return tint(zinc, 0.93 + 0.05 * std::sin(a * 2 + 6 * t.part(1)) + 0.02 * std::sin(z * 1.3)); };
    std::vector<Pt> wall;
    for (int i = 0; i <= 3; ++i) wall.push_back({r, under + (top - under) * i / 3});
    far.lathe(kCorrugated, 0, 0, wall, zinc, n, false, weather);
    far.lathe("metal_sheet", 0, 0, {{r + 0.1, top - 0.1}, {r + 0.1, top}, {0.45, top + cone}, {0.45, top + cone + 0.35}, {0, top + cone + 0.4}}, tint(zinc, 1.05), n);
    if (hopper) {
        far.lathe("metal_sheet", 0, 0, {{0.22, 0.7}, {r, under}}, tint(zinc, 0.85), n);
        const int k = r < 1.3 ? 4 : 6;
        for (int i = 0; i < k; ++i) far.bar("steel", polar(r + 0.05, 2 * kPi * i / k, -0.3), polar(r + 0.05, 2 * kPi * i / k, under + 0.6 * r), 0.14, 0.14, zinc, polar(1, 2 * kPi * i / k, 0));
        for (int i = 0; i < k; ++i) near.rod("steel", polar(r + 0.05, 2 * kPi * i / k, 0.3), polar(r + 0.05, 2 * kPi * (i + 1) / k, under - 0.2), 0.03, zinc, 4);
        far.lathe("concrete", 0, 0, {{r + 0.5, -0.8}, {r + 0.5, 0.08}, {0, 0.08}}, kConcrete, n);
        near.tube("plastic", {{0, 0, 0.75}, {1.2 * r + 0.4, 0, 0.55}}, 0.08, {0.45f, 0.45f, 0.42f}, 6);
        near.box(kPaint, 0, 0, 0.45, 0.45, 0.45, 0.35, {0.45f, 0.05f, 0.03f});
    } else {
        far.lathe("concrete", 0, 0, {{r + 0.5, -1.2}, {r + 0.5, 0.35}, {r, 0.4}}, kConcrete, n);
        const int posts = std::max(12, int(2 * kPi * r / 1.25));
        for (int i = 0; i < posts; ++i) {  // the posts that carry the wall
            const double a = 2 * kPi * i / posts;
            near.bar("steel", polar(r + 0.05, a, 0.35), polar(r + 0.05, a, top), 0.09, 0.1, tint(zinc, 0.95), polar(1, a, 0));
        }
        const int ribs = std::max(12, int(r * 3));
        for (int i = 0; i < ribs; ++i) near.bar("metal_sheet", polar(r + 0.05, 2 * kPi * i / ribs, top + 0.04), polar(0.5, 2 * kPi * i / ribs, top + cone + 0.02), 0.07, 0.08, zinc);
        near.lathe("steel", 0, 0, {{r + 0.12, top - 0.08}, {r + 0.75, top - 0.05}, {r + 0.75, top}, {r + 0.12, top + 0.02}}, kGalvanised, n);
        near.railing(arc(r + 0.72, 0.25 / r + 0.1, 2 * kPi - 0.1, top, top), kGalvanised, 2.0);
        // fans that blow air through the grain, and the door
        for (int i = 0; i < 2; ++i) {
            const double a = 2.0 + 1.4 * i;
            const V3 q = polar(r + 1.25, a, 0);
            near.bar(kPaint, polar(r - 0.1, a, 0.75), polar(r + 0.9, a, 0.65), 1.0, 0.5, {0.08f, 0.20f, 0.42f});
            near.column(kPaint, {q[0] - 0.25 * std::sin(a), q[1] + 0.25 * std::cos(a), 0.75}, {q[0] + 0.25 * std::sin(a), q[1] - 0.25 * std::cos(a), 0.75}, 0.6, 0.6, {0.08f, 0.20f, 0.42f}, 16);
        }
        near.bar(kPaint, polar(r + 0.02, 5.0, 0.4), polar(r + 0.02, 5.0, 2.3), 0.95, 0.16, tint(zinc, 0.7), polar(1, 5.0, 0));
        // stairs or a ladder up the wall and over the roof
        const double a = 0.0;
        near.stairs(polar(r + 0.4, a, top), polar(0.7, a, top + cone + 0.1), {0, 1, 0}, 0.6, kGalvanised);
    }
    near.ladder({r + 0.25, 0, 0.2}, {r + 0.25, 0, top + 1.0}, {0, 1, 0}, {1, 0, 0}, kGalvanised, t.height > 5);
}

void concreteSilo(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, h = t.height;
    const int n = sidesOf(r);
    // slip-formed in one go: faint lying bands, dark tears below the roof
    const Rgb paint = named(t.colour, t.groupPart(1) < 0.45 ? Rgb{0.93f, 0.91f, 0.84f} : kConcrete);
    auto band = [&](double a, double z) {
        const double tear = std::max(0.0, std::sin(a * 9 + 20 * t.part(1))) * std::max(0.0, 1 - (h - z) / (0.35 * h));
        return tint(paint, 0.93 + 0.05 * std::sin(z * 1.9 + 9 * t.groupPart(3)) - 0.16 * tear);
    };
    std::vector<Pt> wall;
    const int k = std::max(4, int(h / 3));
    for (int i = 0; i <= k; ++i) wall.push_back({r, i == 0 ? -1.0 : h * i / k});
    far.lathe(kShell, 0, 0, wall, paint, n, true, band);
    far.lathe(kShell, 0, 0, {{r, h - 0.4}, {r + 0.12, h - 0.4}, {r + 0.12, h}, {0, h + 0.1}}, tint(paint, 0.95), n);
    if (t.part(5) < 0.3) near.column("steel", {r * 0.4, 0, h}, {r * 0.4, 0, h + 0.9}, 0.2, 0.2, kGalvanised, 8);
}

void coolingTower(Pen far, Pen near, const Thing& t) {
    const double r = t.radius, h = t.height;
    if (t.design == "fan") {  // small ones: a drum with a fan on top
        far.flue("concrete#steam", 0, 0, h * 0.9 + 0.02, r * 0.3, r * 0.5, h * 0.1);
        far.lathe("plastic", 0, 0, {{r, 0.8}, {r, h * 0.7}, {r * 0.62, h * 0.85}, {r * 0.62, h}, {r * 0.56, h}, {r * 0.56, h * 0.9}, {0, h * 0.9}}, {0.55f, 0.62f, 0.64f}, sidesOf(r));
        far.lathe(kShell, 0, 0, {{r + 0.5, -0.8}, {r + 0.5, 0.8}, {0, 0.8}}, kConcrete, sidesOf(r));
        for (int i = 0; i < 6; ++i) near.bar("aluminium", {0, 0, h * 0.95}, polar(r * 0.54, i * kPi / 3, h * 0.95), 0.4, 0.05, kGalvanised);
        near.ladder({r + 0.2, 0, 0.1}, {r + 0.2, 0, h * 0.75}, {0, 1, 0}, {1, 0, 0}, kGalvanised, true);
        return;
    }
    const double legs = 0.07 * h, waist = 0.74 * h, rw = 0.58 * r;
    std::vector<Pt> out, in;
    const double b2 = std::pow(waist - legs, 2) / (std::pow(0.97 * r / rw, 2) - 1);
    for (int i = 0; i <= 14; ++i) {
        const double z = legs + (h - legs) * i / 14;
        out.push_back({rw * std::sqrt(1 + std::pow(z - waist, 2) / b2), z});
    }
    for (auto it = out.rbegin(); it != out.rend(); ++it) in.push_back({(*it)[0] - 0.4, (*it)[1]});
    auto stain = [&](double a, double z) { return tint(kConcrete, 0.88 + 0.04 * std::sin(a * 7) * z / h); };
    far.lathe(kShell, 0, 0, out, kConcrete, 72, true, stain);
    far.lathe(kShell, 0, 0, in, tint(kConcrete, 0.7), 72, true);
    far.lathe(kShell, 0, 0, {out.back(), in.front()}, kConcrete, 72);
    far.lathe(kShell, 0, 0, {{r + 1.5, -1.0}, {r + 1.5, 0.8}, {r + 1.0, 0.8}, {r + 1.0, 0.2}}, kConcrete, 72);
    far.lathe("water", 0, 0, {{r + 1.0, 0.3}, {0, 0.3}}, {0.05f, 0.08f, 0.08f}, 72);
    far.flue("concrete#steam", 0, 0, 0.4, 0.5, out.back()[0] - 1.0, h - 0.4);
    const int n = 36;
    for (int i = 0; i < n; ++i)
        for (int e : {0, 1}) far.rod("concrete", polar(r + 0.4, 2 * kPi * (i + 0.5) / n, 0), polar(out[0][0] - 0.2, 2 * kPi * (i + e) / n, legs + 0.2), 0.32, kConcrete, 6);
    near.ladder({out[7][0] + 0.4, 0, legs}, {out.back()[0] + 0.4, 0, h}, {0, 1, 0}, {1, 0, 0}, kGalvanised, true);
}

// --- cranes ---------------------------------------------------------------------------------------------------------------------------
Rgb cranePaint(const Thing& t) {
    static const Rgb kSet[] = {{0.03f, 0.13f, 0.38f}, {0.70f, 0.72f, 0.72f}, {0.03f, 0.13f, 0.38f}, {0.50f, 0.05f, 0.03f}, {0.75f, 0.40f, 0.03f}, {0.05f, 0.28f, 0.34f}};
    return named(t.colour, kSet[int(t.groupPart(11) * 5.999)]);
}

// The five sides of a container that are seen, each from its place in the picture (BOX in tools/make_industry_textures.py).
void containerSides(Pen& p, double z, double L, const Rgb& col) {
    obj::Part& part = p.m.part(kBoxSheet);
    const double x = L / 2, y = 2.438 / 2, h = 2.59;
    const bool forty = L > 10;
    auto side = [&](const V3& a, const V3& b, const V3& c, const V3& d, double u, double v, double w, double k) {
        const V3 n = unit(p.dir(cross(sub(b, a), sub(d, a))));
        const double e = 1.5;  // stay clear of the neighbours in the picture
        const double u0 = (u + e) / 2048, u1 = (u + w - e) / 2048, v0 = (v + e) / 2048, v1 = (v + k - e) / 2048;
        const uint32_t i = p.m.vert(part, p.at(a), n, col, {u0, v1}), j = p.m.vert(part, p.at(b), n, col, {u1, v1}), q = p.m.vert(part, p.at(c), n, col, {u1, v0}),
                       l = p.m.vert(part, p.at(d), n, col, {u0, v0});
        part.idx.insert(part.idx.end(), {i, j, q, i, q, l});
    };
    const double t = z + h;
    side({-x, -y, z}, {x, -y, z}, {x, -y, t}, {-x, -y, t}, 0, forty ? 0 : 780, forty ? 2048 : 1024, 390);
    side({x, y, z}, {-x, y, z}, {-x, y, t}, {x, y, t}, forty ? 0 : 1024, forty ? 390 : 780, forty ? 2048 : 1024, 390);
    side({x, -y, z}, {x, y, z}, {x, y, t}, {x, -y, t}, forty ? 0 : 366, 1536, 366, 390);           // the doors
    side({-x, y, z}, {-x, -y, z}, {-x, -y, t}, {-x, y, t}, forty ? 732 : 1098, 1536, 366, 390);  // the front
    side({-x, -y, t}, {x, -y, t}, {x, y, t}, {-x, y, t}, 0, 1170, forty ? 2048 : 1024, 366);
}
void container(Pen& p, double z, const Rgb& col) {  // hanging under a spreader, its long side across the jib
    containerSides(p, z, 12.19, col);
    p.face(kPaint, {-6.095, 1.219, z}, {6.095, 1.219, z}, {6.095, -1.219, z}, {-6.095, -1.219, z}, tint(col, 0.5));
}
Rgb containerPaint(int i) {
    static const Rgb kSet[] = {{0.26f, 0.045f, 0.03f}, {0.03f, 0.10f, 0.30f}, {0.55f, 0.13f, 0.02f}, {0.72f, 0.72f, 0.69f}, {0.05f, 0.20f, 0.10f},
                               {0.20f, 0.21f, 0.22f}, {0.45f, 0.03f, 0.03f}, {0.10f, 0.33f, 0.48f}, {0.62f, 0.45f, 0.10f}};
    return kSet[((i % 9) + 9) % 9];
}

// Ropes, head block and spreader below a trolley at (0, y, z); down to height s, with a container or without.
void hoist(Pen& far, Pen& near, double y, double z, double s, bool load, const Rgb& paint, int colour) {
    Pen f = far, n = near;
    f.o = far.at(0, y, 0);
    n.o = near.at(0, y, 0);
    for (double a : {-3.0, 3.0}) for (double b : {-0.7, 0.7}) f.rod("steel", {a * 0.75, b, z}, {a, b, s + 1.2}, 0.03, kRope, 3);
    f.box(kPaint, 0, 0, s + 0.7, 6.6, 1.8, 0.6, kYellow);
    f.box(kPaint, 0, 0, s + 0.25, 12.1, 0.5, 0.35, kYellow);
    for (double a : {-5.9, 5.9}) f.box(kPaint, a, 0, s + 0.1, 0.35, 2.4, 0.4, kYellow);
    if (load) container(f, s - 2.5, containerPaint(colour));
    for (double a : {-2.2, 2.2}) n.wheel("steel", {a, -0.35, s + 1.5}, {a, 0.35, s + 1.5}, 0.42, tint(paint, 0.6), 12);
}

void bogies(Pen& far, Pen& near, double x, double y, double reach, const Rgb& paint) {  // the wheels at a corner of a crane on rails
    far.box(kPaint, x, y, 1.55, reach, 0.75, 0.85, tint(paint, 0.85));
    for (double s : {-0.25, 0.25}) {
        far.box(kPaint, x + s * reach, y, 0.75, reach * 0.42, 0.6, 0.8, tint(paint, 0.75));
        for (double e : {-0.13, 0.13}) near.wheel("steel", {x + (s + e * 0.85) * reach, y - 0.16, 0.42}, {x + (s + e * 0.85) * reach, y + 0.16, 0.42}, 0.4, {0.18f, 0.17f, 0.16f}, 16);
    }
}

// Ship-to-shore crane. The foot is the middle of the rail at the water; y points to the ship.
void shipToShore(Pen far, Pen near, const Thing& t) {
    const Rgb paint = cranePaint(t), light = t.groupPart(12) < 0.5 ? kWhite : paint, house = kWhite;
    const double G = t.length, B = t.height, X = t.width / 2, apex = B + 29, back = -G - 17, outreach = 62, hinge = 3.0;
    const double raise = t.pose * kPi / 180, gx = 3.4;  // half the distance between the two girders
    // legs on both rails, tied along the quay near the ground and at the top
    for (double y : {0.0, -G}) {
        for (double x : {-X, X}) {
            bogies(far, near, x, y, 8.0, paint);
            far.bar(kPaint, {x, y, 3.8}, {x, y, B + 1.0}, 1.5, 1.7, paint, {0, 1, 0});
        }
        far.bar(kPaint, {-X - 3.5, y, 3.1}, {X + 3.5, y, 3.1}, 1.3, 1.6, paint);
        far.bar(kPaint, {-X, y, B + 0.2}, {X, y, B + 0.2}, 1.4, 2.0, paint);
        near.box("steel", -X - 4.6, y, 0.6, 0.9, 0.5, 0.7, kYellow);
        near.box("steel", X + 4.6, y, 0.6, 0.9, 0.5, 0.7, kYellow);
    }
    const double tie = 15.5;  // above the lorries and the straddle carriers
    for (double x : {-X, X}) {
        far.bar(kPaint, {x, 0, tie}, {x, -G, tie}, 1.2, 1.7, paint);
        far.bar(kPaint, {x, 0, B - 0.2}, {x, -G, B - 0.2}, 1.0, 1.5, paint);
        far.bar(kPaint, {x, -G, tie + 1.0}, {x, 0, B - 1.2}, 0.85, 0.85, paint);
    }
    far.bar(kPaint, {-X, -G, tie}, {X, -G, tie}, 1.0, 1.4, paint);
    // the fixed girders, over the yard, and the boom, which folds up around the hinge
    const auto boom = [&](double d, double up) { return V3{0, hinge + d * std::cos(raise) - up * std::sin(raise), B + 2.6 + d * std::sin(raise) + up * std::cos(raise)}; };
    auto side = [](V3 q, double x) { q[0] += x; return q; };
    for (double x : {-gx, gx}) {
        far.bar(kPaint, {x, back, B + 2.6}, {x, hinge - 0.3, B + 2.6}, 1.1, 2.3, light);
        far.bar(kPaint, side(boom(0.2, 0), x), side(boom(outreach, 0), x), 1.1, 2.1, light, sub(boom(0, 1), boom(0, 0)));
    }
    for (double y = back + 0.6; y < hinge - 4; y += 11) far.bar(kPaint, {-gx, y, B + 3.2}, {gx, y, B + 3.2}, 0.7, 0.9, light);
    for (double d = 8; d <= outreach; d += 13.4) far.bar(kPaint, side(boom(d, 0.6), -gx), side(boom(d, 0.6), gx), 0.7, 0.8, light);
    far.bar(kPaint, side(boom(outreach, 0), -gx - 0.5), side(boom(outreach, 0), gx + 0.5), 1.0, 1.6, light);
    // the frame on top and the stays that carry the boom
    const V3 head{0, -1.5, apex};
    for (double x : {-1.0, 1.0}) {
        far.bar(kPaint, {x * X, 0, B + 1.0}, side(head, x * 2.0), 1.1, 1.1, paint, {0, 1, 0});
        far.bar(kPaint, side(head, x * 2.0), {x * gx, -G, B + 3.6}, 0.55, 0.55, paint);
        far.bar(kPaint, {x * (X * 0.62), 0, B + 11.5}, {x * gx * 0.95, -G * 0.62, B + 11.5}, 0.4, 0.4, paint);
        far.bar(kPaint, side(head, x * 2.0), {x * gx, back + 3, B + 3.6}, 0.3, 0.3, paint);
        if (t.pose < 5) {
            far.bar("steel", side(head, x * 2.0), side(boom(27, 1.3), x * gx), 0.28, 0.42, paint);
            far.bar("steel", side(head, x * 2.0), side(boom(54, 1.3), x * gx), 0.28, 0.42, paint);
        } else {  // folded: the stays hang in two halves
            for (double d : {27.0, 54.0}) {
                const V3 end = side(boom(d, 1.3), x * gx), mid{x * 2.6, end[1] + 3.0 + d * 0.06, (end[2] + apex) / 2 - d * 0.18};
                far.bar("steel", side(head, x * 2.0), mid, 0.28, 0.42, paint);
                far.bar("steel", mid, end, 0.28, 0.42, paint);
            }
        }
    }
    far.bar(kPaint, side(head, -2.6), side(head, 2.6), 1.2, 1.3, paint);
    far.bar(kPaint, {-X * 0.62, 0, B + 11.5}, {X * 0.62, 0, B + 11.5}, 0.8, 0.9, paint);
    // machinery house at the back, with its switch room
    const double hy = -G - 5.5;
    far.box(kContainer, 0, hy, B + 4.1, 8.4, 17, 6.2, house);
    far.box(kPaint, 0, hy, B + 10.3, 8.8, 17.4, 0.25, tint(house, 0.8));
    near.box("aluminium", 1.5, hy + 3, B + 10.5, 2.2, 2.2, 1.0, kGalvanised);
    near.box("aluminium", -2, hy - 4, B + 10.5, 1.6, 3.0, 0.8, kGalvanised);
    // trolley, cabin, spreader
    const bool up = t.pose >= 5;
    const double ty = up ? -G * (0.25 + 0.4 * t.part(4)) : t.part(4) < 0.35 ? -G * 0.5 : 12 + 38 * t.part(5);
    const double zt = B + 1.0;
    far.box(kPaint, 0, ty, zt, 7.6, 6.4, 0.8, tint(paint, 0.8));
    const double lowest = ty > 0 ? std::min(std::max(18.0, t.radius), B - 8.5) : tie + 6.0;  // over a ship, or above the ties of the legs
    hoist(far, near, ty, zt, lowest + (B - 8 - lowest) * t.part(6), t.part(7) < 0.45, paint, int(t.part(8) * 9));
    cabin(far, near, {gx - 0.4, ty + 4.6, zt - 2.9}, 2.3, 3.0, 2.7, house);
    for (double e : {-0.8, 0.8}) far.box(kPaint, gx - 0.4 + e, ty + 3.6, zt - 0.25, 0.2, 0.8, 0.4, tint(paint, 0.7));  // what it hangs from
    for (double e : {-1.0, 1.0}) {  // drums and their motors on the trolley
        near.wheel("steel", {e * 1.6 - 1.0, ty - 1.4, zt + 1.35}, {e * 1.6 + 1.0, ty - 1.4, zt + 1.35}, 0.5, kDark, 14);
        near.box(kPaint, e * 1.6, ty + 1.2, zt + 0.8, 1.3, 1.6, 0.9, {0.08f, 0.20f, 0.42f});
        for (double q : {-2.6, 2.6}) near.wheel("steel", {e * 3.45 - 0.12, ty + q, zt + 0.55}, {e * 3.45 + 0.12, ty + q, zt + 0.55}, 0.4, kRust, 14);
    }
    // lamps under the girders
    for (double x : {-gx - 1.0, gx + 1.0}) {
        for (double y : {-G - 8.0, -G * 0.5, 1.0}) far.flood({x, y, B + 1.2}, {0, 0, -1}, 0.7);
        if (!up) for (double d : {18.0, 40.0}) far.flood(add(boom(d, -1.3), {x, 0, 0}), {0, 0, -1}, 0.7);
    }
    // close up: the plates that stiffen girders and legs, bolted joints, sheaves, the lift, doors and vents of the house, lettering
    for (double x : {-gx, gx}) {
        for (double y = back + 1.5; y < hinge - 0.5; y += 2.8) near.box(kPaint, x, y, B + 1.5, 1.2, 0.05, 2.2, tint(light, 0.93));
        const V3 n = sub(boom(0, 1), boom(0, 0));
        for (double d = 2.0; d < outreach - 1; d += 2.8) near.bar(kPaint, side(boom(d, -1.0), x), side(boom(d, 1.0), x), 1.2, 0.05, tint(light, 0.93), sub(boom(1, 0), boom(0, 0)));
        near.bar("steel", {x * 0.92, back, B + 1.48}, {x * 0.92, hinge - 0.3, B + 1.48}, 0.12, 0.1, kRust);
        near.wheel(kPaint, {x - 0.75, hinge, B + 2.6}, {x + 0.75, hinge, B + 2.6}, 0.7, tint(paint, 0.7), 16);
        near.wheel("steel", side(boom(outreach - 1.6, 1.5), x - 0.2), side(boom(outreach - 1.6, 1.5), x + 0.2), 0.55, kDark, 14);
        near.wheel("steel", side(head, x * 0.5 - 0.2), side(head, x * 0.5 + 0.2), 0.9, kDark, 16);
        near.bar(kPaint, n[2] > 0.5 ? side(boom(27, 0.9), x) : side(boom(27, 1.0), x), side(boom(27, 1.6), x), 0.5, 0.9, paint, sub(boom(1, 0), boom(0, 0)));
    }
    for (double y : {0.0, -G})
        for (double x : {-X, X}) {
            for (double z : {5.0, tie - 1.2, tie + 1.1, B - 1.6}) near.box(kPaint, x, y, z, 1.72, 1.92, 0.1, tint(paint, 0.9));
            const double o = y < 0 ? -1 : 1;  // stripes on the bumpers and on the foot of the legs
            for (double e : {-1.0, 1.0}) near.mark(kStripes, {e * (X + 4.6), y + o * 0.27, 0.95}, {-o, 0, 0}, {0, 0, 1}, 0.22, kInk);
        }
    const Rgb ink = paint[0] + paint[1] + paint[2] > 1.2 ? kInk : kChalk;
    const std::string number = "STS " + std::to_string(1 + int(t.part(41) * 19));
    near.text(number, {0, -G - 0.53, tie}, {1, 0, 0}, {0, 0, 1}, 1.05, ink);
    near.text(number, {0, 0.68, 3.1}, {-1, 0, 0}, {0, 0, 1}, 1.05, ink);
    const Cell line = t.groupPart(42) < 0.34 ? kLineA : t.groupPart(42) < 0.67 ? kLineB : kLineC;
    for (double e : {-1.0, 1.0}) near.mark(line, {e * 4.24, -G - 5.5, B + 7.6}, {0, e, 0}, {0, 0, 1}, 2.6, {0.03f, 0.10f, 0.30f});
    near.box("metal_sheet", 2.9, -G + 3.03, B + 4.15, 1.0, 0.08, 2.1, {0.30f, 0.32f, 0.33f});
    for (double e : {-1.0, 1.0}) for (double q : {-5.0, 4.5}) {
        near.box("metal_sheet", e * 4.22, -G - 5.5 + q, B + 5.0, 0.12, 2.0, 1.4, {0.25f, 0.27f, 0.28f});
        for (int k = 0; k < 6; ++k) near.fine().box("metal_sheet", e * 4.3, -G - 5.5 + q, B + 5.1 + 0.21 * k, 0.1, 1.9, 0.05, kGalvanised);
    }
    near.bar(kPaint, {0, -G - 14.0, B + 9.6}, {0, -G - 16.6, B + 9.6}, 0.3, 0.5, kYellow);  // the beam that lifts spare parts
    near.box(kPaint, -X - 0.4, -G - 1.6, 4.4 + 20 * t.part(43), 1.3, 1.3, 2.4, kYellow);     // the lift and its rail
    near.bar("steel", {-X - 0.4, -G - 0.92, 4.0}, {-X - 0.4, -G - 0.92, B + 1.0}, 0.3, 0.12, kGalvanised, {0, 1, 0});
    // walkways with railings along the girders, stairs up the leg, cables
    for (double x : {-gx - 1.0, gx + 1.0}) {
        near.bar("steel", {x, back, B + 3.8}, {x, hinge - 1, B + 3.8}, 0.9, 0.06, kGalvanised);
        near.railing({{x * 1.1, back, B + 3.83}, {x * 1.1, hinge - 1, B + 3.83}}, kYellow, 2.2);
        const V3 n = sub(boom(0, 1), boom(0, 0));
        near.bar("steel", side(boom(1.5, 1.1), x), side(boom(outreach - 0.5, 1.1), x), 0.9, 0.06, kGalvanised, n);
        if (!up) near.railing({side(boom(1.5, 1.13), x * 1.1), side(boom(outreach - 0.5, 1.13), x * 1.1)}, kYellow, 2.4);
        near.rod("steel", {x * 0.95, back, B + 1.25}, {x * 0.95, hinge, B + 1.25}, 0.06, kDark, 4);
    }
    const double sx = X + 1.6, sy = -G - 1.9;  // the stair tower, outside the leg on the land side
    const int flights = int((B + 3) / 4.4);
    for (int i = 0; i < flights; ++i) {
        const double z0 = 3.9 + (B - 0.4) * i / flights, z1 = 3.9 + (B - 0.4) * (i + 1) / flights, e = i % 2 ? 1 : -1;
        near.stairs({sx + 0.55 * e, sy - 2.2 * e, z0}, {sx + 0.55 * e, sy + 2.2 * e, z1}, {1, 0, 0}, 0.85, kGalvanised);
        near.box("steel", sx, sy + 2.75 * e, z1 - 0.05, 2.2, 1.1, 0.06, kGalvanised);
        near.railing({{sx - 1.1, sy + 3.3 * e, z1}, {sx + 1.1, sy + 3.3 * e, z1}}, kGalvanised, 1.1);
        near.bar("steel", {X, -G, z1}, {sx - 1.0, sy + 2.2 * e, z1 - 0.1}, 0.15, 0.2, paint);
    }
    for (double x : {sx - 1.1, sx + 1.1}) for (double y : {sy - 3.3, sy + 3.3}) near.bar("steel", {x, y, 3.2}, {x, y, B + 4.6}, 0.12, 0.12, kGalvanised);
    near.box("steel", sx, sy, 3.3, 2.3, 6.8, 0.15, kGalvanised);
    near.ladder({X + 1.0, -G + 0.9, 0.3}, {X + 1.0, -G + 0.9, 3.4}, {0, 1, 0}, {1, 0, 0}, kYellow, false);
    far.box(kPaint, -X - 1.4, -G * 0.0 - 1.6, 4.0, 1.6, 2.4, 2.6, kWhite);                       // switch cabinet on the sill
    {  // the reel of the supply cable: two rims on spokes, the cable wound between them
        const V3 c{-X + 2.6, -G - 1.6, 5.2};
        for (double q : {0.0, 0.55}) {
            near.revolve(kPaint, add(c, {0, q, 0}), {0, 1, 0}, {{0, 1.96}, {0, 2.1}, {0.1, 2.1}, {0.1, 1.96}, {0, 1.96}}, kYellow, 32);
            for (int k = 0; k < 10; ++k) near.bar(kPaint, add(c, {0.25 * std::cos(k * kPi / 5), q + 0.05, 0.25 * std::sin(k * kPi / 5)}), add(c, {2.0 * std::cos(k * kPi / 5), q + 0.05, 2.0 * std::sin(k * kPi / 5)}), 0.09, 0.05, kYellow, {0, 1, 0});
        }
        near.revolve("rubber", add(c, {0, 0.1, 0}), {0, 1, 0}, {{0, 0.9}, {0, 1.65}, {0.45, 1.65}, {0.45, 0.9}}, kDark, 28);
        near.wheel(kPaint, add(c, {0, -0.12, 0}), add(c, {0, 0.95, 0}), 0.32, kYellow, 14);
        near.bar(kPaint, add(c, {0, 0.75, 0}), {-X + 2.6, -G - 0.9, 3.6}, 0.35, 0.35, paint);
    }
    near.tube("rubber", {{-X + 4.6, -G - 1.2, 5.2}, {-X + 5.2, -G - 1.2, 0.3}}, 0.05, kDark, 5);
    // the cables of the trolley hang in loops
    const double end = up ? hinge : hinge + outreach - 4;
    std::vector<V3> loops;
    for (double y = -G; y < end; y += 0.6) loops.push_back({gx + 0.75, y, B + 0.9 - (y < ty ? 1.6 : 0.5) * std::abs(std::sin((y + G) * 0.7))});
    near.tube("rubber", loops, 0.045, kDark, 3);
}

// A gantry on wheels or rails: over container stacks, in a shipyard, for lifting yachts. x: the way it drives, y: its span.
void gantry(Pen far, Pen near, const Thing& t, bool tyres, bool open) {
    const Rgb paint = t.design == "travel_lift" ? named(t.colour, {0.04f, 0.18f, 0.50f}) : cranePaint(t);
    const double S = t.length / 2, X = t.width / 2, H = t.height, leg = t.design == "travel_lift" ? 0.6 : 0.85;
    for (double y : {-S, S}) {
        const double base = tyres ? 1.9 : 1.6;
        far.bar(kPaint, {-X - 1.6, y, base}, {X + 1.6, y, base}, leg, leg * 1.2, paint);
        for (double x : {-X, X}) {
            far.bar(kPaint, {x, y, base}, {x, y, H}, leg, leg, paint, {0, 1, 0});
            if (tyres) {
                far.box(kPaint, x, y, 1.1, 0.7, 0.5, 0.9, tint(paint, 0.7));
                for (double e : {-0.85, 0.85}) far.wheel("rubber", {x + e, y - 0.32, 0.78}, {x + e, y + 0.32, 0.78}, 0.78, kTyre, 18);
                for (double e : {-0.85, 0.85}) for (double q : {-0.34, 0.34}) near.column("steel", {x + e, y + q * 0.5, 0.78}, {x + e, y + q, 0.78}, 0.38, 0.38, kGalvanised, 12);
            } else {
                bogies(far, near, x, y, 3.6, paint);
            }
        }
        far.bar(kPaint, {-X, y, H - 0.4}, {X, y, H - 0.4}, leg, leg, paint);
        if (!tyres || t.design == "travel_lift") far.bar(kPaint, {-X, y, base + 1}, {X, y, H * 0.6}, 0.3, 0.3, paint);
    }
    const double deep = std::max(1.1, S * 0.075);
    for (double x : {-X * 0.72, X * 0.72}) {
        if (open && x > 0) continue;  // a boat lift is open at the front, for the mast
        far.bar(kPaint, {x, -S - 0.6, H + deep / 2}, {x, S + 0.6, H + deep / 2}, 0.8, deep, paint);
        near.bar("steel", {x * 1.22, -S, H + deep}, {x * 1.22, S, H + deep}, 0.7, 0.05, kGalvanised);
        near.railing({{x * 1.32, -S, H + deep}, {x * 1.32, S, H + deep}}, kYellow, 2.0);
    }
    if (t.design == "travel_lift") {
        for (double x : {-X * 0.6, X * 0.6}) {  // the slings a boat lies in
            std::vector<V3> sling;
            for (int i = 0; i <= 12; ++i) { const double a = kPi * i / 12; sling.push_back({x, -S * 0.8 * std::cos(a), H * 0.55 - H * 0.35 * std::sin(a)}); }
            for (double e : {-1.0, 1.0}) far.rod("steel", {x, e * S * 0.8, H * 0.55}, {x, e * (S - 0.3), H - 0.2}, 0.03, kRope, 3);
            far.tube("rubber", sling, 0.08, {0.10f, 0.12f, 0.30f}, 4);
        }
        far.box(kPaint, 0, S, 2.2, 2.0, 0.9, 1.6, paint);
        return;
    }
    // trolley with the driver's cabin, over the stack or over the lorries
    const double ty = (S - 5.5) * (2 * t.part(4) - 1), zt = H + deep;
    far.box(kPaint, 0, ty, zt, X * 1.7, 4.6, 0.5, tint(paint, 0.8));
    far.box(kPaint, 0, ty - 0.6, zt + 0.5, X * 1.1, 2.4, 1.5, kWhite);
    cabin(far, near, {-X * 0.35, ty + 3.2, H - 2.7}, 1.9, 2.2, 2.5, kWhite);
    far.box(kPaint, -X * 0.35, ty + 2.4, H - 0.2, 1.2, 0.3, deep + 0.4, tint(paint, 0.7));  // what it hangs from
    for (double e : {-1.0, 1.0}) {
        near.wheel("steel", {e * X * 0.3 - 0.6, ty - 0.6 + 1.6, zt + 1.0}, {e * X * 0.3 + 0.6, ty - 0.6 + 1.6, zt + 1.0}, 0.42, kDark, 14);
        for (double q : {-1.9, 1.9}) near.wheel("steel", {e * X * 0.72 - 0.1, ty + q, zt + 0.05}, {e * X * 0.72 + 0.1, ty + q, zt + 0.05}, 0.3, kRust, 12);
        for (double y = -S + 1.6; y < S; y += 2.4) near.box(kPaint, e * X * 0.72, y, H + 0.03, 0.88, 0.05, deep - 0.06, tint(paint, 0.93));
    }
    {
        const Rgb ink = paint[0] + paint[1] + paint[2] > 1.2 ? kInk : kChalk;
        const std::string number = (tyres ? "RTG " : "G ") + std::to_string(1 + int(t.part(41) * 39));
        const double size = std::min(0.8, 0.75 * deep);
        for (double e : {-1.0, 1.0}) near.text(number, {e * (X * 0.72 + 0.46), -S * 0.45 * e, H + deep / 2}, {0, e, 0}, {0, 0, 1}, size, ink);
        for (double y : {-S, S}) for (double e : {-1.0, 1.0}) {
            near.mark(kStripes, {e * (X + 0.9), y + (y < 0 ? -1 : 1) * (leg / 2 + 0.02), tyres ? 1.9 : 1.6}, {y < 0 ? 1.0 : -1.0, 0, 0}, {0, 0, 1}, 0.36, kInk);
            for (double z : {H * 0.55, H - 0.95}) near.box(kPaint, e * X, y, z, leg * 1.18, leg * 1.18, 0.08, tint(paint, 0.9));
        }
    }
    if (t.design == "yard_gantry") {
        hoist(far, near, ty, zt, 17.2, false, paint, 0);
        far.box(kPaint, 0, S + 0.9, 2.6, 4.2, 1.3, 2.0, kWhite);  // the engine
        near.box("steel", 0.0, -S - 0.9, 2.6, 3.0, 1.0, 1.9, tint(kWhite, 0.9));
        for (double x : {-X - 0.4, X + 0.4}) for (double y : {-S * 0.6, S * 0.6}) far.flood({x, y, H - 0.1}, {0, 0, -1}, 0.55);
    } else {
        for (double x : {-0.4, 0.4}) far.rod("steel", {x, ty, zt}, {x, ty, H * 0.45}, 0.035, kRope, 3);
        far.box(kPaint, 0, ty, H * 0.45 - 1.2, 1.2, 0.7, 1.2, kYellow);
        near.tube("steel", {{0, ty, H * 0.45 - 1.2}, {0, ty, H * 0.45 - 1.7}, {0.35, ty, H * 0.45 - 2.1}, {0, ty, H * 0.45 - 2.4}, {-0.3, ty, H * 0.45 - 2.1}}, 0.1, kDark, 6);
    }
    near.ladder({X + 0.6, -S, 2.2}, {X + 0.6, -S, H + deep}, {0, 1, 0}, {1, 0, 0}, kYellow, true);
}

// Ropes from the head of a jib down to a hook or a grab.
void hook(Pen& far, Pen& near, const V3& tip, double low, bool grab, const Rgb& col) {
    for (double x : {-0.25, 0.25}) far.rod("steel", {tip[0] + x, tip[1], tip[2]}, {tip[0] + x, tip[1], low + 1.2}, 0.03, kRope, 3);
    far.box(kPaint, tip[0], tip[1], low + 0.5, 0.8, 0.5, 0.9, kYellow);
    if (grab) {
        Pen g = far;
        g.o = far.at(tip[0], tip[1], 0);
        for (double s : {-1.0, 1.0}) {
            g.bar(kPaint, {0, 0, low + 0.4}, {0, s * 1.3, low - 0.9}, 2.2, 0.15, tint(col, 0.6), {0, s, 1});
            g.bar(kPaint, {0, s * 1.3, low - 0.9}, {0, s * 0.1, low - 1.9}, 2.2, 0.15, tint(col, 0.6), {0, s, -1});
        }
    } else {
        near.tube("steel", {{tip[0], tip[1], low + 0.5}, {tip[0], tip[1], low}, {tip[0] + 0.3, tip[1], low - 0.35}, {tip[0], tip[1], low - 0.6}, {tip[0] - 0.28, tip[1], low - 0.35}}, 0.08, kDark, 6);
    }
}

double luffing(const Thing& t) { return 0.90 + 0.2 * t.part(3); }  // how steep the jib stands, radians

// The part of a jib crane that turns: house, frame and jib. The foot of the jib is at height z.
void slewing(Pen& far, Pen& near, const Thing& t, double z, double reach, double mast, const Rgb& paint, bool grab) {
    const double luff = luffing(t), len = reach / std::cos(luff) * 0.8;
    far.box(kContainer, 0, -3.4, z + 0.5, 4.6, 8.0, 3.4, paint);
    far.box(kPaint, 0, -8.3, z + 0.3, 4.8, 1.9, 2.8, tint(kDark, 3));                                          // counterweight
    far.box(kPaint, 0, 0.4, z, 3.6, 3.6, 0.5, tint(paint, 0.7));
    const V3 pivot{0, 1.8, z + (mast > 0 ? mast * 0.55 : 1.2)}, tip = add(pivot, {0, len * std::cos(luff), len * std::sin(luff)}), top{0, -1.2, z + (mast > 0 ? mast : 11.0)};
    if (mast > 0) far.lattice({0, 0, z + 0.5}, {0, 0, z + mast}, 2.0, 2.0, 0.8, 0.26, paint);
    else for (double x : {-1.6, 1.6}) {
        far.bar(kPaint, {x, 1.2, z + 0.5}, {x * 0.4, -1.2, top[2]}, 0.35, 0.35, paint);
        far.bar(kPaint, {x, -5.5, z + 3.6}, {x * 0.4, -1.2, top[2]}, 0.3, 0.3, paint);
    }
    far.lattice(pivot, tip, 1.9, 1.5, 0.45, 0.18, paint, {0, 0, 1}, 1.25);
    for (double x : {-0.5, 0.5}) far.rod("steel", add(top, {x, 0, 0}), add(tip, {x * 0.6, 0, 0.3}), 0.04, kRope, 4);
    if (mast > 0) far.column("steel", {0.9, 0.8, z + 2.0}, add(pivot, {0.0, len * 0.28 * std::cos(luff), len * 0.28 * std::sin(luff) - 0.8}), 0.25, 0.17, kGalvanised, 10);
    near.wheel("steel", add(tip, {-0.25, 0, 0}), add(tip, {0.25, 0, 0}), 0.55, kDark, 14);
    hook(far, near, tip, z * 0.4 + 5.0 + 6 * t.part(5), grab, paint);
    const double c = mast > 0 ? z + mast * 0.6 : z + 1.2;
    cabin(far, near, {2.0, 2.0, c}, 1.7, 2.1, 2.4, kWhite);
    far.box(kPaint, 1.25, 1.2, c - 0.12, 2.4, 0.9, 0.12, tint(paint, 0.7));
    for (int k = 1; k < 4; ++k) near.box("steel", 0, -8.3, z + 0.3 + 0.7 * k - 0.02, 4.84, 1.94, 0.04, kDark);  // the slabs of the counterweight
    for (double e : {-1.0, 1.0}) {
        near.mark(kStripes, {e * 1.5, -9.27, z + 1.6}, {1, 0, 0}, {0, 0, 1}, 0.45, {0.75f, 0.55f, 0.02f});
        near.box("metal_sheet", e * 2.33, -4.6, z + 1.5, 0.1, 2.2, 1.3, {0.22f, 0.24f, 0.25f});  // vents of the engine house
        for (int k = 0; k < 6; ++k) near.fine().box("metal_sheet", e * 2.4, -4.6, z + 1.6 + 0.19 * k, 0.1, 2.1, 0.05, kGalvanised);
        near.box("metal_sheet", e * 2.33, -1.0, z + 0.7, 0.08, 0.9, 2.0, tint(paint, 0.75));      // doors
        near.wheel("steel", add(top, {e * 0.5 - 0.12, 0, 0}), add(top, {e * 0.5 + 0.12, 0, 0}), 0.5, kDark, 14);
    }
    const Rgb ink = paint[0] + paint[1] + paint[2] > 1.2 ? kInk : kChalk;
    for (double e : {-1.0, 1.0}) near.text(std::to_string(1 + int(t.part(41) * 29)), {e * 2.36, -2.5, z + 2.4}, {0, e, 0}, {0, 0, 1}, 1.3, ink);
    near.railing({{-2.3, -7.4, z + 3.9}, {-2.3, 0.5, z + 3.9}, {2.3, 0.5, z + 3.9}, {2.3, -7.4, z + 3.9}, {-2.3, -7.4, z + 3.9}}, kYellow, 1.6);
    near.ladder({-2.4, -1.0, 1.5}, {-2.4, -1.0, z + 4.4}, {0, 1, 0}, {-1, 0, 0}, kYellow, false);
    near.box("steel", 1.2, -5.6, z + 3.9, 0.5, 0.5, 1.2, kDark);
}

// The crane on a portal that every older quay has: rails under it, a lattice jib on top.
void portalCrane(Pen far, Pen near, const Thing& t) {
    const Rgb paint = cranePaint(t);
    const double H = t.height, w = 5.2;
    // (the portal stands square to the jib here: the way the rails run is not known)
    for (double x : {-w, w}) {
        for (double y : {-w, w}) {
            far.bar(kPaint, {x, y, 1.9}, {x * 0.42, y * 0.42, H - 1.0}, 0.9, 0.9, paint, {1, 0, 0});
            bogies(far, near, x, y, 3.0, paint);
        }
        far.bar(kPaint, {x, -w, 2.5}, {x, w, 2.5}, 0.6, 0.8, paint);
    }
    for (double y : {-w, w}) far.bar(kPaint, {-w * 0.8, y * 0.8, H * 0.38}, {w * 0.8, y * 0.8, H * 0.38}, 0.5, 0.6, paint);
    far.lathe(kPaint, 0, 0, {{2.8, H - 1.6}, {2.8, H - 0.5}, {2.2, H - 0.5}, {2.2, H}, {0, H}}, tint(paint, 0.8), 28);
    slewing(far, near, t, H, t.length, 0, paint, t.part(6) < 0.5);
}

// Mobile harbour crane: a chassis on many tyres and four feet, a tower, the cabin half-way up. `width` holds the heading of its chassis.
void harbourMobile(Pen far, Pen near, const Thing& t) {
    const Rgb paint = t.groupPart(13) < 0.5 ? Rgb{0.70f, 0.72f, 0.70f} : Rgb{0.75f, 0.42f, 0.03f};
    Pen base(far.m, t.p, t.ground, t.estimated ? t.width : t.heading + 90), wheels(near.m, t.p, t.ground, t.estimated ? t.width : t.heading + 90);
    base.box(kPaint, 0, 0, 1.3, 3.6, 16.5, 1.3, tint(paint, 0.85));
    for (int i = 0; i < 9; ++i)
        for (double x : {-1.75, 1.75}) base.wheel("rubber", {x - 0.45, -7.2 + 1.8 * i, 0.72}, {x + 0.45, -7.2 + 1.8 * i, 0.72}, 0.72, kTyre, 16);
    for (double y : {-6.8, 6.8}) {
        base.bar(kPaint, {-5.6, y, 2.0}, {5.6, y, 2.0}, 0.9, 0.7, paint);
        for (double x : {-5.6, 5.6}) {
            base.column("steel", {x, y, 0.35}, {x, y, 1.7}, 0.22, 0.22, kGalvanised, 10);
            base.box(kPaint, x, y, 0.0, 2.2, 2.2, 0.35, kYellow);
        }
    }
    cabin(base, wheels, {0, 9.2, 0.75}, 2.7, 1.9, 2.3, kWhite);  // the cab it drives from
    base.box(kPaint, 0, 8.2, 0.9, 2.2, 0.5, 0.8, tint(paint, 0.6));
    for (double x : {-1.0, 1.0}) {
        wheels.box("glass", x, 10.16, 0.95, 0.35, 0.06, 0.22, {0.7f, 0.7f, 0.65f});
        for (double y : {-4.4, 4.4}) wheels.box(kPaint, x * 1.45, y, 2.6, 0.6, 3.6, 0.55, tint(paint, 0.55));  // boxes for tools and batteries
        for (int i = 0; i < 9; ++i) wheels.column("steel", {x * 2.0, -7.2 + 1.8 * i, 0.72}, {x * 2.24, -7.2 + 1.8 * i, 0.72}, 0.34, 0.30, kGalvanised, 12);
        for (double y : {-6.8, 6.8}) wheels.mark(kStripes, {x * 4.6, y + (y < 0 ? -0.47 : 0.47), 2.0}, {y < 0 ? 1.0 : -1.0, 0, 0}, {0, 0, 1}, 0.4, kInk);
    }
    wheels.stairs({-2.4, -4.0, 0.2}, {-2.4, -2.0, 2.6}, {1, 0, 0}, 0.7, kYellow);
    far.column(kPaint, {0, 0, 2.6}, {0, 0, 3.5}, 1.7, 1.7, tint(paint, 0.7), 24);
    slewing(far, near, t, 3.5, t.length, t.height, paint, t.part(6) < 0.7);
}

void towerCrane(Pen far, Pen near, const Thing& t) {  // the crane of a building site
    const Rgb paint = named(t.colour, t.part(2) < 0.7 ? kYellow : Rgb{0.50f, 0.05f, 0.03f});
    const double H = t.height, L = t.length;
    far.box("concrete", 0, 0, -0.5, 6, 6, 1.1, kConcrete, false);
    far.lattice({0, 0, 0.5}, {0, 0, H}, 1.7, 1.7, 1.0, 0.17, paint);
    far.lattice({0, 0.8, H + 1.4}, {0, L, H + 1.4}, 1.2, 1.3, 0.8, 0.12, paint);
    far.lattice({0, -0.8, H + 1.0}, {0, -L * 0.3, H + 1.0}, 1.3, 0.6, 1.0, 0.12, paint);
    far.lattice({0, 0, H}, {0, 0, H + 7.5}, 1.3, 1.3, 0.3, 0.13, paint);
    for (double y : {L * 0.38, L * 0.78}) far.rod("steel", {0, 0, H + 7.3}, {0, y, H + 2.0}, 0.035, kRope, 4);
    far.rod("steel", {0, 0, H + 7.3}, {0, -L * 0.29, H + 1.4}, 0.035, kRope, 4);
    far.box("concrete", 0, -L * 0.28, H - 1.6, 1.0, 2.6, 2.4, kConcrete);
    const double y = L * (0.25 + 0.6 * t.part(3));
    far.box(kPaint, 0, y, H + 0.4, 1.4, 1.6, 0.35, tint(paint, 0.7));
    hook(far, near, {0, y, H + 0.4}, H * (0.35 + 0.4 * t.part(4)), false, paint);
    cabin(far, near, {1.55, 0.6, H - 0.4}, 1.3, 1.7, 2.1, kWhite);
    near.lathe(kPaint, 0, 0, {{1.25, H - 0.5}, {1.25, H - 0.1}, {0.9, H - 0.1}}, tint(paint, 0.7), 20);  // the ring it turns on
    near.ladder({0.5, 0.0, 0.8}, {0.5, 0.0, H}, {0, 1, 0}, {-1, 0, 0}, kGalvanised, false);
}

void pillarCrane(Pen far, Pen near, const Thing& t) {
    const Rgb paint = named(t.colour, kYellow);
    const double H = t.height, L = t.length;
    far.lathe("concrete", 0, 0, {{0.9, -0.6}, {0.9, 0.3}, {0, 0.3}}, kConcrete, 16);
    far.column(kPaint, {0, 0, 0.3}, {0, 0, H}, 0.28, 0.22, paint, 14);
    far.bar(kPaint, {0, -0.5, H - 0.3}, {0, L, H - 0.3}, 0.22, 0.35, paint);
    far.bar(kPaint, {0, 0, H * 0.62}, {0, L * 0.45, H - 0.45}, 0.15, 0.15, paint);
    hook(far, near, {0, L * 0.8, H - 0.5}, H * 0.4, false, paint);
    near.box("steel", 0, -0.7, H - 0.6, 0.6, 0.7, 0.6, kGalvanised);
}

void highMast(Pen far, Pen near, const Thing& t) {
    const double H = t.height;
    far.column("steel", {0, 0, 0.4}, {0, 0, H}, 0.32, 0.13, kGalvanised, 12);
    far.box("concrete", 0, 0, -0.6, 1.6, 1.6, 1.0, kConcrete, false);
    far.lathe("steel", 0, 0, {{0.9, H - 0.75}, {1.35, H - 0.75}, {1.35, H - 0.6}, {0.9, H - 0.6}, {0.9, H - 0.75}}, kGalvanised, 16);
    const int n = 8;
    for (int i = 0; i < n; ++i) {
        const double a = 2 * kPi * i / n;
        far.flood(polar(1.55, a, H - 0.95), {std::cos(a) * 0.75, std::sin(a) * 0.75, -1}, 0.62, kFlood);
        if (i % 2 == 0) near.rod("steel", polar(0.12, a, H - 0.3), polar(1.1, a, H - 0.65), 0.03, kGalvanised, 4);
    }
    near.railing(arc(1.35, 0, 2 * kPi, H - 0.6, H - 0.6), kGalvanised, 1.1, 0.9);
    near.box(kPaint, 0.0, 0.36, 0.9, 0.35, 0.2, 0.9, kGalvanised);
}

// The tower of a bucket elevator: two ducts, the head on top, ladders and landings around.
void elevator(Pen far, Pen near, const Thing& t) {
    const double H = t.height;
    for (double e : {-0.55, 0.55}) far.box("metal_sheet", 0, e, 0, 0.55, 0.38, H - 1.0, {0.62f, 0.64f, 0.65f});
    far.box("metal_sheet", 0, 0, H - 1.0, 0.9, 1.9, 1.3, {0.08f, 0.20f, 0.42f});
    far.box("metal_sheet", 0, 0, -0.3, 1.0, 1.9, 1.3, {0.08f, 0.20f, 0.42f});
    far.box("concrete", 0, 0, -0.8, 3.0, 3.0, 0.9, kConcrete, false);
    far.lattice({0, 0, 0}, {0, 0, H - 1.2}, 2.3, 2.3, 1.0, 0.13, kGalvanised);
    for (double z = 6; z < H - 2; z += 6) {
        near.box("steel", 0, 0, z, 2.9, 2.9, 0.06, kGalvanised);
        near.railing({{-1.45, -1.45, z}, {1.45, -1.45, z}, {1.45, 1.45, z}, {-1.45, 1.45, z}, {-1.45, -1.45, z}}, kGalvanised, 1.4);
    }
    near.ladder({0.95, 0.0, 0.2}, {0.95, 0.0, H - 1.2}, {0, 1, 0}, {-0.01, 0, 0}, kGalvanised, false);
}

void containerBlock(Pen far, Pen near, const Thing& t) {
    const auto stack = stacking(t);
    const double bay = 12.65, row = 2.79, z0 = 0.27;
    const int bays = int(stack.size());
    const double yaw = std::atan2(far.y[1], far.y[0]);  // the containers' own x lies along the block
    auto put = [&](Pen& p, int model, double a, double b, double z, bool turned) {
        const double h = (yaw + (turned ? kPi : 0)) / 2;
        p.m.placed[model].push_back({p.at(b, a, z), {0, 0, std::sin(h), std::cos(h)}, {1, 1, 1}, p.m.feature});
    };
    for (int i = 0; i < bays; ++i) {
        const double a = (i + 0.5 - bays / 2.0) * bay;
        const bool halves = hashOf(t.group, i * 7 + int(t.p[0])) % 5 == 0;  // two of 20 ft
        for (int j = 0; j < 6; ++j) {
            const double b = (j - 2.5) * row;
            for (int k = 0; k < stack[size_t(i)][size_t(j)]; ++k) {
                // what lies inside the pile is not drawn: boxes on top, at both sides and at both ends
                auto taller = [&](int p, int q) { return p >= 0 && p < bays && q >= 0 && q < 6 && stack[size_t(p)][size_t(q)] > k; };
                if (taller(i - 1, j) && taller(i + 1, j) && taller(i, j - 1) && taller(i, j + 1) && k < stack[size_t(i)][size_t(j)] - 1) continue;
                for (int q = 0; q < (halves ? 2 : 1); ++q) {
                    const uint32_t h = hashOf(t.group, int(t.p[1]) * 31 + i * 977 + j * 61 + k * 7 + q);
                    // boxes of one owner lie together: a bay has its favourite colour
                    const int own = int(hashOf(t.group, int(t.p[0]) + i * 13 + k / 2) % 9);
                    const int colour = h % 10 < 5 ? own : int((h >> 8) % 9);
                    const double at = halves ? a + (q ? 3.08 : -3.08) : a;
                    const int model = colour + (halves ? 9 : 0);
                    put(far, model, at, b, z0 + k * 2.6, h & 16);
                    put(near, containerLettering(model), at, b, z0 + k * 2.6, h & 16);
                    Pen close = near.fine();
                    put(close, model + 18, at, b, z0 + k * 2.6, h & 16);
                }
            }
        }
    }
    // painted lines beside the stack: the track of the yard crane, and the slots
    const double L = bays * bay / 2, W = 3 * row;
    for (double b : {-W - 0.35, W + 0.35, W + 5.2}) far.box("road_paint", b, 0, 0.18, 0.15, 2 * L, 0.03, {0.75f, 0.62f, 0.10f}, false);
    for (int i = 0; i <= bays; ++i) near.box("road_paint", 0, -L + i * bay, 0.18, 2 * W, 0.12, 0.025, {0.72f, 0.72f, 0.70f}, false);
}

obj::Part containerBox(double L, const Rgb& col, bool frame) {
    Mesh m;
    Pen p(m, {0, 0}, 0, 0);  // x east, y north
    const double W = 2.438, H = 2.59, o = 0.012, f = 0.11;
    if (!frame) {
        containerSides(p, 0, L, col);
        return m.parts().at(kBoxSheet);
    }
    // only the faces that look outwards: the others lie against the box
    const auto outside = [&](double x, double y, double z, double lx, double ly, double h, double ex, double ey, bool top, const Rgb& c) {
        const double a = x - lx / 2, b = x + lx / 2, d = y - ly / 2, e = y + ly / 2, t = z + h;
        if (ex > 0) p.face(kPaint, {b, d, z}, {b, e, z}, {b, e, t}, {b, d, t}, c);
        if (ex < 0) p.face(kPaint, {a, e, z}, {a, d, z}, {a, d, t}, {a, e, t}, c);
        if (ey > 0) p.face(kPaint, {b, e, z}, {a, e, z}, {a, e, t}, {b, e, t}, c);
        if (ey < 0) p.face(kPaint, {a, d, z}, {b, d, z}, {b, d, t}, {a, d, t}, c);
        if (top) p.face(kPaint, {a, d, t}, {b, d, t}, {b, e, t}, {a, e, t}, c);
    };
    const Rgb c = tint(col, 0.72);
    for (double x : {-1.0, 1.0})
        for (double y : {-1.0, 1.0}) {
            outside(x * (L / 2 - f / 2 + o), y * (W / 2 - f / 2 + o), 0.11, f, f, H - 0.22, x, y, false, c);
            for (double z : {0.0, H - 0.118}) outside(x * (L / 2 - 0.08), y * (W / 2 - 0.075), z, 0.20, 0.19, 0.124, x, y, z > 1, tint(col, 0.55));
        }
    for (double z : {0.0, H - 0.115}) {
        for (double y : {-1.0, 1.0}) outside(0, y * (W / 2 - 0.04 + o), z, L - 0.36, 0.08, 0.12, 0, y, z > 1, c);
        for (double x : {-1.0, 1.0}) outside(x * (L / 2 - 0.04 + o), 0, z, 0.08, W - 0.34, 0.12, x, 0, z > 1, c);
    }
    // four bars on the doors, with handles (their gap is in the picture)
    for (double y : {-0.95, -0.35, 0.35, 0.95}) {
        p.rod(kPaint, {L / 2 + 0.05, y, 0.1}, {L / 2 + 0.05, y, H - 0.1}, 0.018, {0.55f, 0.56f, 0.57f}, 3);
        outside(L / 2 + 0.05, y + (y < 0 ? 0.17 : -0.17), 1.03, 0.03, 0.35, 0.05, 1, 0, true, {0.55f, 0.56f, 0.57f});
    }
    return m.parts().at(kPaint);
}

// Shipping line (0 to 2; 3: only its numbers) and ink of a paint.
struct Owner { int line; bool dark; };
constexpr Owner kOwners[9] = {{0, false}, {1, false}, {2, false}, {0, true}, {1, false}, {3, false}, {2, false}, {0, false}, {1, true}};
constexpr Owner kLettering[6] = {{0, false}, {1, false}, {2, false}, {3, false}, {0, true}, {1, true}};

obj::Part lettering(double L, const Owner& w, int nr) {
    Mesh m;
    Pen p(m, {0, 0}, 0, 0);
    const Rgb ink = w.dark ? kInk : kChalk;
    static const Cell kCodes[] = {kCodeA, kCodeB, kCodeC, kCodeD}, kLines[] = {kLineA, kLineB, kLineC};
    const Cell& code = kCodes[nr % 4];
    const double x = L / 2, y = 1.219 + 0.015;
    const V3 up{0, 0, 1};
    for (double e : {-1.0, 1.0}) {  // both long sides: the name, the number at the right end, the weights at the left
        const V3 right{-e, 0, 0};
        if (w.line < 3) p.mark(kLines[w.line], {L > 10 ? e * 1.4 : 0.0, e * y, 1.45}, right, up, L > 10 ? 1.25 : 0.75, ink);
        p.mark(code, {-e * (x - 0.95), e * y, 2.18}, right, up, 0.42, ink);
        p.mark(kPanel, {e * (x - 0.75), e * y, 0.95}, right, up, 0.5, ink);
    }
    p.mark(code, {x + 0.012, 0.62, 2.12}, {0, 1, 0}, up, 0.32, ink);  // the right door
    p.mark(kPanel, {x + 0.012, 0.64, 1.45}, {0, 1, 0}, up, 0.62, ink);
    if (w.line < 3) p.mark(kLines[w.line], {x + 0.012, -0.62, 1.75}, {0, 1, 0}, up, 0.21, ink);
    p.mark(code, {x - 1.0, 0, 2.59 + 0.012}, {0, 1, 0}, {-1, 0, 0}, 0.5, ink);  // the roof
    return m.parts().at(kMarks);
}

}  // namespace

double Thing::part(int salt) const {
    char at[64];
    std::snprintf(at, sizeof at, "%s|%.1f|%.1f", kind.c_str(), p[0], p[1]);
    return double(hashOf(at, salt) % 100003) / 100003.0;
}
double Thing::groupPart(int salt) const { return double(hashOf(group, salt) % 100003) / 100003.0; }

double Thing::top() const {
    if (design == "ship_to_shore") return height + 29.7 > height + 2.6 + 62 * std::sin(pose * kPi / 180) ? height + 29.7 : height + 4.5 + 62 * std::sin(pose * kPi / 180);
    const double tip = 0.8 * length * std::tan(luffing(*this));
    if (design == "harbour_mobile") return 3.5 + std::max(height, height * 0.55 + tip) + 0.8;
    if (design == "portal") return height + std::max(11.0, 1.2 + tip) + 0.8;
    if (design == "lng") return height + 5;
    if (design == "tower") return height + 7.5;
    if (design == "yard_gantry" || design == "gantry") return height + 4.5;
    return height;
}

std::vector<std::vector<int>> stacking(const Thing& t) {
    const int bays = std::max(1, int(std::lround(t.length / 12.65))), tiers = std::max(1, int(std::lround(t.height / 2.6)));
    std::vector<std::vector<int>> out(static_cast<size_t>(bays), std::vector<int>(6, 0));
    for (int i = 0; i < bays; ++i) {
        const double full = double(hashOf(t.group, int(t.p[0] * 3) + i / 3 * 101) % 1000) / 1000;  // some stretches are nearly empty
        for (int j = 0; j < 6; ++j) {
            const double r = double(hashOf(t.group, int(t.p[1] * 5) + i * 211 + j * 17) % 1000) / 1000;
            out[size_t(i)][size_t(j)] = full < 0.10 ? (r < 0.3 ? 1 : 0) : std::clamp(int(std::lround(tiers * (0.35 + 0.65 * full) + (r - 0.6) * 2.4)), 0, tiers);
        }
    }
    return out;
}

std::vector<obj::Model> containerModels() {
    std::vector<obj::Model> out;
    for (bool frame : {false, true})
        for (double L : {12.19, 6.06})
            for (int c = 0; c < 9; ++c)
                out.push_back({std::string("container_") + (L > 10 ? "40" : "20") + (frame ? "_frame_" : "_") + std::to_string(c), kContainer, containerBox(L, containerPaint(c), frame)});
    for (auto& o : out) o.material = o.name.find("_frame_") != std::string::npos ? kPaint : kBoxSheet;
    for (double L : {12.19, 6.06})
        for (int k = 0; k < 6; ++k)
            out.push_back({std::string("container_") + (L > 10 ? "40" : "20") + "_letters_" + std::to_string(k), kMarks, lettering(L, kLettering[k], k + (L > 10 ? 0 : 1))});
    return out;
}
int containerLettering(int box) {
    const Owner& w = kOwners[box % 9];
    int k = 0;
    while (kLettering[k].line != w.line || kLettering[k].dark != w.dark) ++k;
    return 36 + (box >= 9 ? 6 : 0) + k;
}

void setPictures(obj::LayerSpec& spec, const std::filesystem::path& textures) {
    if (textures.empty()) {  // letters are cut out of a picture: without it nothing is left of them
        json none = obj::gltfMaterial(kMarks);
        none["pbrMetallicRoughness"]["baseColorFactor"] = {1, 1, 1, 0};
        spec.materials[kMarks] = none;
        return;
    }
    const json made = readJsonFile(textures / "industry" / "industry.json").at("materials");
    for (const auto& [id, name] : {std::pair{kBoxSheet, "container_box"}, {kMarks, "marks"}}) {
        const json& t = made.at(name);
        spec.textures[id] = {"industry/" + t.at("file").get<std::string>(), t.contains("normal_file") ? "industry/" + t.at("normal_file").get<std::string>() : std::string(),
                             t.at("size_m").get<double>(), t.at("roughness").get<double>()};
    }
}

nlohmann::json lampMaterial(const std::string& name) {
    // Groups that end in "apron" light the ground in clients that follow the marks (as on an airport's apron). Only the masts and one floodlight
    // on each steel structure of a refinery: with
    // several lamps on every crane too, a quay has hundreds of lights over each other.
    lights::Light l;
    if (name == kFlood) l = {"light_port", {1.0f, 0.93f, 0.80f}, 6.0, "port/apron", {75, 75}, {}, {0, 0, 0}, "night", 4.0};
    else if (name == kPlantFlood) l = {"light_plant", {1.0f, 0.90f, 0.74f}, 6.0, "industry/apron", {75, 75}, {}, {0, 0, 0}, "night", 4.0};
    else if (name == kPlantLamp) l = {"light_plant", {1.0f, 0.86f, 0.62f}, 5.0, "industry/plant", {0, 0}, {}, {0, 0, 0}, "night", 0.35};
    else l = {"light_crane", {1.0f, 0.93f, 0.80f}, 6.0, "port/cranes", {75, 75}, {}, {0, 0, 0}, "night", 4.0};
    auto m = lights::material(l);
    m["name"] = name;
    m["extras"]["surface_material"] = "light";
    return m;
}
nlohmann::json flameMaterial() {
    // Its own surface, "flame": clients can put a moving flame in its place, and an infrared camera sees burning gas.
    return {{"name", kFlame}, {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 0.75}}, {"metallicFactor", 0.0}, {"roughnessFactor", 1.0}}},
            {"alphaMode", "BLEND"}, {"emissiveFactor", {1.0, 0.42, 0.08}}, {"extensions", {{"KHR_materials_emissive_strength", {{"emissiveStrength", 6.0}}}}},
            {"extras", {{"surface_material", "flame"}, {"cast_shadows", false}, {"light_group", "industry/flares"}}}};
}

void emit(Mesh& farMesh, Mesh& nearMesh, const Thing& t) {
    if (emitPlant(farMesh, nearMesh, t)) return;
    Pen far(farMesh, t.p, t.ground, t.heading), near(nearMesh, t.p, t.ground, t.heading);
    const std::string& d = t.design;
    // wheels stand on the head of the rail, or on the paving of a yard
    const double lift = d == "ship_to_shore" ? 0.29 : t.kind == "crane" && t.group.starts_with("yard") ? 0.17 : 0.0;
    far.o[2] += lift;
    near.o[2] += lift;
    if (d == "steel_cone" || d == "steel_dome" || d == "floating_roof") steelTank(far, near, t);
    else if (d == "sphere") sphere(far, near, t);
    else if (d == "bullet") bullet(far, near, t);
    else if (d == "lng") lngTank(far, near, t);
    else if (d == "gas_holder") gasHolder(far, near, t);
    else if (d == "membrane") membrane(far, near, t);
    else if (d == "concrete" || d == "open" || d == "stainless") waterTank(far, near, t);
    else if (d == "steel_silo" || d == "hopper_silo") steelSilo(far, near, t);
    else if (d == "concrete_silo") concreteSilo(far, near, t);
    else if (d == "hyperboloid" || d == "fan") coolingTower(far, near, t);
    else if (d == "ship_to_shore") shipToShore(far, near, t);
    else if (d == "yard_gantry") { Pen a(farMesh, t.p, t.ground + lift, t.heading - 90), b(nearMesh, t.p, t.ground + lift, t.heading - 90); gantry(a, b, t, true, false); }
    else if (d == "gantry") gantry(far, near, t, false, false);
    else if (d == "travel_lift") gantry(far, near, t, true, true);
    else if (d == "portal") portalCrane(far, near, t);
    else if (d == "harbour_mobile") harbourMobile(far, near, t);
    else if (d == "tower") towerCrane(far, near, t);
    else if (d == "pillar") pillarCrane(far, near, t);
    else if (d == "high_mast") highMast(far, near, t);
    else if (d == "bucket") elevator(far, near, t);
    else if (d == "stack") containerBlock(far, near, t);
    else throw std::runtime_error("industry: unknown design " + d + " (made by a newer fetcher?)");
}

void lamps(std::vector<lights::Lamp>& out, const Thing& t) {
    Mesh none;
    const Pen p(none, t.p, t.ground, t.heading);
    const double H = t.top();
    lights::warningLamps(out, t.kind, H, t.kind != "crane" && t.kind != "flare" && t.kind != "chimney", [&](double z) -> std::vector<V3> {
        if (t.kind == "flare" && z >= H - 5) return flareTip(t);
        if (t.design == "ship_to_shore") {
            if (z >= H - 0.1 && t.pose > 5) {
                const double a = t.pose * kPi / 180;
                return {p.at(-3.4, 3 + 62.6 * std::cos(a), t.height + 2.9 + 62.6 * std::sin(a)), p.at(3.4, 3 + 62.6 * std::cos(a), t.height + 2.9 + 62.6 * std::sin(a))};
            }
            if (z >= H - 0.1) return {p.at(0, -1.5, t.height + 30)};
            return {p.at(-t.width / 2 - 0.95, 0, std::min(z, t.height)), p.at(t.width / 2 + 0.95, -t.length, std::min(z, t.height))};
        }
        if (t.kind == "crane") return z >= H - 0.1 ? std::vector<V3>{t.design == "portal" || t.design == "harbour_mobile" ? p.at(0, 1.8 + 0.8 * t.length, H + 0.2) : p.at(0, 0, H + 0.2)} : std::vector<V3>{};
        std::vector<V3> ring;
        for (int i = 0; i < 4; ++i) ring.push_back(p.at(polar(t.radius * (t.design == "hyperboloid" && z > 0.4 * H ? 0.66 : 1.0) + 0.2, i * kPi / 2, std::min(z, H) + 0.2)));
        return ring;
    });
}

// --- lines ------------------------------------------------------------------------------------------------------------------------------
namespace {

struct Path {  // a line with its ground, cut into pieces of at most `step` metres
    std::vector<Pt> p;
    std::vector<double> z, s;
    Path(const Line& l, double step) {
        double run = 0;
        for (size_t i = 0; i + 1 < l.p.size(); ++i) {
            const double d = std::hypot(l.p[i + 1][0] - l.p[i][0], l.p[i + 1][1] - l.p[i][1]);
            if (d < 1e-6) continue;
            const int n = std::max(1, int(std::ceil(d / step)));
            for (int k = p.empty() ? 0 : 1; k <= n; ++k) {
                const double f = double(k) / n;
                p.push_back({l.p[i][0] + (l.p[i + 1][0] - l.p[i][0]) * f, l.p[i][1] + (l.p[i + 1][1] - l.p[i][1]) * f});
                z.push_back(l.ground[i] + (l.ground[i + 1] - l.ground[i]) * f);
                s.push_back(run + d * f);
            }
            run += d;
        }
    }
    Pt normal(size_t i) const {  // to the left, for lines beside this one (longer at a bend)
        auto dir = [&](size_t a, size_t b) { const double x = p[b][0] - p[a][0], y = p[b][1] - p[a][1], d = std::max(1e-9, std::hypot(x, y)); return Pt{x / d, y / d}; };
        const Pt a = i > 0 ? dir(i - 1, i) : dir(0, 1), b = i + 1 < p.size() ? dir(i, i + 1) : a;
        Pt t{a[0] + b[0], a[1] + b[1]};
        const double d = std::hypot(t[0], t[1]);
        if (d < 0.2) return {-b[1], b[0]};
        t = {t[0] / d, t[1] / d};
        const double k = 1 / std::max(0.5, t[0] * b[0] + t[1] * b[1]);
        return {-t[1] * k, t[0] * k};
    }
    V3 at(size_t i, double side, double up) const { const Pt n = normal(i); return {p[i][0] + n[0] * side, p[i][1] + n[1] * side, z[i] + up}; }
};

const Rgb kPipes[] = {{0.60f, 0.61f, 0.61f}, {0.62f, 0.45f, 0.05f}, {0.70f, 0.70f, 0.68f}, {0.10f, 0.28f, 0.14f}, {0.45f, 0.06f, 0.04f}, {0.60f, 0.61f, 0.61f}, {0.32f, 0.17f, 0.09f}};

void pipes(Mesh& far, Mesh& near, const Line& l, bool bridge) {
    const Path path(l, 6.0);
    if (path.p.size() < 2) return;
    const int n = std::max(1, int(std::lround(l.width / 0.55)));
    const size_t last = path.p.size() - 1;
    Pen f(far, {0, 0}, 0, 0), g(near, {0, 0}, 0, 0);
    for (int k = 0; k < n; ++k) {
        const uint32_t h = hashOf(l.group, k);
        const double r = 0.09 + 0.03 * (h % 5), side = (k - (n - 1) / 2.0) * 0.55;
        const Rgb col = kPipes[(h >> 6) % 7];
        std::vector<V3> line;
        if (bridge) line.push_back(path.at(0, side, 0.7));
        for (size_t i = 0; i <= last; ++i) line.push_back(path.at(i, side, l.height + (bridge ? r : 0)));
        if (bridge) line.push_back(path.at(last, side, 0.7));
        far.tube(kPaint, line, r, col, 8);
        for (size_t i = 2; i < last; i += 4) {  // flanges
            const V3 a = path.at(i, side, l.height + (bridge ? r : 0)), b = path.at(i + 1, side, l.height + (bridge ? r : 0)), d = mul(unit(sub(b, a)), 0.05);
            near.column("steel", sub(a, d), add(a, d), r * 1.6, r * 1.6, tint(col, 0.7), 10);
        }
    }
    const double w = l.width / 2 + 0.25;
    if (!bridge) {
        for (size_t i = 0; i <= last; ++i) {
            const V3 a = path.at(i, -w, 0.32), b = path.at(i, w, 0.32);
            f.bar("concrete", a, b, 0.35, 0.5, kConcrete);
            g.bar("steel", add(a, {0, 0, 0.26}), add(b, {0, 0, 0.26}), 0.12, 0.1, kGalvanised);
        }
        return;
    }
    // frames at the ends and every 12 m or so, a girder on each side
    for (size_t i = 0; i <= last; ++i) {
        if (i != 0 && i != last && i % 2) continue;
        // (only the ends when the bridge is short: what it crosses is under its middle)
        if (i != 0 && i != last && path.s[last] < 30) continue;
        for (double e : {-1.0, 1.0}) {
            f.bar("steel", path.at(i, e * w, -0.4), path.at(i, e * w, l.height + 0.9), 0.26, 0.26, kGalvanised);
            f.bar("concrete", path.at(i, e * w, -0.6), path.at(i, e * w, 0.35), 0.8, 0.8, kConcrete);
        }
        f.bar("steel", path.at(i, -w, l.height - 0.15), path.at(i, w, l.height - 0.15), 0.2, 0.3, kGalvanised);
        f.bar("steel", path.at(i, -w, l.height + 0.9), path.at(i, w, l.height + 0.9), 0.16, 0.2, kGalvanised);
    }
    for (double e : {-w, w})
        for (size_t i = 0; i < last; ++i) {
            f.bar("steel", path.at(i, e, l.height - 0.15), path.at(i + 1, e, l.height - 0.15), 0.18, 0.3, kGalvanised);
            f.bar("steel", path.at(i, e, l.height + 0.9), path.at(i + 1, e, l.height + 0.9), 0.14, 0.18, kGalvanised);
            g.bar("steel", path.at(i, e, i % 2 ? l.height + 0.9 : l.height), path.at(i + 1, e, i % 2 ? l.height : l.height + 0.9), 0.08, 0.08, kGalvanised);
        }
}

// A covered belt, on trestles or over the roofs of a row of silos.
void belt(Mesh& far, Mesh& near, const Line& l, bool overSilos) {
    const Path path(l, overSilos ? 4.0 : 12.0);
    if (path.p.size() < 2) return;
    const size_t last = path.p.size() - 1;
    Pen f(far, {0, 0}, 0, 0), g(near, {0, 0}, 0, 0);
    // a belt is straight between its ends, whatever the ground does
    double floor = -1e9;
    for (double z : path.z) floor = std::max(floor, z);
    auto at = [&](size_t i, double side, double up) { V3 q = path.at(i, side, 0); q[2] = floor + l.height + up; return q; };
    const double w = l.width / 2;
    for (size_t i = 0; i < last; ++i) {
        if (overSilos) {
            f.bar("metal_sheet", at(i, -w * 0.3, 0.45), at(i + 1, -w * 0.3, 0.45), 0.75, 0.75, {0.60f, 0.62f, 0.63f});
            f.bar("steel", at(i, 0, -0.05), at(i + 1, 0, -0.05), l.width, 0.08, kGalvanised);
            g.railing({at(i, w, 0), at(i + 1, w, 0)}, kGalvanised);
            g.railing({at(i, -w, 0), at(i + 1, -w, 0)}, kGalvanised);
        } else {
            f.bar(kContainer, at(i, 0, 1.4), at(i + 1, 0, 1.4), l.width, 2.4, {0.62f, 0.64f, 0.62f});
            f.bar("steel", at(i, 0, 0.0), at(i + 1, 0, 0.0), l.width * 0.9, 0.5, kGalvanised);
        }
        for (double e : {-w, w}) f.bar("steel", at(i, e, overSilos ? -0.6 : -0.5), at(i + 1, e, overSilos ? -0.6 : -0.5), 0.09, 0.09, kGalvanised);
        for (double e : {-w, w}) g.rod("steel", at(i, e, i % 2 ? -0.05 : -0.6), at(i + 1, e, i % 2 ? -0.6 : -0.05), 0.03, kGalvanised, 4);
    }
    if (overSilos) {
        for (const auto& [p, h] : l.props)  // it stands on the roofs
            for (double e : {-1.0, 1.0}) {
                const Pt n = path.normal(0);
                f.rod("steel", {p[0] + n[0] * e * 0.7, p[1] + n[1] * e * 0.7, floor + h}, {p[0] + n[0] * e * w, p[1] + n[1] * e * w, floor + l.height - 0.6}, 0.07, kGalvanised, 5);
            }
        return;
    }
    for (size_t i = 0; i <= last; ++i)
        for (double e : {-1.0, 1.0}) {
            const V3 foot = path.at(i, e * (w + 0.6 + 0.05 * l.height), -0.4), head = at(i, e * w, -0.3);
            f.bar("steel", foot, head, 0.28, 0.28, kGalvanised);
            const V3 other = path.at(i, -e * (w + 0.3), l.height * 0.5);
            g.rod("steel", foot, {other[0], other[1], other[2]}, 0.05, kGalvanised, 4);
        }
}

// The house over a battery of concrete cells: a gallery with a band of windows, and the tower with the elevators at its middle.
void siloHouse(Mesh& far, Mesh& near, const Line& l) {
    const Pt a = l.p.front(), b = l.p.back();
    const double len = std::hypot(b[0] - a[0], b[1] - a[1]), z = std::max(l.ground.front(), l.ground.back()) + l.height;
    const double heading = len > 0.1 ? std::atan2(b[0] - a[0], b[1] - a[1]) * 180 / kPi : 0;
    Pen f(far, {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2}, z, heading), g(near, {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2}, z, heading);
    const Rgb wall{0.90f, 0.88f, 0.82f};
    const double L = std::max(len, 6.0), w = l.width, tl = std::min(9.0, 0.5 * L + 3), tw = std::max(w + 0.6, 5.5);
    f.box("concrete", 0, 0, -0.1, w, L, 4.2, wall);
    f.box("concrete", 0, 0, 4.1, w + 0.5, L + 0.5, 0.3, tint(wall, 0.85));
    f.box("concrete", 0, 0, -0.1, tw, tl, 15.5, wall);
    f.box("concrete", 0, 0, 15.4, tw + 0.5, tl + 0.5, 0.35, tint(wall, 0.85));
    for (double e : {-1.0, 1.0}) {
        for (double y = -L / 2 + 2; y <= L / 2 - 1.5; y += 3.4)
            if (std::abs(y) > tl / 2 + 1) f.box("glass", e * w / 2, y, 1.4, 0.12, 1.7, 1.4, kGlass);
        for (int k = 1; k < 5; ++k) for (double y : {-tl * 0.25, tl * 0.25}) f.box("glass", e * tw / 2, y, 0.9 + 3.0 * k, 0.12, 1.2, 1.3, kGlass);
    }
    g.railing({{-tw / 2, -tl / 2, 15.75}, {tw / 2, -tl / 2, 15.75}, {tw / 2, tl / 2, 15.75}, {-tw / 2, tl / 2, 15.75}, {-tw / 2, -tl / 2, 15.75}}, kGalvanised);
    g.box("metal_sheet", 0.8, 0.6, 15.7, 1.6, 2.2, 1.5, kGalvanised);
    g.column("steel", {-1.2, -1.0, 15.7}, {-1.2, -1.0, 18.6}, 0.05, 0.03, kGalvanised, 6);
}

void dyke(Mesh& far, Mesh& near, const Line& l) {
    const Path path(l, 6.0);
    std::vector<double> lo, hi;
    double top = -1e9;
    for (double z : path.z) top = std::max(top, z);
    for (double z : path.z) { lo.push_back(z - 0.6); hi.push_back(std::max(z + 0.5 * l.height, top - 0.6 + l.height)); }  // level all the way round on gentle ground
    if (path.p.size() < 3) return;
    far.wall("concrete", path.p, lo, hi, l.width / 2, tint(kConcrete, 0.92));
    // steps over the wall, on its longest side
    size_t best = 0;
    double longest = 0;
    for (size_t i = 0; i + 1 < l.p.size(); ++i)
        if (const double d = std::hypot(l.p[i + 1][0] - l.p[i][0], l.p[i + 1][1] - l.p[i][1]); d > longest) longest = d, best = i;
    if (longest < 6) return;
    const Pt m{(l.p[best][0] + l.p[best + 1][0]) / 2, (l.p[best][1] + l.p[best + 1][1]) / 2};
    const double z = (l.ground[best] + l.ground[best + 1]) / 2, heading = std::atan2(l.p[best + 1][0] - l.p[best][0], l.p[best + 1][1] - l.p[best][1]) * 180 / kPi;
    Pen g(near, m, z, heading);
    const double h = l.height + std::max(0.0, top - 0.6 - z) + 0.12;
    g.box("steel", 0, 0, h - 0.05, 1.0, 1.0, 0.06, kYellow);
    for (double e : {-1.0, 1.0}) g.stairs({e * (0.5 + 0.8 * h), 0, 0.05}, {e * 0.5, 0, h}, {0, 1, 0}, 0.9, kYellow);
}

void walkway(Mesh& far, Mesh& near, const Line& l) {
    Pen f(far, {0, 0}, 0, 0), g(near, {0, 0}, 0, 0);
    const double z = (l.ground.front() + l.ground.back()) / 2 + l.height + 0.05;
    const V3 a{l.p.front()[0], l.p.front()[1], z}, b{l.p.back()[0], l.p.back()[1], z}, d = unit(sub(b, a)), n{-d[1] * l.width / 2, d[0] * l.width / 2, 0};
    f.bar("steel", a, b, l.width, 0.12, kGalvanised);
    g.railing({add(a, n), add(b, n)}, kGalvanised, 1.2);
    g.railing({sub(a, n), sub(b, n)}, kGalvanised, 1.2);
}

void craneRail(Mesh& far, const Line& l) {
    const Path path(l, 20.0);
    Pen f(far, {0, 0}, 0, 0);
    for (size_t i = 0; i + 1 < path.p.size(); ++i) {
        f.bar("concrete", path.at(i, 0, 0.05), path.at(i + 1, 0, 0.05), l.width, 0.4, tint(kConcrete, 0.7));
        f.bar("steel", path.at(i, 0, 0.27), path.at(i + 1, 0, 0.27), 0.09, 0.08, kRust);
    }
}

}  // namespace

void emit(Mesh& far, Mesh& near, const Line& l) {
    if (l.kind == "dyke") dyke(far, near, l);
    else if (l.kind == "walkway") walkway(far, near, l);
    else if (l.kind == "gallery") belt(far, near, l, true);
    else if (l.kind == "conveyor") belt(far, near, l, false);
    else if (l.kind == "silo_house") siloHouse(far, near, l);
    else if (l.kind == "pipes") pipes(far, near, l, false);
    else if (l.kind == "pipe_bridge") pipes(far, near, l, true);
    else if (l.kind == "crane_rail") craneRail(far, l);
    else if (l.kind == "rack") emitRack(far, near, l);
    else throw std::runtime_error("industry: unknown line " + l.kind + " (made by a newer fetcher?)");
}

}  // namespace st::industry
