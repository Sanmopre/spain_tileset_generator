// tiler buildings: extruded OSM footprints with per-building metadata (EXT_mesh_features), filled in and
// dressed by area profile (zones/profiles.json): heights for untagged buildings, and in city profiles parapets,
// cornices, rooftop housings, solar panels, balconies, entrances, shopfronts, AC units and antennas.
#include <algorithm>
#include <climits>
#include <set>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <set>

#include <mapbox/earcut.hpp>

#include "building_details.hpp"
#include "building_profiles.hpp"
#include "commands.hpp"
#include "common.hpp"
#include "district.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "mask.hpp"
#include "lights.hpp"
#include "vectors.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;
using Ring = std::vector<Pt>;
using bdetail::minAreaRect;
using bdetail::simplifyRing;

// Drawn: the slopes of the workspace's table roof_faces (fetch_core/build/roofs.py), over any outline.
enum class RoofShape { Flat, Gabled, Hipped, Skillion, Drawn };

RoofShape parseShape(const std::string& s) {
    if (s == "gabled" || s == "saltbox" || s == "gambrel") return RoofShape::Gabled;
    if (s == "hipped" || s == "half-hipped" || s == "pyramidal" || s == "side_hipped" || s == "dome" || s == "onion" || s == "cone") return RoofShape::Hipped;
    if (s == "skillion" || s == "lean_to") return RoofShape::Skillion;
    return RoofShape::Flat;
}
const char* shapeName(RoofShape s) {
    switch (s) {
        case RoofShape::Gabled: return "gabled";
        case RoofShape::Hipped: return "hipped";
        case RoofShape::Skillion: return "skillion";
        case RoofShape::Drawn: return "complex";
        default: return "flat";
    }
}

// A piece of a roof as the workspace has it: corners with heights above the top of the walls.
struct RoofFace {
    enum Role { Slope, Gable, Under, Edge } role = Slope;  // Gable: upright, in the wall's colour; Under: what hangs out, from below; Edge: its rim
    int part = 0;                                          // which polygon of the building
    std::string kind;                                      // what it is covered with (textures.json, photo_roofs)
    std::array<float, 3> rgb{};                            // in the photo, linear
    std::vector<std::vector<Vec3>> rings;                  // workspace CRS
};

struct Building {
    std::string osmId, type, name;
    // where the footprint comes from: osm, or a national cadastre named by the fetcher (<cadastre> alone, or
    // <cadastre>+osm: cadastre geometry and floors, OSM name and type), and the cadastral attributes
    std::string source, osmRef, catRef, catUse, catCondition;
    double catYear = NAN, catDwellings = NAN, floorsBelow = NAN;
    double height = 6, levels = std::numeric_limits<double>::quiet_NaN();
    double groundMin = 0, groundMax = 0, groundMean = 0, area = 0;
    std::vector<std::vector<Ring>> polys;  // workspace CRS, ring 0 exterior
    // Per polygon at the distant level: 0 left out, 1 a box (it fills its rectangle well enough), 2 its simplified
    // footprint (farPolys).
    std::vector<char> boxPart;
    std::vector<std::vector<Ring>> farPolys;
    double x = 0, y = 0;                   // centroid, workspace CRS
    double lon = 0, lat = 0;               // centroid
    std::string roofShapeTag;              // OSM roof:shape
    double mappedRise = NAN;                 // OSM roof:height
    std::string form;                      // "tower" or "plain": no house, so without storeys and windows (build step forms)
    int facade = 0, roof = 0;              // texture sets (with textures)
    RoofShape shape = RoofShape::Flat;
    double pitch = 0, maxRise = 0;         // slope (rise / run) and ridge-height cap of a pitched roof
    std::array<float, 3> tint{1, 1, 1}, roofTint{1, 1, 1};
    double year = 2000;                    // of construction: the cadastre's (catYear), or a guess
    int profile = 0;                       // BuildingProfiles index
    std::string heightSource = "default";  // height, levels, <cadastre id>, profile or default
    bool detailed = false;                 // gets the profile's details
    bdetail::Trim trim = bdetail::Trim::None;  // close-up parts of its kind
    double measuredRise = NAN;             // lidar: from the eaves to the ridge (height is that of the ridge)
    std::string styleId;                   // parts of one building share it, and so the looks of their walls
    double wholeArea = 0;                  // of all of them
    std::string roofKind;                  // what the roof is covered with, seen in the aerial photo; empty: unknown
    std::array<float, 3> roofRgb{};        // its colour there, linear
    double roofEave = NAN, roofRise = 0;   // top of the walls above groundMean, and the highest line of the roof above that
    std::vector<RoofFace> faces;           // shape Drawn, or the patches of a flat roof
    bool facesOver(int part) const {
        return std::any_of(faces.begin(), faces.end(), [&](const RoofFace& f) { return f.part == part && f.role == RoofFace::Slope; });
    }
    double stretch = 1;                    // measured walls: their storeys are this much higher than those of the facade picture
    double parapet = 0;                    // top part of `height` that is a parapet round a flat roof
    double eave() const { return std::max(groundMean + height - parapet, groundMax + 1.0); }
    double top() const { return eave() + parapet + (shape == RoofShape::Flat ? 0.0 : maxRise) + (detailed || trim != bdetail::Trim::None ? bdetail::kMaxRise : 0.0); }
};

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

struct MeshOut {
    std::vector<float> pos, nrm, col, uv, fid;
    std::vector<uint32_t> idx;
};

// --- texture sets (assets/textures/textures.json, from tools/import_textures.py) -------------------------
struct TexSet {
    std::string name, file, normalFile, roughnessFile;
    double sizeU = 1, sizeV = 1, bay = 0;  // metres per texture repeat; bay > 0: whole window bays per wall
    double floor = 3.0;                    // facades: storey height of the window rows
    std::array<float, 3> avg{0.8f, 0.8f, 0.8f};
    std::vector<RoofShape> shapes;  // roofs: weighted shape list
    double pitch = 0, maxRise = 0;  // roofs: slope (rise / run), ridge-height cap
    std::vector<std::array<float, 3>> paint;  // facades: colours the wall may be painted in, on top of the picture's
    json window;                    // facades: where the glass is, for clients that put rooms behind it (material extras "facade")
    std::string surface;            // what it is made of (materials.hpp); empty: by its name
    bool balconies = true;          // facades: windows stand in the middle of the bays, so balconies fit
};
struct Rule {
    std::set<std::string> types;     // "*" matches any
    std::set<std::string> profiles;  // empty: any profile
    double minArea = 0;
    double from = -std::numeric_limits<double>::infinity(), to = std::numeric_limits<double>::infinity();  // years of construction
    std::vector<int> facades, roofs;
    bool matches(const Building& b, const std::string& profile) const {
        return (types.count("*") || types.count(b.type)) && (profiles.empty() || profiles.count(profile)) && b.year >= from && b.year < to;
    }
};
struct Textures {
    fs::path dir;
    json source;
    std::vector<TexSet> facades, roofs;
    std::map<std::string, int> photoRoofs;  // what the aerial photo shows -> pale set in `roofs`, to be coloured as in the photo
    std::string railing;       // picture of 1 m of balcony railing
    std::string shops, shopsLit;  // rooms and signs of shops: by day, and what shines at night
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
            ts.normalFile = v.value("normal_file", "");
            ts.roughnessFile = v.value("roughness_file", "");
            ts.sizeU = v.at("size_m")[0];
            ts.sizeV = v.at("size_m")[1];
            if (v.value("windows", false)) ts.bay = v.at("bay_m");
            ts.floor = v.value("floor_m", 3.0);
            for (auto& sh : v.value("shapes", json::array())) ts.shapes.push_back(parseShape(sh.get<std::string>()));
            ts.pitch = std::tan(v.value("pitch_deg", 0.0) * std::numbers::pi / 180.0);
            ts.maxRise = v.value("max_rise_m", 0.0);
            for (auto& p : v.value("paint", json::array())) ts.paint.push_back({p[0].get<float>(), p[1].get<float>(), p[2].get<float>()});
            if (v.contains("window")) {  // [bays, storeys, sill, head, width] and the size of the picture, and who is behind it
                ts.window = v.at("window");
                for (const double k : {ts.sizeU, ts.sizeV, double(v.value("rooms", 0))}) ts.window.push_back(k);
            }
            ts.surface = v.value("surface", "");
            ts.balconies = v.value("balconies", true);
            const auto& c = v.at("avg_color_linear");
            ts.avg = {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()};
            if (!fs::exists(dir / ts.file)) throw std::runtime_error("texture missing: " + (dir / ts.file).string());
            idx[name] = int(out.size());
            out.push_back(ts);
        }
    };
    load(j.at("facades"), t.facades, fIdx);
    load(j.at("roofs"), t.roofs, rIdx);
    load(j.value("photo_roofs", json::object()), t.roofs, t.photoRoofs);
    for (auto& [kind, k] : t.photoRoofs) t.roofs[k].name = "photo_" + kind;
    if (j.contains("railing")) t.railing = j.at("railing").at("file");
    if (j.contains("shopfronts")) {
        t.shops = j.at("shopfronts").at("file");
        t.shopsLit = j.at("shopfronts").at("lit_file");
    }
    const json plain = j.value("plain_variant", json::object());  // (named: items() refers to it)
    for (auto& [from, to] : plain.items()) t.plain[fIdx.at(from)] = fIdx.at(to.get<std::string>());
    t.minWindowsHeight = j.value("min_windows_height_m", 0.0);
    t.minRectangularity = j.value("min_rectangularity", 0.6);
    for (auto& r : j.at("rules")) {
        Rule rule;
        for (auto& ty : r.at("types")) rule.types.insert(ty.get<std::string>());
        for (auto& p : r.value("profiles", json::array())) rule.profiles.insert(p.get<std::string>());
        rule.minArea = r.value("min_area_m2", 0.0);
        if (r.contains("years")) {
            rule.from = r.at("years")[0];
            rule.to = r.at("years")[1];
        }
        for (auto& f : r.at("facades")) rule.facades.push_back(fIdx.at(f.get<std::string>()));
        for (auto& f : r.at("roofs")) rule.roofs.push_back(rIdx.at(f.get<std::string>()));
        t.rules.push_back(rule);
    }
    if (t.rules.empty()) throw std::runtime_error("textures.json has no rules");
    return t;
}

// The set for a roof seen in the photo, and the vertex colour that gives it the colour `rgb`.
int photoSet(const Textures& t, const std::string& kind) {
    auto it = t.photoRoofs.find(kind);
    return it != t.photoRoofs.end() ? it->second : t.photoRoofs.at("concrete");  // white, green: painted concrete
}
std::array<float, 3> photoTint(const TexSet& set, const std::array<float, 3>& rgb) {
    std::array<float, 3> c;
    for (int k = 0; k < 3; ++k) c[k] = std::min(rgb[k] / std::max(set.avg[k], 0.01f), 1.0f);
    return c;
}
std::array<float, 3> linearOf(const std::string& hex) {  // "#rrggbb"
    std::array<float, 3> c{0.5f, 0.5f, 0.5f};
    if (hex.size() != 7) return c;
    for (int k = 0; k < 3; ++k) {
        const double v = std::stoi(hex.substr(1 + 2 * size_t(k), 2), nullptr, 16) / 255.0;
        c[k] = float(v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
    }
    return c;
}

// Picks a facade and a roof for a building (stable: hash of osm_id).
void assignTextures(Building& b, const Textures& t, const std::string& profile) {
    for (auto& r : t.rules) {
        if (b.form.empty() ? !r.matches(b, profile) || b.wholeArea < r.minArea : !r.types.count("church")) continue;
        b.facade = r.facades[hash64(b.styleId, 1) % r.facades.size()];
        b.roof = r.roofs[hash64(b.osmId, 2) % r.roofs.size()];
        if (b.height < t.minWindowsHeight || !b.form.empty())
            if (auto it = t.plain.find(b.facade); it != t.plain.end()) b.facade = it->second;
        break;
    }
    // A measured roof decides between tiles and a flat roof: another set for the same type of building, or the first in the file, when the chosen one is the other kind.
    // (Where only the height was measured, from a coarse grid, there is no rise and the map or the set decides.)
    const bool seen = b.form != "tower" && !b.roofKind.empty() && !t.photoRoofs.empty();
    if (!seen && b.heightSource == "lidar" && std::isfinite(b.measuredRise)) {
        const bool sloped = parseShape(b.roofShapeTag) != RoofShape::Flat && b.measuredRise > 0.3;
        auto fits = [&](int k) { return (t.roofs[k].pitch > 0) == sloped; };
        if (!fits(b.roof)) {
            std::vector<int> sets;
            for (auto& r : t.rules)
                if (r.matches(b, profile))
                    for (int k : r.roofs)
                        if (fits(k)) sets.push_back(k);
            for (int k = 0; sets.empty() && k < int(t.roofs.size()); ++k)
                if (fits(k)) sets.push_back(k);
            if (!sets.empty()) b.roof = sets[0];
        }
    }
    // roof shape: OSM roof:shape when tagged (and the roof set is pitched), otherwise the roof set's list
    const TexSet& rs = t.roofs[b.roof];
    b.pitch = rs.pitch;
    b.maxRise = rs.maxRise;
    if (!rs.shapes.empty()) b.shape = rs.shapes[hash64(b.osmId, 5) % rs.shapes.size()];
    if (!b.roofShapeTag.empty() && rs.pitch > 0) b.shape = parseShape(b.roofShapeTag);
    if (b.pitch <= 0) b.shape = RoofShape::Flat;
    // A measured roof: the walls end at its eaves, and it rises as far as was measured, whatever slope that takes.
    // An outline that no simple roof fits is closed level, halfway up.
    if (!seen && b.measuredRise > 0.3 && b.shape != RoofShape::Flat) {
        double area = 0, rect = 0;
        for (auto& p : b.polys) {
            area += std::abs(ringArea(p[0]));
            rect += std::abs(ringArea(minAreaRect(p[0])));
        }
        if (area < t.minRectangularity * rect) {
            b.shape = RoofShape::Flat;
            b.height = std::max(b.height - b.measuredRise / 2, 2.0);
        } else {
            b.height = std::max(b.height - b.measuredRise, 2.0);
            b.maxRise = b.measuredRise;
            b.pitch = 2.0;
        }
    }
    // The roof of a tower is steeper than that of a house. Its height counts up to the tip.
    if (b.form == "tower" && !(b.measuredRise > 0.3) && b.pitch > 0) {
        b.shape = b.roofShapeTag == "flat" ? RoofShape::Flat : RoofShape::Hipped;
        double wide = 0;
        for (auto& p : b.polys)
            if (const Ring q = minAreaRect(p[0]); q.size() == 4)
                wide = std::max(wide, std::min(std::hypot(q[1][0] - q[0][0], q[1][1] - q[0][1]), std::hypot(q[2][0] - q[1][0], q[2][1] - q[1][1])));
        if (b.shape != RoofShape::Flat) {
            b.maxRise = std::min(b.mappedRise > 0.5 ? b.mappedRise : 0.45 * wide, 0.5 * b.height);
            b.height -= b.maxRise;
            b.pitch = 20;  // (as steep as maxRise makes it)
        }
    }
    // small per-building brightness variation, so a street of the same facade isn't uniform
    const float v = 0.88f + 0.12f * float(hash64(b.styleId, 3) % 1000) / 999.f;
    b.tint = {v, v * (0.99f + 0.01f * float(hash64(b.styleId, 4) % 100) / 99.f), v * 0.985f};
    b.roofTint = b.tint;
    if (const auto& paint = t.facades[b.facade].paint; !paint.empty()) {
        const auto& c = paint[hash64(b.styleId, 6) % paint.size()];
        for (int k = 0; k < 3; ++k) b.tint[k] *= c[k];
    }
    if (seen) {  // the roof as the aerial photo shows it, on walls up to its eaves
        b.roof = photoSet(t, b.roofKind);
        b.roofTint = photoTint(t.roofs[b.roof], b.roofRgb);
        b.shape = b.roofRise > 0 ? RoofShape::Drawn : RoofShape::Flat;
        b.pitch = b.roofRise > 0 ? 0.45 : 0.0;
        b.maxRise = b.roofRise;
        if (b.heightSource == "profile" || b.heightSource == "default") b.height = std::max(b.height - (b.roofRise > 0 ? 0.6 : 0.0), 2.0);
        else b.height = b.roofEave;
        return;
    }
    // tiles are bright orange when new; rain, soot and lichen make them brown and grey, more on some roofs than on others
    if (rs.pitch > 0) {
        const float old = float(std::clamp((2015.0 - b.year) / 100.0, 0.0, 1.0)) * (0.5f + 0.5f * float(unit(hash64(b.osmId, 9))));
        const std::array<float, 3> aged{0.72f, 0.80f, 0.84f}, fresh{1.06f, 1.0f, 0.96f};
        for (int k = 0; k < 3; ++k) b.roofTint[k] *= fresh[k] + (aged[k] - fresh[k]) * old;
    }
}

// The year a building of unknown age may well be from: terraces and closed blocks are the old middle of a place, blocks that stand
// alone came with the growth of the sixties and after, houses with gardens later still. Neighbours are of an age (200 m cells).
double guessYear(const Building& b, const std::string& profile, double shared) {
    const double cell = unit(hash64(int64_t(std::floor(b.x / 200.0)), int64_t(std::floor(b.y / 200.0)), 11));
    const double own = unit(hash64(b.styleId, 12));
    const double t = 0.65 * cell + 0.35 * own;  // most of it is the neighbourhood's
    const double floors = b.height / 3.0;
    auto between = [&](double from, double to) { return std::round(from + (to - from) * t); };
    if (floors > 12) return between(1965, 2015);
    if (profile == "metropolis") {
        if (shared > 0.3) return floors > 7.5 ? between(1915, 1985) : between(1865, 1965);
        return b.wholeArea > 1500 && floors < 5 ? between(1965, 2012) : between(1952, 2012);
    }
    if (shared > 0.25) return b.area < 250 && floors < 4.5 ? between(1880, 1985) : between(1930, 2005);
    if (b.area < 60) return between(1930, 2000);
    return b.area > 400 ? between(1960, 2012) : between(1940, 2015);
}

// One extruded surface: where its triangles go and how they are coloured and mapped.
struct Surf {
    MeshOut* mesh;
    std::array<float, 3> color;
    const TexSet* tex = nullptr;  // null: no TEXCOORD_0
    double stretch = 1;           // storeys of the wall, against those of the picture
    float dirt = 0;               // 0..1: how much rain and splashes have darkened its foot and its top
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
    int face(const Pt& p) const {  // the lowest plane
        int f = 0;
        for (int k = 1; k < n; ++k)
            if (plane(k, p) < plane(f, p)) f = k;
        return f;
    }
};
// How far the eaves stand out from the walls.
double overhangOf(const TexSet* roof) { return roof && roof->pitch < std::tan(15 * std::numbers::pi / 180.0) ? 0.18 : 0.42; }

RoofModel makeRoof(const Ring& exterior, const Pt& o, RoofShape shape, double pitch, double maxRise, double minRect) {
    RoofModel r;
    if (shape == RoofShape::Flat || shape == RoofShape::Drawn || pitch <= 0 || exterior.size() < 3) return r;
    const Ring rect = minAreaRect(exterior);
    if (rect.size() != 4) return r;
    const double rectArea = std::abs(ringArea(rect));
    if (rectArea <= 0 || std::abs(ringArea(exterior)) / rectArea < minRect) return r;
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
    const bool ccw = ringArea(rect) > 0;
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

// Orientation normalised: exterior counter-clockwise, holes clockwise, no closing duplicate, degenerate rings dropped.
std::vector<Ring> normalisedRings(const std::vector<Ring>& rings) {
    std::vector<Ring> rs;
    for (size_t i = 0; i < rings.size(); ++i) {
        Ring r = rings[i];
        if (r.size() > 1 && r.front() == r.back()) r.pop_back();
        if (r.size() < 3) {
            if (i == 0) return {};
            continue;
        }
        const bool ccw = ringArea(r) > 0;
        if ((i == 0) != ccw) std::reverse(r.begin(), r.end());
        rs.push_back(r);
    }
    return rs;
}

// Extrude one polygon (rings in the workspace CRS) from base up to the eaves at `eave`, with a roof on top. Wall UVs are in
// texture repeats: u along the wall (whole window bays when the facade has windows), v from the ground (1 at `ground`,
// decreasing upwards, so image row 0 is the top of the repeat). Wall tops follow the roof, which also closes gable ends.
// Roof UVs: u along each roof face's eave, v up the slope. A flat roof with `parapet` > 0 gets a parapet of that height
// round it (outer face, inner face 0.2 m in and a coping), drawn with `par`. A pitched roof stands out `overhang` metres over the
// walls that have `open` ground in front; the edge and the underside of that go to `trim`.
void extrude(const std::vector<Ring>& rings, double base, double eave, double ground, float featureId, const Surf& wall,
             const Surf& top, Pt roofDir, RoofShape shape, double pitch, double maxRise, double minRect,
             const Projector& proj, const Vec3& center, double parapet = 0, const Surf* par = nullptr, double overhang = 0,
             MeshOut* trim = nullptr, const std::function<bool(Pt)>& open = {}, bool wallsOnly = false) {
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
    const std::vector<Ring> rs = normalisedRings(rings);
    if (rs.empty()) return;
    const Pt o = rs[0][0];
    const Vec3 up = upAt(o);
    const RoofModel roofM = makeRoof(rs[0], o, shape, pitch, maxRise, minRect);
    auto local = [&](const Pt& p) { return Pt{p[0] - o[0], p[1] - o[1]}; };
    auto world = [&](const Pt& p) { return Pt{p[0] + o[0], p[1] + o[1]}; };
    if (roofM.n != 0 || !par) parapet = 0;

    // Walls: for CCW rings the outside is on the right of each edge, so u runs left to right seen from outside. Each
    // edge is split where the roof face above it changes, so its top follows the roof.
    MeshOut& wm = *wall.mesh;
    auto vAt = [&](const Surf& s, double h) { return s.tex ? float(1.0 - (h - ground) / (s.tex->sizeV * s.stretch)) : 0.f; };
    auto uSpan = [&](const Surf& s, double len) {
        if (!s.tex) return 0.f;
        const double bays = s.tex->bay > 0 ? std::round(len / s.tex->bay) : 0;
        // whole bays keep windows centred on each wall; very short walls just show a slice of the wall
        return float(bays >= 1 ? bays * s.tex->bay / s.tex->sizeU : len / s.tex->sizeU);
    };
    for (auto& r : rs) {
        // parapet: inner corners 0.2 m in from the walls, mitred (left of each edge is inside the solid)
        std::vector<Pt> inner;
        if (parapet > 0) {
            const size_t n = r.size();
            for (size_t i = 0; i < n; ++i) {
                const Pt p = local(r[i]), pp = local(r[(i + n - 1) % n]), pn = local(r[(i + 1) % n]);
                auto leftN = [](Pt a, Pt b) {
                    const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
                    return l > 0 ? Pt{-dy / l, dx / l} : Pt{0, 0};
                };
                const Pt n1 = leftN(pp, p), n2 = leftN(p, pn);
                Pt m{n1[0] + n2[0], n1[1] + n2[1]};
                const double ml = std::hypot(m[0], m[1]);
                const double c = ml > 0 ? (m[0] * n1[0] + m[1] * n1[1]) / ml : 0;
                const double t = c > 0.35 ? 0.2 / c : 0.0;  // very sharp corners: no thickness
                inner.push_back(ml > 0 ? Pt{p[0] + m[0] / ml * t, p[1] + m[1] / ml * t} : p);
            }
        }
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt a = local(r[i]), b = local(r[(i + 1) % r.size()]);
            const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (len < 1e-6) continue;
            const float u1 = uSpan(wall, len);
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
                if (wall.dirt > 0 && std::min(ha, hb) > ground + 3.0) {  // splashes at the foot, rain from the edge of the roof
                    const std::array<double, 4> za{base, ground + 1.4, ha - 1.2, ha}, zb{base, ground + 1.4, hb - 1.2, hb};
                    const std::array<float, 4> shade{1 - 0.42f * wall.dirt, 1.f, 1.f, 1 - 0.22f * wall.dirt};
                    uint32_t low0 = 0, low1 = 0;
                    for (int e = 0; e < 4; ++e) {
                        const std::array<float, 3> c{wall.color[0] * shade[e], wall.color[1] * shade[e] * (e ? 1.f : 0.985f), wall.color[2] * shade[e] * (e ? 1.f : 0.95f)};
                        const uint32_t q0 = add(wm, ecef(world(pa), za[e]), nOut, c, ua, vAt(wall, za[e])), q1 = add(wm, ecef(world(pb), zb[e]), nOut, c, ub, vAt(wall, zb[e]));
                        // (a triangle's first corner has the wall's plain colour: clients tell buildings apart by it, NightLights in Iris)
                        if (e == 1) wm.idx.insert(wm.idx.end(), {q1, low0, low1, q1, q0, low0});
                        else if (e) wm.idx.insert(wm.idx.end(), {low0, low1, q1, low0, q1, q0});
                        low0 = q0;
                        low1 = q1;
                    }
                    continue;
                }
                const uint32_t i0 = add(wm, ecef(world(pa), base), nOut, wall.color, ua, vAt(wall, base)),
                               i1 = add(wm, ecef(world(pb), base), nOut, wall.color, ub, vAt(wall, base)),
                               i2 = add(wm, ecef(world(pb), hb), nOut, wall.color, ub, vAt(wall, hb)),
                               i3 = add(wm, ecef(world(pa), ha), nOut, wall.color, ua, vAt(wall, ha));
                wm.idx.insert(wm.idx.end(), {i0, i1, i2, i0, i2, i3});
            }
            if (parapet > 0) {
                MeshOut& pm = *par->mesh;
                const double h0 = eave, h1 = eave + parapet;
                const float pu = uSpan(*par, len);
                const Pt ia = inner[i], ib = inner[(i + 1) % r.size()];
                const Vec3 nIn = nOut * -1.0;
                // outer face
                uint32_t q0 = add(pm, ecef(world(a), h0), nOut, par->color, 0, vAt(*par, h0)),
                         q1 = add(pm, ecef(world(b), h0), nOut, par->color, pu, vAt(*par, h0)),
                         q2 = add(pm, ecef(world(b), h1), nOut, par->color, pu, vAt(*par, h1)),
                         q3 = add(pm, ecef(world(a), h1), nOut, par->color, 0, vAt(*par, h1));
                pm.idx.insert(pm.idx.end(), {q0, q1, q2, q0, q2, q3});
                // inner face, facing the roof
                q0 = add(pm, ecef(world(ib), h0), nIn, par->color, 0, vAt(*par, h0));
                q1 = add(pm, ecef(world(ia), h0), nIn, par->color, pu, vAt(*par, h0));
                q2 = add(pm, ecef(world(ia), h1), nIn, par->color, pu, vAt(*par, h1));
                q3 = add(pm, ecef(world(ib), h1), nIn, par->color, 0, vAt(*par, h1));
                pm.idx.insert(pm.idx.end(), {q0, q1, q2, q0, q2, q3});
                // coping
                const float cv = par->tex ? float(0.2 / par->tex->sizeV) : 0.f;
                q0 = add(pm, ecef(world(a), h1), up, par->color, 0, 0);
                q1 = add(pm, ecef(world(b), h1), up, par->color, pu, 0);
                q2 = add(pm, ecef(world(ib), h1), up, par->color, pu, cv);
                q3 = add(pm, ecef(world(ia), h1), up, par->color, 0, cv);
                pm.idx.insert(pm.idx.end(), {q0, q1, q2, q0, q2, q3});
            }
        }
    }

    if (wallsOnly) return;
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
    if (roofM.n && overhang > 0 && trim) {
        const Ring& r = rs[0];
        const size_t n = r.size();
        auto outward = [&](size_t i) {
            const Pt a = r[i], b = r[(i + 1) % n];
            const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
            return l > 1e-9 ? Pt{dy / l, -dx / l} : Pt{0, 0};
        };
        std::vector<double> out(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            const Pt a = r[i], b = r[(i + 1) % n], q = outward(i);
            if (std::hypot(b[0] - a[0], b[1] - a[1]) < 0.8) continue;
            bool clear = true;
            for (const double f : {0.1, 0.5, 0.9})
                clear = clear && (!open || open({a[0] + (b[0] - a[0]) * f + q[0] * (overhang + 0.25), a[1] + (b[1] - a[1]) * f + q[1] * (overhang + 0.25)}));
            if (clear) out[i] = overhang;
        }
        // where the edge of the roof turns at corner i: `with` its edge i (true) or i - 1
        auto corner = [&](size_t i, bool with) {
            const size_t h = (i + n - 1) % n;
            const Pt p = local(r[i]), a = outward(h), b = outward(i);
            const double det = a[0] * b[1] - a[1] * b[0], d0 = out[h], d1 = out[i];
            Pt x = with ? Pt{b[0] * d1, b[1] * d1} : Pt{a[0] * d0, a[1] * d0};
            if (std::abs(det) > 0.2) x = {(d0 * b[1] - d1 * a[1]) / det, (d1 * a[0] - d0 * b[0]) / det};
            return Pt{p[0] + x[0], p[1] + x[1]};
        };
        constexpr double thick = 0.09;
        const std::array<float, 3> edge{0.24f, 0.17f, 0.12f}, below{0.30f, 0.24f, 0.18f};
        auto z = [&](const Pt& p) { return eave + roofM.plane(roofM.face(p), p); };
        for (size_t i = 0; i < n; ++i) {
            if (out[i] <= 0) continue;
            const Pt a = local(r[i]), b = local(r[(i + 1) % n]), oa = corner(i, true), ob = corner((i + 1) % n, false);
            std::vector<double> ts{0.0, 1.0};
            for (int p = 0; p < roofM.n; ++p)
                for (int q = p + 1; q < roofM.n; ++q) {
                    const double fa = roofM.plane(p, a) - roofM.plane(q, a), fb = roofM.plane(p, b) - roofM.plane(q, b);
                    if ((fa < -1e-6 && fb > 1e-6) || (fa > 1e-6 && fb < -1e-6)) ts.push_back(fa / (fa - fb));
                }
            std::sort(ts.begin(), ts.end());
            auto mix = [](const Pt& p, const Pt& q, double f) { return Pt{p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f}; };
            for (size_t k = 0; k + 1 < ts.size(); ++k) {
                if (ts[k + 1] - ts[k] < 1e-6) continue;
                const std::array<Pt, 4> q{mix(a, b, ts[k]), mix(oa, ob, ts[k]), mix(oa, ob, ts[k + 1]), mix(a, b, ts[k + 1])};
                const int f = roofM.face({(q[0][0] + q[3][0]) / 2 * 0.5 + (q[1][0] + q[2][0]) / 2 * 0.5, (q[0][1] + q[3][1]) / 2 * 0.5 + (q[1][1] + q[2][1]) / 2 * 0.5});
                std::array<Vec3, 4> P, D;
                for (int e = 0; e < 4; ++e) {
                    const double h = e == 0 || e == 3 ? std::max(z(q[e]), eave + roofM.h(q[e])) : z(q[e]);
                    P[e] = ecef(world(q[e]), h);
                    D[e] = ecef(world(q[e]), h - thick);
                }
                const Vec3 nrm = normalize(cross(P[1] - P[0], P[3] - P[0]));
                uint32_t ids[4];
                for (int e = 0; e < 4; ++e) {
                    float u = 0, v = 0;
                    if (top.tex) {
                        const Pt &d = roofM.dir[f], rel{q[e][0] - roofM.p0[f][0], q[e][1] - roofM.p0[f][1]};
                        u = float((rel[0] * d[0] + rel[1] * d[1]) / top.tex->sizeU);
                        v = float(-(rel[0] * roofM.nrm[f][0] + rel[1] * roofM.nrm[f][1]) * std::sqrt(1 + roofM.slope * roofM.slope) / top.tex->sizeV);
                    }
                    ids[e] = add(rm, P[e], nrm, top.color, u, v);
                }
                rm.idx.insert(rm.idx.end(), {ids[0], ids[1], ids[2], ids[0], ids[2], ids[3]});
                const Vec3 side = normalize(cross(P[2] - P[1], up));
                uint32_t e0 = add(*trim, D[1], side, edge, 0, 0), e1 = add(*trim, D[2], side, edge, 0, 0), e2 = add(*trim, P[2], side, edge, 0, 0), e3 = add(*trim, P[1], side, edge, 0, 0);
                trim->idx.insert(trim->idx.end(), {e0, e1, e2, e0, e2, e3});
                e0 = add(*trim, D[0], nrm * -1.0, below, 0, 0); e1 = add(*trim, D[3], nrm * -1.0, below, 0, 0); e2 = add(*trim, D[2], nrm * -1.0, below, 0, 0); e3 = add(*trim, D[1], nrm * -1.0, below, 0, 0);
                trim->idx.insert(trim->idx.end(), {e0, e1, e2, e0, e2, e3});
            }
        }
    }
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

// The roof of the workspace's table roof_faces over walls that end at `eave`. `wall` is the plain wall for the gables, `surface` the mesh and
// the look of a slope, `trim` gets the rims and what is seen from below. Tiles run up every slope, flat pieces along `roofDir`.
void drawRoof(const Building& b, double eave, float featureId, const Surf& wall, const std::function<Surf(const RoofFace&)>& surface, Pt roofDir, MeshOut& trim,
              const Projector& proj, const Vec3& center) {
    constexpr double thick = 0.09;
    const std::array<float, 3> edge{0.24f, 0.17f, 0.12f}, below{0.30f, 0.24f, 0.18f};
    const Pt o = b.polys[0][0][0];
    auto at = [&](const Vec3& p, double lower = 0) {
        double x = p[0], y = p[1];
        proj.toGeo(x, y);
        return toYUp(geodeticToEcef(x, y, eave + p[2] - lower) - center);
    };
    auto add = [&](MeshOut& m, const Vec3& p, const Vec3& n, const std::array<float, 3>& c, double u, double v) {
        m.pos.insert(m.pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        m.col.insert(m.col.end(), c.begin(), c.end());
        m.uv.insert(m.uv.end(), {float(u), float(v)});
        m.fid.push_back(featureId);
        return uint32_t(m.pos.size() / 3 - 1);
    };
    for (const RoofFace& f : b.faces) {
        const std::vector<Vec3>& r = f.rings[0];
        if (f.role == RoofFace::Gable || f.role == RoofFace::Edge) {  // upright: a quad or a triangle, seen from outside counter-clockwise
            const bool rim = f.role == RoofFace::Edge;
            const Surf s = rim ? Surf{&trim, edge} : wall;
            const double du = r[1][0] - r[0][0], dv = r[1][1] - r[0][1], len = std::max(std::hypot(du, dv), 1e-6);
            std::vector<Vec3> P;
            for (size_t k = 0; k < r.size(); ++k) P.push_back(at(r[k], rim && k < 2 ? thick : 0.0));
            const Vec3 n = normalize(cross(P[1] - P[0], P.back() - P[0]));
            if (!std::isfinite(n[0])) continue;
            const double turn = (r[0][0] - o[0]) * du / len + (r[0][1] - o[1]) * dv / len;  // the picture goes on from piece to piece
            std::vector<uint32_t> ids;
            for (size_t k = 0; k < r.size(); ++k) {
                const double along = turn + ((r[k][0] - r[0][0]) * du + (r[k][1] - r[0][1]) * dv) / len;
                ids.push_back(add(*s.mesh, P[k], n, s.color, s.tex ? along / s.tex->sizeU : 0, s.tex ? -r[k][2] / s.tex->sizeV : 0));
            }
            for (size_t k = 1; k + 1 < ids.size(); ++k) s.mesh->idx.insert(s.mesh->idx.end(), {ids[0], ids[k], ids[k + 1]});
            continue;
        }
        // the plane: Newell's normal of its outline
        Vec3 w{0, 0, 0};
        for (size_t k = 0; k < r.size(); ++k) {
            const Vec3 p = r[k] - r[0], q = r[(k + 1) % r.size()] - r[0];
            w = w + Vec3{(p[1] - q[1]) * (p[2] + q[2]), (p[2] - q[2]) * (p[0] + q[0]), (p[0] - q[0]) * (p[1] + q[1])};
        }
        if (std::abs(w[2]) < 1e-6) continue;
        const Pt g{-w[0] / w[2], -w[1] / w[2]};  // metres up per metre
        const double slope = std::hypot(g[0], g[1]);
        const bool under = f.role == RoofFace::Under, level = slope < 0.01;
        const Pt up = level ? Pt{-roofDir[1], roofDir[0]} : Pt{g[0] / slope, g[1] / slope};
        const Surf s = under ? Surf{&trim, below} : surface(f);
        std::vector<std::vector<Pt>> poly;
        std::vector<Vec3> flat;
        for (auto& ring : f.rings) {
            std::vector<Pt> l;
            for (auto& p : ring) { l.push_back({p[0] - o[0], p[1] - o[1]}); flat.push_back(p); }
            poly.push_back(std::move(l));
        }
        const auto tri = mapbox::earcut<uint32_t>(poly);
        if (tri.empty()) continue;
        const Vec3 p0 = at(r[0]), ex = at(r[0] + Vec3{1, 0, g[0]}) - p0, ey = at(r[0] + Vec3{0, 1, g[1]}) - p0;
        const Vec3 n = normalize(cross(ex, ey)) * (under ? -1.0 : 1.0);
        std::vector<uint32_t> ids;
        for (const Vec3& p : flat) {
            const double x = p[0] - o[0], y = p[1] - o[1];
            ids.push_back(add(*s.mesh, at(p, under ? thick : 0.0), n, s.color, s.tex ? (x * up[1] - y * up[0]) / s.tex->sizeU : 0,
                              s.tex ? -(x * up[0] + y * up[1]) * std::sqrt(1 + slope * slope) / s.tex->sizeV : 0));
        }
        for (size_t k = 0; k + 2 < tri.size(); k += 3) {
            const Vec3 &a = flat[tri[k]], &q = flat[tri[k + 1]], &c = flat[tri[k + 2]];
            const double twice = (q[0] - a[0]) * (c[1] - a[1]) - (q[1] - a[1]) * (c[0] - a[0]);
            if (std::abs(twice) < 1e-6) continue;
            if ((twice > 0) != under) s.mesh->idx.insert(s.mesh->idx.end(), {ids[tri[k]], ids[tri[k + 1]], ids[tri[k + 2]]});
            else s.mesh->idx.insert(s.mesh->idx.end(), {ids[tri[k]], ids[tri[k + 2]], ids[tri[k + 1]]});
        }
    }
}

// Height of a drawn roof over a point (workspace CRS), and how steep it is on the whole.
double drawnHeight(const Building& b, const Pt& p) {
    for (const RoofFace& f : b.faces) {
        if (f.role != RoofFace::Slope) continue;
        bool in = false;
        const auto& r = f.rings[0];
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if ((r[i][1] > p[1]) != (r[j][1] > p[1]) && p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
        if (!in) continue;
        for (size_t k = 1; k + 1 < r.size(); ++k) {
            const Vec3 u = r[k] - r[0], v = r[k + 1] - r[0], n = cross(u, v);
            if (std::abs(n[2]) > 0.05) return std::max(0.0, r[0][2] - (n[0] * (p[0] - r[0][0]) + n[1] * (p[1] - r[0][1])) / n[2]);
        }
    }
    return 0;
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

// Tile contents: distant boxes, footprints (with the rooftop parts seen from afar), or the close-up details.
enum class Level { Coarse, Fine, Detail };

// What the detail geometry needs besides the buildings.
struct DetailEnv {
    const BuildingProfiles* profiles = nullptr;
    const FootprintIndex* index = nullptr;
    DemCache* dem = nullptr;  // per thread
    const RegionInfo* region = nullptr;
    std::function<void(const Building&, const lights::Lamp&)> shopLight;  // told of every shop front of a detail tile; null: nobody asks
};

// Appends local-frame detail triangles (bdetail::Mesh) to a tile mesh: x, y metres along the workspace CRS axes from
// `o`, z ellipsoidal height. Linear over a building (sub-millimetre against the exact projection).
void appendLocal(MeshOut& m, const bdetail::Mesh& d, const Pt& o, const Projector& proj, const Vec3& center,
                 const std::array<float, 3>& tint, float featureId) {
    if (d.empty()) return;
    auto geo = [&](double x, double y) {
        proj.toGeo(x, y);
        return std::array<double, 2>{x, y};
    };
    const auto g0 = geo(o[0], o[1]), gx = geo(o[0] + 1, o[1]), gy = geo(o[0], o[1] + 1);
    const Vec3 p0 = geodeticToEcef(g0[0], g0[1], 0);
    const Vec3 ex = geodeticToEcef(gx[0], gx[1], 0) - p0, ey = geodeticToEcef(gy[0], gy[1], 0) - p0;
    const Vec3 ez = ellipsoidNormal(g0[0], g0[1]);
    const Vec3 rel = p0 - center;
    const uint32_t base = uint32_t(m.pos.size() / 3);
    for (size_t i = 0; i < d.pos.size(); i += 3) {
        const Vec3 p = toYUp(rel + ex * d.pos[i] + ey * d.pos[i + 1] + ez * d.pos[i + 2]);
        const Vec3 n = toYUp(normalize(ex * d.nrm[i] + ey * d.nrm[i + 1] + ez * d.nrm[i + 2]));
        m.pos.insert(m.pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        m.col.insert(m.col.end(), {d.col[i] * tint[0], d.col[i + 1] * tint[1], d.col[i + 2] * tint[2]});
        if (d.uv.empty()) m.uv.insert(m.uv.end(), {0.f, 0.f});
        m.fid.push_back(featureId);
    }
    m.uv.insert(m.uv.end(), d.uv.begin(), d.uv.end());
    for (uint32_t k : d.idx) m.idx.push_back(base + k);
}

// The light in front of a shop: a little less than that of an old street lamp. Its group says how long it is open.
lights::Light shopLamp(int kind) {
    static const std::array<const char*, 3> kNames{"shop", "shop_evening", "shop_always"}, kGroups{"city/shops", "city/shops/evening", "city/shops/always"};
    const size_t hours = size_t(bdetail::shopHours(kind));
    lights::Light l{kNames[hours], bdetail::kShopLight[size_t(kind)], 3.0, kGroups[hours]};
    l.hours = "night";
    l.intensity = 0.8;
    return l;
}

// The details of one building (all its polygons) at one level, into the tile's detail meshes.
void addDetails(const Building& b, Level level, const Textures* tex, const DetailEnv& env, const Projector& proj,
                const Vec3& center, float featureId, std::map<int, MeshOut>& meshes) {
    const BuildingProfile& prof = (*env.profiles)[b.profile];
    const DetailParams& dp = prof.details;
    const TexSet* fac = tex ? &tex->facades[b.facade] : nullptr;
    const std::array<float, 3> wall = fac ? std::array<float, 3>{fac->avg[0] * b.tint[0], fac->avg[1] * b.tint[1],
                                                                 fac->avg[2] * b.tint[2]}
                                          : colorFor(b.type);
    auto typeIn = [&](const std::set<std::string>& s) { return s.count("*") || s.count(b.type); };
    for (size_t k = 0; k < b.polys.size(); ++k) {
        std::vector<Ring> rs = normalisedRings(b.polys[k]);
        if (rs.empty() || (b.detailed && std::abs(ringArea(rs[0])) < dp.minArea)) continue;
        const Pt o = rs[0][0];
        for (auto& r : rs)
            for (auto& p : r) p = {p[0] - o[0], p[1] - o[1]};
        const TexSet* roofSet = tex ? &tex->roofs[b.roof] : nullptr;
        const RoofModel roof = makeRoof(rs[0], {0, 0}, b.shape, b.pitch, b.maxRise, tex ? tex->minRectangularity : 1.0);
        bdetail::Request req;
        req.rings = std::move(rs);
        req.ground = b.groundMean;
        req.eave = b.eave();
        req.parapet = b.parapet;
        req.floorM = (fac ? fac->floor : 3.0) * b.stretch;
        req.glass = fac && !fac->balconies;
        req.year = b.year;
        req.bayM = fac && fac->bay > 0 ? fac->bay : 3.5;
        req.wall = wall;
        req.seed = hash64(b.osmId, 100 + k);
        req.balconies = typeIn(dp.balconyTypes) && (!fac || (fac->bay > 0 && fac->balconies));
        req.shops = typeIn(dp.shopTypes);
        req.shopPictures = tex && !tex->shops.empty();
        req.open = [&, o](Pt p) { return env.index->at({p[0] + o[0], p[1] + o[1]}) < 0; };
        if (env.dem) req.terrain = [&, o](Pt p) { return env.dem->ell(p[0] + o[0], p[1] + o[1]); };
        if (b.shape == RoofShape::Drawn) {
            req.roof = [&b, o](Pt p) { return drawnHeight(b, {p[0] + o[0], p[1] + o[1]}); };
            req.overhang = 0.4;
            req.drop = 0.16;
        } else if (roof.n) {
            req.roof = [&](Pt p) { return roof.h(p); };
            req.overhang = overhangOf(roofSet);
            req.drop = req.overhang * roof.slope;
        }
        bdetail::Parts parts;
        if (!b.detailed)
            bdetail::trimParts(req, roof.n || b.shape == RoofShape::Drawn || b.trim == bdetail::Trim::Hall || b.trim == bdetail::Trim::Tower ? b.trim : bdetail::Trim::Shed, parts);
        else if (level == Level::Fine) bdetail::roofParts(req, dp, parts);
        else bdetail::closeParts(req, dp, parts);
        appendLocal(meshes[-2], parts.solid, o, proj, center, {1, 1, 1}, featureId);
        appendLocal(meshes[-3], parts.thin, o, proj, center, {1, 1, 1}, featureId);
        appendLocal(meshes[tex && !tex->railing.empty() ? -4 : -3], parts.rails, o, proj, center, {1, 1, 1}, featureId);
        for (int h = 0; h < int(parts.shops.size()); ++h) appendLocal(meshes[-5 - h], parts.shops[size_t(h)], o, proj, center, {1, 1, 1}, featureId);
        if (env.shopLight)
            for (const bdetail::ShopLight& s : parts.shopLights) env.shopLight(b, {{o[0] + s.at[0], o[1] + s.at[1], s.at[2]}, 0.03, shopLamp(s.kind)});
    }
}

// How dirty the walls of a building are: a little after ten years, a lot after eighty, unless they were painted since.
float weathering(const Building& b) {
    return float(std::clamp((2020.0 - b.year) / 80.0, 0.12, 1.0) * (0.35 + 0.65 * unit(hash64(b.styleId, 13))));
}

std::vector<uint8_t> buildGlb(const std::vector<const Building*>& bs, Level level, const Projector& proj,
                              const Textures* tex, const std::string& assetPrefix, const DetailEnv& env,
                              size_t* triangles) {
    double lonS = 0, latS = 0, hS = 0;
    for (auto* b : bs) { lonS += b->lon; latS += b->lat; hS += b->groundMean; }
    const double n = double(bs.size());
    const Vec3 center = geodeticToEcef(lonS / n, latS / n, hS / n);
    const bool coarse = level == Level::Coarse;
    // Meshes by material: textured tiles get one per facade and roof set; boxes and untextured tiles one in all;
    // details one single-sided (-2) and one double-sided (-3), coloured per vertex.
    const bool textured = tex && !coarse;
    std::map<int, MeshOut> meshes;  // key: facade index, or 1000 + roof index; -1 untextured; -2 / -3 details; -4 railings; -5..-7 shops
    for (size_t i = 0; i < bs.size(); ++i) {
        const Building& b = *bs[i];
        if (level == Level::Detail) {
            addDetails(b, level, tex, env, proj, center, float(i), meshes);
            continue;
        }
        const double base = b.groundMin - 1.0;  // sink slightly: the terrain mesh has up to 0.5 m error
        const double eave = b.eave();
        const double minRect = tex ? tex->minRectangularity : 1.0;
        Surf wall{nullptr, colorFor(b.type)}, top{nullptr, {}}, par{nullptr, {}};
        if (textured) {
            wall = {&meshes[b.facade], b.tint, &tex->facades[b.facade], b.stretch, weathering(b)};
            top = {&meshes[1000 + b.roof], b.roofTint, &tex->roofs[b.roof]};
            const auto pl = tex->plain.find(b.facade);
            const int pf = pl != tex->plain.end() ? pl->second : b.facade;
            par = {&meshes[pf], b.tint, &tex->facades[pf]};
        } else {
            MeshOut* m = &meshes[-1];
            if (tex) {  // distant boxes: the texture sets' average colours, so the switch to textures is smooth
                const auto& fa = tex->facades[b.facade].avg;
                const auto& ra = tex->roofs[b.roof].avg;
                wall = {m, {fa[0] * b.tint[0], fa[1] * b.tint[1], fa[2] * b.tint[2]}};
                top = {m, {ra[0] * b.roofTint[0], ra[1] * b.roofTint[1], ra[2] * b.roofTint[2]}};
            } else {
                wall = {m, colorFor(b.type)};
                top = {m, {wall.color[0] * 0.85f, wall.color[1] * 0.85f, wall.color[2] * 0.85f}};
            }
            par = wall;
        }
        const Pt dir = textured ? longAxis(b) : Pt{1, 0};
        if (coarse) {
            // One box per separate piece (a box around all of them covered the streets and yards between), and only
            // for pieces that fill their rectangle well: a box over a courtyard block or an L is a slab that is not
            // there. Those pieces get their footprint simplified by a few metres instead, courtyards kept.
            for (size_t k = 0; k < b.polys.size(); ++k) {
                const bool drawn = b.shape == RoofShape::Drawn;
                if (b.boxPart[k] == 1)
                    extrude({minAreaRect(b.polys[k][0])}, base, eave + b.parapet, b.groundMean, float(i), wall, top, dir,
                            drawn ? RoofShape::Hipped : b.shape, b.pitch, b.maxRise, minRect, proj, center);
                else if (b.boxPart[k] == 2)
                    extrude(b.farPolys[k], base, eave + b.parapet + (drawn ? b.maxRise / 2 : 0.0), b.groundMean, float(i), wall, top, dir, b.shape,
                            b.pitch, b.maxRise, minRect, proj, center);
            }
        } else {
            for (size_t k = 0; k < b.polys.size(); ++k)
                extrude(b.polys[k], base, eave, b.groundMean, float(i), wall, top, dir, b.shape, b.pitch, b.maxRise, minRect, proj,
                        center, b.parapet, &par, textured ? overhangOf(top.tex) : 0, textured ? &meshes[-2] : nullptr,
                        [&](Pt q) { return !env.index || env.index->at(q) < 0; }, textured && b.facesOver(int(k)));
            if (textured && !b.faces.empty())
                drawRoof(b, eave, float(i), par, [&](const RoofFace& f) {
                    const int set = photoSet(*tex, f.kind);
                    return Surf{&meshes[1000 + set], photoTint(tex->roofs[set], f.rgb), &tex->roofs[set]};
                }, dir, meshes[-2], proj, center);
            if (b.detailed) addDetails(b, level, tex, env, proj, center, float(i), meshes);
        }
    }
    GltfBuilder g;
    std::vector<std::string> ids, types, names, facades, roofs, shapes, profiles, sources;
    std::vector<std::string> dataSrc, osmRefs, catRefs, catUses, catConds;
    std::vector<float> heights, levels, ground, years, assumed, dwellings, below;
    for (auto* b : bs) {
        ids.push_back(b->osmId);
        types.push_back(b->type);
        names.push_back(b->name);
        heights.push_back(float(b->height));
        levels.push_back(std::isnan(b->levels) ? -1.f : float(b->levels));
        ground.push_back(float(b->groundMin));
        profiles.push_back((*env.profiles)[b->profile].name);
        sources.push_back(b->heightSource);
        dataSrc.push_back(b->source.empty() ? "osm" : b->source);
        osmRefs.push_back(b->osmRef);
        catRefs.push_back(b->catRef);
        catUses.push_back(b->catUse);
        catConds.push_back(b->catCondition);
        years.push_back(std::isfinite(b->catYear) ? float(b->catYear) : -1.f);
        assumed.push_back(float(b->year));
        dwellings.push_back(std::isfinite(b->catDwellings) ? float(b->catDwellings) : -1.f);
        below.push_back(std::isfinite(b->floorsBelow) ? float(b->floorsBelow) : -1.f);
        if (tex) {
            facades.push_back(tex->facades[b->facade].name);
            roofs.push_back(tex->roofs[b->roof].name);
            shapes.push_back(shapeName(b->shape));
        }
    }
    const std::string cadName = env.region && !env.region->cadastreName.empty() ? env.region->cadastreName : "cadastre";
    const std::string cadUses = env.region ? env.region->cadastreUseCodes : std::string();
    const std::string cadId = env.region && !env.region->cadastreId.empty() ? env.region->cadastreId : "cadastre";
    json classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"building", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"levels", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                       {"ground_height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"profile", {{"type", "STRING"}, {"description", "area profile (zones/profiles.json): rural, town, metropolis..."}}},
                       {"height_source", {{"type", "STRING"}, {"description", "height (OSM height), lidar or city (measured), levels (OSM building:levels), " + cadId + " (" + cadName + " floors), profile (floors from the area profile) or default (6 m)"}}},
                       {"source", {{"type", "STRING"}, {"description", "osm, " + cadId + " (not in OSM) or " + cadId + "+osm (" + cadName + " geometry and floors, OSM name and type)"}}},
                       {"osm_ref", {{"type", "STRING"}, {"description", "the OSM building merged into this " + cadName + " volume"}}},
                       {"cadastre_ref", {{"type", "STRING"}, {"description", cadName + " cadastral reference of the building"}}},
                       {"cadastre_use", {{"type", "STRING"}, {"description", cadName + " current use" + (cadUses.empty() ? std::string() : ": " + cadUses)}}},
                       {"cadastre_condition", {{"type", "STRING"}, {"description", "functional, declined or ruin"}}},
                       {"year_built", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}, {"description", "from the " + cadName + "; unknown: -1"}}},
                       {"year_assumed", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "the year whose style the building has: year_built, or a guess from its size and neighbours"}}},
                       {"dwellings", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                       {"floors_below", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}}};
    if (tex) {
        classProps["facade"] = {{"type", "STRING"}, {"description", "texture set of the walls (textures.json)"}};
        classProps["roof"] = {{"type", "STRING"}, {"description", "texture set of the roof (textures.json)"}};
        classProps["roof_shape"] = {{"type", "STRING"}, {"description", "flat, gabled, hipped, skillion (flat when the footprint is not rectangular enough) or complex: slopes along every side of the outline"}};
    }
    if (coarse) {
        // distant boxes: just enough to pick a building (the full table is in the content tiles)
        json schema = {{"id", "buildings_far"},
                       {"classes", {{"building_far", {{"properties", {{"osm_id", classProps["osm_id"]},
                                                                        {"building", classProps["building"]},
                                                                        {"height", classProps["height"]}}}}}}}};
        json props = {{"osm_id", g.stringColumn(ids)}, {"building", g.stringColumn(types)}, {"height", g.floatColumn(heights)}};
        json table = {{"class", "building_far"}, {"count", bs.size()}, {"properties", props}};
        g.doc()["extensions"]["EXT_structural_metadata"] = {{"schema", schema}, {"propertyTables", json::array({table})}};
    } else {
    json schema = {{"id", "buildings"}, {"classes", {{"building", {{"properties", classProps}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},
                  {"height", g.floatColumn(heights)},
                  {"levels", g.floatColumn(levels)},
                  {"ground_height", g.floatColumn(ground)},
                  {"profile", g.stringColumn(profiles)},
                  {"height_source", g.stringColumn(sources)}};
    // A string column whose values are all empty would need a zero-length buffer view, which glTF
    // forbids; optional properties can simply be left out of the table instead.
    auto anyText = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
    };
    if (anyText(types)) props["building"] = g.stringColumn(types);
    if (anyText(names)) props["name"] = g.stringColumn(names);
    props["source"] = g.stringColumn(dataSrc);
    // numeric columns always (noData -1): the validator cannot traverse a table that lacks a schema property
    props["year_built"] = g.floatColumn(years);
    props["year_assumed"] = g.floatColumn(assumed);
    props["dwellings"] = g.floatColumn(dwellings);
    props["floors_below"] = g.floatColumn(below);
    if (anyText(catRefs)) {
        props["cadastre_ref"] = g.stringColumn(catRefs);
        if (anyText(catUses)) props["cadastre_use"] = g.stringColumn(catUses);
        if (anyText(catConds)) props["cadastre_condition"] = g.stringColumn(catConds);
    }
    if (anyText(osmRefs)) props["osm_ref"] = g.stringColumn(osmRefs);
    if (tex) {
        props["facade"] = g.stringColumn(facades);
        props["roof"] = g.stringColumn(roofs);
        props["roof_shape"] = g.stringColumn(shapes);
    }
    json table = {{"class", "building"}, {"count", bs.size()}, {"properties", props}};
    g.doc()["extensions"]["EXT_structural_metadata"] = {{"schema", schema}, {"propertyTables", json::array({table})}};
    }

    const bool anyTextured = std::any_of(meshes.begin(), meshes.end(), [](auto& kv) { return (kv.first >= 0 || kv.first <= -4) && !kv.second.idx.empty(); });
    const int sampler = anyTextured ? g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497) : -1;  // REPEAT
    json prims = json::array();
    size_t tris = 0;
    for (auto& [key, m] : meshes) {
        if (m.idx.empty()) continue;
        tris += m.idx.size() / 3;
        json mat;
        if (key == -1) {
            mat = {{"name", coarse ? "building_box" : "building"},
                   {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}}};
        } else if (key == -2) {
            mat = {{"name", "building_detail"},
                   {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.8}}}};
        } else if (key == -3) {
            mat = {{"name", "building_detail_thin"},
                   {"doubleSided", true},
                   {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.7}}}};
        } else if (key == -4) {
            const int t = g.addTexture(g.addImageUri(assetPrefix + tex->railing), sampler);
            mat = {{"name", "building_railing"}, {"doubleSided", true}, {"alphaMode", "BLEND"},
                   {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", t}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.5}}},
                   {"extras", {{"surface_material", "painted_metal"}, {"cast_shadows", false}}}};
        } else if (key <= -5) {
            // Lit rooms behind glass, as those of detailed districts: a client switches them on by extras.lit_share
            const int t = g.addTexture(g.addImageUri(assetPrefix + tex->shops), sampler), lit = g.addTexture(g.addImageUri(assetPrefix + tex->shopsLit), sampler);
            const lights::Light l = shopLamp(key == -7 ? 7 : key == -6 ? 5 : 0);
            mat = {{"name", l.name},
                   {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", t}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.15}}},
                   {"emissiveTexture", {{"index", lit}}}, {"emissiveFactor", {0.05, 0.05, 0.05}},
                   {"extras", {{"surface_material", "glass"}, {"cast_shadows", false}, {"light_group", l.group},
                               {"lit_share", bdetail::kShopHours[size_t(-5 - key)]}}}};
        } else {
            const TexSet& ts = key >= 1000 ? tex->roofs[key - 1000] : tex->facades[key];
            const int t = g.addTexture(g.addImageUri(assetPrefix + ts.file), sampler);
            mat = {{"name", (key >= 1000 ? "roof_" : "facade_") + ts.name},
                   {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", t}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}}};
            if (!ts.normalFile.empty()) mat["normalTexture"] = {{"index", g.addTexture(g.addImageUri(assetPrefix + ts.normalFile), sampler)}};
            if (!ts.roughnessFile.empty()) {
                mat["pbrMetallicRoughness"]["metallicRoughnessTexture"] = {{"index", g.addTexture(g.addImageUri(assetPrefix + ts.roughnessFile), sampler)}};
                mat["pbrMetallicRoughness"]["roughnessFactor"] = 1.0;
            }
            if (!ts.surface.empty()) mat["extras"]["surface_material"] = ts.surface;
            if (key < 1000 && !ts.window.is_null()) mat["extras"]["facade"] = ts.window;
        }
        json attrs = {{"POSITION", g.addVec3(m.pos, true)},
                      {"NORMAL", g.addVec3(m.nrm, false)},
                      {"COLOR_0", g.addColor(m.col)},
                      {"_FEATURE_ID_0", g.addScalarF(m.fid)}};
        if (key >= 0 || key <= -4) attrs["TEXCOORD_0"] = g.addVec2(m.uv);
        if (key >= 0 && !(key >= 1000 ? tex->roofs[key - 1000] : tex->facades[key]).normalFile.empty())
            attrs["TANGENT"] = g.addVec4(computeTangents(m.pos, m.nrm, m.uv, m.idx));
        prims.push_back({{"attributes", attrs},
                         {"indices", g.addIndices(m.idx, uint32_t(m.pos.size() / 3))},
                         {"material", g.addMaterial(mat)},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", bs.size()}, {"attribute", 0}, {"propertyTable", 0},
                                                          {"label", "building"}}})}}}}}});
        if (key == -4) {  // the same bars once more, cut out: what is see-through has no depth, so infrared would miss it, and no shadow
            mat["name"] = "building_railing_bars";
            mat["alphaMode"] = "MASK";
            mat["extras"]["cast_shadows"] = true;
            json bars = prims.back();
            bars["material"] = g.addMaterial(mat);
            prims.push_back(bars);
        }
    }
    if (triangles) *triangles = tris;
    if (prims.empty()) return {};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const char* meshName = level == Level::Coarse ? "building boxes" : level == Level::Fine ? "buildings" : "building details";
    const int mesh = g.addMesh({{"name", meshName}, {"primitives", prims}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

// --- distant mass model (hierarchical LOD above the boxes) -------------------------------------------------------
// From far away a city is drawn as a height field: every building is sampled on a grid of `cell` m (3 x 3 samples per
// cell; a cell is built when at least 3 of them fall inside buildings), the cell's height is the mean roof height
// (eaves + parapet + half the roof rise) banded to `step` m, cells of one band merge into rectangles, and walls are
// drawn only where the neighbour is lower. Blocks with narrow streets merge into one mass, as they look from that far.
// No per-building metadata: the level carries no features.
std::vector<uint8_t> buildMassGlb(const std::vector<const Building*>& bs, double cell, double step, const Projector& proj,
                                  const Textures* tex, size_t* triangles) {
    if (triangles) *triangles = 0;
    if (bs.empty()) return {};
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300, hSum = 0;
    for (auto* b : bs) {
        hSum += b->groundMean;
        for (auto& p : b->polys)
            for (auto& q : p[0]) {
                x0 = std::min(x0, q[0]); y0 = std::min(y0, q[1]);
                x1 = std::max(x1, q[0]); y1 = std::max(y1, q[1]);
            }
    }
    x0 = std::floor(x0 / cell) * cell;  // on a global grid: neighbouring tiles share cell edges
    y0 = std::floor(y0 / cell) * cell;
    const int nx = int(std::ceil((x1 - x0) / cell)) + 1, ny = int(std::ceil((y1 - y0) / cell)) + 1;
    struct Acc { int n = 0; double top = 0, base = 1e300; std::array<double, 3> wall{}, roof{}; };
    std::vector<Acc> acc(size_t(nx) * ny);
    constexpr int kS = 3, kMinSamples = 3;
    for (auto* b : bs) {
        const double topH = b->eave() + b->parapet + (b->shape == RoofShape::Flat ? 0.0 : 0.5 * b->maxRise);
        std::array<float, 3> wc, rc;  // as the boxes: the texture sets' average colours, so the switch is smooth
        if (tex) {
            const auto& fa = tex->facades[b->facade].avg;
            const auto& ra = tex->roofs[b->roof].avg;
            wc = {fa[0] * b->tint[0], fa[1] * b->tint[1], fa[2] * b->tint[2]};
            rc = {ra[0] * b->roofTint[0], ra[1] * b->roofTint[1], ra[2] * b->roofTint[2]};
        } else {
            wc = colorFor(b->type);
            rc = {wc[0] * 0.85f, wc[1] * 0.85f, wc[2] * 0.85f};
        }
        for (auto& p : b->polys) {
            double px0 = 1e300, py0 = 1e300, px1 = -1e300, py1 = -1e300;
            for (auto& q : p[0]) {
                px0 = std::min(px0, q[0]); py0 = std::min(py0, q[1]);
                px1 = std::max(px1, q[0]); py1 = std::max(py1, q[1]);
            }
            const int ix0 = std::max(0, int((px0 - x0) / cell)), ix1 = std::min(nx - 1, int((px1 - x0) / cell));
            const int iy0 = std::max(0, int((py0 - y0) / cell)), iy1 = std::min(ny - 1, int((py1 - y0) / cell));
            for (int iy = iy0; iy <= iy1; ++iy)
                for (int ix = ix0; ix <= ix1; ++ix)
                    for (int sy = 0; sy < kS; ++sy)
                        for (int sx = 0; sx < kS; ++sx) {
                            const double x = x0 + (ix + (sx + 0.5) / kS) * cell, y = y0 + (iy + (sy + 0.5) / kS) * cell;
                            if (!inRings(p, x, y)) continue;
                            Acc& a = acc[size_t(iy) * nx + ix];
                            ++a.n;
                            a.top += topH;
                            a.base = std::min(a.base, b->groundMin - 1.0);
                            for (int c = 0; c < 3; ++c) { a.wall[c] += wc[c]; a.roof[c] += rc[c]; }
                        }
        }
    }
    constexpr int kEmpty = INT_MIN;
    std::vector<int> band(acc.size(), kEmpty);
    for (size_t i = 0; i < acc.size(); ++i)
        if (acc[i].n >= kMinSamples) band[i] = int(std::lround(acc[i].top / acc[i].n / step));
    auto bandAt = [&](int ix, int iy) { return ix < 0 || iy < 0 || ix >= nx || iy >= ny ? kEmpty : band[size_t(iy) * nx + ix]; };

    double lonC = x0 + nx * cell / 2, latC = y0 + ny * cell / 2;
    proj.toGeo(lonC, latC);
    const Vec3 center = geodeticToEcef(lonC, latC, hSum / double(bs.size()));
    auto P = [&](double x, double y, double h) {
        proj.toGeo(x, y);
        return toYUp(geodeticToEcef(x, y, h) - center);
    };
    MeshOut m;
    auto quad = [&](std::array<Vec3, 4> v, const Vec3& n, const std::array<float, 3>& c) {
        if (dot(cross(v[1] - v[0], v[2] - v[0]), n) < 0) std::swap(v[1], v[3]);  // counter-clockwise seen from outside
        const uint32_t i0 = uint32_t(m.pos.size() / 3);
        for (auto& p : v) {
            m.pos.insert(m.pos.end(), {float(p[0]), float(p[1]), float(p[2])});
            m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
            m.col.insert(m.col.end(), c.begin(), c.end());
        }
        m.idx.insert(m.idx.end(), {i0, i0 + 1, i0 + 2, i0, i0 + 2, i0 + 3});
    };

    // greedy rectangles of one band; walls where the neighbour is lower, merged along runs of equal neighbours
    std::vector<char> used(acc.size(), 0);
    for (int iy = 0; iy < ny; ++iy)
        for (int ix = 0; ix < nx; ++ix) {
            const int bd = band[size_t(iy) * nx + ix];
            if (bd == kEmpty || used[size_t(iy) * nx + ix]) continue;
            int w = 1, h = 1;
            while (ix + w < nx && bandAt(ix + w, iy) == bd && !used[size_t(iy) * nx + ix + w]) ++w;
            for (bool grow = true; grow && iy + h < ny;) {
                for (int k = 0; k < w && grow; ++k)
                    grow = bandAt(ix + k, iy + h) == bd && !used[size_t(iy + h) * nx + ix + k];
                if (grow) ++h;
            }
            double base = 1e300;
            std::array<double, 3> wsum{}, rsum{};
            for (int ky = iy; ky < iy + h; ++ky)
                for (int kx = ix; kx < ix + w; ++kx) {
                    const size_t i = size_t(ky) * nx + kx;
                    used[i] = 1;
                    base = std::min(base, acc[i].base);
                    for (int c = 0; c < 3; ++c) { wsum[c] += acc[i].wall[c] / acc[i].n; rsum[c] += acc[i].roof[c] / acc[i].n; }
                }
            const double cells = double(w) * h, top = bd * step;
            const std::array<float, 3> wcol{float(wsum[0] / cells), float(wsum[1] / cells), float(wsum[2] / cells)};
            const std::array<float, 3> rcol{float(rsum[0] / cells), float(rsum[1] / cells), float(rsum[2] / cells)};
            const double xa = x0 + ix * cell, xb = x0 + (ix + w) * cell, ya = y0 + iy * cell, yb = y0 + (iy + h) * cell;
            double lon = (xa + xb) / 2, lat = (ya + yb) / 2;
            proj.toGeo(lon, lat);
            quad({P(xa, ya, top), P(xb, ya, top), P(xb, yb, top), P(xa, yb, top)}, toYUp(ellipsoidNormal(lon, lat)), rcol);
            // one side: cells along it (k), neighbour cell index and the wall's end points as a function of k
            auto side = [&](int count, auto neighbour, auto at, double ox, double oy) {
                int k = 0;
                while (k < count) {
                    const int nb = neighbour(k);
                    const double lo = std::max(nb == kEmpty ? -1e300 : nb * step, base);
                    if (lo >= top) { ++k; continue; }
                    int e = k + 1;
                    while (e < count) {
                        const int nb2 = neighbour(e);
                        if (std::max(nb2 == kEmpty ? -1e300 : nb2 * step, base) != lo) break;
                        ++e;
                    }
                    const auto [pa, pb] = at(k, e);
                    const Vec3 n = normalize(P(pa[0] + ox, pa[1] + oy, top) - P(pa[0], pa[1], top));
                    quad({P(pa[0], pa[1], lo), P(pb[0], pb[1], lo), P(pb[0], pb[1], top), P(pa[0], pa[1], top)}, n, wcol);
                    k = e;
                }
            };
            using Seg = std::pair<Pt, Pt>;
            side(w, [&](int k) { return bandAt(ix + k, iy - 1); },
                 [&](int a, int b) { return Seg{{x0 + (ix + a) * cell, ya}, {x0 + (ix + b) * cell, ya}}; }, 0.0, -1.0);
            side(w, [&](int k) { return bandAt(ix + k, iy + h); },
                 [&](int a, int b) { return Seg{{x0 + (ix + a) * cell, yb}, {x0 + (ix + b) * cell, yb}}; }, 0.0, 1.0);
            side(h, [&](int k) { return bandAt(ix - 1, iy + k); },
                 [&](int a, int b) { return Seg{{xa, y0 + (iy + a) * cell}, {xa, y0 + (iy + b) * cell}}; }, -1.0, 0.0);
            side(h, [&](int k) { return bandAt(ix + w, iy + k); },
                 [&](int a, int b) { return Seg{{xb, y0 + (iy + a) * cell}, {xb, y0 + (iy + b) * cell}}; }, 1.0, 0.0);
        }
    if (m.idx.empty()) return {};
    if (triangles) *triangles = m.idx.size() / 3;
    GltfBuilder g;
    const json mat = {{"name", "building_mass"},
                      {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}}};
    json prim = {{"attributes", {{"POSITION", g.addVec3(m.pos, true)}, {"NORMAL", g.addVec3(m.nrm, false)},
                                 {"COLOR_0", g.addColor(m.col)}}},
                 {"indices", g.addIndices(m.idx, uint32_t(m.pos.size() / 3))},
                 {"material", g.addMaterial(mat)},
                 {"mode", 4}};
    const int mesh = g.addMesh({{"name", "building mass"}, {"primitives", json::array({prim})}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

// The roofs that the workspace drew (table roof_faces), given to their buildings; a rim is added where a roof hangs over.
void readRoofFaces(const VectorFile& db, std::vector<Building>& bs) {
    std::map<std::string, Building*> byId;
    for (Building& b : bs)
        if (!b.roofKind.empty()) byId[b.osmId] = &b;
    db.each("roof_faces", [&](const OGRFeature* f, const OGRGeometry* geom) {
        auto it = byId.find(text(f, "osm_id"));
        if (it == byId.end()) return;
        const std::string role = text(f, "role");
        RoofFace face;
        face.role = role == "gable" ? RoofFace::Gable : role == "under" ? RoofFace::Under : RoofFace::Slope;
        face.part = int(number(f, "part", 0));
        face.kind = text(f, "kind");
        face.rgb = linearOf(text(f, "rgb"));
        eachPolygon(geom, [&](const OGRPolygon* p) {
            face.rings.clear();
            for (const OGRLinearRing* r : *p) {
                std::vector<Vec3> q;
                for (int i = 0; i + 1 < r->getNumPoints(); ++i) q.push_back({r->getX(i), r->getY(i), r->getZ(i)});
                double twice = 0;
                for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) twice += (q[j][0] - q[0][0]) * (q[i][1] - q[0][1]) - (q[i][0] - q[0][0]) * (q[j][1] - q[0][1]);
                if (face.role != RoofFace::Gable && (twice > 0) != face.rings.empty()) std::reverse(q.begin(), q.end());
                if (q.size() >= 3) face.rings.push_back(std::move(q));
                else if (face.rings.empty()) return;
            }
            if (!face.rings.empty()) it->second->faces.push_back(face);
        });
    });
    for (Building& b : bs) {
        auto covered = [&](double x, double y) {
            for (const RoofFace& f : b.faces) {
                if (f.role != RoofFace::Slope) continue;
                bool in = false;
                const auto& r = f.rings[0];
                for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                    if ((r[i][1] > y) != (r[j][1] > y) && x < (r[j][0] - r[i][0]) * (y - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
                if (in) return true;
            }
            return false;
        };
        std::vector<RoofFace> rims;
        for (const RoofFace& f : b.faces) {
            if (f.role != RoofFace::Under) continue;
            const auto& r = f.rings[0];
            for (size_t i = 0; i < r.size(); ++i) {
                const Vec3 &p = r[i], &q = r[(i + 1) % r.size()];
                const double dx = q[0] - p[0], dy = q[1] - p[1], len = std::hypot(dx, dy);
                if (len < 0.03 || covered((p[0] + q[0]) / 2 + dy / len * 0.03, (p[1] + q[1]) / 2 - dx / len * 0.03)) continue;
                RoofFace rim;
                rim.role = RoofFace::Edge;
                rim.part = f.part;
                rim.rings = {{p, q, q, p}};
                rims.push_back(std::move(rim));
            }
        }
        b.faces.insert(b.faces.end(), rims.begin(), rims.end());
    }
}

// The footprints, with their height, their profile and what is known about them; without those that a landmark model or a
// detailed district replaces.
std::vector<Building> readBuildings(const Workspace& ws, const BuildingsOptions& o, const BuildingProfiles& profiles) {
    const VectorFile db(ws.db());
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    OGRLayer* layer = db.table("osm_buildings");
    if (!layer) throw std::runtime_error("no osm_buildings layer in the workspace database");
    Projector proj(ws);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "buildings");
    std::set<std::string> inDistricts;  // buildings that a detailed district contains, also where they stick out of it
    for (const District& d : loadDistricts(ws)) inDistricts.insert(d.replaces.begin(), d.replaces.end());

    ZoneMap zones;
    for (auto& z : o.zones) zones.load(z, profiles);

    AreaMask others;
    for (const auto& e : o.exclude) others.drop.push_back(readMaskPolygons(e));
    std::vector<Building> bs;
    size_t skipped = 0, replacedCount = 0;
    VectorFile::each(layer, [&](const OGRFeature* f, const OGRGeometry* geom) {
        Building b;
        b.osmId = text(f, "osm_id");
        b.type = text(f, "building");
        b.name = text(f, "name");
        b.source = text(f, "source");
        b.osmRef = text(f, "osm_ref");
        b.catRef = text(f, "cadastre_ref");
        b.catUse = text(f, "cadastre_use");
        b.catCondition = text(f, "cadastre_condition");
        b.catYear = number(f, "cadastre_year");
        b.catDwellings = number(f, "cadastre_dwellings");
        b.floorsBelow = number(f, "floors_below");
        b.roofShapeTag = text(f, "roof_shape");
        b.mappedRise = number(f, "roof_height");
        b.form = text(f, "form");
        b.groundMin = number(f, "ground_min");
        b.groundMax = number(f, "ground_max", b.groundMin);
        b.groundMean = number(f, "ground_mean", b.groundMin);
        if (std::isnan(b.groundMin)) { ++skipped; return; }
        b.levels = number(f, "levels");
        b.height = number(f, "height");
        if (std::isfinite(b.height) && b.height > 0) {
            b.heightSource = "height";
            if (text(f, "height_source") == "city") b.heightSource = "city";
            if (text(f, "height_source") == "lidar") {
                b.heightSource = "lidar";
                b.measuredRise = number(f, "roof_height");
            }
        }
        else if (!std::isnan(b.levels)) {
            b.height = b.levels * 3.0 + 1.0;
            // floors from the cadastre: the height source is the cadastre's id (the source up to "+osm")
            b.heightSource = !b.source.empty() && b.source != "osm" ? b.source.substr(0, b.source.find('+')) : "levels";
        }
        else b.height = NAN;  // filled in from the profile below
        b.area = number(f, "area_m2", 0);
        b.styleId = text(f, "whole_id");
        if (b.styleId.empty()) b.styleId = b.catRef.empty() ? b.osmId : b.catRef;
        if (const double eave = number(f, "roof_eave"); std::isfinite(eave)) {
            b.roofEave = eave;
            b.roofRise = number(f, "roof_rise", 0);
            b.roofKind = text(f, "roof_kind");
            b.roofRgb = linearOf(text(f, "roof_rgb"));
        }
        eachPolygon(geom, [&](const OGRPolygon* p) {
            std::vector<Ring> rings;  // closed: the last point is the first one
            for (const OGRLinearRing* r : *p) rings.push_back(pointsOf(r));
            if (!rings.empty()) b.polys.push_back(std::move(rings));
        });
        if (b.polys.empty()) return;
        // area-weighted centroid of the exterior rings (OGR's Centroid() needs GEOS, not built in)
        std::vector<const Ring*> outer;
        for (auto& p : b.polys) outer.push_back(&p[0]);
        const auto [cx, cy] = bdetail::centroidOf(outer);
        if (inDistricts.count(b.osmId.empty() ? b.catRef : b.osmId)) { ++replacedCount; return; }
        if (replaced.covers({cx, cy}) || replaced.coversMost(*outer[0])) { ++replacedCount; return; }  // a placed landmark model stands here
        b.x = cx;
        b.y = cy;
        b.lon = cx;
        b.lat = cy;
        proj.toGeo(b.lon, b.lat);
        if (others.active() && !others.kept(b.lon, b.lat)) { ++replacedCount; return; }
        b.profile = zones.profileOf(b.osmId, b.lon, b.lat, profiles.fallback);
        if (o.plain && profiles.size() > 1) b.profile = profiles.index(b.levels >= 3 || b.height > 9.5 ? "town" : "rural");
        bs.push_back(std::move(b));
    });
    std::map<std::string, double> whole;
    for (const Building& b : bs) whole[b.styleId] += b.area;
    for (Building& b : bs) b.wholeArea = b.styleId.empty() ? b.area : whole[b.styleId];
    readRoofFaces(db, bs);
    std::printf("buildings: %zu footprints (%zu without ground height skipped, %zu replaced by landmarks)\n", bs.size(),
                skipped, replacedCount);
    return bs;
}

// Heights of untagged buildings from the profile: floors from the first matching rule, similar within a block
// (80 m cells), so a street keeps a skyline rather than random steps.
void fillHeights(std::vector<Building>& bs, const BuildingProfiles& profiles, const FootprintIndex& index, std::vector<size_t>& perProfile,
                 std::vector<size_t>& fromProfile) {
    for (size_t i = 0; i < bs.size(); ++i) {
        Building& b = bs[i];
        ++perProfile[size_t(b.profile)];
        if (!std::isnan(b.height)) {
            b.height = std::clamp(b.height, 2.0, 300.0);
            continue;
        }
        const BuildingProfile& prof = profiles[b.profile];
        int lv = 0;
        if (!prof.levels.empty()) {
            const bool detached = sharedOutline(index, int(i), b.polys) < 0.05;
            const uint64_t cell = hash64(int64_t(std::floor(b.x / 80.0)), int64_t(std::floor(b.y / 80.0)), 7);
            lv = defaultLevels(prof, b.type, b.area, detached, cell, hash64(b.osmId, 8));
        }
        if (lv > 0) {
            b.height = lv * 3.0 + 1.0;
            b.heightSource = "profile";
            ++fromProfile[size_t(b.profile)];
        } else {
            b.height = 6.0;
        }
    }
}

// Facades and roofs from the texture set, and its pictures: copied once to buildings/assets/, referenced by every tile.
void dress(std::vector<Building>& bs, const Textures& tex, const BuildingProfiles& profiles, const fs::path& out) {
    std::map<std::string, size_t> perFacade;
    for (Building& b : bs) {
        assignTextures(b, tex, profiles[b.profile].name);
        // metadata reports the roof actually built: the largest part decides
        if (b.shape != RoofShape::Flat && b.shape != RoofShape::Drawn) {
            const Ring* ext = nullptr;
            for (auto& p : b.polys)
                if (!ext || std::abs(ringArea(p[0])) > std::abs(ringArea(*ext))) ext = &p[0];
            const double ra = std::abs(ringArea(minAreaRect(*ext)));
            if (ra <= 0 || std::abs(ringArea(*ext)) / ra < tex.minRectangularity) {
                b.shape = RoofShape::Flat;
                if (b.measuredRise > 0.3) b.height += b.measuredRise / 2;
            }
        }
        ++perFacade[tex.facades[b.facade].name];
        ++perFacade[std::string("roof ") + shapeName(b.shape)];
    }
    fs::create_directories(out / "assets");
    for (const char* d : {"facades", "roofs"})
        fs::copy(tex.dir / d, out / "assets" / d, fs::copy_options::recursive);
    if (fs::exists(tex.dir / "LICENSE.txt")) fs::copy_file(tex.dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
    std::printf("buildings: textures from %s:", tex.dir.string().c_str());
    for (auto& [f, k] : perFacade) std::printf(" %s %zu;", f.c_str(), k);
    std::printf("\n");
}

// A measured wall is no whole number of storeys: the storeys are stretched to fill it, or the roof cuts the top windows.
void stretchStoreys(std::vector<Building>& bs, const Textures& tex) {
    for (auto& b : bs) {
        if (b.heightSource != "lidar" && b.heightSource != "city") continue;
        const double floorM = tex.facades[b.facade].floor, walls = b.height - (b.shape == RoofShape::Flat ? 1.0 : 0.0);
        const double n = std::round(walls / floorM);
        if (n >= 1) b.stretch = std::clamp(walls / (n * floorM), 0.8, 1.25);
    }
}

// Details: buildings of the profile's types, tall and large enough, with a flat roof or a drawn one. Round a flat roof the top of
// the walls becomes a parapet (the 1 m that `levels * 3 + 1` adds above the top floor).
size_t chooseDetails(std::vector<Building>& bs, const BuildingProfiles& profiles, const Textures* tex) {
    size_t detailed = 0;
    for (auto& b : bs) {
        const DetailParams& dp = profiles[b.profile].details;
        if (!dp.enabled || !b.form.empty() || (b.shape != RoofShape::Flat && b.shape != RoofShape::Drawn) || b.area < dp.minArea) continue;
        if (!(dp.types.count("*") || dp.types.count(b.type))) continue;
        const double floorM = tex ? tex->facades[b.facade].floor : 3.0, parapet = b.shape == RoofShape::Flat ? dp.parapetM : 0.0;
        if (std::floor((b.height - parapet) / floorM + 1e-6) < dp.minLevels) continue;
        b.detailed = true;
        b.parapet = parapet;
        ++detailed;
    }
    return detailed;
}

// The others get the close-up parts of their kind: a house, a shed, a hall, a church.
size_t chooseTrim(std::vector<Building>& bs, const Textures& tex) {
    size_t trimmed = 0;
    static const std::set<std::string> churches{"church", "chapel", "cathedral", "monastery", "religious"}, open{"roof", "carport", "greenhouse", "ruins", "wall", "construction", "stadium", "grandstand"};
    for (auto& b : bs) {
        if (b.detailed || open.count(b.type) || b.area < 12 || b.height < 2.6) continue;
        if (!b.form.empty()) {
            if (b.form == "tower") { b.trim = bdetail::Trim::Tower; ++trimmed; }
            continue;
        }
        const TexSet& f = tex.facades[b.facade];
        const bool pitched = b.shape != RoofShape::Flat;
        if (churches.count(b.type)) b.trim = pitched ? bdetail::Trim::Church : bdetail::Trim::Shed;
        else if (tex.roofs[b.roof].name.ends_with("metal_sheet") && b.area > 120) b.trim = bdetail::Trim::Hall;
        else b.trim = f.bay > 0 && b.area >= 40 ? bdetail::Trim::House : bdetail::Trim::Shed;
        ++trimmed;
    }
    return trimmed;
}

Region regionOf(const std::vector<const Building*>& list, const Projector& proj, double pad, double raise) {
    Region r;
    for (auto* b : list) {
        const double m = b->detailed || b->trim != bdetail::Trim::None ? std::max(pad, 1.5) : pad;  // balconies and cornices stand out from the walls
        const double dLat = m / 111320.0, dLon = dLat / std::cos(b->lat * kDeg);
        for (auto& p : b->polys)
            for (auto& pt : p[0]) {
                double x = pt[0], y = pt[1];
                proj.toGeo(x, y);
                r.addRect({x - dLon, y - dLat, x + dLon, y + dLat});
            }
        r.addHeight(b->groundMin - 1.0);
        r.addHeight(b->top() + raise);
    }
    return r;
}

// The tiles of the layer: which building is drawn where, writing them, and the tree over them.
class BuildingTiles {
public:
    BuildingTiles(const Workspace& w, const BuildingsOptions& options, const fs::path& folder, const BuildingProfiles& pr, const FootprintIndex& ix, const Textures* t)
        : ws(w), o(options), out(folder), profiles(pr), index(ix), tex(t), threads(options.threads ? options.threads : defaultThreads()) {
        for (unsigned i = 0; i < threads; ++i) projs.push_back(std::make_unique<Projector>(ws));
    }
    void share(std::vector<Building>& bs);
    void write(bool closeUp);  // closeUp: some buildings have details or trim, which stand on the ground
    void writeMass();
    void writeTree(json extras, const Timer& timer);

private:
    static constexpr double kRootError = 1000.0;
    struct Job { TileId id; Level level; };
    static std::string path(const Job& j) { return j.id.path() + (j.level == Level::Detail ? "_details.glb" : ".glb"); }

    const Workspace& ws;
    const BuildingsOptions& o;
    const fs::path& out;
    const BuildingProfiles& profiles;
    const FootprintIndex& index;
    const Textures* tex;
    const unsigned threads;
    const bool useMass = o.massLevel > 0 && o.massLevel < o.coarseLevel;
    std::vector<std::unique_ptr<Projector>> projs;  // one per thread

    std::map<TileId, std::vector<const Building*>> fine, coarse, detail, mass;
    std::vector<Job> jobs;  // and what became of them:
    std::vector<Region> regions;
    std::vector<size_t> tris;
    std::vector<char> written;
    std::set<TileId> splitCoarse, splitFine;
    size_t splitCount = 0;
    std::vector<TileId> massIds;
    std::vector<Region> massRegions;
    std::vector<size_t> massTris;
    std::vector<char> massWritten;
    const Building* firstBuilding = nullptr;
    std::vector<std::vector<lights::Lamp>> shopLights;  // by building, so that the order of the threads does not matter
};

void BuildingTiles::share(std::vector<Building>& bs) {
    size_t boxed = 0, boxedParts = 0, farParts = 0, allParts = 0;
    firstBuilding = bs.data();
    shopLights.resize(bs.size());
    for (auto& b : bs) {
        const TileId t = tileAt(o.contentLevel, b.lon, b.lat);
        fine[t].push_back(&b);
        if (useMass) mass[t.ancestor(o.massLevel)].push_back(&b);
        if (b.detailed || b.trim != bdetail::Trim::None) detail[tileAt(o.contentLevel + 1, b.lon, b.lat)].push_back(&b);  // smaller: loaded closer in
        if (b.wholeArea < o.coarseMinArea) continue;
        b.boxPart.assign(b.polys.size(), 0);
        b.farPolys.assign(b.polys.size(), {});
        for (size_t k = 0; k < b.polys.size(); ++k) {
            const auto& p = b.polys[k];
            double a = std::abs(ringArea(p[0]));
            for (size_t h = 1; h < p.size(); ++h) a -= std::abs(ringArea(p[h]));
            const double ra = std::abs(ringArea(minAreaRect(p[0])));
            if (ra > 0 && a / ra >= o.coarseMinFill) {
                b.boxPart[k] = 1;
                continue;
            }
            if (!o.farFootprints) continue;
            Ring ext = simplifyRing(p[0], o.farSimplifyM);
            if (ext.empty()) continue;
            std::vector<Ring> rings{std::move(ext)};
            for (size_t h = 1; h < p.size(); ++h) {  // courtyards too small to see from afar are filled in
                Ring hole = simplifyRing(p[h], o.farSimplifyM);
                if (!hole.empty() && std::abs(ringArea(hole)) >= o.farMinHoleM2) rings.push_back(std::move(hole));
            }
            b.farPolys[k] = std::move(rings);
            b.boxPart[k] = 2;
        }
        if (std::find_if(b.boxPart.begin(), b.boxPart.end(), [](char c) { return c != 0; }) != b.boxPart.end()) {
            coarse[t.ancestor(o.coarseLevel)].push_back(&b);
            ++boxed;
        }
        boxedParts += size_t(std::count(b.boxPart.begin(), b.boxPart.end(), 1));
        farParts += size_t(std::count(b.boxPart.begin(), b.boxPart.end(), 2));
        allParts += b.polys.size();
    }
    std::printf("buildings: distant level for %zu buildings: %zu of %zu pieces as boxes, %zu as footprints simplified "
                "by %.1f m (pieces filling under %.0f%% of their rectangle), %zu left out\n", boxed, boxedParts,
                allParts, farParts, o.farSimplifyM, 100.0 * o.coarseMinFill, allParts - boxedParts - farParts);
}

void BuildingTiles::write(bool closeUp) {
    for (auto& [t, v] : fine) jobs.push_back({t, Level::Fine});
    for (auto& [t, v] : coarse) jobs.push_back({t, Level::Coarse});
    for (auto& [t, v] : detail) jobs.push_back({t, Level::Detail});
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<DemCache>> dems;
    for (unsigned i = 0; closeUp && i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        dems.push_back(std::make_unique<DemCache>(*samplers.back()));
    }
    // Tiles over the triangle budget are not written: their four children (one level finer, at most to just above the
    // content level for boxes and one below it for buildings) are built instead, in the next round.
    for (size_t first = 0; first < jobs.size();) {
        const size_t last = jobs.size();
        regions.resize(last);
        tris.resize(last);
        written.resize(last);
        std::vector<char> over(last - first, 0);
        parallelFor(last - first, threads, [&](size_t k, unsigned t) {
            const size_t i = first + k;
            const auto& j = jobs[i];
            const auto& list = j.level == Level::Coarse ? coarse.at(j.id) : j.level == Level::Fine ? fine.at(j.id) : detail.at(j.id);
            DetailEnv env{&profiles, &index, closeUp ? dems[t].get() : nullptr, &ws.region, {}};
            if (j.level == Level::Detail) env.shopLight = [&](const Building& b, const lights::Lamp& l) { shopLights[size_t(&b - firstBuilding)].push_back(l); };
            const auto glb = buildGlb(list, j.level, *projs[t], tex, "../../assets/", env, &tris[i]);
            if (glb.empty()) return;
            const int maxZ = j.level == Level::Coarse ? o.contentLevel - 1 : j.level == Level::Fine ? o.contentLevel + 1 : 0;
            if (o.tileMaxTris > 0 && tris[i] > o.tileMaxTris && j.id.z < maxZ && list.size() > 1) {
                over[k] = 1;
                return;
            }
            writeFile(out / path(j), glb);
            written[i] = 1;
            regions[i] = regionOf(list, *projs[t], 0.0, 0.0);
        });
        for (size_t i = first; i < last; ++i) {
            if (!over[i - first]) continue;
            const Job j = jobs[i];
            auto& lists = j.level == Level::Coarse ? coarse : fine;
            (j.level == Level::Coarse ? splitCoarse : splitFine).insert(j.id);
            ++splitCount;
            for (const TileId& c : j.id.children()) {
                std::vector<const Building*> sub;
                for (auto* b : lists.at(j.id))
                    if (tileAt(c.z, b->lon, b->lat) == c) sub.push_back(b);
                if (sub.empty()) continue;
                lists[c] = std::move(sub);
                jobs.push_back({c, j.level});
            }
        }
        first = last;
    }
}

void BuildingTiles::writeMass() {
    // mass tiles: the grid cells reach up to a cell beyond the footprints
    for (auto& [t, v] : mass) massIds.push_back(t);
    massRegions.resize(massIds.size());
    massTris.resize(massIds.size());
    massWritten.resize(massIds.size());
    parallelFor(massIds.size(), threads, [&](size_t i, unsigned t) {
        const auto& list = mass[massIds[i]];
        const auto glb = buildMassGlb(list, o.massCell, o.massStep, *projs[t], tex, &massTris[i]);
        if (glb.empty()) return;
        writeFile(out / (massIds[i].path() + ".glb"), glb);
        massWritten[i] = 1;
        massRegions[i] = regionOf(list, *projs[t], 2 * o.massCell, o.massStep);  // heights rounded to a band
    });
}

// Tree: root -> coarse-level tiles (boxes of large buildings) -> content-level tiles (all buildings) -> detail
// tiles (ADD, close up, one level finer). A detail tile's buildings are in its parent content tile, so the
// parent's region holds the child's.
void BuildingTiles::writeTree(json extras, const Timer& timer) {
    std::map<TileId, Region> fineR, coarseR, detailR;
    std::map<TileId, std::vector<TileId>> kids;
    size_t fineTris = 0, coarseTris = 0, detailTris = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (!written[i]) continue;
        const Job& j = jobs[i];
        if (j.level == Level::Coarse) { coarseR[j.id] = regions[i]; coarseTris += tris[i]; }
        else if (j.level == Level::Fine) { fineR[j.id] = regions[i]; fineTris += tris[i]; }
        else { detailR[j.id] = regions[i]; detailTris += tris[i]; }
    }
    // the box-level node above a content tile: the coarse tile, or the finer one it was split into
    auto boxKey = [&](const TileId& t) {
        TileId k = t.ancestor(o.coarseLevel);
        while (splitCoarse.count(k) && k.z + 1 < t.z) k = t.ancestor(k.z + 1);
        return k;
    };
    for (auto& [t, r] : fineR) kids[boxKey(t)].push_back(t);
    Region total;
    json children = json::array();
    std::map<TileId, json> massKids;  // mass tile -> its box-level nodes
    std::map<TileId, Region> massKidR;
    for (auto& [ct, list] : kids) {
        Region cr;
        json kj = json::array();
        for (auto& t : list) {
            cr.add(fineR[t]);
            json node = {{"boundingVolume", fineR[t].toJson()}, {"geometricError", 0.0}, {"content", {{"uri", t.path() + ".glb"}}}};
            json dk = json::array();
            // details are one level below the content level: under a content tile that was split, the same tile
            std::vector<TileId> dids;
            if (t.z == o.contentLevel) { auto ch = t.children(); dids.assign(ch.begin(), ch.end()); }
            else dids.push_back(t);
            for (const TileId& c : dids)
                if (auto it = detailR.find(c); it != detailR.end())
                    dk.push_back({{"boundingVolume", it->second.toJson()}, {"geometricError", 0.0},
                                  {"content", {{"uri", c.path() + "_details.glb"}}}});
            if (!dk.empty()) {
                node["geometricError"] = o.detailsError;
                node["refine"] = "ADD";
                node["children"] = dk;
            }
            kj.push_back(node);
        }
        json node = {{"geometricError", o.detailError}, {"refine", "REPLACE"}, {"children", kj}};
        if (coarseR.count(ct)) {
            cr.add(coarseR[ct]);
            node["content"] = {{"uri", ct.path() + ".glb"}};
        } else if (useMass) {
            node["geometricError"] = o.massError;  // nothing to show at this level: refine with the mass tile above
        }
        node["boundingVolume"] = cr.toJson();
        total.add(cr);
        if (useMass) {
            massKids[ct.ancestor(o.massLevel)].push_back(node);
            massKidR[ct.ancestor(o.massLevel)].add(cr);
        } else {
            children.push_back(node);
        }
    }
    // Mass level: root -> mass tiles (error massError) -> box tiles. A tile whose mass came out empty (only buildings
    // too small for the grid) carries the root's error, so its boxes show from as far as before.
    size_t massTileCount = 0, massTriCount = 0;
    for (size_t i = 0; i < massIds.size(); ++i) {
        const TileId& mt = massIds[i];
        auto it = massKids.find(mt);
        if (it == massKids.end()) continue;
        Region r = massKidR[mt];
        json node = {{"geometricError", kRootError}, {"refine", "REPLACE"}, {"children", it->second}};
        if (massWritten[i]) {
            r.add(massRegions[i]);
            node["geometricError"] = o.massError;
            node["content"] = {{"uri", mt.path() + ".glb"}};
            ++massTileCount;
            massTriCount += massTris[i];
        }
        node["boundingVolume"] = r.toJson();
        total.add(r);
        children.push_back(node);
    }
    // The light of the shops, seen from much farther than their windows
    std::vector<lights::Lamp> lamps;
    for (const auto& list : shopLights) lamps.insert(lamps.end(), list.begin(), list.end());
    for (json& node : lights::writeLampTiles(ws, out, lamps, total)) children.push_back(std::move(node));
    extras["shop_lights"] = lamps.size();
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", kRootError}, {"refine", "REPLACE"},
                 {"children", children}};
    if (useMass) extras["mass"] = {{"level", o.massLevel}, {"cell_m", o.massCell}, {"step_m", o.massStep}, {"tiles", massTileCount}};
    const size_t subFiles = writeLayerTileset(out, tilesetDoc(root, 2000.0, extras));
    std::printf("buildings: %zu content tiles (%.2f M triangles) + %zu coarse tiles (%.2f M) + %zu detail tiles (%.2f M)"
                " + %zu mass tiles (%.2f M); %zu tiles over %zu triangles split in four; %zu external subtrees; %.1fs\n",
                fineR.size(), fineTris / 1e6, coarseR.size(), coarseTris / 1e6, detailR.size(), detailTris / 1e6,
                massTileCount, massTriCount / 1e6, splitCount, o.tileMaxTris, subFiles, timer.seconds());
}

}  // namespace

int runBuildings(const BuildingsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / o.folder;
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    // the sources and their attribution (a cadastre) may have changed since the terrain was built
    if (!o.plain) writeJson(fs::absolute(o.out) / "source_manifest.json", ws.manifestSummary(), 1);

    // Area profiles and the zones that set them; without a profiles file one built-in "town" (the old behaviour).
    BuildingProfiles profiles = o.profiles.empty() ? BuildingProfiles() : BuildingProfiles::load(o.profiles);
    if (!o.profile.empty()) profiles.fallback = profiles.index(o.profile);
    std::vector<Building> bs = readBuildings(ws, o, profiles);

    // Every footprint in a grid: free-standing or not (profile rules), and which walls face a street (details).
    FootprintIndex index;
    for (size_t i = 0; i < bs.size(); ++i)
        for (auto& p : bs[i].polys) index.add(int(i), p);
    std::vector<size_t> perProfile(profiles.size()), fromProfile(profiles.size());
    fillHeights(bs, profiles, index, perProfile, fromProfile);

    size_t known = 0;
    for (size_t i = 0; i < bs.size(); ++i) {
        const bool given = std::isfinite(bs[i].catYear) && bs[i].catYear > 1000 && bs[i].catYear < 2200;
        bs[i].year = given ? bs[i].catYear : guessYear(bs[i], profiles[bs[i].profile].name, sharedOutline(index, int(i), bs[i].polys));
        known += given;
    }
    std::printf("buildings: year of construction known for %zu, guessed for %zu\n", known, bs.size() - known);

    const std::optional<Textures> tex = loadTextures(o.textures);
    if (!tex && !o.textures.empty())
        std::printf("buildings: no %s, untextured\n", (o.textures / "textures.json").string().c_str());
    if (tex) {
        dress(bs, *tex, profiles, out);
        stretchStoreys(bs, *tex);
    }
    const size_t detailed = o.plain ? 0 : chooseDetails(bs, profiles, tex ? &*tex : nullptr);
    const size_t trimmed = tex && !o.plain ? chooseTrim(bs, *tex) : 0;
    for (size_t p = 0; p < profiles.size(); ++p)
        if (perProfile[p])
            std::printf("buildings: profile %s: %zu buildings, %zu heights from the profile\n", profiles[int(p)].name.c_str(),
                        perProfile[p], fromProfile[p]);
    if (detailed) std::printf("buildings: %zu with details\n", detailed);

    BuildingTiles tiles(ws, o, out, profiles, index, tex ? &*tex : nullptr);
    tiles.share(bs);
    tiles.write(detailed || trimmed);
    tiles.writeMass();

    json extras = {{"layer", o.folder}, {"buildings", bs.size()}, {"content_level", o.contentLevel},
                   {"coarse_level", o.coarseLevel}, {"textured", tex.has_value()}};
    json profs = json::object();
    for (size_t p = 0; p < profiles.size(); ++p)
        if (perProfile[p]) profs[profiles[int(p)].name] = {{"buildings", perProfile[p]}, {"heights_from_profile", fromProfile[p]}};
    extras["profiles"] = profs;
    extras["detailed_buildings"] = detailed;
    if (tex) {
        extras["textures"] = {{"source", tex->source.value("name", std::string())}, {"files", "assets/"}};
        extras["credits"] = json::array({"Building textures: " + tex->source.value("name", std::string("ambientCG")) + ", CC0 1.0"});
    }
    tiles.writeTree(std::move(extras), timer);
    return 0;
}

}  // namespace st
