// spain-tiler buildings: extruded OSM footprints with per-building metadata (EXT_mesh_features).
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <set>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;
using Ring = std::vector<Pt>;

enum class RoofShape { Flat, Gabled, Hipped, Skillion };

RoofShape parseShape(const std::string& s) {
    if (s == "gabled" || s == "saltbox" || s == "gambrel") return RoofShape::Gabled;
    if (s == "hipped" || s == "half-hipped" || s == "pyramidal" || s == "side_hipped") return RoofShape::Hipped;
    if (s == "skillion" || s == "lean_to") return RoofShape::Skillion;
    return RoofShape::Flat;
}
const char* shapeName(RoofShape s) {
    switch (s) {
        case RoofShape::Gabled: return "gabled";
        case RoofShape::Hipped: return "hipped";
        case RoofShape::Skillion: return "skillion";
        default: return "flat";
    }
}

struct Building {
    std::string osmId, type, name;
    double height = 6, levels = std::numeric_limits<double>::quiet_NaN();
    double groundMin = 0, groundMax = 0, groundMean = 0, area = 0;
    std::vector<std::vector<Ring>> polys;  // EPSG:25830, ring 0 exterior
    double lon = 0, lat = 0;               // centroid
    std::string roofShapeTag;              // OSM roof:shape
    int facade = 0, roof = 0;              // texture sets (with textures)
    RoofShape shape = RoofShape::Flat;
    double pitch = 0, maxRise = 0;         // slope (rise / run) and ridge-height cap of a pitched roof
    std::array<float, 3> tint{1, 1, 1};
};

double signedArea(const Ring& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += (r[j][0] - r[i][0]) * (r[j][1] + r[i][1]);
    return a / 2;  // > 0 for counter-clockwise
}

std::array<float, 3> colorFor(const std::string& type) {
    static const std::map<std::string, std::array<float, 3>> c = {
        {"house", {0.87f, 0.80f, 0.68f}},      {"residential", {0.87f, 0.80f, 0.68f}},
        {"apartments", {0.85f, 0.76f, 0.64f}}, {"detached", {0.88f, 0.82f, 0.70f}},
        {"terrace", {0.86f, 0.78f, 0.66f}},    {"commercial", {0.70f, 0.78f, 0.86f}},
        {"retail", {0.72f, 0.80f, 0.88f}},     {"office", {0.68f, 0.76f, 0.86f}},
        {"industrial", {0.66f, 0.66f, 0.68f}}, {"warehouse", {0.62f, 0.62f, 0.64f}},
        {"church", {0.86f, 0.74f, 0.55f}},     {"chapel", {0.86f, 0.74f, 0.55f}},
        {"school", {0.88f, 0.70f, 0.60f}},     {"garage", {0.60f, 0.56f, 0.52f}},
        {"shed", {0.58f, 0.52f, 0.46f}},       {"farm_auxiliary", {0.70f, 0.62f, 0.50f}},
        {"barn", {0.66f, 0.52f, 0.40f}}};
    auto it = c.find(type);
    return it != c.end() ? it->second : std::array<float, 3>{0.80f, 0.79f, 0.77f};
}

// Minimum-area enclosing rectangle (rotating calipers over the convex hull) for coarse boxes.
Ring minAreaRect(const Ring& pts) {
    Ring p = pts;
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    if (p.size() < 3) return pts;
    auto crossz = [](const Pt& o, const Pt& a, const Pt& b) {
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    };
    Ring hull(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    hull.resize(k - 1);
    double best = 1e300;
    Ring rect;
    for (size_t i = 0; i < hull.size(); ++i) {
        const Pt& a = hull[i];
        const Pt& b = hull[(i + 1) % hull.size()];
        double ex = b[0] - a[0], ey = b[1] - a[1], len = std::hypot(ex, ey);
        if (len == 0) continue;
        ex /= len; ey /= len;
        double lo1 = 1e300, hi1 = -1e300, lo2 = 1e300, hi2 = -1e300;
        for (auto& q : hull) {
            const double u = q[0] * ex + q[1] * ey, v = -q[0] * ey + q[1] * ex;
            lo1 = std::min(lo1, u); hi1 = std::max(hi1, u);
            lo2 = std::min(lo2, v); hi2 = std::max(hi2, v);
        }
        const double area = (hi1 - lo1) * (hi2 - lo2);
        if (area < best) {
            best = area;
            auto P = [&](double u, double v) { return Pt{u * ex - v * ey, u * ey + v * ex}; };
            rect = {P(lo1, lo2), P(hi1, lo2), P(hi1, hi2), P(lo1, hi2)};
        }
    }
    return rect;
}

struct MeshOut {
    std::vector<float> pos, nrm, col, uv, fid;
    std::vector<uint32_t> idx;
};

// --- texture sets (assets/textures/textures.json, from tools/import_building_textures.py) -------------------------
struct TexSet {
    std::string name, file;
    double sizeU = 1, sizeV = 1, bay = 0;  // metres per texture repeat; bay > 0: whole window bays per wall
    std::array<float, 3> avg{0.8f, 0.8f, 0.8f};
    std::vector<RoofShape> shapes;  // roofs: weighted shape list
    double pitch = 0, maxRise = 0;  // roofs: slope (rise / run), ridge-height cap
};
struct Rule {
    std::set<std::string> types;  // "*" matches any
    double minArea = 0;
    std::vector<int> facades, roofs;
};
struct Textures {
    fs::path dir;
    json source;
    std::vector<TexSet> facades, roofs;
    std::map<int, int> plain;  // facade -> facade without windows
    double minWindowsHeight = 0;
    double minRectangularity = 0.6;
    std::vector<Rule> rules;
};

std::optional<Textures> loadTextures(const fs::path& dir) {
    if (dir.empty() || !fs::exists(dir / "textures.json")) return std::nullopt;
    const json j = readJsonFile(dir / "textures.json");
    Textures t;
    t.dir = dir;
    t.source = j.at("source");
    std::map<std::string, int> fIdx, rIdx;
    auto load = [&](const json& sets, std::vector<TexSet>& out, std::map<std::string, int>& idx) {
        for (auto& [name, v] : sets.items()) {
            TexSet ts;
            ts.name = name;
            ts.file = v.at("file");
            ts.sizeU = v.at("size_m")[0];
            ts.sizeV = v.at("size_m")[1];
            if (v.value("windows", false)) ts.bay = v.at("bay_m");
            for (auto& sh : v.value("shapes", json::array())) ts.shapes.push_back(parseShape(sh.get<std::string>()));
            ts.pitch = std::tan(v.value("pitch_deg", 0.0) * std::numbers::pi / 180.0);
            ts.maxRise = v.value("max_rise_m", 0.0);
            const auto& c = v.at("avg_color_linear");
            ts.avg = {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()};
            if (!fs::exists(dir / ts.file)) throw std::runtime_error("texture missing: " + (dir / ts.file).string());
            idx[name] = int(out.size());
            out.push_back(ts);
        }
    };
    load(j.at("facades"), t.facades, fIdx);
    load(j.at("roofs"), t.roofs, rIdx);
    for (auto& [from, to] : j.value("plain_variant", json::object()).items()) t.plain[fIdx.at(from)] = fIdx.at(to.get<std::string>());
    t.minWindowsHeight = j.value("min_windows_height_m", 0.0);
    t.minRectangularity = j.value("min_rectangularity", 0.6);
    for (auto& r : j.at("rules")) {
        Rule rule;
        for (auto& ty : r.at("types")) rule.types.insert(ty.get<std::string>());
        rule.minArea = r.value("min_area_m2", 0.0);
        for (auto& f : r.at("facades")) rule.facades.push_back(fIdx.at(f.get<std::string>()));
        for (auto& f : r.at("roofs")) rule.roofs.push_back(rIdx.at(f.get<std::string>()));
        t.rules.push_back(rule);
    }
    if (t.rules.empty()) throw std::runtime_error("textures.json has no rules");
    return t;
}

uint64_t fnv1a(const std::string& s, uint64_t salt) {
    uint64_t h = 1469598103934665603ull ^ salt;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// Picks a facade and a roof for a building (stable: hash of osm_id).
void assignTextures(Building& b, const Textures& t) {
    for (auto& r : t.rules) {
        if (!(r.types.count("*") || r.types.count(b.type))) continue;
        if (b.area < r.minArea) continue;
        b.facade = r.facades[fnv1a(b.osmId, 1) % r.facades.size()];
        b.roof = r.roofs[fnv1a(b.osmId, 2) % r.roofs.size()];
        if (b.height < t.minWindowsHeight)
            if (auto it = t.plain.find(b.facade); it != t.plain.end()) b.facade = it->second;
        break;
    }
    // roof shape: OSM roof:shape when tagged (and the roof set is pitched), otherwise the roof set's list
    const TexSet& rs = t.roofs[b.roof];
    b.pitch = rs.pitch;
    b.maxRise = rs.maxRise;
    if (!rs.shapes.empty()) b.shape = rs.shapes[fnv1a(b.osmId, 5) % rs.shapes.size()];
    if (!b.roofShapeTag.empty() && rs.pitch > 0) b.shape = parseShape(b.roofShapeTag);
    if (b.pitch <= 0) b.shape = RoofShape::Flat;
    // small per-building brightness variation, so a street of the same facade isn't uniform
    const float v = 0.88f + 0.12f * float(fnv1a(b.osmId, 3) % 1000) / 999.f;
    b.tint = {v, v * (0.99f + 0.01f * float(fnv1a(b.osmId, 4) % 100) / 99.f), v * 0.985f};
}

// One extruded surface: where its triangles go and how they are coloured and mapped.
struct Surf {
    MeshOut* mesh;
    std::array<float, 3> color;
    const TexSet* tex = nullptr;  // null: no TEXCOORD_0
};

// Roof surface over a footprint: the lower envelope of up to 4 planes, each rising inwards from one side of the
// footprint's minimum-area rectangle (hipped: all 4 sides; gabled: the 2 long sides; skillion: 1 long side). For a
// rectangle this is the exact roof; for other footprints it is the rectangle's roof cut by the footprint. Heights are
// above the eaves; coordinates are local (relative to the footprint's first vertex).
struct RoofModel {
    int n = 0;  // 0: flat
    std::array<Pt, 4> p0{}, nrm{}, dir{};  // a point on each eave line, its inward normal, its direction
    double slope = 0;
    double plane(int k, const Pt& p) const { return slope * ((p[0] - p0[k][0]) * nrm[k][0] + (p[1] - p0[k][1]) * nrm[k][1]); }
    double h(const Pt& p) const {
        double v = std::numeric_limits<double>::max();
        for (int k = 0; k < n; ++k) v = std::min(v, plane(k, p));
        return n ? std::max(v, 0.0) : 0.0;
    }
};

RoofModel makeRoof(const Ring& exterior, const Pt& o, RoofShape shape, double pitch, double maxRise, double minRect) {
    RoofModel r;
    if (shape == RoofShape::Flat || pitch <= 0 || exterior.size() < 3) return r;
    const Ring rect = minAreaRect(exterior);
    if (rect.size() != 4) return r;
    const double rectArea = std::abs(signedArea(rect));
    if (rectArea <= 0 || std::abs(signedArea(exterior)) / rectArea < minRect) return r;
    std::array<double, 4> len{};
    for (int k = 0; k < 4; ++k) len[k] = std::hypot(rect[(k + 1) % 4][0] - rect[k][0], rect[(k + 1) % 4][1] - rect[k][1]);
    const int longSide = len[0] >= len[1] ? 0 : 1;
    const double shortLen = std::min(len[0], len[1]);
    if (shortLen < 1.0) return r;
    std::vector<int> sides;
    if (shape == RoofShape::Hipped) sides = {0, 1, 2, 3};
    else if (shape == RoofShape::Gabled) sides = {longSide, longSide + 2};
    else sides = {longSide};
    const double run = shape == RoofShape::Skillion ? shortLen : shortLen / 2;
    r.slope = std::min(pitch, maxRise / run);
    const bool ccw = signedArea(rect) > 0;
    for (int k : sides) {
        const Pt& a = rect[k];
        const Pt& b = rect[(k + 1) % 4];
        const double dx = (b[0] - a[0]) / len[k], dy = (b[1] - a[1]) / len[k];
        r.p0[r.n] = {a[0] - o[0], a[1] - o[1]};
        r.dir[r.n] = {dx, dy};
        r.nrm[r.n] = ccw ? Pt{-dy, dx} : Pt{dy, -dx};  // inward: left of a CCW edge
        ++r.n;
    }
    return r;
}

// Sutherland-Hodgman: keep the part of a convex polygon where f(p) <= 0 (f linear).
template <class F>
std::vector<Pt> clipHalf(const std::vector<Pt>& poly, F f) {
    std::vector<Pt> out;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Pt& a = poly[i];
        const Pt& b = poly[(i + 1) % poly.size()];
        const double fa = f(a), fb = f(b);
        if (fa <= 0) out.push_back(a);
        if ((fa < 0 && fb > 0) || (fa > 0 && fb < 0)) {
            const double t = fa / (fa - fb);
            out.push_back({a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])});
        }
    }
    return out;
}

// Extrude one polygon (rings in EPSG:25830) from base up to the eaves at `eave`, with a roof on top. Wall UVs are in
// texture repeats: u along the wall (whole window bays when the facade has windows), v from the ground (1 at `ground`,
// decreasing upwards, so image row 0 is the top of the repeat). Wall tops follow the roof, which also closes gable ends.
// Roof UVs: u along each roof face's eave, v up the slope.
void extrude(const std::vector<Ring>& rings, double base, double eave, double ground, float featureId, const Surf& wall,
             const Surf& top, Pt roofDir, RoofShape shape, double pitch, double maxRise, double minRect,
             const Projector& proj, const Vec3& center) {
    if (rings.empty() || rings[0].size() < 3) return;
    auto ecef = [&](const Pt& p, double h) {
        double x = p[0], y = p[1];
        proj.toGeo(x, y);
        return toYUp(geodeticToEcef(x, y, h) - center);
    };
    auto upAt = [&](const Pt& p) {
        double x = p[0], y = p[1];
        proj.toGeo(x, y);
        return toYUp(ellipsoidNormal(x, y));
    };
    auto add = [&](MeshOut& m, const Vec3& p, const Vec3& n, const std::array<float, 3>& c, float u, float v) {
        m.pos.insert(m.pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        m.col.insert(m.col.end(), c.begin(), c.end());
        m.uv.insert(m.uv.end(), {u, v});
        m.fid.push_back(featureId);
        return uint32_t(m.pos.size() / 3 - 1);
    };
    // Normalise orientation: exterior CCW, holes CW; drop the closing duplicate.
    std::vector<Ring> rs;
    for (size_t i = 0; i < rings.size(); ++i) {
        Ring r = rings[i];
        if (r.size() > 1 && r.front() == r.back()) r.pop_back();
        if (r.size() < 3) continue;
        const bool ccw = signedArea(r) > 0;
        if ((i == 0) != ccw) std::reverse(r.begin(), r.end());
        rs.push_back(r);
    }
    if (rs.empty()) return;
    const Pt o = rs[0][0];
    const Vec3 up = upAt(o);
    const RoofModel roofM = makeRoof(rs[0], o, shape, pitch, maxRise, minRect);
    auto local = [&](const Pt& p) { return Pt{p[0] - o[0], p[1] - o[1]}; };
    auto world = [&](const Pt& p) { return Pt{p[0] + o[0], p[1] + o[1]}; };

    // Walls: for CCW rings the outside is on the right of each edge, so u runs left to right seen from outside. Each
    // edge is split where the roof face above it changes, so its top follows the roof.
    MeshOut& wm = *wall.mesh;
    auto vAt = [&](double h) { return wall.tex ? float(1.0 - (h - ground) / wall.tex->sizeV) : 0.f; };
    for (auto& r : rs)
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt a = local(r[i]), b = local(r[(i + 1) % r.size()]);
            const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (len < 1e-6) continue;
            float u1 = 0;
            if (wall.tex) {
                const double bays = wall.tex->bay > 0 ? std::round(len / wall.tex->bay) : 0;
                // whole bays keep windows centred on each wall; very short walls just show a slice of the wall
                u1 = float(bays >= 1 ? bays * wall.tex->bay / wall.tex->sizeU : len / wall.tex->sizeU);
            }
            std::vector<double> ts{0.0, 1.0};
            for (int p = 0; p < roofM.n; ++p)
                for (int q = p + 1; q < roofM.n; ++q) {
                    const double fa = roofM.plane(p, a) - roofM.plane(q, a), fb = roofM.plane(p, b) - roofM.plane(q, b);
                    if ((fa < 0 && fb > 0) || (fa > 0 && fb < 0)) ts.push_back(fa / (fa - fb));
                }
            std::sort(ts.begin(), ts.end());
            // (b - a) x up points outwards for a CCW ring (east x up = south: outside of a ring running east)
            const Vec3 nOut = normalize(cross(ecef(world(b), base) - ecef(world(a), base), up));
            for (size_t k = 0; k + 1 < ts.size(); ++k) {
                if (ts[k + 1] - ts[k] < 1e-9) continue;
                const Pt pa{a[0] + ts[k] * (b[0] - a[0]), a[1] + ts[k] * (b[1] - a[1])};
                const Pt pb{a[0] + ts[k + 1] * (b[0] - a[0]), a[1] + ts[k + 1] * (b[1] - a[1])};
                const double ha = eave + roofM.h(pa), hb = eave + roofM.h(pb);
                const float ua = float(ts[k]) * u1, ub = float(ts[k + 1]) * u1;
                const uint32_t i0 = add(wm, ecef(world(pa), base), nOut, wall.color, ua, vAt(base)),
                               i1 = add(wm, ecef(world(pb), base), nOut, wall.color, ub, vAt(base)),
                               i2 = add(wm, ecef(world(pb), hb), nOut, wall.color, ub, vAt(hb)),
                               i3 = add(wm, ecef(world(pa), ha), nOut, wall.color, ua, vAt(ha));
                wm.idx.insert(wm.idx.end(), {i0, i1, i2, i0, i2, i3});
            }
        }

    // Roof: earcut the footprint (local coordinates keep precision), then cut each triangle into the roof faces.
    MeshOut& rm = *top.mesh;
    std::vector<std::vector<Pt>> poly;
    std::vector<Pt> flat;
    for (auto& r : rs) {
        std::vector<Pt> lr;
        for (auto& p : r) { lr.push_back(local(p)); flat.push_back(local(p)); }
        poly.push_back(lr);
    }
    const std::vector<uint32_t> tri = mapbox::earcut<uint32_t>(poly);
    auto emit = [&](const std::vector<Pt>& piece, int face) {
        // fan-triangulate a convex piece lying on one roof face (face -1: flat)
        for (size_t k = 1; k + 1 < piece.size(); ++k) {
            std::array<Pt, 3> t{piece[0], piece[k], piece[k + 1]};
            const double s2 = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[1][1] - t[0][1]) * (t[2][0] - t[0][0]);
            if (std::abs(s2) < 1e-6) continue;
            if (s2 < 0) std::swap(t[1], t[2]);
            std::array<Vec3, 3> P;
            for (int q = 0; q < 3; ++q) P[q] = ecef(world(t[q]), eave + (face < 0 ? 0.0 : roofM.plane(face, t[q])));
            const Vec3 nrm = face < 0 ? up : normalize(cross(P[1] - P[0], P[2] - P[0]));
            uint32_t ids[3];
            for (int q = 0; q < 3; ++q) {
                float u = 0, v = 0;
                if (top.tex) {
                    if (face < 0) {
                        u = float((t[q][0] * roofDir[0] + t[q][1] * roofDir[1]) / top.tex->sizeU);
                        v = float((-t[q][0] * roofDir[1] + t[q][1] * roofDir[0]) / top.tex->sizeV);
                    } else {
                        const Pt& d = roofM.dir[face];
                        const Pt rel{t[q][0] - roofM.p0[face][0], t[q][1] - roofM.p0[face][1]};
                        u = float((rel[0] * d[0] + rel[1] * d[1]) / top.tex->sizeU);
                        // distance up the slope; image rows run along the eave
                        v = float(-(rel[0] * roofM.nrm[face][0] + rel[1] * roofM.nrm[face][1]) *
                                  std::sqrt(1 + roofM.slope * roofM.slope) / top.tex->sizeV);
                    }
                }
                ids[q] = add(rm, P[q], nrm, top.color, u, v);
            }
            rm.idx.insert(rm.idx.end(), {ids[0], ids[1], ids[2]});
        }
    };
    for (size_t i = 0; i + 2 < tri.size(); i += 3) {
        const std::vector<Pt> t{flat[tri[i]], flat[tri[i + 1]], flat[tri[i + 2]]};
        if (roofM.n == 0) { emit(t, -1); continue; }
        for (int f = 0; f < roofM.n; ++f) {
            std::vector<Pt> piece = t;
            for (int g = 0; g < roofM.n && piece.size() >= 3; ++g)
                if (g != f) piece = clipHalf(piece, [&](const Pt& p) { return roofM.plane(f, p) - roofM.plane(g, p); });
            if (piece.size() >= 3) emit(piece, f);
        }
    }
}

// Direction of the longest side of the building's minimum-area rectangle (roof tile rows run along it).
Pt longAxis(const Building& b) {
    Ring all;
    for (auto& p : b.polys) all.insert(all.end(), p[0].begin(), p[0].end());
    const Ring r = minAreaRect(all);
    if (r.size() < 4) return {1, 0};
    const double ax = r[1][0] - r[0][0], ay = r[1][1] - r[0][1], bx = r[2][0] - r[1][0], by = r[2][1] - r[1][1];
    const bool aLong = std::hypot(ax, ay) >= std::hypot(bx, by);
    const double x = aLong ? ax : bx, y = aLong ? ay : by, l = std::hypot(x, y);
    return l > 0 ? Pt{x / l, y / l} : Pt{1, 0};
}

std::vector<uint8_t> buildGlb(const std::vector<const Building*>& bs, bool coarse, const Projector& proj,
                              const Textures* tex, const std::string& assetPrefix) {
    double lonS = 0, latS = 0, hS = 0;
    for (auto* b : bs) { lonS += b->lon; latS += b->lat; hS += b->groundMean; }
    const double n = double(bs.size());
    const Vec3 center = geodeticToEcef(lonS / n, latS / n, hS / n);
    // Meshes by material: textured tiles get one per facade and roof set; boxes and untextured tiles one in all.
    const bool textured = tex && !coarse;
    std::map<int, MeshOut> meshes;  // key: facade index, or 1000 + roof index; -1 untextured
    for (size_t i = 0; i < bs.size(); ++i) {
        const Building& b = *bs[i];
        const double base = b.groundMin - 1.0;  // sink slightly: the terrain mesh has up to 0.5 m error
        const double roof = std::max(b.groundMean + b.height, b.groundMax + 1.0);  // eaves
        const double minRect = tex ? tex->minRectangularity : 1.0;
        Surf wall{nullptr, colorFor(b.type)}, top{nullptr, {}};
        if (textured) {
            wall = {&meshes[b.facade], b.tint, &tex->facades[b.facade]};
            top = {&meshes[1000 + b.roof], b.tint, &tex->roofs[b.roof]};
        } else {
            MeshOut* m = &meshes[-1];
            if (tex) {  // distant boxes: the texture sets' average colours, so the switch to textures is smooth
                const auto& fa = tex->facades[b.facade].avg;
                const auto& ra = tex->roofs[b.roof].avg;
                wall = {m, {fa[0] * b.tint[0], fa[1] * b.tint[1], fa[2] * b.tint[2]}};
                top = {m, {ra[0] * b.tint[0], ra[1] * b.tint[1], ra[2] * b.tint[2]}};
            } else {
                wall = {m, colorFor(b.type)};
                top = {m, {wall.color[0] * 0.85f, wall.color[1] * 0.85f, wall.color[2] * 0.85f}};
            }
        }
        const Pt dir = textured ? longAxis(b) : Pt{1, 0};
        if (coarse) {
            Ring all;
            for (auto& p : b.polys) all.insert(all.end(), p[0].begin(), p[0].end());
            extrude({minAreaRect(all)}, base, roof, b.groundMean, float(i), wall, top, dir, b.shape, b.pitch, b.maxRise,
                    minRect, proj, center);
        } else {
            for (auto& p : b.polys)
                extrude(p, base, roof, b.groundMean, float(i), wall, top, dir, b.shape, b.pitch, b.maxRise, minRect, proj,
                        center);
        }
    }
    GltfBuilder g;
    std::vector<std::string> ids, types, names, facades, roofs, shapes;
    std::vector<float> heights, levels, ground;
    for (auto* b : bs) {
        ids.push_back(b->osmId);
        types.push_back(b->type);
        names.push_back(b->name);
        heights.push_back(float(b->height));
        levels.push_back(std::isnan(b->levels) ? -1.f : float(b->levels));
        ground.push_back(float(b->groundMin));
        if (tex) {
            facades.push_back(tex->facades[b->facade].name);
            roofs.push_back(tex->roofs[b->roof].name);
            shapes.push_back(shapeName(b->shape));
        }
    }
    json classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"building", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"levels", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                       {"ground_height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}}};
    if (tex) {
        classProps["facade"] = {{"type", "STRING"}, {"description", "texture set of the walls (textures.json)"}};
        classProps["roof"] = {{"type", "STRING"}, {"description", "texture set of the roof (textures.json)"}};
        classProps["roof_shape"] = {{"type", "STRING"}, {"description", "flat, gabled, hipped or skillion (flat when the footprint is not rectangular enough)"}};
    }
    json schema = {{"id", "spain_buildings"}, {"classes", {{"building", {{"properties", classProps}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},
                  {"height", g.floatColumn(heights)},
                  {"levels", g.floatColumn(levels)},
                  {"ground_height", g.floatColumn(ground)}};
    // A string column whose values are all empty would need a zero-length buffer view, which glTF
    // forbids; optional properties can simply be left out of the table instead.
    auto anyText = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
    };
    if (anyText(types)) props["building"] = g.stringColumn(types);
    if (anyText(names)) props["name"] = g.stringColumn(names);
    if (tex) {
        props["facade"] = g.stringColumn(facades);
        props["roof"] = g.stringColumn(roofs);
        props["roof_shape"] = g.stringColumn(shapes);
    }
    json table = {{"class", "building"}, {"count", bs.size()}, {"properties", props}};
    g.doc()["extensions"]["EXT_structural_metadata"] = {{"schema", schema}, {"propertyTables", json::array({table})}};

    const int sampler = textured ? g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497) : -1;  // REPEAT
    json prims = json::array();
    for (auto& [key, m] : meshes) {
        if (m.idx.empty()) continue;
        json mat;
        if (key < 0) {
            mat = {{"name", coarse ? "building_box" : "building"},
                   {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}}};
        } else {
            const TexSet& ts = key >= 1000 ? tex->roofs[key - 1000] : tex->facades[key];
            const int t = g.addTexture(g.addImageUri(assetPrefix + ts.file), sampler);
            mat = {{"name", (key >= 1000 ? "roof_" : "facade_") + ts.name},
                   {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", t}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}}};
        }
        json attrs = {{"POSITION", g.addVec3(m.pos, true)},
                      {"NORMAL", g.addVec3(m.nrm, false)},
                      {"COLOR_0", g.addVec3(m.col, false)},
                      {"_FEATURE_ID_0", g.addScalarF(m.fid)}};
        if (key >= 0) attrs["TEXCOORD_0"] = g.addVec2(m.uv);
        prims.push_back({{"attributes", attrs},
                         {"indices", g.addIndices(m.idx, uint32_t(m.pos.size() / 3))},
                         {"material", g.addMaterial(mat)},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", bs.size()}, {"attribute", 0}, {"propertyTable", 0},
                                                          {"label", "building"}}})}}}}}});
    }
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const int mesh = g.addMesh({{"name", coarse ? "building boxes" : "buildings"}, {"primitives", prims}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

double field(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return fallback;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : fallback;
}

}  // namespace

int runBuildings(const BuildingsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "buildings";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    GDALDataset* db = GDALDataset::FromHandle(
        GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    OGRLayer* layer = db->GetLayerByName("osm_buildings");
    if (!layer) throw std::runtime_error("no osm_buildings layer in the workspace database");
    Projector proj;

    std::vector<Building> bs;
    size_t skipped = 0;
    for (auto& f : *layer) {
        OGRGeometry* geom = f->GetGeometryRef();
        if (!geom) continue;
        Building b;
        b.osmId = f->GetFieldAsString("osm_id");
        b.type = f->GetFieldAsString("building");
        b.name = f->GetFieldAsString("name");
        if (f->GetFieldIndex("roof_shape") >= 0) b.roofShapeTag = f->GetFieldAsString("roof_shape");
        b.groundMin = field(f.get(), "ground_min", NAN);
        b.groundMax = field(f.get(), "ground_max", b.groundMin);
        b.groundMean = field(f.get(), "ground_mean", b.groundMin);
        if (std::isnan(b.groundMin)) { ++skipped; continue; }
        b.levels = field(f.get(), "levels", NAN);
        b.height = field(f.get(), "height", NAN);
        if (std::isnan(b.height) || b.height <= 0) b.height = std::isnan(b.levels) ? 6.0 : b.levels * 3.0 + 1.0;
        b.height = std::clamp(b.height, 2.0, 300.0);
        b.area = field(f.get(), "area_m2", 0);
        auto addPoly = [&](const OGRPolygon* p) {
            std::vector<Ring> rings;
            auto conv = [](const OGRLinearRing* lr) {
                Ring r;
                for (int i = 0; i < lr->getNumPoints(); ++i) r.push_back({lr->getX(i), lr->getY(i)});
                return r;
            };
            rings.push_back(conv(p->getExteriorRing()));
            for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(conv(p->getInteriorRing(i)));
            b.polys.push_back(rings);
        };
        const auto gt = wkbFlatten(geom->getGeometryType());
        if (gt == wkbPolygon) addPoly(geom->toPolygon());
        else if (gt == wkbMultiPolygon)
            for (auto* p : *geom->toMultiPolygon()) addPoly(p);
        if (b.polys.empty()) continue;
        // area-weighted centroid of the exterior rings (OGR's Centroid() needs GEOS, not built in)
        double cx = 0, cy = 0, aw = 0;
        for (auto& p : b.polys) {
            const Ring& r = p[0];
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const double c = r[j][0] * r[i][1] - r[i][0] * r[j][1];
                cx += (r[j][0] + r[i][0]) * c;
                cy += (r[j][1] + r[i][1]) * c;
                aw += c;
            }
        }
        if (std::abs(aw) < 1e-9) { cx = b.polys[0][0][0][0]; cy = b.polys[0][0][0][1]; }
        else { cx /= 3 * aw; cy /= 3 * aw; }
        b.lon = cx;
        b.lat = cy;
        proj.toGeo(b.lon, b.lat);
        bs.push_back(std::move(b));
    }
    GDALClose(db);
    std::printf("buildings: %zu footprints (%zu without ground height skipped)\n", bs.size(), skipped);

    // Texture sets: copied once to buildings/assets/, referenced by every tile.
    const std::optional<Textures> tex = loadTextures(o.textures);
    if (tex) {
        std::map<std::string, size_t> perFacade;
        for (auto& b : bs) {
            assignTextures(b, *tex);
            // metadata reports the roof actually built: the largest part decides
            if (b.shape != RoofShape::Flat) {
                const Ring* ext = nullptr;
                for (auto& p : b.polys)
                    if (!ext || std::abs(signedArea(p[0])) > std::abs(signedArea(*ext))) ext = &p[0];
                const double ra = std::abs(signedArea(minAreaRect(*ext)));
                if (ra <= 0 || std::abs(signedArea(*ext)) / ra < tex->minRectangularity) b.shape = RoofShape::Flat;
            }
            ++perFacade[tex->facades[b.facade].name];
            ++perFacade[std::string("roof ") + shapeName(b.shape)];
        }
        fs::create_directories(out / "assets");
        for (const char* d : {"facades", "roofs"})
            fs::copy(tex->dir / d, out / "assets" / d, fs::copy_options::recursive);
        if (fs::exists(tex->dir / "LICENSE.txt")) fs::copy_file(tex->dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
        std::printf("buildings: textures from %s:", tex->dir.string().c_str());
        for (auto& [f, k] : perFacade) std::printf(" %s %zu;", f.c_str(), k);
        std::printf("\n");
    } else if (!o.textures.empty()) {
        std::printf("buildings: no %s, untextured\n", (o.textures / "textures.json").string().c_str());
    }

    std::map<TileId, std::vector<const Building*>> fine, coarse;
    for (auto& b : bs) {
        const TileId t = tileAt(o.contentLevel, b.lon, b.lat);
        fine[t].push_back(&b);
        if (b.area >= o.coarseMinArea) coarse[t.ancestor(o.coarseLevel)].push_back(&b);
    }

    struct Job { TileId id; bool coarse; };
    std::vector<Job> jobs;
    for (auto& [t, v] : fine) jobs.push_back({t, false});
    for (auto& [t, v] : coarse) jobs.push_back({t, true});
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) projs.push_back(std::make_unique<Projector>());
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned t) {
        const auto& j = jobs[i];
        const auto& list = j.coarse ? coarse[j.id] : fine[j.id];
        writeFile(out / (j.id.path() + ".glb"), buildGlb(list, j.coarse, *projs[t], tex ? &*tex : nullptr, "../../assets/"));
        Region r;
        for (auto* b : list) {
            for (auto& p : b->polys)
                for (auto& pt : p[0]) {
                    double x = pt[0], y = pt[1];
                    projs[t]->toGeo(x, y);
                    r.addRect({x, y, x, y});
                }
            r.addHeight(b->groundMin - 1.0);
            r.addHeight(std::max(b->groundMean + b->height, b->groundMax + 1.0) +
                        (b->shape == RoofShape::Flat ? 0.0 : b->maxRise));
        }
        regions[i] = r;
    });

    // Tree: root -> coarse-level tiles (boxes of large buildings) -> content-level tiles (all buildings).
    std::map<TileId, Region> fineR, coarseR;
    std::map<TileId, std::vector<TileId>> kids;
    for (size_t i = 0; i < jobs.size(); ++i) (jobs[i].coarse ? coarseR : fineR)[jobs[i].id] = regions[i];
    for (auto& [t, r] : fineR) kids[t.ancestor(o.coarseLevel)].push_back(t);
    Region total;
    json children = json::array();
    for (auto& [ct, list] : kids) {
        Region cr;
        json kj = json::array();
        for (auto& t : list) {
            cr.add(fineR[t]);
            kj.push_back({{"boundingVolume", fineR[t].toJson()}, {"geometricError", 0.0},
                          {"content", {{"uri", t.path() + ".glb"}}}});
        }
        json node = {{"geometricError", o.detailError}, {"refine", "REPLACE"}, {"children", kj}};
        if (coarseR.count(ct)) {
            cr.add(coarseR[ct]);
            node["content"] = {{"uri", ct.path() + ".glb"}};
        }
        node["boundingVolume"] = cr.toJson();
        total.add(cr);
        children.push_back(node);
    }
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", 1000.0}, {"refine", "REPLACE"},
                 {"children", children}};
    json extras = {{"layer", "buildings"}, {"buildings", bs.size()}, {"content_level", o.contentLevel},
                   {"coarse_level", o.coarseLevel}, {"textured", tex.has_value()}};
    if (tex) {
        extras["textures"] = {{"source", tex->source.value("name", std::string())}, {"files", "assets/"}};
        extras["credits"] = json::array({"Building textures: ambientCG (ambientcg.com), CC0 1.0"});
    }
    writeJson(out / "tileset.json",
              tilesetDoc(root, 2000.0, extras),
              1);
    std::printf("buildings: %zu content tiles + %zu coarse tiles in %.1fs\n", fine.size(), coarse.size(),
                timer.seconds());
    return 0;
}

}  // namespace st
