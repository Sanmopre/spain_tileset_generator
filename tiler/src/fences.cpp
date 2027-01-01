#include "fences.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

#include <mapbox/earcut.hpp>

namespace st::fences {

bool survey(Line& l, const std::vector<Pt>& points, double step, DemCache& dem) {
    for (const Pt& p : points) {
        if (!l.c.empty()) {
            const Pt q = l.c.back();
            const double d = std::hypot(p[0] - q[0], p[1] - q[1]);
            if (d < 0.05) continue;
            const int k = int(std::ceil(d / step));
            for (int j = 1; j < k; ++j) l.c.push_back({q[0] + (p[0] - q[0]) * j / k, q[1] + (p[1] - q[1]) * j / k});
        }
        l.c.push_back(p);
    }
    if (l.c.size() < 2) return false;
    for (size_t i = 0; i < l.c.size(); ++i) {
        l.s.push_back(i ? l.s.back() + std::hypot(l.c[i][0] - l.c[i - 1][0], l.c[i][1] - l.c[i - 1][1]) : 0);
        l.ground.push_back(dem.ell(l.c[i][0], l.c[i][1]));
        if (!std::isfinite(l.ground.back())) return false;
    }
    return true;
}

Spot at(const Line& b, double s) {
    size_t i = size_t(std::upper_bound(b.s.begin(), b.s.end(), s) - b.s.begin());
    i = std::clamp<size_t>(i, 1, b.s.size() - 1) - 1;
    const double d = b.s[i + 1] - b.s[i], f = std::clamp((s - b.s[i]) / d, 0.0, 1.0);
    const Pt &p = b.c[i], &q = b.c[i + 1];
    return {{p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f}, {(q[0] - p[0]) / d, (q[1] - p[1]) / d}, b.ground[i] + (b.ground[i + 1] - b.ground[i]) * f};
}
// The line between two stations with its bends, and its ground.
std::pair<std::vector<Pt>, std::vector<double>> part(const Line& b, double s0, double s1) {
    const Spot a = at(b, s0), e = at(b, s1);
    std::vector<Pt> l{a.p};
    std::vector<double> g{a.z};
    for (size_t i = 0; i < b.s.size(); ++i)
        if (b.s[i] > s0 + 0.02 && b.s[i] < s1 - 0.02) l.push_back(b.c[i]), g.push_back(b.ground[i]);
    l.push_back(e.p); g.push_back(e.z);
    return {l, g};
}
void strip(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double lo, double hi, double t, const Rgb& c) {
    if (s1 - s0 < 0.02) return;
    auto [l, g] = part(b, s0, s1);
    std::vector<double> z0 = g, z1 = g;
    for (double& z : z0) z += lo;
    for (double& z : z1) z += hi;
    m.wall(mat, l, z0, z1, t, c, s0);
}
void rail(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double h, double r, const Rgb& c, int sides) {
    if (s1 - s0 < 0.02) return;
    auto [l, g] = part(b, s0, s1);
    std::vector<V3> line;
    for (size_t i = 0; i < l.size(); ++i) line.push_back({l[i][0], l[i][1], g[i] + h});
    m.tube(mat, line, r, c, sides);
}
void upright(Mesh& m, const Line& b, const std::string& mat, double s, double lo, double hi, double r, const Rgb& c, int sides) {
    const Spot q = at(b, s);
    if (sides == 4) m.beam(mat, {q.p[0], q.p[1], q.z + lo}, {q.p[0], q.p[1], q.z + hi}, r, r, c);
    else m.tube(mat, {{q.p[0], q.p[1], q.z + lo}, {q.p[0], q.p[1], q.z + hi}}, r, c, sides);
}

// Places of the posts between two ends, not more than `gap` apart.
std::vector<double> posts(double s0, double s1, double gap) {
    const int n = std::max(1, int(std::ceil((s1 - s0) / gap)));
    std::vector<double> out;
    for (int i = 0; i <= n; ++i) out.push_back(s0 + (s1 - s0) * i / n);
    return out;
}


Path path(const std::vector<Pt>& c, const std::vector<double>& z, double s0) {
    Path p{c, {}, z, {}};
    const size_t n = c.size();
    for (size_t i = 0; i < n; ++i) {
        auto dir = [&](size_t a, size_t b) {
            const double dx = c[b][0] - c[a][0], dy = c[b][1] - c[a][1], l = std::hypot(dx, dy);
            return l > 1e-9 ? Pt{dx / l, dy / l} : Pt{1, 0};
        };
        const Pt in = i > 0 ? dir(i - 1, i) : dir(0, 1), out = i + 1 < n ? dir(i, i + 1) : in;
        Pt t{in[0] + out[0], in[1] + out[1]};
        const double l = std::hypot(t[0], t[1]);
        t = l > 1e-9 ? Pt{t[0] / l, t[1] / l} : out;
        const double k = std::max(0.4, t[0] * out[0] + t[1] * out[1]);
        p.n.push_back({-t[1] / k, t[0] / k});
        p.s.push_back(i ? p.s.back() + std::hypot(c[i][0] - c[i - 1][0], c[i][1] - c[i - 1][1]) : s0);
    }
    return p;
}
Path path(const Line& b) { return path(b.c, b.ground, b.s.front()); }

Path cut(const Path& p, double s0, double s1) {
    Path r;
    auto add = [&](size_t i, double f) {
        auto mix = [&](const Pt& a, const Pt& b) { return Pt{a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f}; };
        const size_t j = std::min(i + 1, p.c.size() - 1);
        r.c.push_back(mix(p.c[i], p.c[j]));
        r.n.push_back(mix(p.n[i], p.n[j]));
        r.z.push_back(p.z[i] + (p.z[j] - p.z[i]) * f);
        r.s.push_back(p.s[i] + (p.s[j] - p.s[i]) * f);
    };
    auto end = [&](double s) {
        const size_t i = std::clamp<size_t>(size_t(std::upper_bound(p.s.begin(), p.s.end(), s) - p.s.begin()), 1, p.s.size() - 1) - 1;
        add(i, std::clamp((s - p.s[i]) / std::max(p.s[i + 1] - p.s[i], 1e-9), 0.0, 1.0));
    };
    end(s0);
    for (size_t i = 0; i < p.s.size(); ++i)
        if (p.s[i] > s0 + 0.02 && p.s[i] < s1 - 0.02) add(i, 0);
    end(s1);
    return r;
}

void sweep(Mesh& m, const std::string& mat, const Path& p, const std::vector<Pt>& sec, const Rgb& c, bool closed, bool smooth) {
    obj::Part& o = m.part(mat);
    const size_t n = p.c.size(), k = sec.size();
    if (n < 2 || k < 2) return;
    auto point = [&](size_t i, const Pt& q) { return V3{p.c[i][0] + p.n[i][0] * q[0], p.c[i][1] + p.n[i][1] * q[0], p.z[i] + q[1]}; };
    std::vector<Pt> nrm(k - 1);
    for (size_t j = 0; j + 1 < k; ++j) {
        const double dl = sec[j + 1][0] - sec[j][0], dz = sec[j + 1][1] - sec[j][1], l = std::max(std::hypot(dl, dz), 1e-9);
        nrm[j] = {dz / l, -dl / l};
    }
    double around = 0;
    for (size_t j = 0; j + 1 < k; ++j) {
        const double wide = std::hypot(sec[j + 1][0] - sec[j][0], sec[j + 1][1] - sec[j][1]);
        if (wide < 1e-6) continue;
        Pt na = nrm[j], nb = nrm[j];
        if (smooth && j > 0) na = {nrm[j][0] + nrm[j - 1][0], nrm[j][1] + nrm[j - 1][1]};
        if (smooth && j + 2 < k) nb = {nrm[j][0] + nrm[j + 1][0], nrm[j][1] + nrm[j + 1][1]};
        const uint32_t base = uint32_t(o.pos.size());
        for (size_t i = 0; i < n; ++i) {
            const double l = std::hypot(p.n[i][0], p.n[i][1]);
            const Pt left{p.n[i][0] / l, p.n[i][1] / l};
            m.vert(o, point(i, sec[j]), obj::unit({left[0] * na[0], left[1] * na[0], na[1]}), c, {p.s[i], -around});
            m.vert(o, point(i, sec[j + 1]), obj::unit({left[0] * nb[0], left[1] * nb[0], nb[1]}), c, {p.s[i], -around - wide});
        }
        for (uint32_t i = 0; i + 1 < uint32_t(n); ++i) {
            const uint32_t a = base + 2 * i, b = a + 1, a2 = a + 2, b2 = a + 3;
            o.idx.insert(o.idx.end(), {a, b, b2, a, b2, a2});
        }
        around += wide;
    }
    if (!closed) return;
    std::vector<std::vector<Pt>> outline{{}};
    for (const Pt& q : sec) outline[0].push_back({q[0], q[1]});  // (as seen from the far end, looking back: the left is on the right)
    const auto face = mapbox::earcut<uint32_t>(outline);
    double turn = 0;
    if (face.size() >= 3) {
        const Pt &a = outline[0][face[0]], &b = outline[0][face[1]], &d = outline[0][face[2]];
        turn = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]);
    }
    for (const bool last : {false, true}) {
        const size_t i = last ? n - 1 : 0, i1 = last ? n - 2 : 1;
        const V3 out = obj::unit({p.c[i][0] - p.c[i1][0], p.c[i][1] - p.c[i1][1], 0});
        const uint32_t base = uint32_t(o.pos.size());
        for (const Pt& q : sec) m.vert(o, point(i, q), out, c, {q[0], -q[1]});
        const bool keep = (turn > 0) == last;
        for (size_t f = 0; f + 2 < face.size(); f += 3) o.idx.insert(o.idx.end(), {base + face[f], base + face[f + (keep ? 1 : 2)], base + face[f + (keep ? 2 : 1)]});
    }
}

void net(Mesh& m, const Line& b, const std::string& mat, double s0, double s1, double lo, double hi, const Rgb& c) {
    if (s1 - s0 < 0.02) return;
    const auto [l, g] = part(b, s0, s1);
    obj::Part& p = m.part(mat);
    const uint32_t base = uint32_t(p.pos.size());
    double s = s0;
    for (size_t i = 0; i < l.size(); ++i) {
        if (i) s += std::hypot(l[i][0] - l[i - 1][0], l[i][1] - l[i - 1][1]);
        const size_t a = i ? i - 1 : 0;
        const V3 n = obj::unit({-(l[a + 1][1] - l[a][1]), l[a + 1][0] - l[a][0], 0});
        m.vert(p, {l[i][0], l[i][1], g[i] + lo}, n, c, {s, 0});
        m.vert(p, {l[i][0], l[i][1], g[i] + hi}, n, c, {s, lo - hi});
        if (i + 1 < l.size()) {
            const uint32_t q = base + 2 * uint32_t(i);
            p.idx.insert(p.idx.end(), {q, q + 1, q + 3, q, q + 3, q + 2});
        }
    }
}

void chainLink(Mesh& m, const Line& b, double s0, double s1, const Rgb& c, bool close) {
    const double h = b.height;
    net(m, b, "wire_mesh#chain", s0, s1, 0.04, h - 0.03, c);
    for (const double y : close ? std::vector<double>{0.06, h / 2, h - 0.03} : std::vector<double>{h - 0.03}) rail(m, b, "steel", s0, s1, y, 0.004, c, 3);
    const std::vector<double> at_ = posts(0.03, b.length() - 0.03, 3.0);
    for (size_t i = 0; i < at_.size(); ++i) {
        const double s = at_[i];
        if (s < s0 || (s >= s1 && s1 < b.length())) continue;
        const Spot q = at(b, s);
        const V3 foot{q.p[0], q.p[1], q.z - 0.3}, head{q.p[0], q.p[1], q.z + h + 0.04};
        m.column("painted_metal", foot, head, 0.024, 0.024, c, close ? 8 : 4);
        if (!close) continue;
        m.column("concrete", {q.p[0], q.p[1], q.z - 0.2}, {q.p[0], q.p[1], q.z + 0.03}, 0.13, 0.11, {0.80f, 0.79f, 0.76f}, 8);
        const double way = i == 0 ? 1 : i + 1 == at_.size() ? -1 : i % 8 == 0 ? 1 : 0;   // stays at the ends and here and there
        if (way != 0) {
            const Spot e = at(b, std::clamp(s + way * h * 0.6, 0.0, b.length()));
            m.tube("painted_metal", {{q.p[0], q.p[1], q.z + h * 0.92}, {e.p[0], e.p[1], e.z - 0.05}}, 0.017, c, 6);
        }
    }
}

namespace {
// Hedges: a body with an uneven surface; close up twigs stand out of it.
double lump(double s, double h, double seed) {
    return 0.5 * std::sin(s * 2.3 + seed) * std::cos(h * 3.1 + seed * 2) + 0.3 * std::sin(s * 5.9 + h * 4.7 + seed * 5) + 0.2 * std::sin(s * 11.0 - h * 9.0 + seed * 3);
}
Rgb leaf(const Line& b, double shade) {
    const float v = float(shade), k = float(b.tint);
    return {(0.085f + 0.065f * k) * v, (0.165f + 0.06f * k) * v, (0.065f + 0.02f * k) * v};  // (the picture halves it)
}
// A turn that takes z to `out`, after a turn about z by a.
std::array<double, 4> facing(const V3& out, double a) {
    const double w = 1 + out[2], l = std::sqrt(out[0] * out[0] + out[1] * out[1] + w * w);
    const std::array<double, 4> t{-out[1] / l, out[0] / l, 0, w / l};
    const double sn = std::sin(a / 2), cs = std::cos(a / 2);
    return {t[0] * cs + t[1] * sn, t[1] * cs - t[0] * sn, t[3] * sn, t[3] * cs};
}
}  // namespace

void hedgeLeaves(Mesh& m, const Line& b, double s0, double s1, int sprig, double half) {
    const double h = b.height;
    std::mt19937 r(uint32_t(b.tint * 4e9) + uint32_t(s0 * 977));
    auto rnd = [&] { return double(r()) / 4294967296.0; };
    auto twig = [&](double s, double side, double z, const V3& out) {
        const Spot q = at(b, s);
        const double k = 0.85 + 0.45 * rnd();
        const V3 o = obj::unit({-q.dir[1] * out[0] + q.dir[0] * out[1], q.dir[0] * out[0] + q.dir[1] * out[1], out[2]});
        m.placed[sprig].push_back({{q.p[0] - q.dir[1] * side, q.p[1] + q.dir[0] * side, q.z + z}, facing(o, rnd() * 6.2832), {k, k, k}, m.feature});
    };
    const int n = int((s1 - s0) * h * 2 * 20);
    for (int i = 0; i < n; ++i) {
        const double side = i % 2 ? 1 : -1;
        twig(s0 + (s1 - s0) * (i + rnd()) / n, side * (half + 0.01 * rnd()), 0.12 + (h - 0.16) * rnd(), {side, 0.7 * (rnd() - 0.5), 0.6 * (rnd() - 0.3)});
    }
    const int top = int((s1 - s0) * 2 * half * 20);
    for (int i = 0; i < top; ++i) twig(s0 + (s1 - s0) * rnd(), (2 * rnd() - 1) * half, h + 0.015 * rnd(), {0.8 * (rnd() - 0.5), 0.8 * (rnd() - 0.5), 1});
}

void hedge(Mesh& m, const Line& b, double s0, double s1, double half) {
    const double h = b.height, seed = b.tint * 40;
    // a grid around the cross-section, one ring every 0.4 m
    obj::Part& p = m.part("vegetation");
    const int n = std::max(1, int(std::ceil((s1 - s0) / 0.4)));
    const double prof[][2] = {{1, -0.1}, {1, 0.25}, {1, 0.5}, {1, 0.75}, {0.95, 0.94}, {0.6, 1.0}, {0, 1.02}, {-0.6, 1.0}, {-0.95, 0.94}, {-1, 0.75}, {-1, 0.5}, {-1, 0.25}, {-1, -0.1}};
    constexpr int k = 13;
    const uint32_t base = uint32_t(p.pos.size());
    double around[k] = {0};             // along the cross-section, for the picture
    for (int j = 1; j < k; ++j) around[j] = around[j - 1] + std::hypot((prof[j][0] - prof[j - 1][0]) * half, (prof[j][1] - prof[j - 1][1]) * h);
    for (int i = 0; i <= n; ++i) {
        const double s = s0 + (s1 - s0) * i / n;
        const Spot q = at(b, s);
        const Pt left{-q.dir[1], q.dir[0]};
        for (int j = 0; j < k; ++j) {
            const double w = prof[j][0], z = prof[j][1] * h, out = half + 0.05 * lump(b.s[0] + s, z, seed + (w > 0 ? 0 : 9));
            const double nz = j >= 5 && j <= 7 ? 1.0 : 0.15, nx = j == 6 ? 0 : w > 0 ? 1 - nz * 0.6 : nz * 0.6 - 1;
            m.vert(p, {q.p[0] + left[0] * w * out, q.p[1] + left[1] * w * out, q.z + z + (j >= 4 && j <= 8 ? 0.05 * lump(s, 7, seed) : 0)},
                   obj::unit({left[0] * nx, left[1] * nx, nz}), leaf(b, 0.55 + 0.45 * std::max(0.0, prof[j][1]) + 0.25 * lump(s * 1.7, z * 1.7, seed + 4)), {s, around[j]});
        }
    }
    for (uint32_t i = 0; i < uint32_t(n); ++i)
        for (uint32_t j = 0; j + 1 < uint32_t(k); ++j) {
            const uint32_t a = base + i * k + j, c = a + k;
            p.idx.insert(p.idx.end(), {a, a + 1, c + 1, a, c + 1, c});
        }
    for (const int e : {0, n}) {
        const uint32_t ring = base + uint32_t(e) * k;
        const Spot q = at(b, e ? s1 : s0);
        const V3 nn = {q.dir[0] * (e ? 1 : -1), q.dir[1] * (e ? 1 : -1), 0};
        std::vector<uint32_t> v;
        for (int j = 0; j < k; ++j) { const V3 x = p.pos[ring + uint32_t(j)]; const Rgb c = p.col[ring + uint32_t(j)]; v.push_back(m.vert(p, x, nn, c)); }
        for (int j = 1; j + 1 < k; ++j) {
            if (e) p.idx.insert(p.idx.end(), {v[0], v[size_t(j) + 1], v[size_t(j)]});
            else p.idx.insert(p.idx.end(), {v[0], v[size_t(j)], v[size_t(j) + 1]});
        }
    }
}

// Two cards, tilted against each other, that look along +z.
obj::Part sprig() {
    Mesh m;
    obj::Part& p = m.part("vegetation#sprig");
    for (const double a : {0.0, 2.1}) {
        const double cs = std::cos(a), sn = std::sin(a), t = 0.42, r = 0.19;
        const V3 u{cs, sn, 0}, v{-sn * std::cos(t), cs * std::cos(t), std::sin(t)};
        const V3 n = obj::unit(obj::add(obj::cross(u, v), {0, 0, 1.0}));
        const uint32_t base = uint32_t(p.pos.size());
        const double x[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& q : x)
            m.vert(p, obj::add(obj::add(obj::mul(u, q[0] * r), obj::mul(v, q[1] * r)), {0, 0, 0.01}), n, {0.17f, 0.21f, 0.145f}, {(q[0] + 1) / 2, (1 - q[1]) / 2});
        p.idx.insert(p.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    return p;
}

void roughWall(Mesh& m, const Line& b, double s0, double s1, double t, const Rgb& c) {
    const double h = b.height;
    const int n = std::max(2, int(std::ceil((s1 - s0) / 0.45)));
    const Path whole = path(b);
    std::vector<Pt> l;
    std::vector<double> z;
    for (int i = 0; i <= n; ++i) {
        const double s = s0 + (s1 - s0) * i / n;
        const Path q = cut(whole, s, std::min(s + 0.05, b.length()));
        const double way = 0.025 * std::sin(s * 3.7 + b.tint * 9) + 0.02 * std::sin(s * 9.1 + b.tint * 31);
        l.push_back({q.c[0][0] + q.n[0][0] * way, q.c[0][1] + q.n[0][1] * way});
        z.push_back(q.z[0] + 0.035 * std::sin(s * 5.3 + b.tint * 17) + 0.03 * std::sin(s * 12.7 + b.tint * 5));
    }
    sweep(m, "stone", path(l, z, s0), {{t + 0.05, -0.4}, {t + 0.02, h * 0.5}, {t - 0.02, h - 0.06}, {t - 0.09, h}, {-t + 0.09, h}, {-t + 0.02, h - 0.06}, {-t - 0.02, h * 0.5}, {-t - 0.05, -0.4}}, c, true, true);
}

void heap(Mesh& m, const std::string& mat, const Pt& at0, double R, double a0, double steep, double rough, const Rgb& c, DemCache& dem, bool close,
          const std::function<Rgb(double, double)>& tint) {
    constexpr double kPi = 3.14159265358979;
    const double seed = std::fmod(at0[0] * 0.37 + at0[1] * 0.61, 50.0);
    const int rings = close ? 14 : 5, sides = close ? 40 : 14;
    const double top = dem.ell(at0[0], at0[1]) + R * steep * 0.92;
    auto wave = [&](double x, double y) { return std::sin(x * 1.3 + seed) * std::sin(y * 1.7 + seed * 2) * 0.5 + std::sin(x * 3.1 + y * 2.3 + seed) * 0.3 + std::sin(x * 7.3 - y * 6.1) * 0.2; };
    auto point = [&](int i, int j) {
        const double f = double(i) / rings, a = a0 + 2 * kPi * j / sides, r = f * R * (1 + 0.10 * std::sin(a * 2 + seed) + 0.05 * std::sin(a * 5 + seed * 3));
        const double x = std::cos(a) * r, y = std::sin(a) * r;
        // (a blunt tip; the foot runs out a little flatter)
        double h = R * steep * (1 - std::sqrt(f * f + 0.012)) + R * 0.03 * std::sin(a * 9 + seed) * f * (1 - f) + rough * wave(x, y) * std::min(1.0, 4 * f) * (f < 0.99 ? 1 : 0);
        const double g = dem.ell(at0[0] + x, at0[1] + y);
        const double z = f > 0.99 ? g - 0.15 : std::max(top - R * steep * 0.92 + h, g - 0.10);
        return V3{at0[0] + x, at0[1] + y, z};
    };
    obj::Part& p = m.part(mat);
    const uint32_t base = uint32_t(p.pos.size());
    std::vector<V3> v;
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j < sides; ++j) v.push_back(point(i, j));
    auto at = [&](int i, int j) { return v[size_t(i * sides + (j + sides) % sides)]; };
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const V3 du = obj::sub(at(std::min(i + 1, rings), j), at(std::max(i - 1, 0), j)), dv = obj::sub(at(std::max(i, 1), j + 1), at(std::max(i, 1), j - 1));
            V3 n = i ? obj::unit(obj::cross(du, dv)) : V3{0, 0, 1};
            if (n[2] < 0) n = obj::mul(n, -1);
            const float shade = float(0.92 + 0.10 * wave(v[size_t(i * sides + j)][0] * 0.7, v[size_t(i * sides + j)][1] * 0.7) - (i == rings ? 0.12 : 0));
            const V3& q = v[size_t(i * sides + j)];
            const Rgb own = tint ? tint(q[0] - at0[0], q[1] - at0[1]) : c;
            m.vert(p, q, n, {own[0] * shade, own[1] * shade, own[2] * shade}, {q[0] - at0[0], q[1] - at0[1]});
        }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const uint32_t a = base + uint32_t(i * sides + j), b = base + uint32_t(i * sides + (j + 1) % sides), e = a + uint32_t(sides), d = b + uint32_t(sides);
            if (i) p.idx.insert(p.idx.end(), {a, e, b});
            p.idx.insert(p.idx.end(), {b, e, d});
        }
}

}  // namespace st::fences
