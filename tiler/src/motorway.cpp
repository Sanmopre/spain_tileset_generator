// tiler motorway: what stands along motorways, at toll plazas and at petrol stations.
//
// Input: motorway_objects, motorway_lines and motorway_areas (the build step motorway says what stands where, and what the signs say).
// Gantries and arms are put together from models of assets/transport (legs, bays of a girder); panels are lettered here (lettering.hpp).
// Lines become guard rails (a W-beam on posts whose ends go into the ground) and noise barriers (posts and ribbed panels, level in
// every bay). Areas become the roofs of toll plazas and petrol stations: a flat deck with a band that carries the name, and lamps
// underneath that glow at night. Nothing here stands on a carriageway.
//
// Tiles: one item per thing, lines in pieces of 24 m; a property-table row per thing.
#include <cmath>
#include <cstdio>

#include "commands.hpp"
#include "fences.hpp"
#include "industry.hpp"
#include "landmarks.hpp"
#include "lettering.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "street_lighting.hpp"
#include "vectors.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kLeg = 7.62, kGirder = 6.42;  // top of a gantry's leg, lower tubes of its girder, above the road
constexpr double kBay = 4.0;                   // of a noise barrier and between the posts of a guard rail
const std::string kBand = "painted_metal#band", kUnder = "light#canopy";
const Rgb kZinc{0.50f, 0.52f, 0.53f}, kConcrete{0.60f, 0.59f, 0.56f}, kWhite{0.80f, 0.80f, 0.78f}, kRoof{0.42f, 0.42f, 0.41f};

struct Object {
    std::string kind, base;
    Pt p{}, front{}, a{};
    double wide = 1, tall = 1, high = 1, lift = 0, z = 0;
    bool estimated = true;
    std::vector<lettering::Board> signs;
};
struct Area { std::string kind, name, colour; double height = 5, z = 0; bool estimated = false; std::vector<Ring2> rings; Pt middle{}; };
struct Line { std::string kind; double height = 0.75; bool estimated = true; fences::Path path; int tone = 0; };

Pt frontOf(double heading) { const double h = heading * M_PI / 180; return {std::sin(h), std::cos(h)}; }
Pt rightOf(const Pt& f) { return {-f[1], f[0]}; }  // of who reads what has this front
V3 at(const Pt& p, const Pt& r, double x, const Pt& f, double y, double z) { return {p[0] + r[0] * x + f[0] * y, p[1] + r[1] * x + f[1] * y, z}; }

bool inside(const Ring2& r, const Pt& p) {
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        if ((r[i][1] > p[1]) != (r[j][1] > p[1]) && p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
    return in;
}

// Gantry (legs on both sides) or cantilever (one leg at its place, the arm goes to the side that `tall` says).
void girder(obj::Mesh& m, const lettering::Letters& letters, DemCache& dem, const Object& o, bool models) {
    const Pt r = rightOf(o.front);
    const bool arm = o.kind == "cantilever";
    const double x0 = arm ? std::min(0.0, o.tall) : -o.tall / 2, x1 = arm ? std::max(0.0, o.tall) : o.tall / 2;
    const Pt road{o.p[0] + r[0] * (arm ? o.tall : 0), o.p[1] + r[1] * (arm ? o.tall : 0)};
    const double z = std::max(dem.ell(road[0], road[1]), o.z - 0.5);
    if (models) {
        for (const double x : arm ? std::vector<double>{0} : std::vector<double>{x0, x1}) {
            const V3 foot = at(o.p, r, x, o.front, 0, 0);
            const double g = dem.ell(foot[0], foot[1]), w = arm ? 1.35 : 1;
            m.model("gantry_leg", {foot[0], foot[1], g}, o.front, {float(w), float((z + kLeg - g) / kLeg), float(w)});
        }
        const double a = x0 + (arm && o.tall > 0 ? 0.28 : arm ? 0 : 0.21), b = x1 - (arm && o.tall < 0 ? 0.28 : arm ? 0 : 0.21), l = b - a;
        const int n = std::max(1, int(std::round(l / 2)));
        for (int i = 0; i < n; ++i) m.model("gantry_bay", at(o.p, r, a + l * (i + 0.5) / n, o.front, 0, z + kGirder), o.front, {float(l / n / 2), 1, 1});
    }
    for (const lettering::Board& b : o.signs) {
        letters.draw(m, at(o.p, r, 0, o.front, 0.56, z), o.front, b);
        const int n = std::max(2, int(std::round(b.w / 2.2)) + 1);
        for (int i = 0; i < n; ++i) {
            const double x = b.x - b.w / 2 + 0.35 + (b.w - 0.7) * i / (n - 1), lo = std::min(b.z + 0.05, kGirder - 0.05), hi = std::max(b.z + b.h - 0.05, kGirder + 1.12);
            const V3 c = at(o.p, r, x, o.front, 0.465, z + lo);
            m.box("steel", c, r, 0.035, 0.05, hi - lo, kZinc, true);
        }
    }
}

void sign(obj::Mesh& m, const lettering::Letters& letters, DemCache& dem, const Object& o, bool models) {
    const Pt r = rightOf(o.front);
    double wide = 0, top = 0;
    for (const lettering::Board& b : o.signs) wide = std::max(wide, b.w), top = std::max(top, b.z + b.h);
    if (models)
        for (const double x : wide > 1.3 ? std::vector<double>{-wide / 2 + 0.35, wide / 2 - 0.35} : std::vector<double>{0}) {
            const V3 f = at(o.p, r, x, o.front, -0.125, 0);
            const double g = dem.ell(f[0], f[1]) - 0.4;
            m.model("sign_post", {f[0], f[1], g}, o.front, {1, float(o.z + top - 0.06 - g), 1});
        }
    for (const lettering::Board& b : o.signs) letters.draw(m, {o.p[0], o.p[1], o.z}, o.front, b);
}

// A thing that is long along its front stands level across, but follows the slope of the road.
void lengthwise(obj::Mesh& m, DemCache& dem, const Object& o, double half, double up) {
    const double a = dem.ell(o.p[0] + o.front[0] * half, o.p[1] + o.front[1] * half), b = dem.ell(o.p[0] - o.front[0] * half, o.p[1] - o.front[1] * half);
    const double slope = std::isfinite(a) && std::isfinite(b) ? std::clamp((a - b) / (2 * half), -0.08, 0.08) : 0;
    const double z = std::isfinite(a) && std::isfinite(b) ? (a + b) / 2 + up : o.z + up;
    m.modelAlong(o.kind, {o.p[0], o.p[1], z}, {-o.front[0] * slope, -o.front[1] * slope, 1}, obj::unit({o.front[0], o.front[1], slope}), {float(o.wide), 1, 1});
}

Rgb tone(const std::string& colour) {  // of a panel in letters.jpg, linear
    if (colour == "red") return {0.491f, 0.007f, 0.012f};
    if (colour == "green") return {0.0f, 0.181f, 0.065f};
    if (colour == "orange") return {0.871f, 0.223f, 0.007f};
    if (colour == "yellow") return {0.956f, 0.604f, 0.007f};
    return {0.0f, 0.084f, 0.342f};
}
// Colours of the band by the brand, as drivers know them (no logos).
std::string bandOf(const Area& a) {
    if (a.colour == "toll") return "blue";
    std::string n;
    for (const char c : a.name) n += char(std::tolower(static_cast<unsigned char>(c)));
    for (const auto& [brand, c] : {std::pair{"repsol", "orange"}, {"galp", "orange"}, {"plen", "orange"}, {"cepsa", "red"}, {"moeve", "blue"}, {"avia", "red"}, {"campsa", "red"}, {"petronor", "blue"}, {"shell", "yellow"}, {"bp", "green"}, {"ballenoil", "blue"}, {"carrefour", "blue"}, {"alcampo", "red"}})
        if (n.find(brand) != std::string::npos) return c;
    return std::array{"blue", "green", "red"}[n.size() % 3];
}

// Places under a roof, in rows along its longest side about `along` and `across` m apart: fn(place, direction of the rows, across).
template <typename Fn>
void eachLamp(const Area& a, double along, double across, Fn&& fn) {
    const Ring2& r = a.rings[0];
    double area = 0, l = 0, wide = 0;
    size_t at = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt &p = r[i], &q = r[(i + 1) % r.size()];
        area += p[0] * q[1] - q[0] * p[1];
        if (const double d = std::hypot(q[0] - p[0], q[1] - p[1]); d > l) l = d, at = i;
    }
    if (l < 3) return;
    const Pt &p = r[at], &q = r[(at + 1) % r.size()], u{(q[0] - p[0]) / l, (q[1] - p[1]) / l}, v = area < 0 ? Pt{u[1], -u[0]} : Pt{-u[1], u[0]};
    for (const Pt& c : r) wide = std::max(wide, (c[0] - p[0]) * v[0] + (c[1] - p[1]) * v[1]);
    const int n = std::max(1, int(l / along)), k = std::max(1, int(wide / across));
    for (int x = 0; x < n; ++x)
        for (int y = 0; y < k; ++y) {
            const Pt c{p[0] + u[0] * l * (x + 0.5) / n + v[0] * wide * (y + 0.5) / k, p[1] + u[1] * l * (x + 0.5) / n + v[1] * wide * (y + 0.5) / k};
            if (inside(r, c)) fn(c, u);
        }
}

void canopy(obj::Mesh& m, const lettering::Letters& letters, const Area& a) {
    const bool toll = a.kind == "toll_canopy";
    const double h = toll ? 1.15 : 0.95;
    const std::string colour = bandOf(a);
    std::vector<Ring2> rings = a.rings;
    rings.resize(1);
    Ring2& r = rings[0];
    double area = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) area += r[j][0] * r[i][1] - r[i][0] * r[j][1];
    if (area < 0) std::reverse(r.begin(), r.end());
    plots::flat(m, "metal_sheet", rings, a.z + h - 0.22, kRoof);
    obj::Mesh under;
    under.feature = m.feature;
    plots::flat(under, "painted_metal", rings, a.z, kWhite);
    {   // the same face, seen from below
        const obj::Part& f = under.part("painted_metal");
        obj::Part& o = m.part("painted_metal");
        const uint32_t base = uint32_t(o.pos.size());
        for (const V3& q : f.pos) m.vert(o, q, {0, 0, -1}, kWhite);
        for (size_t i = 0; i + 2 < f.idx.size(); i += 3) o.idx.insert(o.idx.end(), {base + f.idx[i], base + f.idx[i + 2], base + f.idx[i + 1]});
    }
    std::vector<std::pair<double, size_t>> sides;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt p = r[i], q = r[(i + 1) % r.size()];
        const double l = std::hypot(q[0] - p[0], q[1] - p[1]);
        if (l < 0.01) continue;
        auto strip = [&](const std::string& mat, double z0, double z1, const Rgb& c) { m.quad(mat, {p[0], p[1], a.z + z0}, {q[0], q[1], a.z + z0}, {q[0], q[1], a.z + z1}, {p[0], p[1], a.z + z1}, c); };
        strip(kBand, 0, 0.12, kWhite);
        strip(kBand, 0.12, h - 0.10, tone(colour));
        strip(kBand, h - 0.10, h, kWhite);
        const Pt in{-(q[1] - p[1]) / l * 0.12, (q[0] - p[0]) / l * 0.12};  // the parapet behind it
        m.quad(kBand, {p[0], p[1], a.z + h}, {q[0], q[1], a.z + h}, {q[0] + in[0], q[1] + in[1], a.z + h}, {p[0] + in[0], p[1] + in[1], a.z + h}, kWhite);
        m.quad(kBand, {q[0] + in[0], q[1] + in[1], a.z + h - 0.22}, {p[0] + in[0], p[1] + in[1], a.z + h - 0.22}, {p[0] + in[0], p[1] + in[1], a.z + h}, {q[0] + in[0], q[1] + in[1], a.z + h}, kWhite);
        sides.push_back({l, i});
    }
    std::sort(sides.rbegin(), sides.rend());
    if (!a.name.empty())
        for (size_t k = 0; k < std::min<size_t>(sides.size(), 4); ++k) {  // the name on every long side
            const auto [l, i] = sides[k];
            if (l < 5) break;
            const Pt p = r[i], q = r[(i + 1) % r.size()], out{(q[1] - p[1]) / l, -(q[0] - p[0]) / l};
            lettering::Board b;
            b.cap = toll ? 0.62 : 0.46;
            b.w = std::min(l - 0.4, letters.width(a.name, b.cap) + b.cap);
            b.h = h - 0.26;
            b.z = 0.14;
            b.colour = colour;
            b.lines = {a.name};
            letters.draw(m, {(p[0] + q[0]) / 2 + out[0] * 0.045, (p[1] + q[1]) / 2 + out[1] * 0.045, a.z}, out, b, false);
        }
    eachLamp(a, 5.0, 4.5, [&](const Pt& c, const Pt& u) {  // set into the deck
        const Pt v{-u[1], u[0]};
        auto corner = [&](double s, double t, double z) { return V3{c[0] + u[0] * s + v[0] * t, c[1] + u[1] * s + v[1] * t, a.z + z}; };
        m.box("aluminium", corner(0, 0, -0.035), u, 0.36, 0.36, 0.04, {0.6f, 0.6f, 0.6f});
        m.quad(kUnder, corner(-0.30, 0.30, -0.04), corner(0.30, 0.30, -0.04), corner(0.30, -0.30, -0.04), corner(-0.30, -0.30, -0.04), {1, 1, 1});
    });
}

void guardRail(obj::Mesh& m, const Line& l, double s0, double s1, bool close) {
    const fences::Path p = fences::cut(l.path, s0, s1);
    const double h = l.height;
    if (close) fences::sweep(m, "steel", p, {{0.0, h - 0.31}, {0.082, h - 0.275}, {0.082, h - 0.215}, {0.0, h - 0.18}, {0.0, h - 0.13}, {0.082, h - 0.095}, {0.082, h - 0.035}, {0.0, h}, {-0.006, h}, {0.072, h - 0.04}, {0.072, h - 0.09}, {-0.01, h - 0.125},
                                         {-0.01, h - 0.185}, {0.072, h - 0.22}, {0.072, h - 0.27}, {-0.006, h - 0.305}, {0.0, h - 0.31}}, kZinc, false);
    else fences::sweep(m, "steel", p, {{0.0, h - 0.31}, {0.082, h - 0.245}, {0.0, h - 0.155}, {0.082, h - 0.065}, {0.0, h}, {-0.01, h}, {-0.01, h - 0.31}, {0.0, h - 0.31}}, kZinc, false);
    for (double s = std::ceil(s0 / kBay) * kBay; s < s1 - 0.01; s += kBay) {
        const fences::Path q = fences::cut(l.path, s, l.path.s.back() + 0.01);
        const Pt along{q.n[0][1], -q.n[0][0]}, c{q.c[0][0] - q.n[0][0] * 0.12, q.c[0][1] - q.n[0][1] * 0.12};
        m.box("steel", {c[0], c[1], q.z[0] - 0.5}, along, 0.03, 0.05, 0.5 + h - 0.05, kZinc);
        if (close) m.box("steel", {c[0] + q.n[0][0] * 0.075, c[1] + q.n[0][1] * 0.075, q.z[0] + h - 0.26}, along, 0.05, 0.04, 0.2, kZinc, true);
    }
}

void noiseBarrier(obj::Mesh& m, const Line& l, double s0, double s1, bool close) {
    static const std::array<std::array<Rgb, 2>, 4> kTones{{{{{0.16f, 0.24f, 0.13f}, {0.22f, 0.31f, 0.18f}}}, {{{0.42f, 0.38f, 0.29f}, {0.50f, 0.46f, 0.37f}}}, {{{0.22f, 0.27f, 0.31f}, {0.31f, 0.36f, 0.40f}}}, {{{0.24f, 0.10f, 0.06f}, {0.34f, 0.17f, 0.11f}}}}};
    const auto& tones = kTones[size_t(l.tone) % kTones.size()];
    const double L = l.path.s.back();
    const int n = std::max(1, int(std::round(L / kBay)));
    auto spot = [&](int i) { const fences::Path q = fences::cut(l.path, std::min(L * i / n, L - 0.02), L + 0.01); return std::pair{q.c[0], q.z[0]}; };
    for (int i = std::max(0, int(std::ceil(s0 / L * n - 0.5))); i < n && (i + 0.5) * L / n < s1; ++i) {
        const auto [a, za] = spot(i);
        const auto [b, zb] = spot(i + 1);
        const double len = std::hypot(b[0] - a[0], b[1] - a[1]), lo = std::min(za, zb) - 0.4, foot = std::max(za, zb) + 0.35, top = std::max(za, zb) + l.height;
        if (len < 0.1) continue;
        const Pt d{(b[0] - a[0]) / len, (b[1] - a[1]) / len}, c{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2};
        m.box("concrete", {c[0], c[1], lo}, d, len / 2, 0.09, foot - lo, kConcrete);
        const int rows = std::max(2, int(std::round((top - foot) / 0.5)));
        const double step = (top - foot) / rows;
        for (int k = 0; k < rows; ++k) {
            const Rgb& tint = tones[size_t(k >= rows - 2)];
            const double z = foot + step * k;
            m.box("metal_sheet", {c[0], c[1], z}, d, len / 2, 0.052, step, tint);
            if (close)
                for (int q = 0; q < 4; ++q) m.box("metal_sheet", {c[0], c[1], z + step * (q + 0.18) / 4}, d, len / 2, 0.066, step / 4 * 0.62, tint, true);
        }
        for (const int e : i + 1 == n ? std::vector<int>{0, 1} : std::vector<int>{0}) {
            const Pt p = e ? b : a;
            const double g = e ? zb : za, up = std::max(top, i > 0 && !e ? std::max(spot(i - 1).second, za) + l.height : top) + 0.04;
            m.box("steel", {p[0], p[1], g - 0.4}, d, 0.075, 0.10, up - g + 0.4, kZinc);
        }
    }
}

json lampUnder() {
    json m = obj::gltfMaterial("light");
    m["name"] = kUnder;
    m["emissiveFactor"] = {0.15, 0.15, 0.14};  // clients switch it on at night
    m["extras"]["surface_material"] = "light";
    m["extras"]["cast_shadows"] = false;
    return m;
}

}  // namespace

int runMotorway(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const VectorFile db(ws.db());
    std::vector<Object> objects;
    std::vector<Area> areas;
    std::vector<Line> lines;
    Sampler sampler(ws);
    DemCache dem(sampler);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "motorway");  // (detailed districts)
    db.each("motorway_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string kind = text(f, "kind");
        if (!kind.ends_with("_canopy")) return;
        eachPolygon(g, [&](const OGRPolygon* p) {
            Area a{kind, text(f, "name"), text(f, "colour"), number(f, "height", 5), 0, number(f, "estimated", 0) > 0, ringsOf(p), {}};
            if (a.rings.empty() || a.rings[0].size() < 3) return;
            const Ring2& r = a.rings[0];  // (OGR's Centroid() needs GEOS, not built in)
            double area = 0, mx = 0, my = 0;
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const double ax = r[j][0] - r[0][0], ay = r[j][1] - r[0][1], bx = r[i][0] - r[0][0], by = r[i][1] - r[0][1], w = ax * by - bx * ay;
                area += w; mx += (ax + bx) * w; my += (ay + by) * w;
            }
            if (std::abs(area) < 1e-6) return;
            a.middle = {r[0][0] + mx / (3 * area), r[0][1] + my / (3 * area)};
            if (replaced.covers(a.middle)) return;
            double z = dem.ell(a.middle[0], a.middle[1]);
            for (const Pt& q : a.rings[0]) z = std::max(z, dem.ell(q[0], q[1]) - 0.12 * a.height);  // high enough at every corner
            if (!std::isfinite(z)) return;
            a.z = z + a.height;
            areas.push_back(std::move(a));
        });
    });
    db.each("motorway_objects", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Object q;
        q.kind = text(f, "kind"); q.base = text(f, "base");
        q.p = {g->toPoint()->getX(), g->toPoint()->getY()};
        if (replaced.covers(q.p)) return;
        q.front = frontOf(number(f, "heading", 0));
        q.wide = number(f, "wide", 1); q.tall = number(f, "long", 1); q.high = number(f, "high", 1); q.lift = number(f, "lift", 0);
        q.a = {number(f, "ax"), number(f, "ay")};
        q.estimated = number(f, "estimated", 1) > 0;
        q.signs = lettering::boards(text(f, "signs"));
        q.z = dem.ell(q.p[0], q.p[1]);
        if (std::isfinite(q.z)) objects.push_back(std::move(q));
    });
    db.each("motorway_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbLineString) return;
        fences::Line l;
        const std::vector<Pt> p = pointsOf(g->toLineString());
        if (replaced.covers(p[p.size() / 2]) || !fences::survey(l, p, 3.0, dem)) return;
        Line q{text(f, "kind"), number(f, "height", 0.75), number(f, "estimated", 1) > 0, fences::path(l), int(std::abs(std::llround(p[0][0] / 200 + p[0][1] / 200)))};
        if (q.kind == "guard_rail")  // its ends go into the ground
            for (size_t i = 0; i < q.path.s.size(); ++i) q.path.z[i] -= 0.72 * (1 - std::min(1.0, std::min(q.path.s[i], q.path.s.back() - q.path.s[i]) / 6.0));
        lines.push_back(std::move(q));
    });
    std::vector<industry::Yard> yards = industry::loadYards(db, "motorway_areas");
    std::erase_if(yards, [&](const industry::Yard& y) { return replaced.covers(y.rings[0][0]); });
    if (objects.empty() && areas.empty() && lines.empty()) {
        fs::remove_all(fs::absolute(o.out) / "motorway");
        std::printf("motorway: no signs, toll plazas or petrol stations in the workspace, layer not written\n");
        return 0;
    }

    struct Item { int row; Pt anchor; std::function<void(obj::Mesh&, bool close)> make; };
    std::vector<Item> items;
    struct Row { std::string kind, words; bool estimated; };
    std::vector<Row> rows;
    std::map<std::string, size_t> count;
    const lettering::Letters letters = lettering::Letters::load(o.textures);
    const models::Library library = models::Library::load(o.assets / "models.json");
    for (const Object& q : objects) {
        const bool sign_ = q.kind == "sign", girder_ = q.kind == "gantry" || q.kind == "cantilever";
        if (!sign_ && !girder_ && !library.has(q.kind)) { std::printf("motorway: no model %s in %s\n", q.kind.c_str(), o.assets.string().c_str()); continue; }
        items.push_back({int(rows.size()), q.p, [&, sign_, girder_](obj::Mesh& m, bool close) {
            if (girder_) return girder(m, letters, dem, q, !close);
            if (sign_) return sign(m, letters, dem, q, !close);
            const V3 foot{q.p[0], q.p[1], q.z};
            if (q.kind == "km_post")
                for (const lettering::Board& b : q.signs) letters.draw(m, {foot[0] + q.front[0] * 0.03, foot[1] + q.front[1] * 0.03, foot[2]}, q.front, b);
            if (q.kind == "fuel_totem" && !q.signs.empty())
                for (const double side : {-1.0, 1.0}) {
                    const Pt f{q.front[0] * side, q.front[1] * side};
                    letters.draw(m, {foot[0] + f[0] * 0.205, foot[1] + f[1] * 0.205, foot[2]}, f, {0, 4.77, 1.72, 0.27, 0.17, "white", q.signs[0].lines}, false);
                }
            if (close) return;
            if (q.kind == "toll_island") return lengthwise(m, dem, q, 10, 0.24);
            if (q.kind == "crash_cushion") return lengthwise(m, dem, q, 2, 0);
            if (q.kind == "fuel_pump") return lengthwise(m, dem, q, 2, industry::kPaving);
            if (q.base == "mid") {  // columns and lights of a roof
                const Area* roof = nullptr;
                for (const Area& a : areas) if (inside(a.rings[0], q.p)) roof = &a;
                const double mid = dem.ell(q.a[0], q.a[1]);
                if (q.kind == "toll_column") {
                    const double top = roof ? roof->z : (std::isfinite(mid) ? mid : q.z) + 6 * q.high;
                    return m.model(q.kind, {q.p[0], q.p[1], q.z - 0.1}, q.front, {1, float((top - q.z + 0.1) / 6), 1});
                }
                return m.model(q.kind, {q.p[0], q.p[1], roof ? roof->z - 0.5 : (std::isfinite(mid) ? mid : q.z) + q.lift}, q.front);
            }
            m.model(q.kind, foot, q.front, {float(q.wide), float(q.high), float(q.tall)});
        }});
        std::string words;
        for (const lettering::Board& b : q.signs) for (const std::string& l : b.lines) words += (words.empty() ? "" : " | ") + l;
        rows.push_back({q.kind, words, q.estimated});
        ++count[q.kind];
    }
    for (const Area& a : areas) {
        items.push_back({int(rows.size()), a.middle, [&a, &letters](obj::Mesh& m, bool) { canopy(m, letters, a); }});
        rows.push_back({a.kind, a.name, a.estimated});
        ++count[a.kind];
    }
    for (const industry::Yard& y : yards) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const Pt& q : y.rings[0]) x0 = std::min(x0, q[0]), y0 = std::min(y0, q[1]), x1 = std::max(x1, q[0]), y1 = std::max(y1, q[1]);
        for (auto i = (long long)std::floor(x0 / industry::kBlock); double(i) * industry::kBlock < x1; ++i)
            for (auto j = (long long)std::floor(y0 / industry::kBlock); double(j) * industry::kBlock < y1; ++j)
                items.push_back({int(rows.size()), {(double(i) + 0.5) * industry::kBlock, (double(j) + 0.5) * industry::kBlock}, [&y, &dem, i, j](obj::Mesh& m, bool) { industry::pave(m, dem, y, i, j); }});
        rows.push_back({"paving", "", true});
        ++count["paving"];
    }
    for (const Line& l : lines) {
        const double L = l.path.s.back();
        const int n = std::max(1, int(std::ceil(L / 24)));
        for (int i = 0; i < n; ++i) {
            const double s0 = L * i / n, s1 = L * (i + 1) / n;
            items.push_back({int(rows.size()), fences::cut(l.path, (s0 + s1) / 2, L).c[0], [&l, s0, s1](obj::Mesh& m, bool close) {
                if (l.kind == "noise_barrier") noiseBarrier(m, l, s0, s1, close); else guardRail(m, l, s0, s1, close);
            }});
        }
        rows.push_back({l.kind, "", l.estimated});
        ++count[l.kind];
    }

    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "motorway";
    spec.className = spec.label = "motorway";
    spec.contentLevel = o.contentLevel;
    spec.farLevel = 15;
    spec.viewError = o.viewError;
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].anchor; };
    spec.featureOf = [&](size_t i) { return items[i].row; };
    spec.library = &library;
    spec.emit = [&](size_t i, obj::Mesh& m) { items[i].make(m, false); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { items[i].make(m, true); };
    spec.materials[kUnder] = lampUnder();
    // Points of light like those of street lamps, so that clients light the ground: road lamps, and one for every 10 m of a roof
    for (const Object& q : objects)
        if (q.kind == "motorway_lamp") spec.lamps.push_back({at(q.p, rightOf(q.front), 0, q.front, 2.2, q.z + 12.2), 0.05, lighting::lamp(lighting::kSodium, 12.2)});
    for (const Area& a : areas)
        eachLamp(a, 10, 9, [&](const Pt& c, const Pt&) { spec.lamps.push_back({{c[0], c[1], a.z - lighting::kUnderRoof}, lighting::kUnseen, lighting::lamp(lighting::kNeutral, a.height)}); });
    if (!o.textures.empty() && fs::exists(o.textures / "roads" / "concrete.jpg")) {
        spec.textureDir = o.textures;
        spec.textures["concrete"] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 3.0, 0.9};
        spec.textures[industry::kYard] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 8.0, 0.9};
        letters.use(spec);
    }
    spec.classProps = {{"kind", {{"type", "STRING"}, {"description", "gantry, sign, km_post, guard_rail, noise_barrier, toll_island, fuel_pump ... (models of assets/transport)"}}},
                       {"estimated", {{"type", "BOOLEAN"}, {"description", "placed by the pipeline because such places have it, not from the map"}}},
                       {"text", {{"type", "STRING"}, {"description", "what its signs say, line by line; <exit>, <down> ...: symbols, {red:N-6}: a plate of that colour"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& which) {
        std::vector<std::string> kinds, words;
        std::vector<bool> est;
        for (int r : which) {
            const Row& w = rows[size_t(r)];
            kinds.push_back(w.kind); words.push_back(w.words); est.push_back(w.estimated);
        }
        json p = {{"kind", g.stringColumn(kinds)}, {"estimated", g.boolColumn(est)}};
        if (obj::anyText(words)) p["text"] = g.stringColumn(words);
        return p;
    };
    spec.extras = {{"motorway", count},
                   {"credits", json::array({"Exits, destinations, toll booths and petrol stations: OpenStreetMap contributors, ODbL; kilometre posts: Instituto Geográfico Nacional, CC BY 4.0; models procedural",
                                            "Textures: Poly Haven (polyhaven.com), CC0 1.0; letters: Overpass (OFL 1.1)"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("motorway:");
    for (const auto& [k, n] : count) std::printf(" %zu %s,", n, k.c_str());
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, double(r.triangles) / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
