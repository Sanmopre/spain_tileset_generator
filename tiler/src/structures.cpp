#include "structures.hpp"

#include "fences.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace st::structures {

using obj::Pt;
using obj::Rgb;
using obj::V3;

namespace {
const Rgb kConcrete = {0.60f, 0.59f, 0.56f}, kPale = {0.68f, 0.67f, 0.63f}, kSteel = {0.50f, 0.52f, 0.52f};
}

namespace {
std::pair<int64_t, int64_t> endKey(const Pt& p) { return {int64_t(std::llround(p[0] * 2)), int64_t(std::llround(p[1] * 2))}; }
}  // namespace

void TunnelEnds::add(const std::vector<Pt>& line) {
    if (line.size() < 2) return;
    ++n_[endKey(line.front())];
    ++n_[endKey(line.back())];
}
void TunnelEnds::addSurface(const std::vector<Pt>& line) {
    if (line.size() < 2) return;
    ++surface_[endKey(line.front())];
    ++surface_[endKey(line.back())];
}
bool TunnelEnds::surfaced(const Pt& p) const { return surface_.count(endKey(p)) > 0; }
bool TunnelEnds::joined(const Pt& p) const {
    auto it = n_.find(endKey(p));
    return it != n_.end() && it->second > 1;
}

std::vector<Portal> portalsAt(const std::vector<Pt>& line, double halfWidth, double height, DemCache& dem,
                              const TunnelEnds* ends) {
    std::vector<Portal> out;
    if (line.size() < 2) return out;
    auto make = [&](const Pt& p, const Pt& q) {
        if (ends && (ends->joined(p) || !ends->surfaced(p))) return;
        const double dx = p[0] - q[0], dy = p[1] - q[1], l = std::hypot(dx, dy);
        if (l < 1e-6) return;
        const double g = dem.ell(p[0], p[1]);
        if (!std::isfinite(g)) return;
        out.push_back({p, {dx / l, dy / l}, halfWidth, height, g});
    };
    make(line.front(), line[1]);
    make(line.back(), line[line.size() - 2]);
    return out;
}

void portal(obj::Mesh& m, const Portal& p, bool close) {
    const Pt d = p.out, n = {-d[1], d[0]};  // n: across the opening
    constexpr double kDeep = 2.6, kPi = 3.14159265358979;
    const double w = p.halfWidth, hw = w + 1.6, H = p.height + 2.4, spring = p.height * 0.55;
    auto at = [&](double across, double along, double z) {
        return V3{p.p[0] + n[0] * across + d[0] * along, p.p[1] + n[1] * across + d[1] * along, p.ground + z};
    };
    // outline of the opening, from its foot on the +n side over the crown to the other foot
    const int arc = close ? 16 : 8;
    auto rim = [&](double grow) {
        std::vector<Pt> r{{w + grow, -0.3}};
        for (int k = 0; k <= arc; ++k) {
            const double a = kPi * k / arc;
            r.push_back({(w + grow) * std::cos(a), spring + (p.height - spring + grow) * std::sin(a)});
        }
        r.push_back({-w - grow, -0.3});
        return r;
    };
    const auto hole = rim(0);
    obj::Part& c = m.part("concrete");
    // front wall around the opening
    const V3 front{d[0], d[1], 0};
    auto face = [&](const Pt& q, const Pt& r, const Pt& s, const Pt& t, double along, const Rgb& col) {
        const uint32_t b = uint32_t(c.pos.size());
        for (const Pt& v : {q, r, s, t}) m.vert(c, at(v[0], along, v[1]), front, col, {v[0], -v[1]});
        c.idx.insert(c.idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    };
    for (const double side : {1.0, -1.0}) {
        const double x0 = side > 0 ? w : -hw, x1 = side > 0 ? hw : -w;
        face({x1, -1}, {x1, H}, {x0, H}, {x0, -1}, kDeep, kConcrete);
    }
    for (size_t k = 1; k + 2 < hole.size(); ++k)
        face(hole[k], {hole[k][0], H}, {hole[k + 1][0], H}, hole[k + 1], kDeep, kConcrete);
    // sides and top of the block, and its coping
    m.quad("concrete", at(hw, kDeep, -1), at(hw, -1, -1), at(hw, -1, H), at(hw, kDeep, H), kConcrete);
    m.quad("concrete", at(-hw, -1, -1), at(-hw, kDeep, -1), at(-hw, kDeep, H), at(-hw, -1, H), kConcrete);
    m.box("concrete", at(0, (kDeep - 1) / 2 + 0.06, H), n, hw + 0.15, (kDeep + 1) / 2 + 0.21, 0.35, kPale, true);
    // the bore: dark towards its end
    const std::vector<std::pair<double, float>> depth = close ? std::vector<std::pair<double, float>>{{kDeep, 0.75f}, {1.7, 0.34f}, {0.8, 0.11f}, {0.03, 0.02f}}
                                                             : std::vector<std::pair<double, float>>{{kDeep, 0.6f}, {0.03, 0.02f}};
    double run = 0;
    for (size_t k = 0; k + 1 < hole.size(); ++k) {
        const Pt q = hole[k], r = hole[k + 1];
        const double l = std::hypot(r[0] - q[0], r[1] - q[1]);
        const V3 in = obj::unit({-n[0] * (r[1] - q[1]) / l, -n[1] * (r[1] - q[1]) / l, (r[0] - q[0]) / l});
        for (size_t e = 0; e + 1 < depth.size(); ++e) {
            const uint32_t b = uint32_t(c.pos.size());
            const auto [a0, f0] = depth[e];
            const auto [a1, f1] = depth[e + 1];
            const Rgb c0{f0 * kConcrete[0], f0 * kConcrete[1], f0 * kConcrete[2]}, c1{f1 * kConcrete[0], f1 * kConcrete[1], f1 * kConcrete[2]};
            m.vert(c, at(q[0], a0, q[1]), in, c0, {run, a0}); m.vert(c, at(q[0], a1, q[1]), in, c1, {run, a1});
            m.vert(c, at(r[0], a1, r[1]), in, c1, {run + l, a1}); m.vert(c, at(r[0], a0, r[1]), in, c0, {run + l, a0});
            c.idx.insert(c.idx.end(), {b, b + 2, b + 1, b, b + 3, b + 2});
        }
        run += l;
    }
    for (size_t k = 1; k + 1 < hole.size(); ++k) {  // its end
        const uint32_t b = uint32_t(c.pos.size());
        const Rgb dark{0.012f, 0.012f, 0.012f};
        for (const Pt& v : {hole[0], hole[k], hole[k + 1]}) m.vert(c, at(v[0], 0.03, v[1]), front, dark, {v[0], -v[1]});
        c.idx.insert(c.idx.end(), {b, b + 1, b + 2});
    }
    if (close) {  // a raised band round the opening
        const auto o = rim(0.45);
        for (size_t k = 0; k + 1 < o.size(); ++k) {
            face(hole[k], o[k], o[k + 1], hole[k + 1], kDeep + 0.12, kPale);
            m.quad("concrete", at(o[k][0], kDeep, o[k][1]), at(o[k + 1][0], kDeep, o[k + 1][1]), at(o[k + 1][0], kDeep + 0.12, o[k + 1][1]), at(o[k][0], kDeep + 0.12, o[k][1]), kPale);
            m.quad("concrete", at(hole[k + 1][0], kDeep, hole[k + 1][1]), at(hole[k][0], kDeep, hole[k][1]), at(hole[k][0], kDeep + 0.12, hole[k][1]), at(hole[k + 1][0], kDeep + 0.12, hole[k + 1][1]), kPale);
        }
    }
    // wing walls, splayed outwards, sloping down to the road
    for (const double side : {1.0, -1.0}) {
        std::vector<Pt> l;
        std::vector<double> z0, z1;
        for (int k = 0; k <= 4; ++k) {
            const V3 q = at(side * (hw - 0.2 + 4.0 * k / 4), kDeep - 0.1 + 6.0 * k / 4, 0);
            l.push_back({q[0], q[1]});
            z0.push_back(p.ground - 1.0);
            z1.push_back(p.ground + H - 0.3 + (1.2 - H + 0.3) * k / 4);
        }
        fences::Path e = fences::path(l, z0);
        for (size_t k = 0; k < l.size(); ++k) e.z[k] = z1[k];
        m.wall("concrete", l, z0, z1, 0.2, kConcrete);
        for (const size_t k : {size_t(4)}) {  // its free end
            const Pt t{e.n[k][0] * 0.2, e.n[k][1] * 0.2};
            m.quad("concrete", {l[k][0] - t[0], l[k][1] - t[1], z0[k]}, {l[k][0] + t[0], l[k][1] + t[1], z0[k]}, {l[k][0] + t[0], l[k][1] + t[1], z1[k]}, {l[k][0] - t[0], l[k][1] - t[1], z1[k]}, kConcrete);
        }
        fences::sweep(m, "concrete", e, {{0.27, -0.02}, {0.27, 0.16}, {-0.27, 0.16}, {-0.27, -0.02}, {0.27, -0.02}}, kPale);
    }
}

Span Span::of(const std::vector<Pt>& whole, const std::vector<Pt>& piece) {
    Span out;
    if (whole.size() < 2 || piece.size() < 2) return out;
    out.first = whole.front();
    out.last = whole.back();
    double len = 0;
    for (size_t i = 1; i < whole.size(); ++i) len += std::hypot(whole[i][0] - whole[i - 1][0], whole[i][1] - whole[i - 1][1]);
    if (len < 1e-9) return out;
    auto along = [&](const Pt& p) {
        double best = 1e300, at = 0, s = 0;
        for (size_t i = 1; i < whole.size(); ++i) {
            const double dx = whole[i][0] - whole[i - 1][0], dy = whole[i][1] - whole[i - 1][1], l = std::hypot(dx, dy);
            const double t = l > 1e-9 ? std::clamp(((p[0] - whole[i - 1][0]) * dx + (p[1] - whole[i - 1][1]) * dy) / (l * l), 0.0, 1.0) : 0.0;
            const double d = std::hypot(whole[i - 1][0] + dx * t - p[0], whole[i - 1][1] + dy * t - p[1]);
            if (d < best) best = d, at = s + l * t;
            s += l;
        }
        return at / len;
    };
    out.from = along(piece.front());
    out.to = along(piece.back());
    return out;
}

std::vector<double> columnsOf(double halfAcross) {
    if (halfAcross < 1.6) return {0};
    const double edge = halfAcross - 0.7;
    const int n = std::max(1, int(std::ceil(2 * edge / 5.0)));
    std::vector<double> x;
    for (int k = 0; k <= n; ++k) x.push_back(-edge + 2 * edge * k / n);
    return x;
}

void pier(obj::Mesh& m, const Pt& c, const Pt& along, double halfAcross, double z0, double z1, bool close) {
    const Pt n = {-along[1], along[0]};
    const double cap = std::min(1.0, (z1 - z0) * 0.3), half = std::max(0.9, halfAcross), r = std::clamp((z1 - z0) * 0.05, 0.42, 1.0);
    // cross beam, thinner towards its ends
    const fences::Path across = fences::path({{c[0] - n[0] * half, c[1] - n[1] * half}, {c[0] - n[0] * half * 0.6, c[1] - n[1] * half * 0.6},
                                              {c[0] + n[0] * half * 0.6, c[1] + n[1] * half * 0.6}, {c[0] + n[0] * half, c[1] + n[1] * half}},
                                             {z1, z1, z1, z1});
    const double t = r + 0.12;
    fences::sweep(m, "concrete", across, {{t, -cap}, {t, 0}, {-t, 0}, {-t, -cap}, {t, -cap}}, kConcrete);
    if (m.columns) for (const double x : columnsOf(half)) m.columns->push_back({c[0] + n[0] * x, c[1] + n[1] * x, r});
    for (const double x : columnsOf(half))
        m.column("concrete", {c[0] + n[0] * x, c[1] + n[1] * x, z0}, {c[0] + n[0] * x, c[1] + n[1] * x, z1 - cap}, r, r, kConcrete, close ? 16 : 7, false);
}

namespace { constexpr double kCell = 40; }
void Under::add(const std::vector<Pt>& line, double halfWidth) {
    for (size_t i = 1; i < line.size(); ++i) {
        const Pt a = line[i - 1], b = line[i];
        const double pad = halfWidth + 3;
        for (int x = int(std::floor((std::min(a[0], b[0]) - pad) / kCell)); x <= int(std::floor((std::max(a[0], b[0]) + pad) / kCell)); ++x)
            for (int y = int(std::floor((std::min(a[1], b[1]) - pad) / kCell)); y <= int(std::floor((std::max(a[1], b[1]) + pad) / kCell)); ++y)
                cells_[{x, y}].push_back({a, b, halfWidth});
    }
}
bool Under::clear(const Pt& p, double margin) const {
    const auto it = cells_.find({int(std::floor(p[0] / kCell)), int(std::floor(p[1] / kCell))});
    if (it == cells_.end()) return true;
    return std::none_of(it->second.begin(), it->second.end(), [&](const Seg& s) {
        const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1], l = dx * dx + dy * dy;
        const double t = l > 1e-12 ? std::clamp(((p[0] - s.a[0]) * dx + (p[1] - s.a[1]) * dy) / l, 0.0, 1.0) : 0.0;
        return std::hypot(s.a[0] + dx * t - p[0], s.a[1] + dy * t - p[1]) < s.half + margin;
    });
}

}  // namespace st::structures

// ---- tiler structures: road bridge piers and parapets, road tunnel portals -----------------------------------
#include <cstdio>
#include <sstream>

#include "commands.hpp"
#include "landmarks.hpp"
#include "plots.hpp"
#include "vectors.hpp"
#include "waterside.hpp"

namespace st {

namespace {

using structures::Portal;

struct RoadPiece {
    std::string osmId, highway, name, kind;  // kind: bridge or tunnel
    std::string material;  // bridges that the map lists with the buildings (table bridges): what they are made of, or "other"
    std::vector<double> deck;  // and the heights of their deck, evenly along the line (none: straight between the ends)
    double width = 6;
    std::vector<obj::Pt> line;
    structures::Span span;  // bridges: the way it is a piece of
};

// The roads layer's deck: straight between the DEM at the two ends but never below the ground across it, 0.25 m +
// rank lift above that; 1.2 m deep. Piers and end walls keep clear of the streets and tracks below.
bool onFoot(const std::string& h) {
    static const std::set<std::string> foot = {"footway", "path", "cycleway", "steps", "pedestrian", "corridor", "bridleway"};
    return foot.count(h) > 0;
}
void bridge(obj::Mesh& m, DemCache& dem, const RoadPiece& r, const structures::Under& under, bool close) {
    const auto& L = r.line;
    const auto [h0, h1] = r.span.heights(dem.ell(r.span.first[0], r.span.first[1]), dem.ell(r.span.last[0], r.span.last[1]));
    if (!std::isfinite(h0) || !std::isfinite(h1)) return;
    std::vector<obj::Pt> pts;
    for (size_t i = 0; i < L.size(); ++i) {
        if (!pts.empty()) {
            const obj::Pt q = pts.back();
            const double d = std::hypot(L[i][0] - q[0], L[i][1] - q[1]);
            const int k = int(std::ceil(d / 3.0));
            for (int j = 1; j < k; ++j) pts.push_back({q[0] + (L[i][0] - q[0]) * j / k, q[1] + (L[i][1] - q[1]) * j / k});
        }
        pts.push_back(L[i]);
    }
    std::vector<double> s(pts.size(), 0.0);
    for (size_t i = 1; i < pts.size(); ++i) s[i] = s[i - 1] + std::hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]);
    const double len = s.back();
    if (len < 1) return;
    const double lift = 0.3, half = r.width / 2;
    std::vector<obj::Pt> nrm(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        const obj::Pt a = pts[i > 0 ? i - 1 : 0], b = pts[std::min(i + 1, pts.size() - 1)];
        const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
        nrm[i] = l > 1e-9 ? obj::Pt{-dy / l, dx / l} : obj::Pt{0, 1};
    }
    std::vector<double> deckH(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        double h = h0 + (h1 - h0) * s[i] / len;
        for (double c : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            const double g = dem.ell(pts[i][0] + nrm[i][0] * c * half, pts[i][1] + nrm[i][1] * c * half);
            if (std::isfinite(g)) h = std::max(h, g);
        }
        deckH[i] = h + lift;
    }
    using obj::Rgb;
    using obj::V3;
    const Rgb concrete{0.60f, 0.59f, 0.56f}, pale{0.68f, 0.67f, 0.63f}, steel{0.50f, 0.52f, 0.52f};
    const fences::Path mid = fences::path(pts, deckH);
    // the edge of the deck, its cornice and the barrier on it; offsets from the edge, outwards
    const bool foot = onFoot(r.highway);
    auto along = [&](double side, double off, double up, double radius, int sides) {
        std::vector<V3> l;
        for (size_t i = 0; i < pts.size(); ++i) l.push_back({pts[i][0] + mid.n[i][0] * side * (half + off), pts[i][1] + mid.n[i][1] * side * (half + off), deckH[i] + up});
        m.tube("steel", l, radius, steel, sides);
    };
    for (const double side : {1.0, -1.0}) {
        std::vector<obj::Pt> sec;
        if (foot) sec = {{0.0, -0.5}, {0.22, -0.40}, {0.22, 0.10}, {0.0, 0.10}, {0.0, 0.0}};
        else if (close) sec = {{0.0, -0.55}, {0.36, -0.42}, {0.36, 0.02}, {0.28, 0.05}, {0.28, 0.78}, {0.08, 0.78}, {0.05, 0.32}, {0.0, 0.10}, {0.0, 0.0}};
        else sec = {{0.0, -0.55}, {0.36, -0.42}, {0.28, 0.78}, {0.08, 0.78}, {0.0, 0.0}};
        for (auto& q : sec) q[0] = side * (half + q[0]);
        if (side < 0) std::reverse(sec.begin(), sec.end());
        fences::sweep(m, "concrete", mid, sec, pale);
        const double base = foot ? 0.10 : 0.78, top = foot ? 1.15 : 1.12, off = foot ? 0.11 : 0.18;
        along(side, off, top, close ? 0.035 : 0.04, close ? 8 : 3);
        if (foot && close) for (const double y : {0.36, 0.62, 0.88}) along(side, off, y, 0.014, 5);
        if (foot && !close) along(side, off, 0.6, 0.03, 3);
        const double gap = foot ? 1.5 : 2.5;
        if (close || foot)
            for (double at = gap / 2; at < len; at += gap) {
                const fences::Path q = fences::cut(mid, at, len);
                const obj::Pt e{q.c[0][0] + q.n[0][0] * side * (half + off), q.c[0][1] + q.n[0][1] * side * (half + off)};
                m.beam("steel", {e[0], e[1], q.z[0] + base}, {e[0], e[1], q.z[0] + top}, 0.03, 0.03, steel);
            }
    }
    // what is under the deck: beams where there is room, piers about every 28 m, a wall where the ground meets it
    std::vector<double> room(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        const double g = dem.ell(pts[i][0], pts[i][1]);
        room[i] = std::isfinite(g) ? deckH[i] - 1.2 - g : 0;
    }
    const double beam = foot ? 0.35 : 0.55;
    for (size_t i = 0; i < pts.size();) {
        size_t j = i;
        while (j < pts.size() && room[j] > 5.2 + beam) ++j;
        if (j > i + 2) {
            fences::Path run = fences::cut(mid, s[i], s[j - 1]);
            const int n = foot ? 2 : std::max(3, int(std::round(2 * half / 2.4)));
            for (int k = 0; k < n; ++k) {
                const double x = (half - 0.7) * (2.0 * k / (n - 1) - 1), t = 0.24;
                fences::sweep(m, "concrete", run, {{x - t, -1.2}, {x - t, -1.2 - beam}, {x + t, -1.2 - beam}, {x + t, -1.2}}, concrete, false);
            }
        }
        i = std::max(j, i + 1);
    }
    const double across = std::max(0.9, half * 0.85);
    auto stands = [&](size_t i, bool wall) {
        std::vector<double> x = structures::columnsOf(across);
        if (wall) { x.clear(); for (double q = -half; q <= half; q += 1.5) x.push_back(q); }
        return std::all_of(x.begin(), x.end(), [&](double q) { return under.clear({pts[i][0] + nrm[i][0] * q, pts[i][1] + nrm[i][1] * q}, 1.4); });
    };
    double last = 0;
    const int spans = std::max(1, int(std::round(len / 28.0)));
    for (int k = 1; k < spans; ++k) {
        const double want = len * k / spans;
        size_t best = 0;
        for (size_t i = 1; i + 1 < pts.size(); ++i)
            if (room[i] > 2.5 && std::abs(s[i] - want) < 11 && s[i] - last > 8 && len - s[i] > 8 && (!best || std::abs(s[i] - want) < std::abs(s[best] - want)) && stands(i, false)) best = i;
        if (!best) continue;
        last = s[best];
        structures::pier(m, pts[best], {nrm[best][1], -nrm[best][0]}, across, dem.bed(pts[best][0], pts[best][1]) - 0.5,
                         deckH[best] - 1.2 - (room[best] > 5.2 + beam ? beam : 0), close);
    }
    for (const bool end : {false, true})  // abutments
        for (size_t q = 0; q < pts.size(); ++q) {
            const size_t i = end ? pts.size() - 1 - q : q;
            if ((end ? len - s[i] : s[i]) > len * 0.4) break;
            if (room[i] < 1.0) continue;
            if ((end ? len - s[i] : s[i]) > 0.5 && stands(i, true)) {
                const double g = dem.bed(pts[i][0], pts[i][1]) - 1.5;
                m.box("concrete", {pts[i][0], pts[i][1], g}, nrm[i], half - 0.05, 0.6, deckH[i] - 1.2 - g, concrete);
            }
            break;
        }
}

// A bridge that the map lists with the buildings and no street layer draws: one of stone or brick has round arches between piers
// with half-round buttresses, any other is a plain slab; both bring their own deck.
bool arched(const std::string& material) {
    static const std::set<std::string> masonry = {"stone", "granite", "limestone", "sandstone", "masonry", "brick"};
    return masonry.count(material) > 0;
}
struct DeckLine {
    fences::Path mid;
    double len = 0;
};
DeckLine deckOf(DemCache& dem, const RoadPiece& r, double lift) {
    DeckLine out;
    std::vector<obj::Pt> pts;
    for (size_t i = 0; i < r.line.size(); ++i) {
        if (!pts.empty()) {
            const obj::Pt q = pts.back();
            const int k = int(std::ceil(std::hypot(r.line[i][0] - q[0], r.line[i][1] - q[1]) / 2.0));
            for (int j = 1; j < k; ++j) pts.push_back({q[0] + (r.line[i][0] - q[0]) * j / k, q[1] + (r.line[i][1] - q[1]) * j / k});
        }
        pts.push_back(r.line[i]);
    }
    if (pts.size() < 2) return out;
    const double h0 = dem.ell(pts.front()[0], pts.front()[1]), h1 = dem.ell(pts.back()[0], pts.back()[1]);
    if (!std::isfinite(h0) || !std::isfinite(h1)) return out;
    std::vector<double> s(pts.size(), 0.0), z(pts.size());
    for (size_t i = 1; i < pts.size(); ++i) s[i] = s[i - 1] + std::hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]);
    for (size_t i = 0; i < pts.size(); ++i) {
        const double g = dem.ell(pts[i][0], pts[i][1]);
        z[i] = h0 + (h1 - h0) * s[i] / s.back();
        if (r.deck.size() > 1) {
            const double at = s[i] / s.back() * double(r.deck.size() - 1);
            const size_t k = std::min(size_t(at), r.deck.size() - 2);
            z[i] = r.deck[k] + (r.deck[k + 1] - r.deck[k]) * (at - double(k));
        }
        if (std::isfinite(g)) z[i] = std::max(z[i], g);
        z[i] += lift;
    }
    out.len = s.back();
    out.mid = fences::path(pts, z);
    return out;
}
void stoneBridge(obj::Mesh& m, DemCache& dem, const RoadPiece& r, bool close) {
    using obj::Rgb;
    using obj::V3;
    const auto [mid, len] = deckOf(dem, r, 0.15);
    if (len < 4) return;
    const double half = r.width / 2;
    const std::string mat = r.material == "brick" ? "brick" : "stone";
    const Rgb wall = mat == "brick" ? Rgb{0.60f, 0.50f, 0.45f} : Rgb{0.64f, 0.60f, 0.53f}, pale{0.72f, 0.69f, 0.62f}, deck{0.50f, 0.48f, 0.45f};
    struct At { obj::Pt c, n; double z, g; };
    auto at = [&](double s) {
        const fences::Path q = fences::cut(mid, std::clamp(s, 0.0, len - 0.05), len);
        const double g = dem.bed(q.c[0][0], q.c[0][1]);
        return At{q.c[0], q.n[0], q.z[0], std::isfinite(g) ? g : q.z[0]};
    };
    auto point = [&](const At& p, double across, double z) { return V3{p.c[0] + p.n[0] * across, p.c[1] + p.n[1] * across, z}; };
    // the two faces between two places along the bridge: from a lower edge up to the deck
    auto faces = [&](const At& a, double a0, const At& b, double b0) {
        m.quad(mat, point(a, -half, a0), point(b, -half, b0), point(b, -half, b.z), point(a, -half, a.z), wall);
        m.quad(mat, point(b, half, b0), point(a, half, a0), point(a, half, a.z), point(b, half, b.z), wall);
    };
    constexpr double kFoot = 1.5, kCrown = 1.1, kLeast = 3.0;  // m below the ground; over the crown of an arch; least room for one
    auto solid = [&](double s0, double s1) {
        const int n = std::max(1, int(std::ceil((s1 - s0) / 4.0)));
        for (int k = 0; k < n && s1 - s0 > 0.01; ++k) {
            const At a = at(s0 + (s1 - s0) * k / n), b = at(s0 + (s1 - s0) * (k + 1) / n);
            faces(a, std::min(a.g, a.z) - kFoot, b, std::min(b.g, b.z) - kFoot);
        }
    };
    // where there is room for arches, and how many
    double from = -1, to = -1, room = 0;
    for (double s = 0; s <= len; s += 2) {
        const At p = at(s);
        if (p.z - p.g < kLeast) continue;
        if (from < 0) from = s;
        to = s;
        room = std::max(room, p.z - p.g);
    }
    const double pitch = std::clamp(room * 1.45, 7.0, 18.0);
    const int bays = from < 0 ? 0 : int(std::floor((to - from) / pitch + 0.35));
    if (bays < 1) from = to = len;
    solid(0, from);
    const double bay = bays ? (to - from) / bays : 0, pier = std::clamp(bay * 0.24, 1.4, 4.0), w = bay - pier;
    const int arc = close ? 18 : 8;
    for (int b = 0; b < bays; ++b) {
        const double s0 = from + b * bay, mids = s0 + bay / 2, a0 = mids - w / 2, a1 = mids + w / 2;
        solid(s0, a0);
        solid(a1, s0 + bay);
        const At top = at(mids);
        const double low = std::min({at(a0).g, at(a1).g, top.g}) - kFoot, rise = std::min(w / 2, top.z - kCrown - top.g - 0.4), spring = top.z - kCrown - rise;
        struct Rim { At p; double z; V3 in; };
        std::vector<Rim> rim;
        const obj::Pt dir{top.n[1], -top.n[0]};
        for (int k = 0; k <= arc; ++k) {
            const double t = 3.14159265358979 * (1 - double(k) / arc), x = std::cos(t), y = std::sin(t);
            rim.push_back({at(mids + x * w / 2), spring + rise * y, obj::unit({-dir[0] * x / (w / 2), -dir[1] * x / (w / 2), -y / rise})});
        }
        for (int k = 0; k < arc; ++k) {
            const Rim &p = rim[size_t(k)], &q = rim[size_t(k) + 1];
            faces(p.p, p.z, q.p, q.z);
            obj::Part& part = m.part(mat);  // the vault
            const uint32_t i = uint32_t(part.pos.size());
            const double u0 = w * k / arc, u1 = w * (k + 1) / arc;
            const Rgb dim{wall[0] * 0.85f, wall[1] * 0.85f, wall[2] * 0.85f};
            m.vert(part, point(p.p, -half, p.z), p.in, dim, {0, u0}); m.vert(part, point(p.p, half, p.z), p.in, dim, {2 * half, u0});
            m.vert(part, point(q.p, half, q.z), q.in, dim, {2 * half, u1}); m.vert(part, point(q.p, -half, q.z), q.in, dim, {0, u1});
            part.idx.insert(part.idx.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
            if (close) for (const double side : {1.0, -1.0}) {  // voussoirs: a raised ring round the opening
                const double y = half * side, o = y + 0.1 * side, t = 0.55;
                const V3 a{point(p.p, o, p.z)}, d{point(q.p, o, q.z)}, e = obj::add(d, obj::mul(q.in, -t)), f = obj::add(a, obj::mul(p.in, -t));
                if (side < 0) m.quad(mat, a, d, e, f, pale);
                else m.quad(mat, d, a, f, e, pale);
                const V3 g = point(p.p, y, p.z), h = point(q.p, y, q.z);
                if (side < 0) m.quad(mat, g, h, d, a, pale);
                else m.quad(mat, h, g, a, d, pale);
                const V3 k0 = obj::add(g, obj::mul(p.in, -t)), k1 = obj::add(h, obj::mul(q.in, -t));
                if (side < 0) m.quad(mat, f, e, k1, k0, pale);
                else m.quad(mat, e, f, k0, k1, pale);
            }
        }
        for (const bool end : {false, true}) {  // the sides of the piers under the vault
            const Rim& e = end ? rim.back() : rim.front();
            if (e.z <= low) continue;
            if (end) m.quad(mat, point(e.p, half, low), point(e.p, -half, low), point(e.p, -half, e.z), point(e.p, half, e.z), wall);
            else m.quad(mat, point(e.p, -half, low), point(e.p, half, low), point(e.p, half, e.z), point(e.p, -half, e.z), wall);
        }
        if (b > 0) {  // buttresses, round as a tower, up to a balcony at the deck
            const At p = at(s0);
            const double rad = pier * 0.46;
            for (const double side : {1.0, -1.0}) {
                const V3 foot = point(p, side * half, p.g - kFoot), head = point(p, side * half, p.z + 0.05);
                m.column(mat, foot, head, rad * 1.06, rad, wall, close ? 18 : 8, true);
                if (m.columns) m.columns->push_back({foot[0], foot[1], rad});
                if (close) m.column(mat, point(p, side * half, p.z - 0.25), point(p, side * half, p.z + 0.06), rad + 0.18, rad + 0.18, pale, 18, true);
            }
        }
    }
    solid(to, len);
    // the deck, a string course under it and the parapets
    fences::sweep(m, "stone_paving", mid, {{half, 0}, {-half, 0}}, deck, false);
    for (const double side : {1.0, -1.0}) {
        std::vector<obj::Pt> sec = {{half - 0.34, 0}, {half - 0.34, 1.0}, {half - 0.40, 1.0}, {half - 0.40, 1.12}, {half + 0.06, 1.12}, {half + 0.06, 1.0}, {half, 1.0}, {half, 0.0}, {half + 0.14, 0.0}, {half + 0.14, -0.24}, {half, -0.3}};
        if (!close) sec = {{half - 0.34, 0}, {half - 0.34, 1.12}, {half, 1.12}, {half, 0}};
        for (auto& q : sec) q[0] *= side;
        if (side > 0) std::reverse(sec.begin(), sec.end());
        fences::sweep(m, mat, mid, sec, pale);
    }
}
void plainDeck(obj::Mesh& m, DemCache& dem, const RoadPiece& r) {
    const auto [mid, len] = deckOf(dem, r, 0.3);
    const double half = r.width / 2;
    if (len >= 1) fences::sweep(m, "concrete", mid, {{half, -1.2}, {half, 0}, {-half, 0}, {-half, -1.2}, {half, -1.2}}, {0.62f, 0.61f, 0.58f});
}
void span(obj::Mesh& m, DemCache& dem, const RoadPiece& r, const structures::Under& under, bool close) {
    if (arched(r.material)) return stoneBridge(m, dem, r, close);
    if (!r.material.empty()) plainDeck(m, dem, r);
    bridge(m, dem, r, under, close);
}

}  // namespace

structures::Under structures::Under::load(const Workspace& ws) {
    Under out;
    const VectorFile db(ws.db());
    if (!db) return out;
    OGRLayer* streets = db.table("road_segments");
    if (!streets) streets = db.table("osm_roads");
    for (OGRLayer* l : {streets, db.table("osm_railways")}) {
        if (!l) continue;
        for (auto& f : *l) {
            OGRGeometry* g = f->GetGeometryRef();
            const std::string tunnel = text(f.get(), "tunnel");
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString || (!tunnel.empty() && tunnel != "no")) continue;
            if (l != streets && std::atoi(text(f.get(), "layer").c_str()) < 0) continue;
            std::vector<Pt2> line = pointsOf(g->toLineString());
            const double tracks = std::max(1, std::atoi(text(f.get(), "tracks").c_str()));
            out.add(line, l != streets ? 2.15 * (tracks - 1) + 2.6 : std::clamp(number(f.get(), "width", 6), 1.0, 40.0) / 2);
        }
    }
    return out;
}

std::string structures::pillarsInWater(const std::vector<std::array<double, 3>>& columns, DemCache& dem, const Projector& proj) {
    std::vector<waterside::Standing> feet;
    for (const auto& c : columns) feet.push_back({c[0], c[1], c[2]});
    return waterside::inWater(feet, dem, proj);
}

int runStructures(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<RoadPiece> roads;
    std::vector<Portal> portals;
    std::vector<int> portalRoad;
    structures::TunnelEnds ends;
    structures::Under under;
    Sampler sampler(ws);
    DemCache dem(sampler);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "roads");  // (what the roads layer leaves out)
    {
        const VectorFile db(ws.db());
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        // bridges of the curated streets (build step roadnet) when the workspace has them: that is what the roads layer draws
        OGRLayer* curated = db.table("road_segments");
        const bool built = db.table("tunnel_parts") != nullptr;  // the layer tunnels draws them whole, with their mouths
        for (OGRLayer* l : {db.table("osm_roads"), curated}) {
            if (!l || l->GetLayerDefn()->GetFieldIndex("bridge") < 0) continue;
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
                const std::string br = text(f.get(), "bridge"), tu = text(f.get(), "tunnel");
                if (br.empty() && tu.empty()) {
                    under.add(pointsOf(g->toLineString()), std::clamp(number(f.get(), "width", 6), 1.0, 40.0) / 2);
                    if (l == curated) continue;
                    const std::string layer = text(f.get(), "layer");
                    if (layer.empty() || std::atoi(layer.c_str()) >= 0) {
                        const OGRLineString* ls = g->toLineString();
                        if (ls->getNumPoints() >= 2)
                            ends.addSurface({{ls->getX(0), ls->getY(0)},
                                             {ls->getX(ls->getNumPoints() - 1), ls->getY(ls->getNumPoints() - 1)}});
                    }
                    continue;
                }
                if (curated && (l == curated) != !br.empty()) continue;
                if (built && !tu.empty()) continue;
                // building passages and culverts are not tunnels through the ground
                if (!tu.empty() && (tu == "building_passage" || tu == "culvert" || tu == "avalanche_protector")) continue;
                RoadPiece r;
                r.osmId = text(f.get(), "osm_id");
                r.highway = text(f.get(), "highway");
                r.name = text(f.get(), "name");
                r.kind = br.empty() ? "tunnel" : "bridge";
                r.width = std::clamp(number(f.get(), "width", 6), 2.0, 40.0);
                r.line = pointsOf(g->toLineString());
                if (r.line.size() < 2) continue;
                // footways and paths through tunnels are mostly underpasses: portals only for roads
                if (r.kind == "tunnel") {
                    static const std::set<std::string> foot = {"footway", "path", "cycleway", "steps", "pedestrian", "corridor"};
                    if (foot.count(r.highway)) continue;
                    ends.add(r.line);
                    roads.push_back(std::move(r));
                    continue;
                }
                for (auto& piece : replaced.outside(r.line)) {
                    RoadPiece part = r;
                    part.span = structures::Span::of(r.line, piece);
                    if (l == curated) {
                        part.span.lift0 = number(f.get(), "lift0", 0);
                        part.span.lift1 = number(f.get(), "lift1", 0);
                    }
                    part.line = std::move(piece);
                    roads.push_back(std::move(part));
                }
            }
        }
        if (OGRLayer* others = db.table("bridges"))  // build step forms: no street layer draws these
            for (auto& f : *others) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
                RoadPiece r;
                r.osmId = text(f.get(), "osm_id");
                r.highway = "footway";
                r.name = text(f.get(), "name");
                r.kind = "bridge";
                r.material = text(f.get(), "material");
                if (r.material.empty()) r.material = "other";
                r.width = std::clamp(number(f.get(), "width", 4), 2.0, 40.0);
                std::istringstream heights(text(f.get(), "deck"));
                for (double z; heights >> z;) r.deck.push_back(z);
                r.line = pointsOf(g->toLineString());
                if (r.line.size() < 2 || replaced.covers(r.line[r.line.size() / 2])) continue;
                r.span = structures::Span::of(r.line, r.line);
                roads.push_back(std::move(r));
            }
        if (OGRLayer* rails = db.table("osm_railways"))
            for (auto& f : *rails) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString || !text(f.get(), "tunnel").empty() || !text(f.get(), "bridge").empty()) continue;
                std::vector<Pt2> line = pointsOf(g->toLineString());
                under.add(line, 2.2 * std::max(1, std::atoi(text(f.get(), "tracks").c_str())));
            }
    }
    for (int ri = 0; ri < int(roads.size()); ++ri) {
        const RoadPiece& r = roads[ri];
        if (r.kind != "tunnel") continue;
        for (auto& p : structures::portalsAt(r.line, r.width / 2 + 1.0, r.width > 8 ? 7.0 : 6.0, dem, &ends)) {
            if (replaced.covers(p.p)) continue;
            portals.push_back(p);
            portalRoad.push_back(ri);
        }
    }
    std::vector<int> bridgeIdx;
    for (int i = 0; i < int(roads.size()); ++i)
        if (roads[i].kind == "bridge") bridgeIdx.push_back(i);
    const size_t nB = bridgeIdx.size();
    if (nB + portals.size() == 0) {
        fs::remove_all(fs::absolute(o.out) / "structures");
        std::printf("structures: no road bridges or tunnels in the workspace, layer not written\n");
        return 0;
    }
    std::vector<std::string> inWater(roads.size());
    if (sampler.hasWater()) {
        const Projector proj(ws);
        for (const int i : bridgeIdx) {
            const auto& L = roads[size_t(i)].line;
            bool wet = false;  // (drawing a bridge to know its piers takes a while)
            for (size_t k = 1; k < L.size() && !wet; ++k)
                for (double t = 0; t <= 1 && !wet; t += 5 / std::max(5.0, std::hypot(L[k][0] - L[k - 1][0], L[k][1] - L[k - 1][1])))
                    wet = std::isfinite(dem.waterLevel(L[k - 1][0] + (L[k][0] - L[k - 1][0]) * t, L[k - 1][1] + (L[k][1] - L[k - 1][1]) * t));
            if (!wet) continue;
            obj::Mesh m;
            std::vector<std::array<double, 3>> columns;
            m.columns = &columns;
            span(m, dem, roads[size_t(i)], under, false);
            inWater[size_t(i)] = structures::pillarsInWater(columns, dem, proj);
        }
    }
    obj::LayerSpec spec;
    spec.layer = "structures";
    spec.schemaId = "structures";
    spec.className = "structure";
    spec.label = "structure";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = nB + portals.size();
    spec.anchor = [&](size_t i) {
        if (i < nB) { const auto& L = roads[bridgeIdx[i]].line; return L[L.size() / 2]; }
        return portals[i - nB].p;
    };
    spec.featureOf = [&](size_t i) { return i < nB ? bridgeIdx[i] : portalRoad[i - nB]; };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        if (i < nB) span(m, dem, roads[bridgeIdx[i]], under, false);
        else structures::portal(m, portals[i - nB]);
    };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) {
        if (i < nB) span(m, dem, roads[bridgeIdx[i]], under, true);
        else structures::portal(m, portals[i - nB], true);
    };
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.textureDir = o.textures;
    if (!o.textures.empty() && fs::exists(o.textures / "roads/concrete.jpg")) spec.textures["concrete"] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 3.0, 0.9};
    if (!o.textures.empty())
        for (const auto& [name, t] : plots::textures(o.textures, {"stone", "brick", "stone_paving"})) spec.textures[name] = t;
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"structure", {{"type", "STRING"}, {"description", "bridge (piers and parapets) or tunnel (portal)"}}},
                       {"highway", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}},
                       {"in_water", {{"type", "STRING"}, {"description", waterside::kInWaterMeaning}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, hw, names, water;
        for (int r : rows) {
            ids.push_back(roads[r].osmId); kinds.push_back(roads[r].kind); hw.push_back(roads[r].highway);
            names.push_back(roads[r].name);
            water.push_back(inWater[size_t(r)]);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"structure", g.stringColumn(kinds)}, {"highway", g.stringColumn(hw)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        if (obj::anyText(water)) p["in_water"] = g.stringColumn(water);
        return p;
    };
    spec.extras = {{"road_bridges", nB}, {"tunnel_portals", portals.size()},
                   {"credits", json::array({"Bridges and tunnels: OpenStreetMap contributors, ODbL; models procedural; textures Poly Haven, CC0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("structures: %zu road bridges (piers, parapets), %zu tunnel portals; %zu tiles, %.2f M triangles; %.1fs\n",
                nB, portals.size(), r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
