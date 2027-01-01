// tiler tunnels: the walls, ceilings, mouths, cuttings and fittings of road tunnels, from the tables tunnel_* of the workspace.
#include "tunnels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include <mapbox/earcut.hpp>

#include "commands.hpp"
#include "landmarks.hpp"
#include "lettering.hpp"
#include "objmesh.hpp"
#include "vectors.hpp"

namespace st {

namespace tunnels {

std::vector<std::vector<double>> rowsOf(const std::string& s) {
    std::vector<std::vector<double>> out;
    const char* p = s.c_str();
    bool fresh = true;
    while (*p) {
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p) throw std::runtime_error("a list of numbers of a tunnel cannot be read: " + s.substr(0, 60));
        if (fresh) out.emplace_back();
        out.back().push_back(v);
        fresh = *end == ';';
        p = *end ? end + 1 : end;
    }
    return out;
}

Profile profileOf(const std::string& s) {
    Profile out;
    for (const auto& r : rowsOf(s))
        if (r.size() == 2) out.points.push_back({r[0], r[1]});
    return out;
}
double Profile::at(double t) const {
    if (points.empty()) return NAN;
    if (t <= points.front()[0]) return points.front()[1];
    for (size_t i = 1; i < points.size(); ++i)
        if (t <= points[i][0]) {
            const auto &a = points[i - 1], &b = points[i];
            return a[1] + (b[1] - a[1]) * (t - a[0]) / std::max(b[0] - a[0], 1e-9);
        }
    return points.back()[1];
}

Field fieldOf(const std::string& s) {
    Field out;
    for (const auto& r : rowsOf(s))
        if (r.size() == 3) out.known.push_back({r[0], r[1], r[2]});
    return out;
}
double Field::at(const Pt2& p) const {  // (the same as blend() in roads/tunnels.py)
    double sum = 0, all = 0;
    for (const auto& k : known) {
        const double dx = p[0] - k[0], dy = p[1] - k[1], w = 1 / std::pow(dx * dx + dy * dy + 0.01, 1.5);
        sum += w * k[2];
        all += w;
    }
    return all > 0 ? sum / all : NAN;
}

double sunkHeight(double ground, double middle, double deck) {
    const double deep = std::clamp((middle - deck) / 0.5, 0.0, 1.0);
    return ground * (1 - deep) + deck * deep;
}

// A ring moved outwards (holes: inwards) by d metres.
Ring2 movedOut(const Ring2& r, double d, bool hole) {
    Ring2 out;
    const double turn = (ringArea(r) > 0) != hole ? 1 : -1;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt2 &a = r[(i + r.size() - 1) % r.size()], &b = r[i], &c = r[(i + 1) % r.size()];
        const double l1 = std::hypot(b[0] - a[0], b[1] - a[1]), l2 = std::hypot(c[0] - b[0], c[1] - b[1]);
        if (l1 < 1e-6 || l2 < 1e-6) continue;
        const Pt2 n1{(b[1] - a[1]) / l1, (a[0] - b[0]) / l1}, n2{(c[1] - b[1]) / l2, (b[0] - c[0]) / l2};
        Pt2 n{n1[0] + n2[0], n1[1] + n2[1]};
        const double q = std::max(0.5, n[0] * n[0] + n[1] * n[1]) / 2;
        out.push_back({b[0] + n[0] / q * d * turn, b[1] + n[1] / q * d * turn});
    }
    return out;
}

Places Places::load(const Workspace& ws) {
    Places out;
    VectorFile(ws.db()).each("tunnel_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
        const std::string kind = text(f, "kind");
        if (kind == "ceiling") return;
        eachPolygon(g, [&](const OGRPolygon* p) { (kind == "covered" ? out.covered : kind == "lid" ? out.lid : out.open).push_back(ringsOf(p)); });
    });
    return out;
}

}  // namespace tunnels

namespace {

using obj::Mesh;
using obj::Pt;
using obj::Rgb;
using obj::V3;

const std::string kConcrete = "concrete", kPanel = "painted_metal#tunnel", kLamp = "tunnel_lamp", kExit = "tunnel_exit_sign", kMark = "tunnel_exit_mark";
constexpr Rgb kDark{0.16f, 0.16f, 0.155f}, kGrey{0.42f, 0.42f, 0.4f}, kPale{0.62f, 0.61f, 0.57f}, kLight{0.74f, 0.73f, 0.68f}, kLine{0.05f, 0.12f, 0.3f};

// A row of `points`: a line with the height of the road (or lower edge), the upper edge, and the metres along the street.
struct Row { Pt p; double low, high, s; };

struct Item {
    std::string kind, road;
    std::vector<Row> rows;               // walls, ceilings
    double half = 0;
    std::vector<Ring2> rings;            // ceiling of a junction
    tunnels::Field heights;
    double z = 0, top = 0, angle = 0;    // fittings
    Pt at{};
};

Pt leftOf(const Pt& d) { return {-d[1], d[0]}; }

class Drawer {
public:
    Drawer(Mesh& m, const lettering::Letters& letters, bool close) : m_(m), letters_(letters), close_(close) {}

    void draw(const Item& i) {
        if (i.kind == "wall") wall(i.rows, false);
        else if (i.kind == "cutting") wall(i.rows, true);
        else if (i.kind == "outside") outside(i.rows);
        else if (i.kind == "ceiling") i.rings.empty() ? strip(i.rows, i.half, -1) : plate(i);
        else if (i.kind == "lid") strip(i.rows, i.half + kThick, 1);
        else if (i.kind == "mouth") mouth(i.rows);
        else fitting(i);
    }
    static constexpr double kThick = 0.3, kVerge = 0.5, kStep = 0.18;

private:
    Mesh& m_;
    const lettering::Letters& letters_;
    bool close_;

    // Left normals of a line at its points, longer in the bends.
    static std::vector<Pt> normals(const std::vector<Row>& r) {
        std::vector<Pt> out(r.size());
        for (size_t i = 0; i < r.size(); ++i) {
            auto dir = [&](size_t a, size_t b) {
                const double x = r[b].p[0] - r[a].p[0], y = r[b].p[1] - r[a].p[1], l = std::max(std::hypot(x, y), 1e-9);
                return Pt{x / l, y / l};
            };
            const Pt a = i > 0 ? dir(i - 1, i) : dir(0, 1), b = i + 1 < r.size() ? dir(i, i + 1) : a;
            Pt t{a[0] + b[0], a[1] + b[1]};
            const double l = std::hypot(t[0], t[1]);
            t = l > 1e-6 ? Pt{t[0] / l, t[1] / l} : a;
            const double c = std::max(0.5, t[0] * a[0] + t[1] * a[1]);
            out[i] = {-t[1] / c, t[0] / c};
        }
        return out;
    }
    static V3 at(const Row& r, const Pt& n, double in, double z) { return {r.p[0] + n[0] * in, r.p[1] + n[1] * in, z}; }

    // A band along a line, its picture running with the street. From `low` up to `high` it faces left (flip: right), from left to right up
    // (flip: down).
    template <class Low, class High>
    void band(const std::string& mat, const std::vector<Row>& r, const Low& low, const High& high, const Rgb& c, bool flip = false) {
        double along = 0;
        for (size_t i = 0; i + 1 < r.size(); ++i) {
            const double l = std::hypot(r[i + 1].p[0] - r[i].p[0], r[i + 1].p[1] - r[i].p[1]);
            const V3 a = low(i), b = low(i + 1), d = high(i + 1), e = high(i);
            V3 n = obj::cross(obj::sub(d, a), obj::sub(e, b));
            if (obj::cross(obj::sub(b, a), obj::sub(e, a)) == V3{0, 0, 0} && obj::cross(obj::sub(d, b), obj::sub(e, b)) == V3{0, 0, 0}) { along += l; continue; }
            n = obj::unit(flip ? n : obj::mul(n, -1));
            const double h0 = std::hypot(std::hypot(e[0] - a[0], e[1] - a[1]), e[2] - a[2]), h1 = std::hypot(std::hypot(d[0] - b[0], d[1] - b[1]), d[2] - b[2]);
            obj::Part& p = m_.part(mat);
            const uint32_t k[4] = {m_.vert(p, a, n, c, Pt{along, h0}), m_.vert(p, b, n, c, Pt{along + l, h1}), m_.vert(p, d, n, c, Pt{along + l, 0}), m_.vert(p, e, n, c, Pt{along, 0})};
            if (flip) p.idx.insert(p.idx.end(), {k[0], k[1], k[2], k[0], k[2], k[3]});
            else p.idx.insert(p.idx.end(), {k[0], k[2], k[1], k[0], k[3], k[2]});
            along += l;
        }
    }

    // The side of a tunnel or of a cutting: a raised verge, and a wall to the ceiling or to a parapet. The road is to the left.
    void wall(const std::vector<Row>& r, bool open) {
        const std::vector<Pt> n = normals(r);
        const double road = tunnels::kSurface;
        auto line = [&](double in, double up) { return [&, in, up](size_t i) { return at(r[i], n[i], in, r[i].low + road + up); }; };
        // how deep: a verge only where the walls begin to stand over it
        auto depth = [&](size_t i) { return r[i].high - r[i].low; };
        auto step = [&](size_t i) { return open ? std::clamp(depth(i) * 0.6, 0.0, kStep) : kStep; };
        auto kerbTop = [&](size_t i) { return at(r[i], n[i], kVerge, r[i].low + road + step(i)); };
        auto foot = [&](size_t i) { return at(r[i], n[i], 0, r[i].low + road + step(i)); };
        band(kConcrete, r, line(kVerge, -0.15), kerbTop, kPale, false);
        band(kConcrete, r, kerbTop, foot, kGrey, false);
        if (!open) {
            auto up = [&](double h) { return [&, h](size_t i) { return at(r[i], n[i], 0, std::min(r[i].low + road + h, r[i].high + 0.05)); }; };
            auto top = [&](size_t i) { return at(r[i], n[i], 0, r[i].high + 0.05); };
            band(kConcrete, r, foot, up(1.0), kGrey);
            band(kPanel, r, up(1.0), up(1.12), kLine);
            band(kPanel, r, up(1.12), up(3.2), kLight);
            band(kConcrete, r, up(3.2), top, kDark);
            return;
        }
        // the cutting: bare concrete with a parapet that grows with the drop, its back towards the street above
        auto parapet = [&](size_t i) { return r[i].high + std::clamp((depth(i) - 0.15) * 1.6, 0.08, 0.95); };
        auto lip = [&](size_t i) { return at(r[i], n[i], 0, parapet(i)); };
        auto back = [&](size_t i) { return at(r[i], n[i], -kThick, parapet(i)); };
        auto ground = [&](size_t i) { return at(r[i], n[i], -kThick, r[i].high - 0.4); };
        band(kConcrete, r, foot, lip, kPale);
        band(kConcrete, r, lip, back, kLight);
        band(kConcrete, r, back, ground, kPale);
        for (const size_t i : {size_t(0), r.size() - 1}) {   // the ends, where it stops at an opening
            const V3 a = lip(i), b = back(i), c = ground(i), d = at(r[i], n[i], 0, r[i].high - 0.4);
            if (i == 0) m_.quad(kConcrete, a, d, c, b, kPale);
            else m_.quad(kConcrete, a, b, c, d, kPale);
        }
    }

    // Where the slab stands out of the ground: its side, seen from outside.
    void outside(const std::vector<Row>& r) {
        const std::vector<Pt> n = normals(r);
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], -kThick, r[i].low); }, [&](size_t i) { return at(r[i], n[i], -kThick, r[i].high); }, kPale, true);
    }

    // The ceiling (side -1: seen from below) or the slab's upper side (1) over a street.
    void strip(const std::vector<Row>& r, double half, int side) {
        const std::vector<Pt> n = normals(r);
        auto edge = [&](double d) { return [&, d](size_t i) { return at(r[i], n[i], d, r[i].low); }; };
        band(kConcrete, r, edge(half), edge(-half), side < 0 ? kDark : kPale, side < 0);
    }

    void plate(const Item& i) {
        const Pt o = i.rings[0][0];
        std::vector<std::vector<Pt>> local;
        std::vector<V3> pts;
        for (const Ring2& ring : i.rings) {
            auto& l = local.emplace_back();
            for (const Pt2& p : ring) {
                l.push_back({p[0] - o[0], p[1] - o[1]});
                pts.push_back({p[0], p[1], i.heights.at(p)});
            }
        }
        const std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(local);
        for (size_t k = 0; k + 2 < idx.size(); k += 3) {
            V3 a = pts[idx[k]], b = pts[idx[k + 1]], c = pts[idx[k + 2]];
            const double up = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            if (std::abs(up) < 1e-6) continue;
            if (up > 0) std::swap(b, c);
            m_.tri(kConcrete, a, b, c, kDark);
        }
    }

    // The face over the road where the sky begins; outside is to the left of the line.
    void mouth(const std::vector<Row>& r) {
        const std::vector<Pt> n = normals(r);
        const double out = 0.25, in = -0.35;
        auto low = [&](size_t i) { return r[i].low - 0.25; };
        auto high = [&](size_t i) { return r[i].high + 0.95; };
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], out, low(i)); }, [&](size_t i) { return at(r[i], n[i], out, high(i)); }, kPale);
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], out, high(i)); }, [&](size_t i) { return at(r[i], n[i], in, high(i)); }, kLight);
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], in, high(i)); }, [&](size_t i) { return at(r[i], n[i], in, r[i].high - 0.4); }, kPale);
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], in, low(i)); }, [&](size_t i) { return at(r[i], n[i], out, low(i)); }, kGrey);
        band(kConcrete, r, [&](size_t i) { return at(r[i], n[i], in, r[i].low + 0.02); }, [&](size_t i) { return at(r[i], n[i], in, low(i)); }, kGrey);
        for (const size_t i : {size_t(0), r.size() - 1}) {
            const V3 a = at(r[i], n[i], out, high(i)), b = at(r[i], n[i], in, high(i)), c = at(r[i], n[i], in, low(i)), d = at(r[i], n[i], out, low(i));
            if (i == 0) m_.quad(kConcrete, a, d, c, b, kPale);
            else m_.quad(kConcrete, a, b, c, d, kPale);
        }
    }

    void fitting(const Item& i) {
        const Pt d{std::cos(i.angle), std::sin(i.angle)};
        const Pt in = {d[1], -d[0]};                          // from a wall towards the road (walls: the road is to the right of `angle`)
        const double road = i.z + tunnels::kSurface;
        auto p = [&](double along, double off, double z) { return V3{i.at[0] + d[0] * along + in[0] * off, i.at[1] + d[1] * along + in[1] * off, z}; };
        if (i.kind == "lamp") {
            m_.box("aluminium", p(0, 0, i.top - 0.16), d, 0.8, 0.16, 0.12, kGrey);
            const double z = i.top - 0.165;
            m_.quad(kLamp, p(-0.74, 0.13, z), p(-0.74, -0.13, z), p(0.74, -0.13, z), p(0.74, 0.13, z), {1, 1, 1});
        } else if (i.kind == "fan") {                         // a jet fan that keeps the air moving
            const V3 a = p(-1.6, 0, i.top - 0.65), b = p(1.6, 0, i.top - 0.65);
            m_.tube("metal_sheet", {a, b}, 0.42, kGrey, close_ ? 16 : 8);
            m_.column("steel", p(-1.58, 0, i.top - 0.65), p(-1.6, 0, i.top - 0.65), 0.4, 0.4, {0.03f, 0.03f, 0.03f}, close_ ? 16 : 8);
            m_.column("steel", p(1.58, 0, i.top - 0.65), p(1.6, 0, i.top - 0.65), 0.4, 0.4, {0.03f, 0.03f, 0.03f}, close_ ? 16 : 8);
            for (double s : {-1.0, 1.0}) m_.beam("steel", p(s, 0, i.top - 0.3), p(s, 0, i.top), 0.04, 0.04, kGrey);
        } else if (i.kind == "exit_sign") {                   // a lit green sign with the running man's arrow
            if (i.top < road + 2.5) return;
            const double z = road + std::min(2.3, i.top - road - 0.5);
            m_.box("aluminium", p(0, 0.05, z), d, 0.42, 0.045, 0.34, kLight, true);
            m_.quad(kExit, p(-0.4, 0.1, z + 0.02), p(0.4, 0.1, z + 0.02), p(0.4, 0.1, z + 0.32), p(-0.4, 0.1, z + 0.32), {0.05f, 0.75f, 0.25f});
            auto dot = [&](double x0, double z0, double x1, double z1) {
                m_.quad(kMark, p(x0, 0.105, z + z0), p(x1, 0.105, z + z0), p(x1, 0.105, z + z1), p(x0, 0.105, z + z1), {1, 1, 1});
            };
            if (close_) {  // a figure at a door, and an arrow
                dot(0.14, 0.05, 0.30, 0.07); dot(0.14, 0.05, 0.155, 0.29); dot(0.14, 0.275, 0.30, 0.29); dot(0.285, 0.05, 0.30, 0.29);
                dot(-0.02, 0.24, 0.03, 0.29); dot(-0.03, 0.14, 0.02, 0.23); dot(-0.1, 0.18, 0.08, 0.2); dot(-0.08, 0.06, -0.02, 0.14); dot(0.02, 0.05, 0.05, 0.15);
                dot(-0.32, 0.155, -0.16, 0.185);
                m_.tri(kMark, p(-0.36, 0.105, z + 0.17), p(-0.27, 0.105, z + 0.11), p(-0.27, 0.105, z + 0.23), {1, 1, 1});
            }
        } else if (i.kind == "sos") {                         // an emergency post: telephone, extinguisher
            m_.box("painted_metal", p(0, 0.13, road + kStep + 0.5), d, 0.45, 0.13, 1.3, {0.85f, 0.28f, 0.02f}, true);
            lettering::Board b;
            b.z = 0; b.w = 0.62; b.h = 0.3; b.cap = 0.17; b.colour = "blue"; b.lines = {"SOS"};
            letters_.draw(m_, p(0, 0.3, road + kStep + 1.4), in, b);
        } else if (i.kind == "door") {                        // an emergency exit: green frame, steel door, lit sign over it
            const double z = road + kStep, h = std::min(2.1, i.top - z - 0.5);
            if (h < 1.8) return;
            m_.box("painted_metal", p(0, 0.01, z), d, 1.0, 0.05, h + 0.25, {0.03f, 0.42f, 0.16f});
            m_.box("painted_metal", p(0, 0.05, z), d, 0.62, 0.05, h, {0.55f, 0.57f, 0.56f});
            if (close_) m_.box("steel", p(0, 0.12, z + 1.0), d, 0.5, 0.025, 0.06, {0.75f, 0.08f, 0.05f}, true);
            lettering::Board b;
            b.z = 0; b.w = 1.5; b.h = 0.34; b.cap = 0.16; b.colour = "green"; b.lines = {"SALIDA"};
            if (i.top > z + h + 0.75) letters_.draw(m_, p(0, 0.14, z + h + 0.3), in, b);
        } else if (i.kind == "limit_sign") {                  // on the mouth: no vehicles higher than...
            const Pt front{d[0], d[1]}, right = leftOf(front);
            const V3 c{i.at[0] + front[0] * 0.3, i.at[1] + front[1] * 0.3, i.z + (std::max(i.top + 0.9, i.z + 1.2) - i.z) * 0.5};
            const int sides = close_ ? 24 : 12;
            auto ring = [&](double radius, double out, const Rgb& col) {
                for (int k = 0; k < sides; ++k) {
                    auto q = [&](int j) {
                        const double a = 2 * 3.14159265358979 * j / sides;
                        return V3{c[0] + front[0] * out + right[0] * std::cos(a) * radius, c[1] + front[1] * out + right[1] * std::cos(a) * radius, c[2] + std::sin(a) * radius};
                    };
                    m_.tri("painted_metal", {c[0] + front[0] * out, c[1] + front[1] * out, c[2]}, q(k), q(k + 1), col);
                }
            };
            ring(0.5, 0, {0.75f, 0.02f, 0.02f});
            ring(0.38, 0.012, {0.9f, 0.9f, 0.9f});
            lettering::Board b;
            b.z = 0; b.w = 0.56; b.h = 0.28; b.cap = 0.19; b.colour = "white"; b.lines = {"4,5"};
            letters_.draw(m_, {c[0] + front[0] * 0.02, c[1] + front[1] * 0.02, c[2] - 0.14}, front, b, false);
        }
    }
};

// A lamp of a tunnel burns day and night. Its group lets a client switch it, and light the road under it.
json lampMaterial(const char* name, const lights::Colour& c, double strength, const char* group) {
    json m = {{"name", name},
              {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.5}}},
              {"emissiveFactor", {c[0], c[1], c[2]}},
              {"extensions", {{"KHR_materials_emissive_strength", {{"emissiveStrength", strength}}}}},
              {"extras", {{"surface_material", "light"}, {"cast_shadows", false}, {"light_group", group}}}};
    return m;
}

}  // namespace

int runTunnels(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::vector<Item> items;
    // (inside a detailed district too: its ground is cut open over the ramps)
    const LandmarkFootprints districts = LandmarkFootprints::load(ws, "tunnels");
    {
        const VectorFile db(ws.db());
        auto up = [&](const Pt& p) { const double n = dem.undulation(p[0], p[1]); return std::isfinite(n) ? n : 0.0; };
        db.each("tunnel_parts", [&](const OGRFeature* f, const OGRGeometry*) {
            Item i;
            i.kind = text(f, "kind");
            i.road = text(f, "road");
            i.half = number(f, "half", 0);
            for (const auto& r : tunnels::rowsOf(text(f, "points"))) {
                if (r.size() != 5) continue;
                const Pt p{r[0], r[1]};
                i.rows.push_back({p, r[2] + up(p), r[3] + up(p), r[4]});
            }
            if (i.rows.size() < 2) return;
            i.at = i.rows[i.rows.size() / 2].p;
            if (i.kind != "wall" && i.kind != "ceiling" && districts.covers(i.at)) return;
            items.push_back(std::move(i));
        });
        db.each("tunnel_areas", [&](const OGRFeature* f, const OGRGeometry* g) {
            if (text(f, "kind") != "ceiling") return;
            eachPolygon(g, [&](const OGRPolygon* p) {
                Item i;
                i.kind = "ceiling";
                i.rings = ringsOf(p);
                if (i.rings.empty() || i.rings[0].size() < 3) return;
                i.at = i.rings[0][0];
                i.heights = tunnels::fieldOf(text(f, "heights"));
                if (i.heights.empty()) return;
                for (auto& k : i.heights.known) k[2] += up({k[0], k[1]});
                items.push_back(std::move(i));
            });
        });
        db.each("tunnel_objects", [&](const OGRFeature* f, const OGRGeometry* g) {
            if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
            Item i;
            i.kind = text(f, "kind");
            i.road = text(f, "road");
            i.at = {g->toPoint()->getX(), g->toPoint()->getY()};
            i.z = number(f, "z", 0) + up(i.at);
            i.top = number(f, "top", 0) + up(i.at);
            i.angle = number(f, "angle", 0);
            if (i.kind == "limit_sign" && districts.covers(i.at)) return;
            items.push_back(std::move(i));
        });
    }
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "tunnels");
        std::printf("tunnels: no road tunnels in the workspace, layer not written\n");
        return 0;
    }
    const lettering::Letters letters = lettering::Letters::load(o.textures);
    static const std::set<std::string> kFittings = {"lamp", "fan", "exit_sign", "sos", "door", "limit_sign"};
    obj::LayerSpec spec;
    spec.layer = "tunnels";
    spec.schemaId = "tunnels";
    spec.className = "tunnel";
    spec.label = "tunnel";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return items[i].at; };
    std::vector<std::string> names;                          // one row of the table for each street
    std::map<std::string, int> row;
    for (const Item& i : items)
        if (row.try_emplace(i.road, int(names.size())).second) names.push_back(i.road);
    spec.featureOf = [&](size_t i) { return row.at(items[i].road); };
    spec.emit = [&](size_t i, Mesh& m) { Drawer(m, letters, false).draw(items[i]); };
    spec.emitDetail = [&](size_t i, Mesh& m) { Drawer(m, letters, true).draw(items[i]); };
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.textureDir = o.textures;
    if (!o.textures.empty() && fs::exists(o.textures / "roads/concrete.jpg")) spec.textures[kConcrete] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 3.0, 0.9};
    letters.use(spec);
    spec.materials[kLamp] = lampMaterial("tunnel_lamp", {1.0f, 0.93f, 0.8f}, 6.0, "tunnel/lamps");
    spec.materials[kExit] = lampMaterial("tunnel_exit_sign", {0.05f, 0.75f, 0.25f}, 1.2, "tunnel/signs");
    spec.materials[kMark] = lampMaterial("tunnel_exit_mark", {1, 1, 1}, 1.5, "tunnel/signs");
    spec.classProps = {{"road", {{"type", "STRING"}, {"description", "the OSM way, or the junction in roads.xml"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids;
        for (int r : rows) ids.push_back(names[size_t(r)]);
        return json{{"road", g.stringColumn(ids)}};
    };
    std::map<std::string, size_t> count;
    for (const Item& i : items) ++count[i.kind];
    spec.extras = {{"tunnel_mouths", count["mouth"]}, {"tunnel_lamps", count["lamp"]},
                   {"credits", json::array({"Tunnels: OpenStreetMap contributors, ODbL; depth and models procedural; textures Poly Haven, CC0"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("tunnels: %zu streets and junctions, %zu mouths, %zu lamps; %zu tiles, %.2f M triangles; %.1fs\n", names.size(), count["mouth"], count["lamp"],
                r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
