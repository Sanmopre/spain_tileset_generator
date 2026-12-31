// The shapes of building sites: houses going up, scaffolding, huts, containers, heaps, stacks of material and machines. The tower cranes are
// those of the industry layer. Fences, nets, hoardings and painted lines of sports grounds and sites are here too.
#include <mapbox/earcut.hpp>

#include "fences.hpp"
#include "grounds.hpp"

namespace st::grounds {

using namespace industry;

namespace {

constexpr double kStorey = 3.1, kSlab = 0.28;
const Rgb kRaw{0.62f, 0.60f, 0.56f}, kWood{0.50f, 0.36f, 0.20f}, kOrange{0.68f, 0.17f, 0.02f}, kRedPaint{0.50f, 0.05f, 0.03f}, kSheerGreen{0.10f, 0.32f, 0.16f}, kSheerWhite{0.75f, 0.77f, 0.78f},
    kBlock{0.52f, 0.24f, 0.13f}, kBoxes[6] = {{0.05f, 0.16f, 0.34f}, {0.45f, 0.08f, 0.05f}, {0.07f, 0.24f, 0.13f}, {0.55f, 0.55f, 0.53f}, {0.58f, 0.30f, 0.03f}, {0.20f, 0.21f, 0.22f}};

void hut(Pen far, Pen near, const Thing& t) {
    const double l = t.length, w = t.width, h = 2.6, z = 0.15 + t.pose * (h + 0.05), x = w / 2;
    const Rgb c = t.look() % 4 == 0 ? Rgb{0.06f, 0.18f, 0.36f} : t.look() % 4 == 1 ? Rgb{0.70f, 0.70f, 0.68f} : t.look() % 4 == 2 ? Rgb{0.50f, 0.50f, 0.47f} : Rgb{0.60f, 0.62f, 0.60f}, edge = tint(c, 0.6);
    far.box("metal_sheet#clad", 0, 0, z, w - 0.06, l - 0.06, h, c);
    for (double e : {-1.0, 1.0}) {
        for (double f : {-1.0, 1.0}) far.box(kPaint, e * (x - 0.07), f * (l / 2 - 0.07), z, 0.16, 0.16, h, edge);
        near.box(kPaint, e * (x - 0.06), 0, z, 0.14, l, 0.16, edge);
        near.box(kPaint, e * (x - 0.06), 0, z + h - 0.14, 0.14, l, 0.18, edge);
    }
    if (t.pose < 0.5) for (double f : {-1.0, 0.0, 1.0}) near.box("concrete", 0, f * (l / 2 - 0.3), 0, w, 0.3, 0.15, kConcrete);
    near.box("aluminium", x - 0.02, -l * 0.28, z + 0.95, 0.06, 1.3, 1.05, kGalvanised);
    far.box("glass", x + 0.0, -l * 0.28, z + 1.0, 0.06, 1.2, 0.95, kGlass);
    near.box(kPaint, x, l * 0.18, z + 0.1, 0.05, 0.9, 2.05, edge);
    near.box("glass", x + 0.01, l * 0.18, z + 1.2, 0.06, 0.4, 0.6, kGlass);
    for (int i = 0; i < 3; ++i) near.fine().box("steel", x + 0.02, -l * 0.28 - 0.4 + 0.4 * i, z + 0.95, 0.07, 0.02, 1.05, kGalvanised);
    near.box("aluminium", -x - 0.12, l * 0.2, z + 1.6, 0.28, 0.8, 0.55, {0.7f, 0.7f, 0.68f});   // air conditioning
    if (t.pose > 0.5) near.stairs({x + 0.5, l * 0.18 - 3.2, 0}, {x + 0.5, l * 0.18 - 0.4, z}, {1, 0, 0}, 0.8, kGalvanised);
}

void container(Pen far, Pen near, const Thing& t) {
    const double l = t.length, w = t.width, x = w / 2, y = l / 2, h = 2.59;
    const Rgb c = kBoxes[t.look() % 6], edge = tint(c, 0.75);
    far.box(kContainer, 0, 0, 0.08, w - 0.06, l - 0.06, h - 0.08, c);
    for (double e : {-1.0, 1.0}) {
        for (double f : {-1.0, 1.0}) far.box(kPaint, e * (x - 0.07), f * (y - 0.07), 0, 0.15, 0.15, h, edge);
        near.box(kPaint, e * (x - 0.05), 0, 0, 0.11, l, 0.16, edge);
        near.box(kPaint, e * (x - 0.05), 0, h - 0.1, 0.11, l, 0.11, edge);
    }
    for (int i = 0; i < 4; ++i) near.rod("steel", {-0.8 + i * 0.53, y - 0.01, 0.15}, {-0.8 + i * 0.53, y - 0.01, h - 0.15}, 0.02, kGalvanised, 5);
}

void toilet(Pen far, Pen near, const Thing& t) {
    const Rgb c = t.look() % 3 == 0 ? Rgb{0.03f, 0.18f, 0.45f} : t.look() % 3 == 1 ? Rgb{0.05f, 0.30f, 0.16f} : Rgb{0.05f, 0.28f, 0.36f};
    far.box("plastic", 0, 0, 0.05, 1.1, 1.1, 2.05, c);
    far.lathe("plastic", 0, 0, {{0.72, 2.1}, {0.60, 2.25}, {0.0, 2.32}}, {0.75f, 0.76f, 0.74f}, 4);
    near.box("plastic", 0.56, 0, 0.15, 0.04, 0.8, 1.85, tint(c, 1.3));
    near.box("plastic", 0.59, 0.3, 1.05, 0.03, 0.10, 0.14, kInk);
    near.box("plastic", 0, 0, 0, 1.2, 1.2, 0.08, kDark);
}

void skip(Pen far, Pen near, const Thing& t) {
    const Rgb c = t.look() % 2 ? kYellow : Rgb{0.06f, 0.20f, 0.36f};
    const double y = t.length / 2, x = t.width / 2, h = 1.35;
    auto side = [&](const V3& a, const V3& b, const V3& d, const V3& e) { far.face(kPaint, a, b, d, e, c); far.face(kPaint, e, d, b, a, tint(c, 0.6)); };
    const double k = 0.55;
    side({x * 0.95, -y * k, 0.1}, {x * 0.95, y * k, 0.1}, {x, y, h}, {x, -y, h});
    side({-x * 0.95, y * k, 0.1}, {-x * 0.95, -y * k, 0.1}, {-x, -y, h}, {-x, y, h});
    side({-x * 0.95, -y * k, 0.1}, {x * 0.95, -y * k, 0.1}, {x, -y, h}, {-x, -y, h});
    side({x * 0.95, y * k, 0.1}, {-x * 0.95, y * k, 0.1}, {-x, y, h}, {x, y, h});
    far.box(kEarth, 0, 0, 0.1, x * 1.85, y * 1.4, 0.75, {0.42f, 0.36f, 0.30f});
    for (double e : {-1.0, 1.0}) near.bar(kPaint, {e * x, -y, h}, {e * x, y, h}, 0.07, 0.07, c);
    for (double f : {-1.0, 1.0}) near.bar(kPaint, {-x, f * y, h}, {x, f * y, h}, 0.07, 0.07, c);
    for (int i = 0; i < 7; ++i) near.bar(i % 2 ? "wood" : "concrete", {(t.part(i) - 0.5) * x, (t.part(i + 9) - 0.5) * y, 0.75}, {(t.part(i + 20) - 0.5) * x * 1.2, (t.part(i + 30) - 0.5) * y * 1.2, 1.0 + 0.5 * t.part(i + 40)}, 0.12, 0.05, i % 2 ? kWood : kRaw);
}

void heap(Pen far, Pen, const Thing& t) {  // loose earth: a cone with an uneven foot
    const double a = t.length / 2, b = t.width / 2, h = t.height;
    const Rgb c = t.design == "sand" ? Rgb{0.60f, 0.47f, 0.29f} : Rgb{0.36f, 0.25f, 0.15f};
    const std::string mat = t.design == "sand" ? kSand : kEarth;
    const int n = 26, m = 9;
    auto noise = [&](int i, int j) { return t.part(1000 + ((i % n + n) % n) * 31 + j) - 0.5; };
    std::vector<std::vector<V3>> q(size_t(m) + 1, std::vector<V3>(size_t(n)));
    for (int j = 0; j <= m; ++j)
        for (int i = 0; i < n; ++i) {
            const double r = 1 - double(j) / m, w = 2 * kPi * i / n, u = 1 + 0.10 * std::sin(3 * w + 6 * t.part(1)) + 0.07 * std::sin(5 * w + 6 * t.part(2)) + (j < m ? 0.05 * noise(i, j) : 0);
            const double z = j == 0 ? -0.15 : h * (1 - r) * (1.18 - 0.18 * (1 - r)) + (j < m ? 0.10 * h * noise(i, j + 50) : 0);
            q[size_t(j)][size_t(i)] = {a * r * u * std::cos(w), b * r * u * std::sin(w), z};
        }
    obj::Part& p = far.m.part(mat);
    std::vector<uint32_t> id;
    for (int j = 0; j <= m; ++j)
        for (int i = 0; i < n; ++i) {
            const V3 &l = q[size_t(j)][size_t((i + n - 1) % n)], &r = q[size_t(j)][size_t((i + 1) % n)], &d = q[size_t(std::max(0, j - 1))][size_t(i)], &e = q[size_t(std::min(m, j + 1))][size_t(i)];
            V3 nrm = j == m ? V3{0, 0, 1} : obj::unit(obj::cross(sub(r, l), sub(e, d)));
            const V3 at = far.at(q[size_t(j)][size_t(i)]);
            id.push_back(far.m.vert(p, at, far.dir(nrm), tint(c, 0.85 + 0.3 * (0.5 + noise(i, j + 90))), {at[0] - std::floor(far.o[0]), -(at[1] - std::floor(far.o[1]))}));
        }
    for (int j = 0; j < m; ++j)
        for (int i = 0; i < n; ++i) {
            const uint32_t A = id[size_t(j * n + i)], B = id[size_t(j * n + (i + 1) % n)], C = id[size_t((j + 1) * n + (i + 1) % n)], D = id[size_t((j + 1) * n + i)];
            p.idx.insert(p.idx.end(), {A, B, C});
            if (j + 1 < m) p.idx.insert(p.idx.end(), {A, C, D});
        }
}

void stack(Pen far, Pen near, const Thing& t) {
    const double l = t.length, w = t.width, y = l / 2, x = w / 2;
    const std::string& d = t.design;
    auto pallet = [&](double cx, double cy, double a, double b) {
        for (int i = 0; i < 3; ++i) near.box("wood", cx + (i - 1) * a * 0.42, cy, 0, 0.1, b, 0.12, kWood);
        near.box("wood", cx, cy, 0.12, a, b, 0.02, kWood);
    };
    if (d == "bricks" || d == "blocks" || d == "bags") {
        const double s = 1.05;
        const int nx = std::max(1, int(w / 1.25)), ny = std::max(1, int(l / 1.2));
        for (int i = 0; i < nx; ++i)
            for (int j = 0; j < ny; ++j) {
                const double cx = (i - (nx - 1) / 2.0) * 1.22, cy = (j - (ny - 1) / 2.0) * 1.15, h = (0.6 + 0.6 * t.part(3 + i * 7 + j));
                pallet(cx, cy, s, s);
                const Rgb c = d == "bricks" ? kBlock : d == "blocks" ? kRaw : Rgb{0.62f, 0.60f, 0.55f};
                far.box(d == "bricks" ? "brick" : d == "blocks" ? "concrete" : "plastic", cx, cy, 0.14, s - 0.05, s - 0.05, h, tint(c, 0.85 + 0.3 * t.part(30 + i * 5 + j)));
                for (int k = 1; k < int(h / 0.2); ++k) near.fine().box("plastic", cx, cy, 0.14 + k * 0.2, s - 0.035, s - 0.035, 0.012, kDark, false);
            }
        return;
    }
    if (d == "pipes") {
        const double r = 0.2;
        const Rgb c = t.part(2) < 0.5 ? Rgb{0.55f, 0.24f, 0.08f} : Rgb{0.10f, 0.10f, 0.11f};
        const int n = std::max(2, int(w / (2 * r)));
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < n - j; ++i) {
                const double cx = (i - (n - j - 1) / 2.0) * 2 * r, z = r + j * r * 1.74 + 0.05;
                far.wheel("plastic", {cx, -y, z}, {cx, y, z}, r, tint(c, 0.9 + 0.2 * t.part(i + j * 9)), 12);
                for (double e : {-1.0, 1.0}) near.wheel("plastic", {cx, e * (y + 0.004), z}, {cx, e * (y + 0.006), z}, r * 0.88, kInk, 12);
            }
        return;
    }
    if (d == "rebar") {
        for (double q : {-y * 0.6, 0.0, y * 0.6}) near.box("wood", 0, q, 0, w, 0.1, 0.1, kWood);
        for (int i = 0; i < 4; ++i) far.box("steel", (i - 1.5) * w / 4, (t.part(i) - 0.5) * 0.4, 0.1, w / 5, l - 0.5, 0.12 + 0.12 * t.part(i + 5), {0.26f, 0.12f, 0.07f});
        for (int i = 0; i < 22; ++i) near.rod("steel", {(t.part(50 + i) - 0.5) * w, -y + 0.4 * t.part(90 + i), 0.34}, {(t.part(130 + i) - 0.5) * w, y - 0.4 * t.part(170 + i), 0.33}, 0.012, {0.28f, 0.12f, 0.07f}, 4);
        return;
    }
    // timber and formwork: boards on battens
    const int n = d == "timber" ? 6 : 9;
    for (int j = 0; j < n; ++j) {
        const double z = 0.1 + j * (d == "timber" ? 0.16 : 0.12);
        for (double q : {-y * 0.6, y * 0.6}) near.box("wood", 0, q, z - 0.06, w * 0.95, 0.08, 0.06, kWood);
        far.box(d == "timber" ? "wood" : kPly, (t.part(j) - 0.5) * 0.12, (t.part(j + 20) - 0.5) * 0.15, z, w - 0.1, l - 0.2, d == "timber" ? 0.09 : 0.05, d == "timber" ? kWood : Rgb{0.70f, 0.46f, 0.12f});
    }
}

void track(Pen& p, Pen& near, double x, double y, double w) {  // the crawler of an excavator, its middle at x
    std::vector<V3> loop;
    const double r = 0.42;
    for (int i = 0; i <= 8; ++i) loop.push_back({x, y - r + r * std::sin(kPi * i / 8), r + r * -std::cos(kPi * i / 8)});
    for (int i = 0; i <= 8; ++i) loop.push_back({x, -y + r - r * std::sin(kPi * i / 8), r + r * std::cos(kPi * i / 8)});
    loop.push_back(loop[0]);
    for (size_t i = 0; i + 1 < loop.size(); ++i) p.bar("rubber", loop[i], loop[i + 1], w, 0.09, kDark, {0, 0, 1});
    p.box("steel", x, 0, 0.25, w * 0.6, 2 * y - 0.8, 0.4, kGalvanised);
    for (int i = 0; i < 5; ++i) { const double q = -y + r + (2 * y - 2 * r) * i / 4; near.wheel("steel", {x - w * 0.4, q, 0.3}, {x + w * 0.4, q, 0.3}, 0.2, kRust, 10); }
}

void machine(Pen far, Pen near, const Thing& t) {
    const Rgb paint = t.groupPart(4) < 0.6 ? kYellow : t.groupPart(4) < 0.8 ? kOrange : Rgb{0.60f, 0.60f, 0.57f};
    if (t.design == "excavator") {
        for (double e : {-1.0, 1.0}) track(far, near, e * 1.15, 1.95, 0.55);
        far.box("steel", 0, 0, 0.45, 1.8, 2.2, 0.35, kDark);
        Pen up = far, un = near;                                            // the upper carriage, turned
        const double a = (t.pose - 0.5) * 2.4;
        const Pt x{far.x[0] * std::cos(a) + far.y[0] * std::sin(a), far.x[1] * std::cos(a) + far.y[1] * std::sin(a)};
        up.x = un.x = x; up.y = un.y = {-x[1], x[0]};
        up.lathe("steel", 0, 0, {{0.6, 0.75}, {0.6, 0.95}}, kDark, 16);
        up.box(kPaint, 0, -0.7, 0.95, 2.5, 2.4, 0.25, tint(paint, 0.5));
        up.box(kPaint, 0.45, -0.9, 1.2, 1.5, 1.9, 0.85, paint);
        up.box(kPaint, 0, -1.95, 1.0, 2.5, 0.6, 0.95, tint(paint, 0.35));
        cabin(up, un, {-0.8, 0.0, 1.2}, 0.9, 1.6, 1.65, paint);
        const double k = 0.5 + 0.5 * t.part(5);                             // how far its arm is stretched
        const V3 b0{0.1, 0.5, 1.4}, b1{0.1, 2.0 + 0.4 * k, 3.4 + 0.5 * (1 - k)}, b2{0.1, 3.4 + 1.2 * k, 3.3}, b3{0.1, 3.6 + 1.9 * k, 0.9};
        up.bar(kPaint, b0, b1, 0.34, 0.5, paint); up.bar(kPaint, b1, b2, 0.32, 0.42, paint); up.bar(kPaint, b2, b3, 0.26, 0.34, paint);
        for (double e : {-0.28, 0.28}) un.rod("steel", {0.1 + e, 0.9, 1.3}, {0.1 + e, 1.7, 2.7}, 0.06, kGalvanised, 8);
        un.rod("steel", {0.1, b1[1], b1[2] + 0.35}, {0.1, b2[1], b2[2] + 0.35}, 0.06, kGalvanised, 8);
        un.rod("steel", {0.1, b2[1] + 0.2, b2[2] - 0.1}, {0.1, b3[1] + 0.35, b3[2] + 0.35}, 0.05, kGalvanised, 8);
        const double by = b3[1], bz = b3[2];                                // the bucket
        for (double e : {-0.5, 0.5}) up.bar("steel", {0.1 + e, by + 0.05, bz - 0.2}, {0.1 + e, by - 0.45, bz - 0.55}, 0.03, 0.55, kDark);
        up.bar("steel", {-0.4, by - 0.05, bz - 0.35}, {0.6, by - 0.05, bz - 0.35}, 0.75, 0.1, kDark, {0, 0, 1});
        up.bar("steel", {-0.4, by - 0.35, bz - 0.75}, {0.6, by - 0.35, bz - 0.75}, 0.1, 0.6, kDark, {0, 1, 0});
        return;
    }
    const bool mixer = t.design == "mixer";
    const double y = t.length / 2, x = t.width / 2;
    auto wheels = [&](std::vector<double> at, double r) {
        for (double q : at) for (double e : {-1.0, 1.0}) {
            far.wheel("rubber", {e * (x - 0.42), q, r}, {e * (x - 0.02), q, r}, r, kTyre, 16);
            near.wheel("steel", {e * (x - 0.1), q, r}, {e * x, q, r}, r * 0.55, kInk, 12);
        }
    };
    if (!mixer) {                                                           // a site dumper: the tub in front, the seat behind
        wheels({y - 1.1, -y + 0.9}, 0.55);
        far.box(kPaint, 0, -0.2, 0.5, 1.1, t.length - 0.8, 0.45, tint(paint, 0.5));
        far.box(kPaint, 0, -y + 0.8, 0.95, 1.3, 1.3, 0.6, paint);
        const double a = 0.95, c = y - 0.1;
        auto wall = [&](const V3& p, const V3& q, const V3& r, const V3& s) { far.face(kPaint, p, q, r, s, paint); far.face(kPaint, s, r, q, p, tint(paint, 0.6)); };
        wall({-a * 0.7, 0.3, 0.95}, {a * 0.7, 0.3, 0.95}, {a, 0.0, 1.75}, {-a, 0.0, 1.75});
        wall({a * 0.7, 0.3, 0.95}, {a * 0.7, c - 0.6, 0.95}, {a, c, 1.6}, {a, 0.0, 1.75});
        wall({-a * 0.7, c - 0.6, 0.95}, {-a * 0.7, 0.3, 0.95}, {-a, 0.0, 1.75}, {-a, c, 1.6});
        wall({a * 0.7, c - 0.6, 0.95}, {-a * 0.7, c - 0.6, 0.95}, {-a, c, 1.6}, {a, c, 1.6});
        far.box(kEarth, 0, 0.95, 0.95, 1.4, 1.2, 0.55, {0.36f, 0.25f, 0.15f});
        near.box("rubber", 0, -y + 0.75, 1.55, 0.5, 0.5, 0.12, kDark); near.box("rubber", 0, -y + 0.48, 1.6, 0.5, 0.1, 0.5, kDark);
        for (double e : {-1.0, 1.0}) near.rod("steel", {e * 0.55, -y + 0.4, 1.5}, {e * 0.55, -y + 0.4, 2.7}, 0.035, kDark, 6);
        near.rod("steel", {-0.55, -y + 0.4, 2.7}, {0.55, -y + 0.4, 2.7}, 0.035, kDark, 6);
        near.rod("steel", {0, -y + 1.3, 1.5}, {0, -y + 1.15, 2.0}, 0.03, kDark, 6);
        return;
    }
    wheels({y - 1.3, y - 3.0, -y + 2.4, -y + 1.1}, 0.5);                    // a concrete mixer
    far.box("steel", 0, -0.4, 0.7, 0.95, t.length - 1.2, 0.3, kDark);
    far.box(kPaint, 0, y - 0.95, 0.65, t.width - 0.1, 1.9, 2.3, {0.72f, 0.72f, 0.70f});
    far.box("glass", 0, y - 0.03, 1.75, t.width - 0.35, 0.08, 0.95, kGlass);
    for (double e : {-1.0, 1.0}) far.box("glass", e * (x - 0.03), y - 0.8, 1.75, 0.06, 1.0, 0.85, kGlass);
    near.box("plastic", 0, y + 0.02, 0.55, t.width - 0.1, 0.12, 0.45, kDark);
    for (double e : {-1.0, 1.0}) near.box("glass", e * (x - 0.35), y + 0.07, 0.75, 0.35, 0.05, 0.18, {0.6f, 0.6f, 0.6f});
    const double d = 0.25;
    const V3 way = obj::unit({0, -std::cos(d), std::sin(d)});
    far.revolve(kPaint, {0, y - 2.4, 1.75}, way, {{0, 0}, {0.05, 0.6}, {1.2, 1.12}, {2.9, 1.12}, {4.9, 0.55}, {5.0, 0.45}}, {0.75f, 0.75f, 0.72f}, 20,
                [&](double s) { return s > 1.1 && s < 1.5 ? paint : Rgb{0.75f, 0.75f, 0.72f}; });
    near.box("steel", 0, -y + 1.3, 1.0, 1.2, 0.2, 1.7, kDark, false);
    near.bar(kPaint, {0, -y + 0.6, 2.2}, {0, -y - 0.4, 1.1}, 0.4, 0.08, paint);
}

// The points of a ring moved outwards by d (corners mitred).
Ring outward(const Ring& r, double d) {
    Ring out;
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        const Pt &a = r[(i + n - 1) % n], &b = r[i], &c = r[(i + 1) % n];
        const double l0 = std::hypot(b[0] - a[0], b[1] - a[1]), l1 = std::hypot(c[0] - b[0], c[1] - b[1]);
        if (l0 < 1e-6 || l1 < 1e-6) { out.push_back(b); continue; }
        const Pt n0{(b[1] - a[1]) / l0, -(b[0] - a[0]) / l0}, n1{(c[1] - b[1]) / l1, -(c[0] - b[0]) / l1};
        Pt m{n0[0] + n1[0], n0[1] + n1[1]};
        const double k = std::max(0.35, (m[0] * m[0] + m[1] * m[1]) / 2);
        out.push_back({b[0] + m[0] / k * d, b[1] + m[1] / k * d});
    }
    return out;
}
bool inside(const Ring& r, const Pt& p) {
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        if ((r[i][1] > p[1]) != (r[j][1] > p[1]) && p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
    return in;
}
double toEdge(const Ring& r, const Pt& p) {
    double best = 1e9;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
        const double dx = r[i][0] - r[j][0], dy = r[i][1] - r[j][1], l = dx * dx + dy * dy, u = l > 0 ? std::clamp(((p[0] - r[j][0]) * dx + (p[1] - r[j][1]) * dy) / l, 0.0, 1.0) : 0;
        best = std::min(best, std::hypot(p[0] - r[j][0] - u * dx, p[1] - r[j][1] - u * dy));
    }
    return best;
}

}  // namespace

double Frame::height() const { return floors * kStorey + 0.3; }

// A concrete frame: its slabs, columns and lift shaft; below, brick walls as far as the masons have come; on top, props, boards and bars.
void emitFrame(Mesh& far, Mesh& near, const Frame& f) {
    if (f.ring.size() < 3) return;
    const Pt o = f.ring[0];
    Ring r;                                                                  // from its first corner, for the sake of the digits
    for (const Pt& q : f.ring) r.push_back({q[0] - o[0], q[1] - o[1]});
    std::vector<Ring> rings{r};
    for (const Ring& h : f.holes) { rings.push_back({}); for (const Pt& q : h) rings.back().push_back({q[0] - o[0], q[1] - o[1]}); }
    Pen p{far, o, f.ground, 0}, n{near, p};
    // (x to the right of north is east: the pen's axes are those of the map)
    const double a = f.heading * kPi / 180;
    const Pt along{std::sin(a), std::cos(a)}, across{along[1], -along[0]};
    auto rnd = [&](int salt) { return hashOf(f.osmId + std::to_string(std::llround(f.ring[0][0])), salt) / 4294967296.0; };
    const bool scaffold = f.design == "scaffold", done = f.floors >= f.planned;
    const int walls = done ? int(f.floors * std::clamp((f.pose - 0.35) / 0.6, 0.0, 1.0)) : 0;  // storeys with their brick walls

    std::vector<uint32_t> tri = mapbox::earcut<uint32_t>(rings);
    std::vector<Pt> all;
    for (const Ring& q : rings) all.insert(all.end(), q.begin(), q.end());
    auto cap = [&](const std::string& mat, double z, bool up, const Rgb& c) {
        obj::Part& part = far.part(mat);
        std::vector<uint32_t> id;
        for (const Pt& q : all) id.push_back(far.vert(part, p.at(q[0], q[1], z), {0, 0, up ? 1.0 : -1.0}, c, {q[0], -q[1]}));
        for (size_t i = 0; i + 2 < tri.size(); i += 3) {
            const Pt &A = all[tri[i]], &B = all[tri[i + 1]], &C = all[tri[i + 2]];
            const double area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]);
            if (std::abs(area) < 1e-9) continue;
            if ((area > 0) == up) part.idx.insert(part.idx.end(), {id[tri[i]], id[tri[i + 1]], id[tri[i + 2]]});
            else part.idx.insert(part.idx.end(), {id[tri[i]], id[tri[i + 2]], id[tri[i + 1]]});
        }
    };
    auto rim = [&](const std::string& mat, double z0, double z1, const Rgb& c) {
        for (size_t k = 0; k < rings.size(); ++k) {
            double area = 0;
            const Ring& q = rings[k];
            for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) area += q[j][0] * q[i][1] - q[i][0] * q[j][1];
            for (size_t i = 0; i < q.size(); ++i) {
                const Pt *u = &q[i], *v = &q[(i + 1) % q.size()];
                if ((area > 0) != (k == 0)) std::swap(u, v);
                p.face(mat, {(*u)[0], (*u)[1], z0}, {(*v)[0], (*v)[1], z0}, {(*v)[0], (*v)[1], z1}, {(*u)[0], (*u)[1], z1}, c);
            }
        }
    };
    // columns: a grid, and one at every step along the edge
    std::vector<Pt> columns;
    Ring in = outward(r, -0.35);
    for (size_t i = 0; i < in.size(); ++i) {
        const Pt &u = in[i], &v = in[(i + 1) % in.size()];
        const double l = std::hypot(v[0] - u[0], v[1] - u[1]);
        const int m = std::max(1, int(std::lround(l / 5.4)));
        if (l < 1.2) continue;
        for (int k = 0; k < m; ++k) {
            const Pt q{u[0] + (v[0] - u[0]) * k / m, u[1] + (v[1] - u[1]) * k / m};
            if (std::none_of(columns.begin(), columns.end(), [&](const Pt& w) { return std::hypot(w[0] - q[0], w[1] - q[1]) < 1.8; })) columns.push_back(q);
        }
    }
    double lo[2] = {1e9, 1e9}, hi[2] = {-1e9, -1e9};
    for (const Pt& q : r) for (int k = 0; k < 2; ++k) { const Pt& e = k ? along : across; const double s = q[0] * e[0] + q[1] * e[1]; lo[k] = std::min(lo[k], s); hi[k] = std::max(hi[k], s); }
    const Pt centre{(across[0] * (lo[0] + hi[0]) + along[0] * (lo[1] + hi[1])) / 2, (across[1] * (lo[0] + hi[0]) + along[1] * (lo[1] + hi[1])) / 2};
    std::vector<Pt> inner;
    auto taken = [&](const Pt& q) { return std::any_of(f.holes.begin(), f.holes.end(), [&](const Ring& h) { return inside(h, {q[0] + o[0], q[1] + o[1]}); }); };
    for (double u = lo[0] + 5.4; u < hi[0] - 2; u += 5.4)
        for (double v = lo[1] + 5.4; v < hi[1] - 2; v += 5.4) {
            const Pt q{across[0] * u + along[0] * v, across[1] * u + along[1] * v};
            if (inside(r, q) && toEdge(r, q) > 2.2 && !taken(q) && std::hypot(q[0] - centre[0], q[1] - centre[1]) > 3.4) inner.push_back(q);
        }
    const bool core = inside(r, centre) && toEdge(r, centre) > 2.6 && !taken(centre);
    Pen turned = p;
    turned.x = across; turned.y = along;
    auto columnAt = [&](const Pt& q, double z0, double z1) {
        const double u = q[0] * across[0] + q[1] * across[1], v = q[0] * along[0] + q[1] * along[1];
        turned.box("concrete", u, v, z0, 0.38, 0.38, z1 - z0, kRaw, false);
    };
    cap("concrete", 0.18, true, kRaw);                                       // the ground slab
    rim("concrete", -0.5, 0.18, kRaw);
    for (int s = 0; s < f.floors; ++s) {
        const double z0 = s ? s * kStorey + 0.18 : 0.18, z1 = (s + 1) * kStorey + 0.18;
        cap("concrete", z1, true, tint(kRaw, 0.92 + 0.1 * rnd(s)));
        cap("concrete", z1 - kSlab, false, tint(kRaw, 0.8));
        rim("concrete", z1 - kSlab, z1, kRaw);
        for (const Pt& q : columns) columnAt(q, z0, z1 - kSlab);
        for (const Pt& q : inner) columnAt(q, z0, z1 - kSlab);
    }
    const double top = f.floors * kStorey + 0.18;
    if (core) {
        const double u = centre[0] * across[0] + centre[1] * across[1], v = centre[0] * along[0] + centre[1] * along[1], h = top + (done ? 2.4 : 1.6);
        for (double e : {-1.0, 1.0}) { turned.box("concrete", u + e * 1.9, v, 0.18, 0.22, 4.4, h, kRaw); turned.box("concrete", u, v + e * 2.1, 0.18, 3.6, 0.22, h, kRaw); }
    }
    // bricks in the edges
    for (int s = 0; s < walls; ++s) {
        const double z0 = s ? s * kStorey + 0.18 : 0.18, z1 = (s + 1) * kStorey + 0.18 - kSlab;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt &u = r[i], &v = r[(i + 1) % r.size()];
            const double l = std::hypot(v[0] - u[0], v[1] - u[1]);
            if (l < 1.0) continue;
            const Pt d{(v[0] - u[0]) / l, (v[1] - u[1]) / l}, out{d[1], -d[0]};
            Pen w = p;                                                       // along the wall, x outwards
            w.o = p.at(u[0], u[1], 0);
            w.y = d; w.x = out;
            const int bays = std::max(1, int(std::lround(l / 3.4)));
            for (int b = 0; b < bays; ++b) {
                const double y0 = l * b / bays, y1 = l * (b + 1) / bays, m = (y0 + y1) / 2, half = std::min(0.75, (y1 - y0) * 0.3);
                if (s + 1 == walls && rnd(300 + int(i) * 17 + b) < 0.35) continue;  // not all of the last storey
                if (s == 0 && rnd(600 + int(i) * 7 + b) < 0.25) continue;
                const Rgb c = tint(kBlock, 0.9 + 0.2 * rnd(900 + int(i) * 31 + b + s * 5));
                const double x = -0.13, sill = z0 + 0.95, head = std::min(z0 + 2.2, z1 - 0.1);
                w.box("brick", x, (y0 + m - half) / 2, z0, 0.14, m - half - y0, z1 - z0, c, false);
                w.box("brick", x, (y1 + m + half) / 2, z0, 0.14, y1 - m - half, z1 - z0, c, false);
                w.box("brick", x, m, z0, 0.14, 2 * half, sill - z0, c, false);
                w.box("brick", x, m, head, 0.14, 2 * half, z1 - head, c);
            }
        }
    }
    // the edge of the floors without walls: posts, rails and a net
    Ring edge = outward(r, -0.08);
    for (int s = walls; s <= f.floors; ++s) {
        if (scaffold && s < f.floors) continue;
        const double z = s * kStorey + 0.18;
        if (s == 0) continue;
        for (size_t i = 0; i < edge.size(); ++i) {
            const Pt &u = edge[i], &v = edge[(i + 1) % edge.size()];
            const double l = std::hypot(v[0] - u[0], v[1] - u[1]);
            if (l < 0.8) continue;
            for (double h : {0.5, 1.0}) n.bar("wood", {u[0], u[1], z + h}, {v[0], v[1], z + h}, 0.03, 0.12, h > 0.7 ? kRedPaint : kWood);
            const int m = std::max(1, int(l / 2.4));
            Pen fine = n.fine();
            for (int k = 0; k <= m; ++k) fine.rod("steel", {u[0] + (v[0] - u[0]) * k / m, u[1] + (v[1] - u[1]) * k / m, z}, {u[0] + (v[0] - u[0]) * k / m, u[1] + (v[1] - u[1]) * k / m, z + 1.1}, 0.022, kRedPaint, 5);
        }
    }
    // steel bars that wait for the next storey, and the boards and props of the next slab
    if (!done) {
        for (const auto* set : {&columns, &inner})
            for (const Pt& q : *set) for (double e : {-0.13, 0.13}) for (double g : {-0.13, 0.13}) n.rod("steel", {q[0] + e, q[1] + g, top}, {q[0] + e, q[1] + g, top + 1.0}, 0.01, {0.28f, 0.12f, 0.07f}, 3);
        const double half = hi[1] - (hi[1] - lo[1]) * (0.25 + 0.5 * rnd(8));  // a part of the next floor is boarded
        std::vector<Pt> props;
        for (double u = lo[0] + 0.9; u < hi[0] - 0.4; u += 1.5)
            for (double v = lo[1] + 0.9; v < half; v += 1.5) {
                const Pt q{across[0] * u + along[0] * v, across[1] * u + along[1] * v};
                if (!inside(r, q) || taken(q) || toEdge(r, q) < 0.7 || (core && std::hypot(q[0] - centre[0], q[1] - centre[1]) < 3.4)) continue;
                n.rod("steel", {q[0], q[1], top}, {q[0], q[1], top + kStorey - 0.45}, 0.028, kRedPaint, 5);
                turned.box(kPly, u, v, top + kStorey - 0.42, 1.48, 1.48, 0.05, {0.70f, 0.46f, 0.12f});
                turned.box("wood", u, v, top + kStorey - 0.56, 0.1, 1.5, 0.14, kWood);
            }
    } else {
        for (int k = 0; k < 4; ++k) {                                        // pallets on the roof
            const double u = lo[0] + (hi[0] - lo[0]) * (0.2 + 0.6 * rnd(40 + k)), v = lo[1] + (hi[1] - lo[1]) * (0.1 + 0.8 * rnd(50 + k));
            const Pt q{across[0] * u + along[0] * v, across[1] * u + along[1] * v};
            if (inside(r, q) && toEdge(r, q) > 1.2 && !taken(q) && std::hypot(q[0] - centre[0], q[1] - centre[1]) > 4) turned.box(k % 2 ? "brick" : "concrete", u, v, top + 0.1, 1.0, 1.0, 0.5 + 0.5 * rnd(60 + k), k % 2 ? kBlock : kRaw);
        }
    }
    if (!scaffold) return;
    // scaffolding along the outline: standards, boards, rails, and a net on some sides
    const double gap = 0.25, wide = 0.8, h = f.floors * kStorey + 1.6;
    const Ring a0 = outward(r, gap), a1 = outward(r, gap + wide);
    const int lifts = int(h / 2);
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt &u0 = a0[i], &v0 = a0[(i + 1) % r.size()], &u1 = a1[i], &v1 = a1[(i + 1) % r.size()];
        const double l = std::hypot(v1[0] - u1[0], v1[1] - u1[1]);
        if (l < 2) continue;
        const int m = std::max(1, int(std::lround(l / 2.5)));
        auto on = [&](const Pt& A, const Pt& B, double k) { return Pt{A[0] + (B[0] - A[0]) * k / m, A[1] + (B[1] - A[1]) * k / m}; };
        for (int k = 0; k <= m; ++k) {
            const Pt q0 = on(u0, v0, k), q1 = on(u1, v1, k);
            p.rod("steel", {q1[0], q1[1], 0}, {q1[0], q1[1], h}, 0.025, kGalvanised, 5);
            n.rod("steel", {q0[0], q0[1], 0}, {q0[0], q0[1], h}, 0.025, kGalvanised, 5);
            for (int s = 1; s <= lifts; ++s) n.fine().rod("steel", {q0[0], q0[1], s * 2.0 - 0.05}, {q1[0], q1[1], s * 2.0 - 0.05}, 0.022, kGalvanised, 4);
        }
        const Pt c0{(u0[0] + u1[0]) / 2, (u0[1] + u1[1]) / 2}, c1{(v0[0] + v1[0]) / 2, (v0[1] + v1[1]) / 2};
        for (int s = 1; s <= lifts; ++s) {
            const double z = s * 2.0;
            p.bar("metal_sheet", {c0[0], c0[1], z - 0.02}, {c1[0], c1[1], z - 0.02}, wide - 0.1, 0.05, kGalvanised);
            for (double e : {0.5, 1.0}) n.rod("steel", {u1[0], u1[1], z + e}, {v1[0], v1[1], z + e}, 0.02, kGalvanised, 4);
        }
        for (int k = 0; k < m; k += 3) for (int s = 0; s < lifts; ++s) {
            const Pt q0 = on(u1, v1, s % 2 ? k + 1 : k), q1 = on(u1, v1, s % 2 ? k : k + 1);
            n.rod("steel", {q0[0], q0[1], s * 2.0}, {q1[0], q1[1], s * 2.0 + 2}, 0.02, kGalvanised, 4);
        }
        if (rnd(70 + int(i)) < 0.65) {
            const Rgb c = rnd(5) < 0.55 ? kSheerGreen : kSheerWhite;
            const double q = 0.06 / l;
            const Pt A{u1[0] + (u1[1] - v1[1]) * -q, u1[1] + (v1[0] - u1[0]) * -q}, B{v1[0] + (u1[1] - v1[1]) * -q, v1[1] + (v1[0] - u1[0]) * -q};
            p.face(kSheer, {A[0], A[1], 1.8}, {B[0], B[1], 1.8}, {B[0], B[1], h}, {A[0], A[1], h}, c);
        }
    }
}

void emitSite(Mesh& farMesh, Mesh& nearMesh, const Thing& t) {
    const Pen far{farMesh, t.p, t.ground, t.heading}, near{nearMesh, far};
    static const std::map<std::string, void (*)(Pen, Pen, const Thing&)> kinds = {{"hut", hut}, {"container", container}, {"toilet", toilet}, {"skip", skip}, {"heap", heap}, {"stack", stack}, {"machine", machine}};
    if (const auto it = kinds.find(t.kind); it != kinds.end()) it->second(far, near, t);
}

// --- lines -------------------------------------------------------------------------------------------------------------------
void emitLine(Mesh& far, Mesh& near, const Line& l, DemCache& dem) {
    fences::Line b;
    b.height = l.height;
    if (!fences::survey(b, l.p, l.kind == "paint" ? 4.0 : 2.5, dem)) return;
    const double n = b.length(), h = l.height;
    const int look = std::atoi(l.colour.c_str());
    auto chance = [&](int salt) { return hashOf(l.group, salt) / 4294967296.0; };
    if (l.kind == "paint") {
        for (double& z : b.ground) z += kLift + kMark;
        obj::Part& p = far.part(kLine);
        const fences::Path q = fences::path(b);
        const uint32_t base = uint32_t(p.pos.size());
        for (size_t i = 0; i < q.c.size(); ++i)
            for (double e : {0.5, -0.5}) far.vert(p, {q.c[i][0] + q.n[i][0] * e * l.width, q.c[i][1] + q.n[i][1] * e * l.width, q.z[i]}, {0, 0, 1}, {0.80f, 0.80f, 0.78f}, {q.s[i], e * l.width});
        for (uint32_t i = 0; i + 1 < uint32_t(q.c.size()); ++i) p.idx.insert(p.idx.end(), {base + 2 * i, base + 2 * i + 1, base + 2 * i + 3, base + 2 * i, base + 2 * i + 3, base + 2 * i + 2});
        return;
    }
    if (l.kind == "chain") {
        const Rgb c = chance(3) < 0.5 ? Rgb{0.55f, 0.57f, 0.58f} : Rgb{0.05f, 0.16f, 0.09f};
        fences::chainLink(far, b, 0, n, c, false);
        fences::rail(near, b, "steel", 0, n, h, 0.02, c, 5);
    } else if (l.kind == "ballnet") {
        for (const double s : fences::posts(0.05, n - 0.05, 8)) fences::upright(far, b, "steel", s, -0.2, h, 0.06, kGalvanised, 8);
        fences::net(far, b, kNet, 0, n, 0.3, h - 0.05, {0.75f, 0.76f, 0.74f});
        fences::rail(near, b, "steel", 0, n, h - 0.05, 0.006, kGalvanised, 3);
    } else if (l.kind == "rail") {                                           // the railing round a football pitch
        fences::rail(far, b, kPaint, 0, n, h, 0.03, kWhite, 6);
        for (const double s : fences::posts(0, n, 2.5)) fences::upright(near, b, kPaint, s, -0.2, h, 0.025, kWhite, 6);
    } else if (l.kind == "paddock") {
        for (double z : {0.55, 1.0, h}) fences::strip(far, b, "wood", 0, n, z - 0.07, z, 0.02, kWhite);
        for (const double s : fences::posts(0, n, 2.6)) fences::upright(far, b, "wood", s, -0.2, h + 0.05, 0.05, kWhite, 4);
    } else if (l.kind == "pickets") {                                        // the low coloured fence of a playground
        static const Rgb kC[6] = {{0.60f, 0.06f, 0.04f}, {0.04f, 0.18f, 0.50f}, {0.72f, 0.47f, 0.03f}, {0.06f, 0.33f, 0.10f}, {0.62f, 0.22f, 0.03f}, {0.28f, 0.08f, 0.32f}};
        const bool wood = chance(5) < 0.5;
        const Rgb brown{0.42f, 0.29f, 0.17f};
        for (double z : {0.25, h - 0.2}) fences::strip(far, b, "wood", 0, n, z, z + 0.08, 0.018, wood ? brown : kC[(look + 1) % 6]);
        const int m = std::max(1, int(n / 0.17));
        for (int i = 0; i <= m; ++i) {
            const fences::Spot q = fences::at(b, n * i / m);
            const Rgb c = wood ? tint(brown, 0.9 + 0.2 * (hashOf(l.group, 100 + i) / 4294967296.0)) : kC[(look + i / 4) % 6];
            const Pt side{-q.dir[1] * 0.03, q.dir[0] * 0.03};
            near.box(wood ? "wood" : "plastic", {q.p[0] + side[0], q.p[1] + side[1], q.z + 0.06}, q.dir, 0.05, 0.011, h - 0.06 + (i % 2 ? 0.0 : 0.06), c);
        }
        for (const double s : fences::posts(0, n, 1.9)) fences::upright(far, b, "wood", s, -0.2, h, 0.04, wood ? brown : kC[look % 6], 4);
    } else if (l.kind == "hoarding") {
        const int kind = look % 5;
        if (kind < 3) {                                                      // corrugated sheets on posts
            const Rgb c = kind == 0 ? Rgb{0.62f, 0.63f, 0.62f} : kind == 1 ? Rgb{0.06f, 0.22f, 0.14f} : Rgb{0.08f, 0.17f, 0.33f};
            fences::strip(far, b, "metal_sheet#silo", 0, n, 0.03, h, 0.012, c);
            for (const double s : fences::posts(0, n, 2.5)) fences::upright(near, b, "steel", s, -0.2, h + 0.03, 0.035, kGalvanised, 6);
            fences::rail(near, b, "steel", 0, n, h, 0.02, kGalvanised, 4);
        } else {                                                             // panels of welded mesh on concrete feet
            fences::net(far, b, "wire_mesh#welded", 0, n, 0.12, h, {0.6f, 0.6f, 0.6f});
            for (double z : {0.12, h}) fences::rail(far, b, "steel", 0, n, z, 0.02, kGalvanised, 5);
            for (const double s : fences::posts(0, n, 3.5)) {
                fences::upright(far, b, "steel", s, 0, h, 0.021, kGalvanised, 5);
                const fences::Spot q = fences::at(b, s);
                near.box("concrete", {q.p[0], q.p[1], q.z}, {-q.dir[1], q.dir[0]}, 0.32, 0.11, 0.13, kConcrete);
            }
        }
    }
}

}  // namespace st::grounds
