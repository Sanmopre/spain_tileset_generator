// tiler plots: what closes the plots of houses, flats, workshops, schools and farms: walls, railings, fences, hedges and
// gates along the plot lines of the cadastre (the build step plots, which decides where and what; barriers mapped in OSM are the
// layer barriers).
//
// A border is a line on the ground with its plot on the left. Close up (detailError) railings get all their bars, meshes their
// wires and hedges their leaves; from further away stand the walls, posts, rails and the body of the hedge.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "landmarks.hpp"
#include "plots.hpp"

namespace st {

namespace {

using obj::Mesh;
using obj::Pt;
using obj::Rgb;
using obj::V3;

struct Border {
    std::string id, ref, side, use, kind, style, piece;
    double height = 1.8, tint = 0;
    std::vector<Pt> c;               // at most kStep apart
    std::vector<double> s, ground;   // metres along, height of the ground
    double length() const { return s.back(); }
};
constexpr double kStep = 2.0;
constexpr double kPillar = 0.17;     // half width

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : fallback;
}

struct Spot { Pt p, dir; double z; };
Spot at(const Border& b, double s) {
    size_t i = size_t(std::upper_bound(b.s.begin(), b.s.end(), s) - b.s.begin());
    i = std::clamp<size_t>(i, 1, b.s.size() - 1) - 1;
    const double d = b.s[i + 1] - b.s[i], f = std::clamp((s - b.s[i]) / d, 0.0, 1.0);
    const Pt &p = b.c[i], &q = b.c[i + 1];
    return {{p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f}, {(q[0] - p[0]) / d, (q[1] - p[1]) / d}, b.ground[i] + (b.ground[i + 1] - b.ground[i]) * f};
}
// The line between two stations with its bends, and its ground.
std::pair<std::vector<Pt>, std::vector<double>> part(const Border& b, double s0, double s1) {
    const Spot a = at(b, s0), e = at(b, s1);
    std::vector<Pt> l{a.p};
    std::vector<double> g{a.z};
    for (size_t i = 0; i < b.s.size(); ++i)
        if (b.s[i] > s0 + 0.02 && b.s[i] < s1 - 0.02) l.push_back(b.c[i]), g.push_back(b.ground[i]);
    l.push_back(e.p); g.push_back(e.z);
    return {l, g};
}
void strip(Mesh& m, const Border& b, const std::string& mat, double s0, double s1, double lo, double hi, double t, const Rgb& c) {
    if (s1 - s0 < 0.02) return;
    auto [l, g] = part(b, s0, s1);
    std::vector<double> z0 = g, z1 = g;
    for (double& z : z0) z += lo;
    for (double& z : z1) z += hi;
    m.wall(mat, l, z0, z1, t, c, s0);
}
void rail(Mesh& m, const Border& b, const std::string& mat, double s0, double s1, double h, double r, const Rgb& c, int sides = 4) {
    if (s1 - s0 < 0.02) return;
    auto [l, g] = part(b, s0, s1);
    std::vector<V3> line;
    for (size_t i = 0; i < l.size(); ++i) line.push_back({l[i][0], l[i][1], g[i] + h});
    m.tube(mat, line, r, c, sides);
}
void upright(Mesh& m, const Border& b, const std::string& mat, double s, double lo, double hi, double r, const Rgb& c, int sides) {
    const Spot q = at(b, s);
    if (sides == 4) m.beam(mat, {q.p[0], q.p[1], q.z + lo}, {q.p[0], q.p[1], q.z + hi}, r, r, c);
    else m.tube(mat, {{q.p[0], q.p[1], q.z + lo}, {q.p[0], q.p[1], q.z + hi}}, r, c, sides);
}

struct Look { std::string mat; Rgb wall, cap, metal; };
Look lookOf(const Border& b) {
    static const Rgb plasters[] = {{0.98f, 0.97f, 0.93f}, {0.95f, 0.88f, 0.74f}, {0.93f, 0.80f, 0.62f}, {0.90f, 0.86f, 0.80f}, {0.88f, 0.70f, 0.56f}};
    static const Rgb metals[] = {{0.03f, 0.03f, 0.035f}, {0.04f, 0.10f, 0.06f}, {0.80f, 0.80f, 0.78f}, {0.14f, 0.07f, 0.04f}, {0.16f, 0.17f, 0.18f}};
    const int k = int(b.tint * 997);
    Look l;
    l.metal = metals[k % 5];
    l.cap = {0.72f, 0.69f, 0.63f};
    if (b.style == "stone" || (b.side == "front" && k % 7 < 3 && b.use != "industry")) l.mat = "stone", l.wall = {0.92f, 0.88f, 0.82f};
    else if (b.use == "industry" || b.style == "wall_mesh") l.mat = "concrete", l.wall = {0.85f, 0.84f, 0.80f};
    else l.mat = "plaster", l.wall = plasters[k % 5];
    return l;
}

void pillar(Mesh& m, const Border& b, const Look& l, double s, double h, double half = kPillar) {
    const Spot q = at(b, s);
    m.box(l.mat, {q.p[0], q.p[1], q.z - 0.4}, q.dir, half, half, h + 0.4, l.wall);
    m.box("concrete", {q.p[0], q.p[1], q.z + h}, q.dir, half + 0.04, half + 0.04, 0.07, l.cap, true);
}
// Places of the posts between two ends, not more than `gap` apart.
std::vector<double> posts(double s0, double s1, double gap) {
    const int n = std::max(1, int(std::ceil((s1 - s0) / gap)));
    std::vector<double> out;
    for (int i = 0; i <= n; ++i) out.push_back(s0 + (s1 - s0) * i / n);
    return out;
}

// Upright bars between two rails; `detail`: the ones that show from nearby only (three of four).
void bars(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    const int n = std::max(1, int(std::round((s1 - s0) / 0.12)));
    for (int i = 1; i < n; ++i)
        if ((i % 4 != 0) == detail) upright(m, b, "painted_metal", s0 + (s1 - s0) * i / n, lo, hi, 0.009, c, 3);
}
void railing(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    if (!detail) {
        rail(m, b, "painted_metal", s0, s1, lo, 0.02, c);
        rail(m, b, "painted_metal", s0, s1, hi - 0.10, 0.02, c);
    }
    bars(m, b, s0, s1, lo, hi, c, detail);
}
// Welded mesh on steel posts.
void mesh(Mesh& m, const Border& b, double s0, double s1, double lo, double hi, const Rgb& c, bool detail) {
    if (detail) {
        for (double h = lo; h <= hi + 1e-6; h += 0.20) rail(m, b, "painted_metal", s0, s1, h, 0.0025, c, 3);
        const int n = int((s1 - s0) / 0.10);
        for (int i = 1; i < n; ++i) upright(m, b, "painted_metal", s0 + (s1 - s0) * i / n, lo, hi, 0.002, c, 3);
        return;
    }
    strip(m, b, "wire_mesh", s0, s1, lo, hi, 0.003, c);
    rail(m, b, "painted_metal", s0, s1, hi, 0.012, c, 3);
    for (const double s : posts(s0 + 0.03, s1 - 0.03, 2.6)) upright(m, b, "painted_metal", s, -0.3, hi + 0.04, 0.024, c, 6);
}

// Hedge: a body with an uneven surface; close up tufts of leaves stand out of it.
constexpr double kHedge = 0.27;  // half thickness
double lump(double s, double h, double seed) {
    return 0.5 * std::sin(s * 2.3 + seed) * std::cos(h * 3.1 + seed * 2) + 0.3 * std::sin(s * 5.9 + h * 4.7 + seed * 5) + 0.2 * std::sin(s * 11.0 - h * 9.0 + seed * 3);
}
Rgb leaf(const Border& b, double shade) {
    const float v = float(shade), k = float(b.tint);
    return {(0.085f + 0.065f * k) * v, (0.165f + 0.06f * k) * v, (0.065f + 0.02f * k) * v};  // (the picture halves it)
}
void hedge(Mesh& m, const Border& b, double s0, double s1, bool detail) {
    const double h = b.height, seed = b.tint * 40;
    if (detail) {
        uint32_t r = uint32_t(b.tint * 4e9) + uint32_t(s0 * 977);
        auto rnd = [&] { r = r * 1664525u + 1013904223u; return double(r >> 8) / double(1u << 24); };
        auto tuft = [&](double s, double side, double z) {
            const Spot q = at(b, s);
            const V3 p{q.p[0] - q.dir[1] * side, q.p[1] + q.dir[0] * side, q.z + z};
            const double a = rnd() * 6.2832, k = 0.8 + 0.5 * rnd();
            const double tilt = 1.2 * (rnd() - 0.5);
            m.placed[0].push_back({p, {std::sin(tilt / 2) * std::cos(a / 2), std::sin(tilt / 2) * std::sin(a / 2), std::cos(tilt / 2) * std::sin(a / 2), std::cos(tilt / 2) * std::cos(a / 2)}, {k, k, k}, m.feature});
        };
        const int n = int((s1 - s0) * h * 2 * 10);
        for (int i = 0; i < n; ++i) tuft(s0 + (s1 - s0) * rnd(), (i % 2 ? 1 : -1) * (kHedge - 0.03), 0.1 + (h - 0.15) * rnd());
        const int top = int((s1 - s0) * 2 * kHedge * 16);
        for (int i = 0; i < top; ++i) tuft(s0 + (s1 - s0) * rnd(), (2 * rnd() - 1) * kHedge, h - 0.03);
        return;
    }
    // a grid around the cross-section, one ring every 0.4 m
    obj::Part& p = m.part("vegetation");
    const int n = std::max(1, int(std::ceil((s1 - s0) / 0.4)));
    const double prof[][2] = {{1, -0.1}, {1, 0.25}, {1, 0.5}, {1, 0.75}, {0.95, 0.94}, {0.6, 1.0}, {0, 1.02}, {-0.6, 1.0}, {-0.95, 0.94}, {-1, 0.75}, {-1, 0.5}, {-1, 0.25}, {-1, -0.1}};
    constexpr int k = 13;
    const uint32_t base = uint32_t(p.pos.size());
    double around[k] = {0};             // along the cross-section, for the picture
    for (int j = 1; j < k; ++j) around[j] = around[j - 1] + std::hypot((prof[j][0] - prof[j - 1][0]) * kHedge, (prof[j][1] - prof[j - 1][1]) * h);
    for (int i = 0; i <= n; ++i) {
        const double s = s0 + (s1 - s0) * i / n;
        const Spot q = at(b, s);
        const Pt left{-q.dir[1], q.dir[0]};
        for (int j = 0; j < k; ++j) {
            const double w = prof[j][0], z = prof[j][1] * h, out = kHedge + 0.05 * lump(b.s[0] + s, z, seed + (w > 0 ? 0 : 9));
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
// A sprig of sixteen leaves around the origin.
obj::Part sprig() {
    Mesh m;
    uint32_t r = 5;
    auto rnd = [&] { r = r * 1664525u + 1013904223u; return double(r >> 8) / double(1u << 24); };
    for (int i = 0; i < 16; ++i) {
        const double a = rnd() * 6.2832, e = std::asin(2 * rnd() - 1), l = 0.045 + 0.04 * rnd(), d = 0.02 + 0.08 * rnd();
        const V3 o{std::cos(a) * std::cos(e), std::sin(a) * std::cos(e), std::sin(e)}, c = obj::mul(o, d);
        const V3 along = obj::unit(obj::add(o, {rnd() - 0.5, rnd() - 0.5, rnd() * 0.8})), side = obj::unit(obj::cross(along, {rnd() - 0.5, rnd() - 0.5, 1}));
        const float v = float(0.7 + 0.6 * rnd());
        const Rgb g{0.17f * v, 0.32f * v, 0.11f * v};
        const V3 p0 = c, p1 = obj::add(obj::add(c, obj::mul(along, l * 0.5)), obj::mul(side, l * 0.28)), p2 = obj::add(c, obj::mul(along, l)),
                 p3 = obj::add(obj::add(c, obj::mul(along, l * 0.5)), obj::mul(side, -l * 0.28));
        m.quad("vegetation", p0, p1, p2, p3, g);
        m.quad("vegetation", p3, p2, p1, p0, g);
    }
    return m.parts().at("vegetation");
}

void gate(Mesh& m, const Border& b, const Look& l, bool detail) {
    const double n = b.length(), h = std::min(b.height, 2.2) - 0.05;
    double z = -1e300;
    for (const double g : b.ground) z = std::max(z, g);
    Border flat = b;                                    // a gate is level: on the higher end of its opening
    for (double& g : flat.ground) g = z;
    const bool car = b.piece == "car_gate", wood = b.use == "farm";
    const bool solid = !wood && (b.style == "wall" || b.style == "sheet" || b.style == "stone" || (b.style.starts_with("wall_hedge") && b.tint < 0.7));
    const double s0 = 0.03, s1 = n - 0.03, lo = 0.07;
    const std::string mat = wood ? "wood" : "painted_metal";
    const Rgb c = wood ? Rgb{0.42f, 0.30f, 0.20f} : l.metal;
    if (detail) {
        if (!solid && !wood) bars(m, flat, s0, s1, lo, h, c, true);
        if (!car) {  // the handle
            const Spot q = at(flat, s1 - 0.10);
            for (const double side : {-0.055, 0.055})
                m.box("steel", {q.p[0] - q.dir[1] * side, q.p[1] + q.dir[0] * side, z + 1.0}, q.dir, 0.06, 0.01, 0.022, {0.7f, 0.7f, 0.7f}, true);
        }
        return;
    }
    for (const double s : {s0 + 0.025, s1 - 0.025}) upright(m, flat, mat, s, lo, h, 0.025, c, 4);
    for (const double y : {lo + 0.025, h - 0.025}) rail(m, flat, mat, s0, s1, y, 0.032, c);
    if (wood) {
        for (double y = lo + 0.3; y < h - 0.15; y += 0.28) rail(m, flat, mat, s0, s1, y, 0.035, c);
        return;
    }
    if (solid) {  // slats
        const int k = int((h - lo - 0.1) / 0.14);
        for (int i = 0; i < k; ++i) strip(m, flat, mat, s0 + 0.04, s1 - 0.04, lo + 0.055 + i * 0.14, lo + 0.055 + i * 0.14 + 0.132, 0.012, c);
    } else {
        strip(m, flat, mat, s0 + 0.04, s1 - 0.04, lo + 0.04, lo + 0.45, 0.008, c);
        bars(m, flat, s0, s1, lo, h, c, false);
    }
}

void emit(const Border& b, double s0, double s1, Mesh& m, bool detail) {
    const Look l = lookOf(b);
    const double h = b.height, n = b.length();
    if (b.piece == "hedge") return hedge(m, b, s0, s1, detail);
    if (b.piece != "run") return gate(m, b, l, detail);
    const std::string& k = b.style;
    const bool walled = k == "wall" || k.starts_with("wall_");
    if (walled && n < 0.6) {  // between two gates
        if (!detail) pillar(m, b, l, n / 2, h, std::min(kPillar, n / 2));
        return;
    }
    // pillars at both ends and in between (not in the middle of long plain walls)
    const bool pillars = walled && b.side == "front" && k != "wall_mesh";
    const std::vector<double> at0 = pillars ? posts(kPillar, n - kPillar, k == "wall" ? 7.0 : 3.4) : std::vector<double>{};
    if (pillars && !detail)
        for (const double s : at0)
            if (s >= s0 && (s < s1 || (s1 == n && s <= s1))) pillar(m, b, l, s, h);
    // a function for every bay between two pillars, or for the whole piece
    auto bays = [&](auto fn) {
        if (!pillars) return fn(s0, s1);
        for (size_t i = 0; i + 1 < at0.size(); ++i) {
            const double a = std::max(at0[i] + kPillar, s0), e = std::min(at0[i + 1] - kPillar, s1);
            if (e - a > 0.05) fn(a, e);
        }
    };
    if (walled) {
        const double low = k == "wall" ? h - 0.06 : k == "wall_mesh" ? std::min(1.0, h - 0.7) : k == "wall_hedge" ? 0.9 : 0.75;
        if (!detail) {
            strip(m, b, l.mat, s0, s1, -0.4, low, 0.10, l.wall);
            bays([&](double a, double e) { strip(m, b, "concrete", a, e, low, low + 0.05, 0.13, l.cap); });
        }
        if (k == "wall_railing") bays([&](double a, double e) { railing(m, b, a, e, low + 0.12, h - 0.05, l.metal, detail); });
        if (k == "wall_mesh") mesh(m, b, s0, s1, low + 0.07, h, {0.10f, 0.22f, 0.14f}, detail);
    } else if (k.starts_with("railing")) {
        if (!detail) {
            strip(m, b, "concrete", s0, s1, -0.3, 0.12, 0.09, l.cap);
            for (const double s : posts(0.04, n - 0.04, 2.5))
                if (s >= s0 && s <= s1) upright(m, b, "painted_metal", s, 0.1, h, 0.03, l.metal, 4);
        }
        railing(m, b, s0, s1, 0.22, h - 0.02, l.metal, detail);
    } else if (k.starts_with("mesh")) {
        mesh(m, b, s0, s1, 0.05, h, {0.10f, 0.22f, 0.14f}, detail);
    } else if (k == "sheet") {
        if (detail) return;
        strip(m, b, "metal_sheet", s0, s1, 0.05, h, 0.015, {0.45f, 0.50f, 0.50f});
        for (const double s : posts(0.05, n - 0.05, 2.5))
            if (s >= s0 && s <= s1) upright(m, b, "steel", s, -0.3, h + 0.05, 0.04, {0.45f, 0.46f, 0.46f}, 4);
    } else if (k == "stone") {
        if (!detail) strip(m, b, "stone", s0, s1, -0.3, h, 0.24, l.wall);
    } else {  // wood_mesh: timber posts with wires
        if (!detail)
            for (const double s : posts(0.06, n - 0.06, 3.0))
                if (s >= s0 && s <= s1) {
                    const Spot q = at(b, s);
                    m.column("wood", {q.p[0], q.p[1], q.z - 0.3}, {q.p[0], q.p[1], q.z + h}, 0.05, 0.045, {0.40f, 0.31f, 0.23f}, 7);
                }
        const int wires = 5;
        for (int i = 0; i < wires; ++i)
            if ((i % 2 == 1) == detail) rail(m, b, "steel", s0, s1, 0.18 + (h - 0.25) * i / (wires - 1), detail ? 0.002 : 0.004, {0.5f, 0.5f, 0.5f}, 3);
    }
}

}  // namespace

int runPlots(const PlotsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<Border> all;
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::map<std::string, size_t> perStyle;
    double metres = 0;
    {
        GDALDataset* db = GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("plot_borders");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "plots");
            std::printf("plots: no plot_borders (build step plots, needs the plots of the cadastre), layer not written\n");
            return 0;
        }
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "plots");
        for (auto& f : *l) {
            const OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
            const OGRLineString* whole = g->toLineString();
            std::vector<Pt> line;
            for (int i = 0; i < whole->getNumPoints(); ++i) line.push_back({whole->getX(i), whole->getY(i)});
            Border b;
            b.id = text(f.get(), "id"); b.ref = text(f.get(), "ref"); b.side = text(f.get(), "side"); b.use = text(f.get(), "use");
            b.kind = text(f.get(), "barrier"); b.style = text(f.get(), "style"); b.piece = text(f.get(), "piece");
            b.height = number(f.get(), "height", 1.8); b.tint = number(f.get(), "tint", 0.5);
            const auto pieces = replaced.outside(line);
            if (b.piece != "run" && b.piece != "hedge" && (pieces.size() != 1 || pieces[0].size() != line.size())) continue;  // no half gates
            for (const auto& piece : pieces) {
                Border q = b;
                for (const Pt& p : piece) {
                    if (!q.c.empty()) {
                        const Pt a = q.c.back();
                        const double d = std::hypot(p[0] - a[0], p[1] - a[1]);
                        if (d < 0.02) continue;
                        const int k = int(std::ceil(d / kStep));
                        for (int j = 1; j < k; ++j) q.c.push_back({a[0] + (p[0] - a[0]) * j / k, a[1] + (p[1] - a[1]) * j / k});
                    }
                    q.c.push_back(p);
                }
                if (q.c.size() < 2) continue;
                bool ok = true;
                double s = 0;
                for (size_t i = 0; i < q.c.size() && ok; ++i) {
                    if (i) s += std::hypot(q.c[i][0] - q.c[i - 1][0], q.c[i][1] - q.c[i - 1][1]);
                    q.s.push_back(s);
                    q.ground.push_back(dem.ell(q.c[i][0], q.c[i][1]));
                    ok = std::isfinite(q.ground.back());
                }
                if (!ok) continue;
                metres += b.piece == "hedge" ? 0 : s;
                ++perStyle[b.piece == "run" ? b.style : b.piece];
                all.push_back(std::move(q));
            }
        }
        GDALClose(db);
    }
    struct Item { int border; double s0, s1; };
    std::vector<Item> items;
    for (int i = 0; i < int(all.size()); ++i) {
        const double n = all[size_t(i)].length();
        const int k = std::max(1, int(std::ceil(n / 60)));
        for (int j = 0; j < k; ++j) items.push_back({i, n * j / k, j + 1 == k ? n : n * (j + 1) / k});
    }
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "plots");
        std::printf("plots: no closed plots in the workspace, layer not written\n");
        return 0;
    }
    obj::LayerSpec spec;
    spec.layer = "plots";
    spec.schemaId = "plots";
    spec.className = "plot_border";
    spec.label = "plot_border";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"plaster", "stone", "concrete", "vegetation"});
    spec.models = {{"sprig", "vegetation", sprig()}};
    spec.anchor = [&](size_t i) { return at(all[size_t(items[i].border)], (items[i].s0 + items[i].s1) / 2).p; };
    spec.featureOf = [&](size_t i) { return items[i].border; };
    spec.emit = [&](size_t i, Mesh& m) { emit(all[size_t(items[i].border)], items[i].s0, items[i].s1, m, false); };
    spec.emitDetail = [&](size_t i, Mesh& m) { emit(all[size_t(items[i].border)], items[i].s0, items[i].s1, m, true); };
    spec.classProps = {{"plot", {{"type", "STRING"}, {"description", "cadastral reference of the plot"}}},
                       {"barrier", {{"type", "STRING"}, {"description", "wall, fence, hedge or gate (estimated: only the line is known)"}}},
                       {"style", {{"type", "STRING"}}},
                       {"use", {{"type", "STRING"}, {"description", "house, terrace, flats, industry, public or farm"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m, estimated"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> refs, kinds, styles, uses;
        std::vector<float> hs;
        for (int r : rows) {
            const Border& b = all[size_t(r)];
            refs.push_back(b.ref); kinds.push_back(b.kind); styles.push_back(b.style); uses.push_back(b.use); hs.push_back(float(b.height));
        }
        return json{{"plot", g.stringColumn(refs)}, {"barrier", g.stringColumn(kinds)}, {"style", g.stringColumn(styles)}, {"use", g.stringColumn(uses)},
                    {"height", g.floatColumn(hs)}};
    };
    json counts = json::object();
    for (auto& [k, n] : perStyle) counts[k] = n;
    spec.extras = {{"borders", all.size()}, {"by_style", counts}, {"credits", json::array({"Plot lines: the cadastre; walls, fences and hedges procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("plots: %zu pieces, %.1f km;", all.size(), metres / 1000);
    for (auto& [k, n] : perStyle) std::printf(" %s %zu;", k.c_str(), n);
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
