// tiler places: what the build step places put into cemeteries, on beaches, at salt pans and landfills, the old windmills, and the ski lifts and cable
// cars (place_things, place_lines, place_areas). Models: tools/models/places.py. Drawn here: walls, nets, heaps, ponds, masts, ropes and what hangs on them.
#include <cmath>
#include <cstdio>
#include <sstream>

#include "commands.hpp"
#include "fences.hpp"
#include "geo.hpp"
#include "landmarks.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "vectors.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kPi = 3.14159265358979;
constexpr double kHalf = 2.6;       // from the middle of a lift to each of its ropes (lift_head)
constexpr double kHead = 0.66;      // the rope over the top of the mast
const Rgb kSteel{0.55f, 0.57f, 0.58f}, kRope{0.20f, 0.20f, 0.21f}, kLime{0.90f, 0.88f, 0.83f}, kCoping{0.66f, 0.62f, 0.55f};

struct Thing {
    std::string model, group, source, ref;
    Pt p{};
    double heading = 0, size = 1, z = 0;
};
struct Wall : fences::Line {
    std::string kind, ref;
};
struct Lift {
    std::string kind, ref;
    std::vector<Pt> p, n;            // supports, and the direction to the left there
    std::vector<double> z, h, s;     // rope above sea, rope above ground, metres along
    std::vector<std::string> what;   // station, mast, tower (a landmark), building
    double spacing = 20, sag = 0.02;
    int seats = 0;
};

double part(const std::string& s, int i) {
    uint32_t h = 2166136261u ^ (uint32_t(i) * 2654435761u);
    for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
    h ^= h >> 15;
    return double((h * 2246822519u) % 100003u) / 100003.0;
}

template <class T, class F>
std::vector<T> split(const std::string& s, F&& make) {
    std::vector<T> out;
    std::stringstream in(s);
    for (std::string t; std::getline(in, t, ',');) out.push_back(make(t));
    return out;
}

// --- lifts ---------------------------------------------------------------------------------------------------------------------------
V3 rope(const Lift& l, size_t i, double t, double side) {
    const Pt a{l.p[i][0] + l.n[i][0] * side, l.p[i][1] + l.n[i][1] * side}, b{l.p[i + 1][0] + l.n[i + 1][0] * side, l.p[i + 1][1] + l.n[i + 1][1] * side};
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, l.z[i] + (l.z[i + 1] - l.z[i]) * t - 4 * l.sag * (l.s[i + 1] - l.s[i]) * t * (1 - t)};
}

void mast(obj::Mesh& m, const Lift& l, size_t i, double ground, bool close) {
    const Pt p = l.p[i], left = l.n[i], along{left[1], -left[0]};
    const double top = l.z[i] - kHead, h = top - ground, r = std::clamp(0.16 + h * 0.018, 0.2, 0.55);
    const Rgb c = l.kind == "chair_lift" && part(l.ref, 1) < 0.5 ? Rgb{0.27f, 0.36f, 0.31f} : kSteel;
    m.box("concrete", {p[0], p[1], ground - 1.2}, along, r + 0.45, r + 0.45, 1.5, {0.72f, 0.71f, 0.68f});
    if (h > 34) {  // a lattice tower
        const double foot = h * 0.075 + 1.2, head = 1.1;
        auto leg = [&](int k, double f) {
            const double w = foot + (head - foot) * f, a = (k & 1) ? w : -w, b = (k & 2) ? w : -w;
            return V3{p[0] + along[0] * a + left[0] * b, p[1] + along[1] * a + left[1] * b, ground + h * f};
        };
        const int parts = std::max(4, int(h / 6));
        for (int k = 0; k < 4; ++k) m.beam("painted_metal", leg(k, -0.01), leg(k, 1), 0.20, 0.13, c);
        const int next[4] = {1, 3, 0, 2};
        for (int j = 0; j < parts; ++j)
            for (int k = 0; k < 4; ++k) {
                const double f = double(j) / parts, g = double(j + 1) / parts;
                m.beam("painted_metal", leg(k, f), leg(next[k], g), 0.07, 0.07, c);
                if (close) m.beam("painted_metal", leg(next[k], f), leg(k, g), 0.07, 0.07, c), m.beam("painted_metal", leg(k, g), leg(next[k], g), 0.06, 0.06, c);
            }
    } else {
        m.column("painted_metal", {p[0], p[1], ground}, {p[0], p[1], top}, r, r * 0.72, c, close ? 18 : 8, false);
        if (close) {
            m.column("painted_metal", {p[0], p[1], ground + 0.28}, {p[0], p[1], ground + 0.36}, r + 0.2, r + 0.2, c, 18);
            for (const double s : {-0.2, 0.2})  // the ladder
                m.tube("steel", {{p[0] - along[0] * (r + 0.18) + left[0] * s, p[1] - along[1] * (r + 0.18) + left[1] * s, ground + 2.2},
                                 {p[0] - along[0] * (r * 0.72 + 0.18) + left[0] * s, p[1] - along[1] * (r * 0.72 + 0.18) + left[1] * s, top}}, 0.02, kSteel, 5);
            for (double z = 2.4; z < h; z += 0.3) {
                const double o = r + (r * 0.72 - r) * z / h + 0.18;
                m.tube("steel", {{p[0] - along[0] * o - left[0] * 0.2, p[1] - along[1] * o - left[1] * 0.2, ground + z},
                                 {p[0] - along[0] * o + left[0] * 0.2, p[1] - along[1] * o + left[1] * 0.2, ground + z}}, 0.013, kSteel, 4);
            }
        }
    }
    m.model("lift_head", {p[0], p[1], top}, along);
}

// The span after support i: two ropes, and what hangs on them: going up on the right, coming back on the left.
void span(obj::Mesh& m, const Lift& l, size_t i, bool close) {
    const double length = l.s[i + 1] - l.s[i], all = l.s.back();
    const bool cable = l.kind == "cable_car";
    const int k = std::max(3, int(std::ceil(length / (close ? 8 : 25))));
    const double r = cable ? 0.03 : 0.022;
    for (const double side : {-kHalf, kHalf}) {
        for (const double down : cable ? std::vector<double>{0, 0.35} : std::vector<double>{0}) {
            std::vector<V3> line;
            for (int j = 0; j <= k; ++j) {
                V3 q = rope(l, i, double(j) / k, side);
                q[2] -= down;
                line.push_back(q);
            }
            m.tube("steel", line, close ? r : r * 2.2, kRope, close ? 6 : 3);
        }
        const std::string what = l.kind == "chair_lift" ? "lift_chair" : l.kind == "gondola" ? "lift_gondola" : cable ? "lift_cabin" : "lift_tbar";
        std::vector<double> places;
        if (cable) places.push_back(side < 0 ? 0.31 * all : 0.69 * all);
        else
            for (double s = l.spacing * (side < 0 ? 0.35 : 0.8); s < all; s += l.spacing) places.push_back(s);
        for (const double s : places) {
            if (s < l.s[i] || s >= l.s[i + 1] || (!cable && (s < 11 || s > all - 11))) continue;
            double t = (s - l.s[i]) / length;
            const double off = std::min(0.45, 2.0 / length);   // (not among the sheaves)
            t = std::clamp(t, off, 1 - off);
            const double way = side < 0 ? 1 : -1;              // (left is positive)
            const Pt d{(l.p[i + 1][0] - l.p[i][0]) / length * way, (l.p[i + 1][1] - l.p[i][1]) / length * way};
            const float wide = l.kind == "chair_lift" && l.seats > 0 ? float(std::clamp(l.seats / 4.0, 0.55, 1.6)) : 1.0f;
            m.model(what, rope(l, i, t, side), d, {wide, 1, 1});
        }
    }
}

// --- walls, nets, waste, ponds --------------------------------------------------------------------------------------------------------
void wall(obj::Mesh& m, const Wall& b, double s0, double s1, bool close) {
    const double h = b.height;
    if (b.kind == "litter_net") {
        fences::net(m, b, "wire_mesh#chain", s0, s1, 0.1, h, {0.42f, 0.44f, 0.42f});
        for (const double s : fences::posts(0.1, b.length() - 0.1, 5.0)) {
            if (s < s0 || (s >= s1 && s1 < b.length() - 1e-6)) continue;
            const fences::Spot q = fences::at(b, s);
            m.column("painted_metal", {q.p[0], q.p[1], q.z - 0.4}, {q.p[0], q.p[1], q.z + h + 0.1}, 0.07, 0.07, kSteel, close ? 10 : 4);
        }
        for (const double y : {h, h / 2}) fences::rail(m, b, "steel", s0, s1, y, 0.006, kRope, 3);
        return;
    }
    fences::strip(m, b, "plaster", s0, s1, -0.5, h, 0.16, kLime);
    fences::strip(m, b, "stone", s0, s1, h, h + 0.09, 0.23, kCoping);
    if (close) fences::strip(m, b, "stone", s0, s1, -0.3, 0.42, 0.19, {0.60f, 0.57f, 0.52f});
}

// Open waste: a low uneven mound in all colours, and loose bags and boxes on it.
double wasteWave(const Thing& t, double x, double y) {
    return std::sin(x * 0.9 + t.size) * std::sin(y * 1.1 + t.size * 2) * 0.5 + std::sin(x * 2.1 + y * 1.7 + t.size) * 0.3 + std::sin(x * 4.3 - y * 3.1) * 0.2;
}
// The edge of a tip in this direction, metres from its middle.
double wasteEdge(const Thing& t, double a) { return t.size * (0.86 + 0.09 * std::sin(a * 2 + t.size) + 0.05 * std::sin(a * 5 + t.size * 3)); }
// The top of the waste: a layer over the ground, steep where it is tipped and running out on the other side.
double wasteTop(const Thing& t, const Pt& p, DemCache& dem) {
    const double x = p[0] - t.p[0], y = p[1] - t.p[1], a = std::atan2(y, x), f = std::hypot(x, y) / wasteEdge(t, a), g = dem.ell(p[0], p[1]);
    if (f >= 1) return g;
    const double u = std::min(1.0, (1 - f) / (0.14 + 0.36 * (0.5 - 0.5 * std::cos(a - t.heading * kPi / 180)))), k = u * u * (3 - 2 * u);
    return g + k * (std::min(3.2, t.size * 0.13) + 0.3 * wasteWave(t, x, y));
}
void waste(obj::Mesh& m, const Thing& t, DemCache& dem, bool close) {
    static const Rgb bags[] = {{0.70f, 0.70f, 0.68f}, {0.03f, 0.03f, 0.035f}, {0.10f, 0.20f, 0.42f}, {0.45f, 0.38f, 0.26f}, {0.45f, 0.08f, 0.06f}, {0.10f, 0.28f, 0.14f}, {0.55f, 0.55f, 0.52f},
                               {0.05f, 0.05f, 0.055f}};
    const int rings = close ? 22 : 8, sides = close ? 64 : 20;
    obj::Part& part0 = m.part("gravel#litter");
    const uint32_t base = uint32_t(part0.pos.size());
    auto at = [&](int i, int j) {
        // (rings closer together towards the edge, where it is steep)
        const double f = 1 - std::pow(1 - double(i) / rings, 1.5), a = 2 * kPi * j / sides, r = f * wasteEdge(t, a);
        const Pt p{t.p[0] + std::cos(a) * r, t.p[1] + std::sin(a) * r};
        return V3{p[0], p[1], i == rings ? dem.ell(p[0], p[1]) - 1.0 : wasteTop(t, p, dem) + 0.02};
    };
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const V3 q = at(i, j), du = obj::sub(at(std::min(i + 1, rings), j), at(std::max(i - 1, 0), j)), dv = obj::sub(at(std::max(i, 1), j + 1), at(std::max(i, 1), j - 1));
            V3 n = i ? obj::unit(obj::cross(du, dv)) : V3{0, 0, 1};
            if (n[2] < 0) n = obj::mul(n, -1);
            const float c = float(0.95 + 0.25 * wasteWave(t, (q[0] - t.p[0]) * 0.4, (q[1] - t.p[1]) * 0.4) - (i == rings ? 0.2 : 0));
            m.vert(part0, q, n, {c, c * 0.97f, c * 0.92f}, {q[0] - t.p[0], q[1] - t.p[1]});
        }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const uint32_t a = base + uint32_t(i * sides + j), b = base + uint32_t(i * sides + (j + 1) % sides), e = a + uint32_t(sides), d = b + uint32_t(sides);
            if (i) part0.idx.insert(part0.idx.end(), {a, e, b});
            part0.idx.insert(part0.idx.end(), {b, e, d});
        }
    const int n = int(t.size * t.size * (close ? 1.6 : 0.25));
    for (int i = 0; i < n; ++i) {  // loose bags on it
        const double a = part(t.ref, i * 5) * 2 * kPi, f = std::sqrt(part(t.ref, i * 5 + 1)) * 0.95, q = part(t.ref, i * 5 + 2), r = f * wasteEdge(t, a);
        const double s = (0.10 + 0.24 * part(t.ref, i * 5 + 3) * part(t.ref, i * 5 + 4)) * (close ? 1 : 1.8), turn = q * 57;
        const Pt p{t.p[0] + std::cos(a) * r, t.p[1] + std::sin(a) * r};
        const double z = wasteTop(t, p, dem);
        if (!std::isfinite(z)) continue;
        m.column("plastic", {p[0], p[1], z - 0.1}, {p[0] + 0.25 * s * std::cos(turn), p[1] + 0.25 * s * std::sin(turn), z + s * 0.75}, s, s * 0.62, bags[size_t(q * 7.999)], close ? 6 : 4);
    }
}

struct Pond {
    plots::Polygon ring;
    double z = 0;
    std::string kind, ref;
    Rgb c{};
    Pt middle{};
};
// A pond of a saltworks: brine in the colour that it has in the photo, or the ground of the photo; salt along its edge.
void pond(obj::Mesh& m, const Pond& p, DemCache& dem, bool close) {
    const bool dry = p.kind == "salt_pan";
    if (!dry) plots::flat(m, "water#brine", p.ring, p.z, p.c);  // (a dry one is best as the photo has it)
    const double wide = close ? 0.55 : 0.8;
    for (const auto& ring : p.ring) {
        fences::Line b;
        std::vector<Pt> around = ring;
        around.push_back(ring.front());
        if (!fences::survey(b, around, close ? 2.0 : 12.0, dem)) continue;
        if (!dry)
            for (double& z : b.ground) z = p.z;
        std::vector<Pt> section{{-wide, -0.05}, {-wide * 0.3, 0.05}, {wide * 0.3, 0.06}, {wide, -0.05}};
        fences::sweep(m, "sand", fences::path(b), section, {0.80f, 0.77f, 0.73f}, false, true);
    }
}

void place(obj::Mesh& m, const Thing& t, DemCache& dem, const Thing* under) {
    const double a = t.heading * kPi / 180;
    const Pt f{std::cos(a), std::sin(a)};
    const float s = float(t.size);
    auto z = [&](double along, double side) { const double e = dem.ell(t.p[0] + f[0] * along - f[1] * side, t.p[1] + f[1] * along + f[0] * side);
        return !std::isfinite(e) ? t.z : under ? wasteTop(*under, {t.p[0] + f[0] * along - f[1] * side, t.p[1] + f[1] * along + f[0] * side}, dem) : e; };
    for (const char* sloping : {"landfill_compactor", "dump_truck", "boardwalk", "pedal_boat", "waste_bales", "beach_umbrella_blue", "beach_umbrella_red", "beach_umbrella_green",
                                "beach_umbrella_orange", "beach_parasol_straw"})
        if (t.model == sloping) {
            const double e = 1.1;
            const V3 front{f[0], f[1], (z(e, 0) - z(-e, 0)) / (2 * e)}, left{-f[1], f[0], (z(0, e) - z(0, -e)) / (2 * e)};
            m.modelAlong(t.model, {t.p[0], t.p[1], (z(e, 0) + z(-e, 0) + z(0, e) + z(0, -e)) / 4}, obj::unit(obj::cross(front, left)), obj::unit(front), {s, s, s});
            return;
        }
    double low = t.z;
    if (t.model.starts_with("niche_wall") || t.model.starts_with("tomb")) low = (z(0, 0.5) + z(0, -0.5) + z(0.5, 0) + z(-0.5, 0)) / 4;
    if (t.model == "chiringuito" || t.model == "pantheon") low = (z(2, 0) + z(-2, 0) + z(0, 2) + z(0, -2)) / 4;
    if (t.model == "windmill") low = std::min({z(3, 0), z(-3, 0), z(0, 3), z(0, -3), t.z}) + 0.1;
    m.model(t.model, {t.p[0], t.p[1], low}, f, {s, s, s});
}

}  // namespace

int runPlaces(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const VectorFile db(ws.db());
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "places");
    std::vector<Thing> things;
    std::vector<Wall> walls;
    std::vector<Lift> lifts;
    std::map<std::string, size_t> count;
    Projector proj(ws);
    auto inside = [&](Pt p) {      // (the map reaches further than the ground that is drawn)
        proj.toGeo(p[0], p[1]);
        return ws.aoiBuffered.contains(p[0], p[1]);
    };
    db.each("place_things", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        Thing t{text(f, "model"), text(f, "group"), text(f, "source"), text(f, "ref"), {g->toPoint()->getX(), g->toPoint()->getY()}, number(f, "heading", 0), number(f, "size", 1), 0};
        t.z = dem.ell(t.p[0], t.p[1]);
        if (!std::isfinite(t.z) || !inside(t.p) || replaced.covers(t.p)) return;
        ++count[t.model];
        things.push_back(std::move(t));
    });
    db.each("place_lines", [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string heights = text(f, "heights");
        eachLine(g, [&](const OGRLineString* whole) {
            const std::vector<Pt> points = pointsOf(whole);
            if (!heights.empty()) {
                Lift l;
                l.kind = text(f, "kind"), l.ref = text(f, "ref"), l.spacing = std::max(4.0, number(f, "spacing", 20)), l.sag = number(f, "sag", 0.02), l.seats = int(number(f, "seats", 0));
                l.p = points;
                l.h = split<double>(heights, [](const std::string& s) { return std::stod(s); });
                l.what = split<std::string>(text(f, "supports"), [](const std::string& s) { return s; });
                if (l.h.size() != l.p.size() || l.what.size() != l.p.size()) return;
                // (one that runs out of the area ends at its last support with ground under it)
                auto ground = [&](size_t i) { return inside(l.p[i]) && std::isfinite(dem.ell(l.p[i][0], l.p[i][1])); };
                size_t a = 0, b = l.p.size();
                while (a < b && !ground(a)) ++a;
                while (b > a && !ground(b - 1)) --b;
                auto keep = [&](auto& v) { v = {v.begin() + long(a), v.begin() + long(b)}; };
                keep(l.p), keep(l.h), keep(l.what);
                if (l.p.size() < 2) return;
                for (size_t i = 0; i < l.p.size(); ++i) {
                    const Pt from = l.p[i ? i - 1 : 0], to = l.p[std::min(i + 1, l.p.size() - 1)];
                    const double d = std::max(1e-6, std::hypot(to[0] - from[0], to[1] - from[1]));
                    l.n.push_back({-(to[1] - from[1]) / d, (to[0] - from[0]) / d});
                    l.s.push_back(i ? l.s.back() + std::max(0.01, std::hypot(l.p[i][0] - l.p[i - 1][0], l.p[i][1] - l.p[i - 1][1])) : 0);
                    l.z.push_back(dem.ell(l.p[i][0], l.p[i][1]) + l.h[i]);
                    if (!std::isfinite(l.z.back())) return;
                }
                ++count[l.kind];
                lifts.push_back(std::move(l));
                return;
            }
            for (const auto& l : replaced.outside(points)) {
                Wall b;
                b.kind = text(f, "kind"), b.ref = text(f, "ref"), b.height = number(f, "height", 2);
                if (!fences::survey(b, l, 3.0, dem)) continue;
                ++count[b.kind];
                walls.push_back(std::move(b));
            }
        });
    });
    std::vector<Pond> ponds;
    db.each("place_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string kind = text(f, "kind");
        if (kind != "brine" && kind != "salt_pan") return;
        eachPolygon(g, [&](const OGRPolygon* poly) {
            plots::Polygon p = ringsOf(poly);
            if (p.empty() || p[0].size() < 3) return;
            std::vector<double> z;
            Pt c{0, 0};
            for (const Pt& q : p[0]) {
                z.push_back(dem.ell(q[0], q[1]));
                c[0] += q[0] / double(p[0].size()), c[1] += q[1] / double(p[0].size());
            }
            if (z.empty() || !inside(c) || !std::all_of(z.begin(), z.end(), [](double v) { return std::isfinite(v); })) return;
            std::nth_element(z.begin(), z.begin() + long(z.size() / 2), z.end());
            ++count[kind];
            const auto linear = [&](const char* name) { return float(std::pow(std::clamp(number(f, name, 120) / 255, 0.0, 1.0), 2.2)); };
            ponds.push_back({std::move(p), z[z.size() / 2] + 0.05, kind, text(f, "ref"), {linear("red"), linear("green"), linear("blue")}, c});
        });
    });
    std::vector<const Thing*> tips;
    for (const Thing& t : things)
        if (t.model == "waste_tip") tips.push_back(&t);
    enum What { kThing, kWall, kSpan, kMast, kPond };
    struct Item { What what; int i; double s0, s1; };
    std::vector<Item> items;
    for (int i = 0; i < int(things.size()); ++i) items.push_back({kThing, i, 0, 0});
    for (int i = 0; i < int(walls.size()); ++i) {
        const double n = walls[size_t(i)].length();
        const int k = std::max(1, int(std::round(n / 60)));
        for (int j = 0; j < k; ++j)
            if (inside(fences::at(walls[size_t(i)], n * (j + 0.5) / k).p)) items.push_back({kWall, i, n * j / k, n * (j + 1) / k});
    }
    for (int i = 0; i < int(lifts.size()); ++i)
        for (size_t j = 0; j < lifts[size_t(i)].p.size(); ++j) {
            if (j + 1 < lifts[size_t(i)].p.size()) items.push_back({kSpan, i, double(j), 0});
            if (lifts[size_t(i)].what[j] == "mast") items.push_back({kMast, i, double(j), 0});
        }
    for (int i = 0; i < int(ponds.size()); ++i) items.push_back({kPond, i, 0, 0});
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "places");
        std::printf("places: no cemeteries, beaches, salt pans, landfills, windmills or lifts in the workspace (build step places), layer not written\n");
        return 0;
    }
    const int firstWall = int(things.size()), firstLift = firstWall + int(walls.size()), firstPond = firstLift + int(lifts.size());
    obj::LayerSpec spec;
    spec.layer = spec.schemaId = "places";
    spec.className = spec.label = "place_thing";
    spec.contentLevel = o.contentLevel;
    spec.farLevel = 14;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t n) -> Pt {
        const Item& e = items[n];
        const size_t i = size_t(e.i), j = size_t(e.s0);
        switch (e.what) {
            case kThing: return things[i].p;
            case kWall: return fences::at(walls[i], (e.s0 + e.s1) / 2).p;
            case kSpan: return {(lifts[i].p[j][0] + lifts[i].p[j + 1][0]) / 2, (lifts[i].p[j][1] + lifts[i].p[j + 1][1]) / 2};
            case kMast: return lifts[i].p[j];
            default: return ponds[i].middle;
        }
    };
    spec.featureOf = [&](size_t n) {
        const Item& e = items[n];
        return e.i + (e.what == kThing ? 0 : e.what == kWall ? firstWall : e.what == kPond ? firstPond : firstLift);
    };
    const models::Library library = models::Library::load(o.assets / "models.json");
    spec.library = &library;
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"stone", "gravel#litter", "plaster", "concrete", "wire_mesh#chain"});
    spec.textures["water#brine"] = {"", "plots/ripples_n.jpg", 3.0, 0.07};
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    auto draw = [&](size_t n, obj::Mesh& m, bool close) {
        const Item& e = items[n];
        const size_t i = size_t(e.i), j = size_t(e.s0);
        if (e.what == kWall) return wall(m, walls[i], e.s0, e.s1, close);
        if (e.what == kSpan) return span(m, lifts[i], j, close);
        if (e.what == kMast) return mast(m, lifts[i], j, lifts[i].z[j] - lifts[i].h[j], close);
        if (e.what == kPond) return pond(m, ponds[i], dem, close);
        const Thing& t = things[i];
        if (t.model == "heap_salt") fences::heap(m, "plaster", t.p, t.size, t.heading * kPi / 180, 0.72, 0.03, {0.95f, 0.94f, 0.93f}, dem, close);
        else if (t.model == "waste_tip") waste(m, t, dem, close);
        else {
            const auto tip = std::find_if(tips.begin(), tips.end(), [&](const Thing* w) { return std::hypot(w->p[0] - t.p[0], w->p[1] - t.p[1]) < w->size; });
            place(m, t, dem, t.model == "landfill_compactor" && tip != tips.end() ? *tip : nullptr);  // (the compactor drives on the waste)
        }
    };
    spec.emit = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, false); };
    spec.emitDetail = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, true); };
    spec.classProps = {{"kind", {{"type", "STRING"}, {"description", "model, kind of wall, lift or pond"}}},
                       {"group", {{"type", "STRING"}, {"description", "cemetery, beach, salt, landfill, windmill, lift"}}},
                       {"source", {{"type", "STRING"}, {"description", "osm: it is on the map; estimated: put there to look right"}}},
                       {"ref", {{"type", "STRING"}, {"description", "the cemetery, beach, lift ... it belongs to"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> kind, group, source, ref;
        for (const int r : rows) {
            if (r < firstWall) {
                const Thing& t = things[size_t(r)];
                kind.push_back(t.model), group.push_back(t.group), source.push_back(t.source), ref.push_back(t.ref);
            } else if (r < firstLift) {
                const Wall& w = walls[size_t(r - firstWall)];
                kind.push_back(w.kind), group.push_back(w.kind == "litter_net" ? "landfill" : "cemetery"), source.push_back("estimated"), ref.push_back(w.ref);
            } else if (r < firstPond) {
                const Lift& l = lifts[size_t(r - firstLift)];
                kind.push_back(l.kind), group.push_back("lift"), source.push_back("osm"), ref.push_back(l.ref);
            } else {
                const Pond& p = ponds[size_t(r - firstPond)];
                kind.push_back(p.kind), group.push_back("salt"), source.push_back("osm"), ref.push_back(p.ref);
            }
        }
        return json{{"kind", g.stringColumn(kind)}, {"group", g.stringColumn(group)}, {"source", g.stringColumn(source)}, {"ref", g.stringColumn(ref)}};
    };
    json counts = json::object();
    for (auto& [k, n] : count) counts[k] = n;
    spec.extras = {{"by_kind", counts}, {"credits", json::array({"Cemeteries, beaches, salt ponds, landfills, windmills and lifts: OpenStreetMap contributors, ODbL; models procedural; textures Poly Haven, CC0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("places: %zu things, %zu walls, %zu lifts, %zu ponds; %zu tiles, %.2f M triangles; %.1fs\n", things.size(), walls.size(), lifts.size(), ponds.size(), r.tiles, r.triangles / 1e6,
                timer.seconds());
    return 0;
}

}  // namespace st
