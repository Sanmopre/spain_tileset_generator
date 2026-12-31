// The pen that the shapes of ports and industry are drawn with (industry_models.cpp, plant_models.cpp, ship_models.cpp): bars, boxes, round
// shells, railings, stairs and lattices in the frame of the thing itself, x to the right of y, z above its foot.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

#include "industry.hpp"

namespace st::industry {

using obj::add;
using obj::cross;
using obj::Mesh;
using obj::mul;
using obj::sub;
using obj::unit;
inline constexpr double kPi = std::numbers::pi;

inline const Rgb kGalvanised{0.55f, 0.57f, 0.58f}, kWhite{0.86f, 0.86f, 0.83f}, kConcrete{0.88f, 0.86f, 0.80f}, kDark{0.05f, 0.05f, 0.055f},
    kTyre{0.03f, 0.03f, 0.03f}, kYellow{0.78f, 0.45f, 0.03f}, kGlass{0.03f, 0.05f, 0.06f}, kRope{0.06f, 0.06f, 0.06f}, kRust{0.24f, 0.11f, 0.06f};

inline uint32_t hashOf(const std::string& s, int salt) {
    uint32_t h = 2166136261u ^ (uint32_t(salt) * 2654435761u);
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return h;
}
inline Rgb tint(const Rgb& c, double k) { return {float(std::min(1.0, c[0] * k)), float(std::min(1.0, c[1] * k)), float(std::min(1.0, c[2] * k))}; }

struct Cell { double x, y, w, h; };  // a place in the picture of lettering, in its pixels (MARKS in tools/make_industry_textures.py)
inline constexpr Cell kLineA{0, 100, 1000, 220}, kLineB{1024, 100, 1000, 220}, kLineC{0, 330, 1000, 220}, kCodeA{1024, 330, 480, 160}, kCodeB{1536, 330, 480, 160},
    kCodeC{1024, 500, 480, 160}, kCodeD{1536, 500, 480, 160}, kStripes{0, 560, 512, 128}, kDiamond{0, 700, 300, 300}, kPanel{320, 700, 260, 300};
inline const Rgb kInk{0.02f, 0.02f, 0.025f}, kChalk{0.80f, 0.80f, 0.78f};

// A frame and the pen that draws in it.
struct Pen {
    Mesh& m;
    V3 o;
    Pt x, y;  // unit vectors
    Pen(Mesh& mesh, const Pt& p, double z, double headingOfY) : m(mesh), o{p[0], p[1], z} {
        const double a = headingOfY * kPi / 180;
        y = {std::sin(a), std::cos(a)};
        x = {y[1], -y[0]};
    }
    Pen(Mesh& mesh, const Pen& frame) : m(mesh), o(frame.o), x(frame.x), y(frame.y) {}
    Pen fine() const { return {m.close ? *m.close : m, *this}; }  // the same pen for what is only seen from quite near
    V3 at(double a, double b, double c) const { return {o[0] + x[0] * a + y[0] * b, o[1] + x[1] * a + y[1] * b, o[2] + c}; }
    V3 at(const V3& q) const { return at(q[0], q[1], q[2]); }
    V3 dir(const V3& q) const { return {x[0] * q[0] + y[0] * q[1], x[1] * q[0] + y[1] * q[1], q[2]}; }

    void flue(const std::string& mat, double a, double b, double z, double size, double radius, double above) {
        m.flue(mat, at(a, b, z), size, radius, above, {0.05f, 0.05f, 0.05f});
    }

    // Four corners, counter-clockwise from outside; the picture lies along the first edge and stands on it.
    void face(const std::string& mat, const V3& a, const V3& b, const V3& c, const V3& d, const Rgb& col, const Rgb& top) {
        obj::Part& p = m.part(mat);
        const V3 A = at(a), B = at(b), C = at(c), D = at(d), n = unit(cross(sub(C, A), sub(D, B)));
        const double w = std::sqrt(std::pow(B[0] - A[0], 2) + std::pow(B[1] - A[1], 2) + std::pow(B[2] - A[2], 2));
        const double h = std::sqrt(std::pow(D[0] - A[0], 2) + std::pow(D[1] - A[1], 2) + std::pow(D[2] - A[2], 2));
        const uint32_t i = m.vert(p, A, n, col, {0, h}), j = m.vert(p, B, n, col, {w, h}), k = m.vert(p, C, n, top, {w, 0}), l = m.vert(p, D, n, top, {0, 0});
        p.idx.insert(p.idx.end(), {i, j, k, i, k, l});
    }
    void face(const std::string& mat, const V3& a, const V3& b, const V3& c, const V3& d, const Rgb& col) { face(mat, a, b, c, d, col, col); }

    // Box around the segment a-b, w wide and h high (h is measured along `up` as far as that is square to the segment).
    void bar(const std::string& mat, const V3& a, const V3& b, double w, double h, const Rgb& col, V3 up = {0, 0, 1}) {
        const V3 d = unit(sub(b, a));
        if (std::abs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) > 0.98) up = std::abs(d[1]) < 0.9 ? V3{0, 1, 0} : V3{1, 0, 0};
        const V3 s = unit(cross(d, up)), t = cross(s, d);
        const V3 S = mul(s, w / 2), T = mul(t, h / 2);
        const V3 q[4] = {mul(add(S, T), -1), sub(T, S), add(S, T), sub(S, T)};  // counter-clockwise seen from b
        for (int k = 0; k < 4; ++k) {
            const V3 &u = q[k], &v = q[(k + 1) % 4];
            // dirt runs down the picture: it stands on the lower edge of a lying bar, and across an upright one
            if (std::abs(d[2]) > 0.7) face(mat, add(a, u), add(a, v), add(b, v), add(b, u), col);
            else if (v[2] >= u[2]) face(mat, add(b, u), add(a, u), add(a, v), add(b, v), col);
            else face(mat, add(a, v), add(b, v), add(b, u), add(a, u), col);
        }
        face(mat, add(b, q[0]), add(b, q[1]), add(b, q[2]), add(b, q[3]), col);
        face(mat, add(a, q[3]), add(a, q[2]), add(a, q[1]), add(a, q[0]), col);
    }
    // Upright box: middle, bottom, sizes along x and y, height.
    void box(const std::string& mat, double cx, double cy, double z, double lx, double ly, double h, const Rgb& col, bool bottom = true) {
        const double a = cx - lx / 2, b = cx + lx / 2, c = cy - ly / 2, d = cy + ly / 2, t = z + h;
        // (x, y, up) is right-handed: y is to the left of x
        face(mat, {a, c, z}, {b, c, z}, {b, c, t}, {a, c, t}, col);
        face(mat, {b, c, z}, {b, d, z}, {b, d, t}, {b, c, t}, col);
        face(mat, {b, d, z}, {a, d, z}, {a, d, t}, {b, d, t}, col);
        face(mat, {a, d, z}, {a, c, z}, {a, c, t}, {a, d, t}, col);
        face(mat, {a, c, t}, {b, c, t}, {b, d, t}, {a, d, t}, col);
        if (bottom) face(mat, {a, d, z}, {b, d, z}, {b, c, z}, {a, c, z}, col);
    }
    void tube(const std::string& mat, const std::vector<V3>& line, double r, const Rgb& col, int sides = 6) {
        std::vector<V3> w;
        for (const V3& q : line) w.push_back(at(q));
        m.tube(mat, w, r, col, sides);
    }
    void rod(const std::string& mat, const V3& a, const V3& b, double r, const Rgb& col, int sides = 4) { tube(mat, {a, b}, r, col, sides); }
    void column(const std::string& mat, const V3& a, const V3& b, double ra, double rb, const Rgb& col, int sides = 12, bool cap = true) {
        m.column(mat, at(a), at(b), ra, rb, col, sides, cap);
    }

    // A wheel or drum: closed on both sides.
    void wheel(const std::string& mat, const V3& a, const V3& b, double r, const Rgb& col, int sides = 16) {
        const V3 mid = mul(add(a, b), 0.5);
        column(mat, mid, a, r, r, col, sides);
        column(mat, mid, b, r, r, col, sides);
    }

    // A round shell about the upright axis through (cx, cy): the profile's points (radius, height) from the bottom up, seen from outside
    // (or from inside when it runs down). `smooth`: rounded over the points of the profile, else a crease at each of them.
    void lathe(const std::string& mat, double cx, double cy, const std::vector<Pt>& profile, const Rgb& col, int sides, bool smooth = false,
               const std::function<Rgb(double angle, double z)>& paint = {}) {
        obj::Part& p = m.part(mat);
        double run = 0;
        double widest = 0;
        for (const Pt& q : profile) widest = std::max(widest, q[0]);
        auto normal = [&](size_t i) { return Pt{profile[i + 1][1] - profile[i][1], profile[i][0] - profile[i + 1][0]}; };
        for (size_t i = 0; i + 1 < profile.size(); ++i) {
            const Pt a = profile[i], b = profile[i + 1];
            const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (len < 1e-6) continue;
            Pt na = normal(i), nb = na;
            if (smooth) {
                if (i > 0) { const Pt q = normal(i - 1); na = {na[0] / len + q[0] / std::max(1e-6, std::hypot(q[0], q[1])), na[1] / len + q[1] / std::max(1e-6, std::hypot(q[0], q[1]))}; }
                if (i + 2 < profile.size()) { const Pt q = normal(i + 1); nb = {nb[0] / len + q[0] / std::max(1e-6, std::hypot(q[0], q[1])), nb[1] / len + q[1] / std::max(1e-6, std::hypot(q[0], q[1]))}; }
            }
            const uint32_t base = uint32_t(p.pos.size());
            for (int k = 0; k <= sides; ++k) {
                const double t = 2 * kPi * k / sides, c = std::cos(t), s = std::sin(t);
                for (int e = 0; e < 2; ++e) {
                    const Pt& q = e ? b : a;
                    const Pt& n = e ? nb : na;
                    m.vert(p, at(cx + q[0] * c, cy + q[0] * s, q[1]), unit(dir({n[0] * c, n[0] * s, n[1]})), paint ? paint(t, q[1]) : col,
                           {t * widest, -(run + (e ? len : 0))});
                }
            }
            for (uint32_t k = 0; k < uint32_t(sides); ++k) {
                const uint32_t a0 = base + 2 * k, b0 = a0 + 1, a1 = a0 + 2, b1 = a0 + 3;
                if (a[0] > 1e-6) p.idx.insert(p.idx.end(), {a0, a1, b1});
                if (b[0] > 1e-6) p.idx.insert(p.idx.end(), {a[0] > 1e-6 ? a0 : a1, b1, b0});
            }
            run += len;
        }
    }
    // A body of revolution about any axis: from `o` along the unit vector `d`, the profile's points (distance along the axis, radius) in the
    // order of the axis, seen from outside. Bends of less than about 40 degrees are rounded.
    void revolve(const std::string& mat, const V3& o, const V3& d, const std::vector<Pt>& prof, const Rgb& col, int sides,
                 const std::function<Rgb(double along)>& paint = {}) {
        const V3 up = std::abs(d[2]) > 0.95 ? V3{1, 0, 0} : V3{0, 0, 1}, s = unit(cross(d, up)), t = cross(d, s);
        obj::Part& p = m.part(mat);
        const size_t n = prof.size();
        std::vector<Pt> normal;  // of each stretch: (along the axis, away from it)
        for (size_t i = 0; i + 1 < n; ++i) {
            const double a = prof[i + 1][0] - prof[i][0], r = prof[i + 1][1] - prof[i][1], l = std::max(1e-9, std::hypot(a, r));
            normal.push_back({-r / l, a / l});
        }
        auto blend = [&](size_t i, size_t j) {  // of stretch i, at the end it shares with j
            if (j >= normal.size() || normal[i][0] * normal[j][0] + normal[i][1] * normal[j][1] < 0.76) return normal[i];
            const Pt q{normal[i][0] + normal[j][0], normal[i][1] + normal[j][1]};
            const double l = std::hypot(q[0], q[1]);
            return Pt{q[0] / l, q[1] / l};
        };
        for (size_t i = 0; i + 1 < n; ++i) {
            const Pt a = prof[i], b = prof[i + 1];
            if (std::hypot(b[0] - a[0], b[1] - a[1]) < 1e-6) continue;
            const Pt na = i ? blend(i, i - 1) : normal[i], nb = blend(i, i + 1);
            const uint32_t base = uint32_t(p.pos.size());
            for (int k = 0; k <= sides; ++k) {
                const double w = 2 * kPi * k / sides, c = std::cos(w), e = std::sin(w);
                const V3 out = add(mul(s, c), mul(t, e));
                for (int f = 0; f < 2; ++f) {
                    const Pt &q = f ? b : a, &nn = f ? nb : na;
                    m.vert(p, at(add(o, add(mul(d, q[0]), mul(out, q[1])))), unit(dir(add(mul(d, nn[0]), mul(out, nn[1])))), paint ? paint(q[0]) : col,
                           {w * std::max(a[1], b[1]), q[0]});
                }
            }
            for (uint32_t k = 0; k < uint32_t(sides); ++k) {
                const uint32_t a0 = base + 2 * k, b0 = a0 + 1, a1 = a0 + 2, b1 = a0 + 3;
                if (a[1] > 1e-6) p.idx.insert(p.idx.end(), {a0, a1, b1});
                if (b[1] > 1e-6) p.idx.insert(p.idx.end(), {a[1] > 1e-6 ? a0 : a1, b1, b0});
            }
        }
    }
    // A closed vessel with dished ends between two points.
    void vessel(const std::string& mat, const V3& a, const V3& b, double r, const Rgb& col, int sides = 20, double dish = 0.5) {
        const V3 d = sub(b, a);
        const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), e = std::min(dish * r, l * 0.45);
        revolve(mat, a, unit(d), {{0, 0}, {e * 0.13, r * 0.5}, {e * 0.5, r * 0.866}, {e, r}, {l - e, r}, {l - e * 0.5, r * 0.866}, {l - e * 0.13, r * 0.5}, {l, 0}}, col, sides);
    }
    // Posts and two rails along a line (heights are those of the floor).
    void railing(const std::vector<V3>& line, const Rgb& col, double spacing = 1.8, double h = 1.05) {
        if (m.close) return fine().railing(line, col, spacing, h);
        for (double z : {h, h * 0.52}) {
            std::vector<V3> r;
            for (const V3& q : line) r.push_back({q[0], q[1], q[2] + z});
            tube("steel", r, 0.022, col, 3);
        }
        double left = 0;
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const V3 d = sub(line[i + 1], line[i]);
            const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (double s = left; s < len; s += spacing) {
                const V3 q = add(line[i], mul(d, s / len));
                rod("steel", q, {q[0], q[1], q[2] + h}, 0.022, col, 3);
                left = s + spacing;
            }
            left = std::max(0.0, left - len);
        }
        if (!line.empty()) rod("steel", line.back(), {line.back()[0], line.back()[1], line.back()[2] + h}, 0.022, col, 3);
    }
    // A flight of steps from a to b with a railing on each side; `side`: unit vector across it.
    void stairs(const V3& a, const V3& b, const V3& side, double width, const Rgb& col, bool rails = true) {
        const int n = std::max(1, int(std::lround(std::abs(b[2] - a[2]) / 0.22)));
        const V3 s = mul(side, width / 2);
        Pen near = fine();
        for (int i = 0; i < n; ++i) {
            const V3 q = add(a, mul(sub(b, a), (i + 0.5) / n));
            near.bar("steel", sub(q, s), add(q, s), 0.27, 0.03, col);
        }
        for (double k : {-1.0, 1.0}) {
            const V3 e = mul(s, k);
            bar("steel", add(a, e), add(b, e), 0.04, 0.2, col);
            if (rails) railing({add(a, e), add(b, e)}, col, 2.0);
        }
    }
    void ladder(const V3& a, const V3& b, const V3& side, const V3& out, const Rgb& col, bool cage) {
        if (m.close) return fine().ladder(a, b, side, out, col, cage);
        const double h = b[2] - a[2];
        const V3 s = mul(side, 0.22);
        rod("steel", add(a, s), add(b, s), 0.025, col, 4);
        rod("steel", sub(a, s), sub(b, s), 0.025, col, 4);
        for (double z = 0.3; z < h; z += 0.3) {
            const V3 q = add(a, mul(sub(b, a), z / h));
            rod("steel", add(q, s), sub(q, s), 0.014, col, 3);
        }
        if (!cage) return;
        auto hoop = [&](double z, int k) {  // around the climber, away from the wall
            const double t = kPi * k / 4;
            const V3 q = add(a, mul(sub(b, a), z / h));
            return add(q, add(mul(side, 0.36 * std::cos(t)), mul(out, 0.05 + 0.68 * std::sin(t))));
        };
        for (double z = 2.3; z < h; z += 0.9) {
            std::vector<V3> r;
            for (int k = 0; k <= 4; ++k) r.push_back(hoop(z, k));
            tube("steel", r, 0.018, col, 3);
        }
        if (h > 2.6)
            for (int k = 0; k <= 4; ++k) rod("steel", hoop(2.3, k), hoop(h, k), 0.015, col, 3);
    }
    // A girder of four chords and zigzag braces from a to b, w wide and h high at a, k times that at b.
    void lattice(const V3& a, const V3& b, double w, double h, double k, double chord, const Rgb& col, V3 up = {0, 0, 1}, double pitch = 1.1) {
        const V3 d = unit(sub(b, a));
        if (std::abs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) > 0.98) up = {0, 1, 0};
        const V3 s = unit(cross(d, up)), t = cross(s, d);
        const double len = std::sqrt(std::pow(b[0] - a[0], 2) + std::pow(b[1] - a[1], 2) + std::pow(b[2] - a[2], 2));
        const int n = std::max(1, int(std::lround(len / (pitch * std::max(w, h)))));
        auto corner = [&](int i, int c) {
            const double f = double(i) / n, g = 1 + (k - 1) * f;
            const V3 q = add(a, mul(sub(b, a), f));
            const double su = c == 0 || c == 3 ? -1 : 1, sv = c < 2 ? -1 : 1;
            return add(q, add(mul(s, su * w / 2 * g), mul(t, sv * h / 2 * g)));
        };
        for (int c = 0; c < 4; ++c) bar(kPaint, corner(0, c), corner(n, c), chord, chord, col, t);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 4; ++c) {
                const int e = (c + 1) % 4;
                rod(kPaint, corner(i, i % 2 ? c : e), corner(i + 1, i % 2 ? e : c), chord * 0.32, col, 4);
                rod(kPaint, corner(i, c), corner(i, e), chord * 0.28, col, 4);
            }
    }
    // Something from the picture of lettering (kMarks), flat on what is behind it: its middle, the way it reads, and up; h high.
    void mark(const Cell& c, const V3& mid, const V3& right, const V3& up, double h, const Rgb& col) {
        obj::Part& p = m.part(kMarks);
        const V3 n = unit(dir(cross(right, up))), R = mul(right, h * c.w / c.h / 2), U = mul(up, h / 2);
        const double u = c.x / 2048, v = c.y / 1024, w = c.w / 2048, k = c.h / 1024;
        const uint32_t i = m.vert(p, at(sub(sub(mid, R), U)), n, col, {u, v + k}), j = m.vert(p, at(sub(add(mid, R), U)), n, col, {u + w, v + k}),
                       q = m.vert(p, at(add(add(mid, R), U)), n, col, {u + w, v}), l = m.vert(p, at(add(sub(mid, R), U)), n, col, {u, v});
        p.idx.insert(p.idx.end(), {i, j, q, i, q, l});
    }
    static Cell sign(char c) { return {56.0 * (c >= 'A' ? c - 'A' + 10 : c - '0'), 0, 56, 96}; }
    void text(const std::string& s, const V3& mid, const V3& right, const V3& up, double h, const Rgb& col) {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] != ' ') mark(sign(s[i]), add(mid, mul(right, (double(i) - (double(s.size()) - 1) / 2) * h * 0.6)), right, up, h, col);
    }
    // The same around an upright shell of radius r, its middle at the angle a.
    void textAround(const std::string& s, double r, double a, double z, double h, const Rgb& col) {
        for (size_t i = 0; i < s.size(); ++i) {
            const double t = a + (double(i) - (double(s.size()) - 1) / 2) * h * 0.6 / r;
            mark(sign(s[i]), {(r + 0.03) * std::cos(t), (r + 0.03) * std::sin(t), z}, {-std::sin(t), std::cos(t), 0}, {0, 0, 1}, h, col);
        }
    }
    // A floodlight: its housing, and the lens, which shines along `way`.
    void flood(const V3& p, const V3& way, double size = 0.5, const std::string& lamp = kCraneLamp) {
        const V3 w = unit(way), s = std::abs(w[2]) > 0.95 ? V3{1, 0, 0} : unit(cross({0, 0, 1}, w)), u = cross(w, s);
        bar("aluminium", sub(p, mul(w, 0.16)), p, size * 1.1, size * 0.8, tint(kGalvanised, 0.8), u);
        const V3 q = add(p, mul(w, 0.03)), S = mul(s, size / 2), U = mul(u, size * 0.35);
        face(lamp, add(q, mul(add(S, U), -1)), add(q, sub(S, U)), add(q, add(S, U)), add(q, sub(U, S)), {1, 1, 1});
    }
};

// The cabin of a crane, looking along the pen's y: a floor pan, glass all round, a roof that overhangs; close up its posts, door and rail.
// The middle of its floor, its sizes along x, y and up.
inline void cabin(Pen& far, Pen& near, const V3& c, double lx, double ly, double h, const Rgb& paint) {
    const double pan = 0.26 * h, roof = 0.10 * h, x = lx / 2, y = ly / 2, z = c[2];
    far.box(kPaint, c[0], c[1], z, lx, ly, pan, paint);
    far.box("glass", c[0], c[1], z + pan, lx - 0.08, ly - 0.08, h - pan - roof, kGlass, false);
    far.box(kPaint, c[0], c[1] + 0.12, z + h - roof, lx + 0.12, ly + 0.36, roof, paint);
    far.box(kPaint, c[0], c[1] - y + 0.09, z + pan, lx, 0.18, h - pan - roof, paint, false);  // the closed back
    Pen f = near.fine();
    for (double e : {-1.0, 1.0}) {
        for (double k : {0.0, 0.52}) f.bar(kPaint, {c[0] + e * (x - 0.035), c[1] + y - 0.035 - k * ly, z + pan}, {c[0] + e * (x - 0.035), c[1] + y - 0.035 - k * ly, z + h - roof}, 0.08, 0.08, paint, {0, 1, 0});
        f.bar("steel", {c[0] + e * (x + 0.05), c[1] - y + 0.3, z + pan + 0.35}, {c[0] + e * (x + 0.05), c[1] + y - 0.2, z + pan + 0.35}, 0.04, 0.04, kGalvanised);
    }
    f.bar(kPaint, {c[0], c[1] + y - 0.03, z + pan}, {c[0], c[1] + y - 0.03, z + h - roof}, 0.05, 0.05, paint, {0, 1, 0});
    f.bar(kPaint, {c[0] - x, c[1] + y - 0.03, z + pan + 0.45 * (h - pan - roof)}, {c[0] + x, c[1] + y - 0.03, z + pan + 0.45 * (h - pan - roof)}, 0.05, 0.05, paint);
    f.bar("steel", {c[0] + 0.15, c[1] + y + 0.02, z + pan + 0.1}, {c[0] + 0.45, c[1] + y + 0.02, z + pan + 0.9}, 0.02, 0.03, kDark);  // the wiper
    f.box("aluminium", c[0], c[1] - y * 0.4, z + h, lx * 0.5, ly * 0.3, 0.22, kGalvanised);                                           // air conditioning
}

inline V3 polar(double r, double t, double z) { return {r * std::cos(t), r * std::sin(t), z}; }
inline std::vector<V3> arc(double r, double t0, double t1, double z0, double z1) {
    const int n = std::max(2, int(std::ceil(std::abs(t1 - t0) * std::max(r, 1.0) / 1.6)));
    std::vector<V3> out;
    for (int i = 0; i <= n; ++i) out.push_back(polar(r, t0 + (t1 - t0) * i / n, z0 + (z1 - z0) * i / n));
    return out;
}
inline int sidesOf(double r) { return std::clamp(int(12 + r * 3.0), 16, 72); }

}  // namespace st::industry
