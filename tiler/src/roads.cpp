// tiler roads: OSM highway lines as textured ribbons draped on the DEM, with painted lines and bridge decks.
//
// Each way is densified to short stations. A station carries the centre point, the miter normal and the surface
// height at a few points across the width (DEM, ellipsoidal, plus an offset that grows with the road's rank, so
// crossing roads don't z-fight and major roads draw on top). The ribbon is meshed between stations; round caps
// close the ends, so junctions have no gaps. Bridges (OSM bridge=*) don't follow the DEM: the deck runs straight
// between the heights at its two ends, with concrete sides and underside. Tunnels are left out.
//
// Surfaces are textured in metres (u across the road, v along it) with the road sets of assets/textures: a colour map
// and, when the set has one, a tangent-space normal map (with a TANGENT attribute), so the aggregate catches the light.
// The images are shared by every tile (external URIs, loaded once by clients that cache by URI); with --ktx2 they are
// converted to KTX2 / Basis Universal once, at copy time, and stay compressed in video memory. Painted lines are
// separate thin strips (white material), placed with the same height function as the surface.
//
// Curated streets (road_segments, road_junctions, road_marks, road_islands of the build step roadnet) are drawn instead of
// the lines of the map when the workspace has them: streets end where a junction begins, a junction is one paved area with
// rounded corners, and every painted line, zebra and arrow is given. The lanes of roads/roads.xml and of the SUMO network lie
// on this same surface.
//
// Tiles: triangles go to content tiles by centroid. Each content tile sits under a contentless parent whose
// geometric error sets the view distance (~1.2 km): beyond it cesium-native draws nothing for the roads (the
// terrain imagery already shows them), and only the nearby tiles are loaded.
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <unordered_map>

#include <mapbox/earcut.hpp>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "ktx2.hpp"
#include "landmarks.hpp"
#include "structures.hpp"
#include "tunnels.hpp"
#include "vectors.hpp"
#include "waterworks.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // workspace CRS
using Line = std::vector<Pt>;

// --- textures (assets/textures/textures.json: road_surfaces, road_rules, road_markings) -------------------------
struct Surface {
    std::string name, file, normalFile;  // normalFile empty: no normal map
    double size = 4, roughness = 0.95;
    std::array<float, 3> avg{0.3f, 0.3f, 0.3f};
};
struct RoadRule {
    std::set<std::string> surface, highway;  // empty: not a condition
    int use = 0;
};
struct RoadStyle {
    std::vector<Surface> surfaces;
    std::vector<RoadRule> rules;
    int concrete = -1;  // bridge sides
    int dirt = -1, track = -1;  // farm tracks of earth are drawn with their ruts
    int sidewalk = -1, kerb = -1;  // --sidewalks (concrete, else the first surface, when the set has none)
    double lineWidth = 0.15, edgeInset = 0.3, dash = 3.5, gap = 9.0, endTrim = 5.0, minMarkedWidth = 5.0;
    std::array<float, 3> lineColor{0.8f, 0.8f, 0.78f};
    std::map<std::string, std::set<std::string>> markings;  // highway -> {"edges", "centre"}
    fs::path dir;
    bool ktx2 = false;  // the copied assets are .ktx2 (Compression::ktx2), not the .jpg named in textures.json
};

// The image a tile references for a texture file of the set: the .ktx2 written next to it with --ktx2.
std::string assetFile(const RoadStyle& s, const std::string& file) {
    return s.ktx2 ? fs::path(file).replace_extension(".ktx2").generic_string() : file;
}

RoadStyle loadStyle(const fs::path& dir) {
    RoadStyle s;
    const fs::path manifest = dir / "textures.json";
    if (dir.empty() || !fs::exists(manifest)) {
        // untextured fallback: one grey asphalt-coloured surface, no painted lines
        s.surfaces.push_back({"asphalt", "", "", 4, 0.95, {0.05f, 0.05f, 0.05f}});
        s.rules.push_back({{}, {"*"}, 0});
        return s;
    }
    const json j = readJsonFile(manifest);
    if (!j.contains("road_surfaces")) throw std::runtime_error("textures.json has no road_surfaces: re-run tools/import_textures.py");
    s.dir = dir;
    std::map<std::string, int> idx;
    for (auto& [name, v] : j.at("road_surfaces").items()) {
        Surface sf;
        sf.name = name;
        sf.file = v.at("file");
        sf.size = v.at("size_m")[0];
        const auto& c = v.at("avg_color_linear");
        sf.avg = {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()};
        sf.normalFile = v.value("normal_file", std::string());
        sf.roughness = v.value("roughness", sf.roughness);
        if (!fs::exists(dir / sf.file)) throw std::runtime_error("texture missing: " + (dir / sf.file).string());
        if (!sf.normalFile.empty() && !fs::exists(dir / sf.normalFile)) {
            std::printf("roads: %s missing, %s drawn without a normal map (re-run tools/import_textures.py)\n",
                        (dir / sf.normalFile).string().c_str(), name.c_str());
            sf.normalFile.clear();
        }
        idx[name] = int(s.surfaces.size());
        s.surfaces.push_back(sf);
    }
    if (idx.count("concrete")) s.concrete = idx["concrete"];
    if (idx.count("dirt") && idx.count("track")) { s.dirt = idx["dirt"]; s.track = idx["track"]; }
    if (idx.count("sidewalk")) s.sidewalk = idx["sidewalk"];
    if (idx.count("kerb")) s.kerb = idx["kerb"];
    for (auto& r : j.at("road_rules")) {
        RoadRule rule;
        for (auto& v : r.value("surface", json::array())) rule.surface.insert(v.get<std::string>());
        for (auto& v : r.value("highway", json::array())) rule.highway.insert(v.get<std::string>());
        rule.use = idx.at(r.at("use").get<std::string>());
        s.rules.push_back(rule);
    }
    const json& m = j.at("road_markings");
    s.lineWidth = m.value("line_width_m", s.lineWidth);
    s.edgeInset = m.value("edge_inset_m", s.edgeInset);
    s.dash = m.value("dash_m", s.dash);
    s.gap = m.value("gap_m", s.gap);
    s.endTrim = m.value("end_trim_m", s.endTrim);
    s.minMarkedWidth = m.value("min_width_m", s.minMarkedWidth);
    if (m.contains("color_linear")) {
        const auto& c = m["color_linear"];
        s.lineColor = {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()};
    }
    const json byHighway = m.value("by_highway", json::object());  // (named: items() refers to it)
    for (auto& [hw, kinds] : byHighway.items())
        for (auto& k : kinds) s.markings[hw].insert(k.get<std::string>());
    return s;
}

int pickSurface(const RoadStyle& s, const std::string& highway, const std::string& surface) {
    for (auto& r : s.rules) {
        if (!r.surface.empty() && !r.surface.count(surface)) continue;
        if (!r.highway.empty() && !(r.highway.count("*") || r.highway.count(highway))) continue;
        return r.use;
    }
    return 0;
}

// Draw order: higher ranks are lifted a little more, so they win where roads overlap.
int rankOf(const std::string& hw) {
    static const std::map<std::string, int> r = {
        {"track", 0},       {"service", 1},     {"pedestrian", 2}, {"living_street", 2}, {"residential", 2},
        {"unclassified", 2}, {"tertiary", 3},   {"tertiary_link", 3}, {"secondary", 4},   {"secondary_link", 4},
        {"primary", 5},     {"primary_link", 5}, {"trunk", 6},     {"trunk_link", 6},    {"motorway", 7},
        {"motorway_link", 7}};
    auto it = r.find(hw);
    return it == r.end() ? 1 : it->second;
}

// Paint on a curated street: along it from s0 to s1, `off` metres to the left of its middle.
struct Mark {
    std::string kind, turns;
    double s0 = 0, s1 = 0, off = 0, width = 0.1, dash = 0, gap = 0;
};

struct Road {
    std::string osmId, highway, name, surfaceTag, oneway;
    std::string id;                 // curated streets: the id in roads.xml
    std::vector<Mark> marks;        // curated streets
    std::vector<Line> area;         // curated: a junction (one polygon, exterior first) instead of a street
    double lift = 0;                // of a junction on a bridge: above the ground at `middle`
    Pt middle{};
    bool curated = false, island = false, median = false, paintOnly = false;  // paintOnly: a line painted across a junction
    double width = 4, lanes = NAN, layer = 0;
    bool bridge = false;
    Line line;
    int surface = 0, rank = 0;
    bool edges = false, centre = false;
    structures::Span span;          // bridges: the way it is a piece of
    std::vector<double> crossings;  // zebra crossings: distance along the way
    double length = 0;              // curated: of the whole street
    tunnels::Profile profile;       // curated: a tunnel or its ramp
    tunnels::Field heights;         // curated: a junction of those
};

// --- sidewalks ----------------------------------------------------------------------------------------------------
// Where a street gets a sidewalk: buildings (point in footprint) and the corridors of the other drivable roads
// (junctions: no sidewalk across a side street), both in 20 m grids.
class SidewalkEnv {
public:
    static constexpr double kCell = 20.0;

    void addBuilding(std::vector<Line> rings) {
        const uint32_t id = uint32_t(bld_.size());
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (auto& p : rings.front()) {
            x0 = std::min(x0, p[0]); y0 = std::min(y0, p[1]);
            x1 = std::max(x1, p[0]); y1 = std::max(y1, p[1]);
        }
        bld_.push_back(std::move(rings));
        forCells(x0, y0, x1, y1, [&](uint64_t k) { bgrid_[k].push_back(id); });
    }
    void addRoad(const Line& l, double half, int road) {
        for (size_t i = 0; i + 1 < l.size(); ++i) {
            const uint32_t id = uint32_t(segs_.size());
            segs_.push_back({l[i], l[i + 1], half, road});
            const double m = half + 1;
            forCells(std::min(l[i][0], l[i + 1][0]) - m, std::min(l[i][1], l[i + 1][1]) - m,
                     std::max(l[i][0], l[i + 1][0]) + m, std::max(l[i][1], l[i + 1][1]) + m,
                     [&](uint64_t k) { rgrid_[k].push_back(id); });
        }
    }
    bool inBuilding(const Pt& p) const {
        auto it = bgrid_.find(key(cell(p[0]), cell(p[1])));
        if (it == bgrid_.end()) return false;
        for (uint32_t id : it->second) {
            bool in = false;
            for (auto& r : bld_[id])
                for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                    if ((r[i][1] > p[1]) != (r[j][1] > p[1]) &&
                        p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                        in = !in;
            if (in) return true;
        }
        return false;
    }
    // Inside the surface (plus margin) of a drivable road other than `self`.
    bool inOtherRoad(const Pt& p, int self, double margin) const {
        if (areas_.covers(p)) return true;
        auto it = rgrid_.find(key(cell(p[0]), cell(p[1])));
        if (it == rgrid_.end()) return false;
        for (uint32_t id : it->second) {
            const Seg& s = segs_[id];
            if (s.road == self) continue;
            const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1], l2 = dx * dx + dy * dy;
            const double t = l2 > 0 ? std::clamp(((p[0] - s.a[0]) * dx + (p[1] - s.a[1]) * dy) / l2, 0.0, 1.0) : 0.0;
            if (std::hypot(p[0] - s.a[0] - t * dx, p[1] - s.a[1] - t * dy) < s.half + margin) return true;
        }
        return false;
    }
    void addArea(const std::vector<Line>& rings) { areas_.add(rings); }  // a junction
    size_t buildings() const { return bld_.size(); }

private:
    LandmarkFootprints areas_;
    struct Seg {
        Pt a, b;
        double half;
        int road;
    };
    std::vector<std::vector<Line>> bld_;
    std::vector<Seg> segs_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> bgrid_, rgrid_;
    static int64_t cell(double v) { return int64_t(std::floor(v / kCell)); }
    static uint64_t key(int64_t x, int64_t y) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(y); }
    template <class F> static void forCells(double x0, double y0, double x1, double y1, F f) {
        for (int64_t x = cell(x0); x <= cell(x1); ++x)
            for (int64_t y = cell(y0); y <= cell(y1); ++y) f(key(x, y));
    }
};

// Streets that get sidewalks, and the roads whose surface a sidewalk must not cross.
bool sidewalkStreet(const std::string& hw) {
    static const std::set<std::string> s = {"residential", "living_street", "unclassified", "tertiary", "tertiary_link",
                                            "secondary", "secondary_link", "primary", "primary_link"};
    return s.count(hw) > 0;
}
bool drivable(const std::string& hw) {
    static const std::set<std::string> no = {"footway", "path", "cycleway", "steps", "bridleway", "corridor", "track",
                                             "sidewalk", "crossing", "platform"};
    return !no.count(hw);
}

struct SidewalkParams {
    const SidewalkEnv* env = nullptr;
    double width = 2.0, kerb = 0.15, reach = 12.0;
    int surface = 0, kerbSurface = 0;
};

// --- mesh -------------------------------------------------------------------------------------------------------
enum Mat : int { MatMarking = -1 };  // surfaces use their index; markings -1; bridge sides use the concrete surface

struct Vtx {
    double lon, lat, h;
    Vec3 n;      // unit normal, ECEF
    float u, v;  // metres
    int road;
};
struct Tri {
    uint32_t a, b, c;
    int mat;
};

struct Mesh {
    std::vector<Vtx> v;
    std::vector<Tri> t;
};

// A cross-section of a road.
struct Station {
    Pt c, t, n;            // centre, unit tangent, unit left normal
    double miter = 1;      // offsets across the road are scaled by this at bends
    double s = 0;          // distance along the way
    std::vector<double> h; // surface height at each column (ellipsoidal)
};

class RoadMesher {
public:
    RoadMesher(Projector& proj, DemCache& dem, const RoadStyle& style, Mesh& mesh, double step, double offset,
               double rankOffset, double lineLift)
        : proj_(proj), dem_(dem), st_(style), m_(mesh), step_(step), offset_(offset), rankOffset_(rankOffset),
          lineLift_(lineLift) {}

    // Returns false if the way has no DEM under it.
    bool add(const Road& r, int roadIdx) {
        road_ = roadIdx;
        if (!r.area.empty()) return area(r);
        half_ = r.width / 2;
        cols_ = r.width > 8 ? std::vector<double>{-1, -0.5, 0, 0.5, 1} : std::vector<double>{-1, 0, 1};
        lift_ = r.curated ? curatedLift(r) : offset_ + rankOffset_ * r.rank;
        if (!stations(r)) return false;
        if (sts_.size() < 2) return false;
        const int mat = r.surface;
        if (r.paintOnly) {
            paint(r);
            return true;
        }
        if (r.highway == "track" && mat == st_.dirt && !r.bridge && r.width >= kTrackMin) track();
        else ribbon(0, sts_.back().s, -1, 1, mat, 0.0, true);
        if (!r.curated) {
            cap(sts_.front(), -1, mat);
            cap(sts_.back(), 1, mat);
        }
        if (r.bridge && st_.concrete >= 0) bridgeSides(st_.concrete);
        if (sw_.env && !r.bridge && r.profile.empty() && sidewalkStreet(r.highway)) {
            const std::string& sn = st_.surfaces[r.surface].name;
            if (sn == "asphalt" || sn == "concrete" || sn == "setts")
                for (int side : {1, -1}) sidewalkMetres_ += sidewalk(side);
        }
        if (r.curated) {
            paint(r);
            return true;
        }
        // painted lines, on paved surfaces only
        const std::string& sname = st_.surfaces[mat].name;
        if ((sname == "asphalt" || sname == "concrete") && r.width >= st_.minMarkedWidth) {
            const double L = sts_.back().s, trim = std::min(st_.endTrim, L / 4);
            const double w = st_.lineWidth / half_;  // in column units
            if (r.edges) {
                const double e = 1 - st_.edgeInset / half_;
                ribbon(trim, L - trim, -e - w / 2, -e + w / 2, MatMarking, lineLift_, false);
                ribbon(trim, L - trim, e - w / 2, e + w / 2, MatMarking, lineLift_, false);
            }
            if (r.centre && !(r.oneway == "yes" || r.oneway == "1")) {
                for (double s0 = trim; s0 + st_.dash <= L - trim; s0 += st_.dash + st_.gap)
                    ribbon(s0, s0 + st_.dash, -w / 2, w / 2, MatMarking, lineLift_, false);
            }
        }
        // zebra crossings: 0.5 m bars along the road, 0.5 m apart, 4 m long (OSM highway=crossing with markings)
        if (sname == "asphalt" || sname == "concrete" || sname == "setts")
            for (double sc : r.crossings) {
                const double s0 = std::max(0.0, sc - 2.0), s1 = std::min(sts_.back().s, sc + 2.0);
                const double bar = 0.5 / half_, edge = 0.3 / half_;
                for (double c = -1 + edge; c + bar <= 1 - edge + 1e-9; c += 2 * bar)
                    ribbon(s0, s1, c, c + bar, MatMarking, lineLift_ * 1.5, false);
            }
        return true;
    }

    // The parts of a junction inside these are left out (streets are cut before).
    void setLeftOut(const LandmarkFootprints* f) { leftOut_ = f; }
    void setSidewalks(const SidewalkParams& p) { sw_ = p; }
    void setDams(const std::vector<waterworks::Dam>* dams) { dams_ = dams; }  // a road on a dam lies on its crest
    double sidewalkMetres() const { return sidewalkMetres_; }

private:
    const LandmarkFootprints* leftOut_ = nullptr;
    SidewalkParams sw_;
    const std::vector<waterworks::Dam>* dams_ = nullptr;
    double sidewalkMetres_ = 0;
    Projector& proj_;
    DemCache& dem_;
    const RoadStyle& st_;
    Mesh& m_;
    double step_, offset_, rankOffset_, lineLift_;
    int road_ = 0;
    double half_ = 2, lift_ = 0;
    std::vector<double> cols_;
    std::vector<Station> sts_;
    bool bridge_ = false;
    double h0_ = 0, h1_ = 0;  // bridge deck heights at the ends

    double dem(const Pt& p) { return dem_.ell(p[0], p[1]); }

    bool stations(const Road& r) {
        sts_.clear();
        // densify
        Line pts;
        for (size_t i = 0; i < r.line.size(); ++i) {
            const Pt& p = r.line[i];
            if (!pts.empty()) {
                const Pt q = pts.back();  // (a copy: push_back moves the points)
                const double d = std::hypot(p[0] - q[0], p[1] - q[1]);
                if (d < 0.05) continue;
                const int k = int(std::ceil(d / step_));
                for (int j = 1; j < k; ++j) pts.push_back({q[0] + (p[0] - q[0]) * j / k, q[1] + (p[1] - q[1]) * j / k});
            }
            pts.push_back(p);
        }
        if (pts.size() < 2) return false;
        bridge_ = r.bridge;
        if (bridge_) {
            const auto h = r.span.heights(dem(r.span.first), dem(r.span.last));
            h0_ = h[0];
            h1_ = h[1];
            if (!std::isfinite(h0_) || !std::isfinite(h1_)) return false;
        }
        double s = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            Station st;
            st.c = pts[i];
            if (i > 0) s += std::hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]);
            st.s = s;
            auto dir = [&](size_t a, size_t b) {
                const double dx = pts[b][0] - pts[a][0], dy = pts[b][1] - pts[a][1], l = std::hypot(dx, dy);
                return Pt{dx / l, dy / l};
            };
            const Pt tin = i > 0 ? dir(i - 1, i) : dir(i, i + 1);
            const Pt tout = i + 1 < pts.size() ? dir(i, i + 1) : tin;
            Pt t{tin[0] + tout[0], tin[1] + tout[1]};
            const double tl = std::hypot(t[0], t[1]);
            t = tl > 1e-9 ? Pt{t[0] / tl, t[1] / tl} : tout;
            st.t = t;
            st.n = {-t[1], t[0]};
            const double c = st.n[0] * -tout[1] + st.n[1] * tout[0];  // cos of the half turn angle
            st.miter = 1.0 / std::max(c, 0.5);
            sts_.push_back(st);
        }
        const double L = sts_.back().s;
        if (!r.profile.empty()) {
            for (auto& st : sts_) {
                const double middle = dem(st.c), up = dem_.undulation(st.c[0], st.c[1]);
                if (!std::isfinite(middle) || !std::isfinite(up)) return false;
                const double deck = r.profile.at(r.span.from + (r.span.to - r.span.from) * (L > 0 ? st.s / L : 0)) + up;
                for (double c : cols_) {
                    const double h = dem(across(st, c));
                    st.h.push_back(tunnels::sunkHeight(std::isfinite(h) ? h : middle, middle, deck) + lift_);
                }
            }
            return true;
        }
        for (auto& st : sts_) {
            // Bridge deck: straight between the end heights, but never below the ground across it (embankments and
            // approach ramps rise above that line near the abutments, and the terrain would cover the deck there).
            double deck = NAN;
            if (bridge_) {
                deck = h0_ + (h1_ - h0_) * (L > 0 ? st.s / L : 0);
                for (double c : cols_)
                    if (const double g = dem(across(st, c)); std::isfinite(g)) deck = std::max(deck, g);
            }
            double crest = NAN;
            if (dams_)
                for (auto& d : *dams_)
                    if (const double z = d.crestAt(st.c); std::isfinite(z)) crest = z + 0.3;  // (the slab, waterworks.cpp)
            for (double c : cols_) {
                double h;
                if (std::isfinite(crest)) h = std::max(crest, std::min(dem(st.c), crest + 1.5)) - offset_ + 0.05;
                else if (bridge_) h = deck;
                else h = dem(across(st, c));
                if (!std::isfinite(h)) {
                    h = dem(st.c);  // edge off the DEM: use the centre
                    if (!std::isfinite(h)) return false;
                }
                st.h.push_back(h + lift_);
            }
        }
        return true;
    }

    Pt across(const Station& st, double c) const {
        const double d = c * half_ * st.miter;
        return {st.c[0] + st.n[0] * d, st.c[1] + st.n[1] * d};
    }
    double heightAt(const Station& st, double c) const {
        if (c <= cols_.front()) return st.h.front();
        for (size_t k = 0; k + 1 < cols_.size(); ++k)
            if (c <= cols_[k + 1]) {
                const double f = (c - cols_[k]) / (cols_[k + 1] - cols_[k]);
                return st.h[k] + f * (st.h[k + 1] - st.h[k]);
            }
        return st.h.back();
    }
    Station at(double s) const {  // station interpolated at distance s
        if (s <= sts_.front().s) return sts_.front();
        for (size_t i = 0; i + 1 < sts_.size(); ++i)
            if (s <= sts_[i + 1].s) {
                const Station& a = sts_[i];
                const Station& b = sts_[i + 1];
                const double f = (s - a.s) / std::max(b.s - a.s, 1e-9);
                Station r = a;
                r.c = {a.c[0] + f * (b.c[0] - a.c[0]), a.c[1] + f * (b.c[1] - a.c[1])};
                r.s = s;
                r.miter = a.miter + f * (b.miter - a.miter);
                for (size_t k = 0; k < r.h.size(); ++k) r.h[k] = a.h[k] + f * (b.h[k] - a.h[k]);
                return r;
            }
        return sts_.back();
    }

    uint32_t vertex(const Pt& p, double h, const Vec3& n, double u, double v) {
        double lon = p[0], lat = p[1];
        proj_.toGeo(lon, lat);
        m_.v.push_back({lon, lat, h, n, float(u), float(v), road_});
        return uint32_t(m_.v.size() - 1);
    }
    // Normal from the surface slope: d = (along, across) gradients in the station frame.
    Vec3 slopeNormal(const Pt& p, const Station& st, double dhds, double dhdt) {
        double lon = p[0], lat = p[1];
        proj_.toGeo(lon, lat);
        const Enu f = enuFrame(lon, lat, 0);
        const double gx = st.t[0] * dhds + st.n[0] * dhdt, gy = st.t[1] * dhds + st.n[1] * dhdt;
        return normalize(f.east * -gx + f.north * -gy + f.up);
    }

    // Curated streets and junctions do not overlap, so they need no ranks to draw in the right order: a few millimetres are
    // for the odd place where two streets run too close.
    // streets and junctions meet edge to edge: a few millimetres decide where they overlap, more would be a step across the street
    double curatedLift(const Road& r) const { return offset_ + 0.11 + 0.0005 * r.rank + (r.area.empty() ? 0 : 0.005); }

    // --- curated streets: paint -----------------------------------------------------------------------------------------
    void paint(const Road& r) {
        const double base = r.span.from * r.length, L = sts_.back().s;
        for (const Mark& m : r.marks) {
            const double s0 = std::max(m.s0 - base, 0.0), s1 = std::min(m.s1 - base, L);
            if (m.kind == "arrow") {
                if (m.s0 - base >= 0 && m.s1 - base <= L) arrow(m, s0, s1);
                continue;
            }
            const double c0 = (m.off - m.width / 2) / half_, c1 = (m.off + m.width / 2) / half_;
            if (m.kind == "zebra" || m.kind == "yield") {  // bars: 0.5 m wide and apart; give way: 0.8 m long, 0.4 m apart
                const double bar = (m.kind == "zebra" ? 0.5 : 0.8) / half_, gap = (m.kind == "zebra" ? 0.5 : 0.4) / half_;
                const int n = std::max(1, int((c1 - c0 + gap) / (bar + gap) + 1e-6));
                double c = c0 + (c1 - c0 - n * bar - (n - 1) * gap) / 2;
                for (int i = 0; i < n; ++i, c += bar + gap)
                    ribbon(s0, s1, std::max(c, -1.0), std::min(c + bar, 1.0), MatMarking, lineLift_, false);
            } else if (m.dash > 0) {
                const int n = std::max(1, int((s1 - s0 + m.gap) / (m.dash + m.gap)));
                double s = s0 + (s1 - s0 - n * m.dash - (n - 1) * m.gap) / 2;
                for (int i = 0; i < n; ++i, s += m.dash + m.gap) ribbon(std::max(s, s0), std::min(s + m.dash, s1), c0, c1, MatMarking, lineLift_, false);
            } else {
                ribbon(s0, s1, c0, c1, MatMarking, lineLift_, false);
            }
        }
    }

    // An arrow on a lane: a shaft with a head for every turn that the lane allows. Drawn in (along, to the left), 5 m long.
    void arrow(const Mark& m, double s0, double s1) {
        const bool back = m.turns.ends_with("|back");
        const double k = (s1 - s0) / 5;
        auto decal = [&](std::vector<std::array<double, 2>> p) {
            double area2 = 0;
            for (size_t i = 0; i < p.size(); ++i) {
                const auto &a = p[i], &b = p[(i + 1) % p.size()];
                area2 += a[0] * b[1] - a[1] * b[0];
            }
            if (area2 < 0) std::reverse(p.begin(), p.end());
            std::vector<uint32_t> ids;
            for (const auto& [a, l] : p) {
                const Station st = at(back ? s1 - a * k : s0 + a * k);
                const double c = (m.off + (back ? -l : l)) / half_;
                ids.push_back(vertex(across(st, c), heightAt(st, c) + lineLift_, slopeNormal(st.c, st, 0, 0), c * half_, st.s));
            }
            for (size_t i = 1; i + 1 < ids.size(); ++i) m_.t.push_back({ids[0], ids[i], ids[i + 1], MatMarking});
        };
        const bool through = m.turns.find("through") != std::string::npos;
        decal({{0, -0.08}, {through ? 3.2 : 2.9, -0.08}, {through ? 3.2 : 2.9, 0.08}, {0, 0.08}});
        if (through) decal({{3.2, -0.38}, {5, 0}, {3.2, 0.38}});
        for (const double side : {1.0, -1.0}) {
            if (m.turns.find(side > 0 ? "left" : "right") == std::string::npos) continue;
            const double b = through ? 1.3 : 2.6;  // where it leaves the shaft
            decal({{b, 0}, {b + 0.3, 0}, {b + 0.95, side * 0.42}, {b + 0.65, side * 0.42}});
            decal({{b + 0.25, side * 0.42}, {b + 1.35, side * 0.42}, {b + 1.15, side * 0.95}});
        }
    }

    // --- curated junctions ----------------------------------------------------------------------------------------------
    // The paved area: triangles of at most 3 m draped on the ground, or flat where it is part of a bridge. An island of a
    // roundabout: a kerb around it.
    bool area(const Road& r) {
        const Pt o{std::floor(r.area[0][0][0] / 64) * 64, std::floor(r.area[0][0][1] / 64) * 64};
        lift_ = curatedLift(r);
        double flat = NAN;
        if (r.bridge) {
            flat = dem(r.middle) + r.lift + lift_;
            if (!std::isfinite(flat)) return false;
        }
        std::vector<Line> local;
        std::vector<Pt> pts;
        for (const Line& ring : r.area) {
            auto& l = local.emplace_back();
            for (const Pt& p : ring) {
                l.push_back({p[0] - o[0], p[1] - o[1]});
                pts.push_back(p);
            }
        }
        const Enu f = [&] {
            double lon = pts[0][0], lat = pts[0][1];
            proj_.toGeo(lon, lat);
            return enuFrame(lon, lat, 0);
        }();
        double last = NAN;  // beyond the elevation model: the height next to it
        auto height = [&](const Pt& p) {
            if (r.bridge) {
                const double g = dem(p);  // (never below the ground, as the decks)
                return std::isfinite(g) ? std::max(flat, g + lift_) : flat;
            }
            const double h = dem(p);
            if (std::isfinite(h)) last = h;
            if (!r.heights.empty())
                if (const double up = dem_.undulation(p[0], p[1]); std::isfinite(up)) return r.heights.at(p) + up + lift_;
            return (std::isfinite(h) ? h : last) + lift_;
        };
        if (!std::isfinite(dem(pts[0])) && !std::isfinite(dem(r.middle))) return false;
        last = std::isfinite(dem(r.middle)) ? dem(r.middle) : dem(pts[0]);
        if (r.island) {
            for (const Line& ring : r.area) kerbRing(ring, f, height);
            return true;
        }
        if (r.median) lift_ += 0.12;  // raised ground between two carriageways: a paved top with the kerb as its side
        auto add = [&](const Pt& p) {
            Vec3 n = f.up;
            if (!r.bridge) {
                const double gx = (height({p[0] + 1, p[1]}) - height({p[0] - 1, p[1]})) / 2, gy = (height({p[0], p[1] + 1}) - height({p[0], p[1] - 1})) / 2;
                n = normalize(f.east * -gx + f.north * -gy + f.up);
            }
            return vertex(p, height(p), n, p[0] - o[0], p[1] - o[1]);
        };
        std::vector<uint32_t> ids;
        for (const Pt& p : pts) ids.push_back(add(p));
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> mids;
        std::map<uint32_t, Pt> at;
        for (size_t i = 0; i < pts.size(); ++i) at[ids[i]] = pts[i];
        // across the edge of a detailed district in small pieces: whole triangles are left out, large ones would leave teeth
        const auto gone = [&](const Pt& p) { return leftOut_ && leftOut_->covers(p); };
        const auto inside = std::count_if(pts.begin(), pts.end(), gone);
        const double longest = inside > 0 && inside < std::ptrdiff_t(pts.size()) ? 0.4 : 3.0;
        std::function<void(uint32_t, uint32_t, uint32_t)> halve;
        const std::function<void(uint32_t, uint32_t, uint32_t)> split = [&](uint32_t a, uint32_t b, uint32_t c) {
            const auto len = [&](uint32_t i, uint32_t j) { return std::hypot(at[i][0] - at[j][0], at[i][1] - at[j][1]); };
            const double ab = len(a, b), bc = len(b, c), ca = len(c, a);
            if (std::max({ab, bc, ca}) <= longest) tri(a, b, c, r);
            else if (ab >= bc && ab >= ca) halve(a, b, c);
            else if (bc >= ca) halve(b, c, a);
            else halve(c, a, b);
        };
        halve = [&](uint32_t a, uint32_t b, uint32_t c) {  // the edge a-b
            auto [it, fresh] = mids.try_emplace(std::minmax(a, b), 0);
            if (fresh) {
                const Pt m{(at[a][0] + at[b][0]) / 2, (at[a][1] + at[b][1]) / 2};
                it->second = add(m);
                at[it->second] = m;
            }
            const uint32_t m = it->second;
            split(a, m, c);
            split(m, b, c);
        };
        const std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(local);
        where_ = &at;
        for (size_t i = 0; i + 2 < idx.size(); i += 3) {
            uint32_t a = ids[idx[i]], b = ids[idx[i + 1]], c = ids[idx[i + 2]];
            const Pt &p = at[a], &q = at[b], &s = at[c];
            if ((q[0] - p[0]) * (s[1] - p[1]) - (q[1] - p[1]) * (s[0] - p[0]) < 0) std::swap(b, c);
            split(a, b, c);
        }
        // An edge down into the ground hides the hair between a junction and its streets; on a bridge it is the side of the deck.
        const double deep = r.bridge ? 1.2 : 0.35;
        const int mat = (r.bridge && st_.concrete >= 0) ? st_.concrete : r.median && st_.kerb >= 0 ? st_.kerb : r.surface;
        for (const Line& ring : r.area) {
            const bool ccw = ringArea(ring) > 0, outer = &ring == &r.area[0];
            double s = 0;
            for (size_t i = 0; i < ring.size(); ++i) {
                Pt a = ring[i], b = ring[(i + 1) % ring.size()];
                const double l = std::hypot(b[0] - a[0], b[1] - a[1]);
                if (l < 0.01) continue;
                const double sign = ccw == outer ? 1 : -1;  // the outside is on the right of a ring that runs against the clock
                const Vec3 out = normalize(f.east * (sign * (b[1] - a[1])) + f.north * (-sign * (b[0] - a[0])));
                const int n = std::max(1, int(std::ceil(l / 3.0)));
                for (int k = 0; k < n; ++k) {
                    const Pt p{a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n}, q{a[0] + (b[0] - a[0]) * (k + 1) / n, a[1] + (b[1] - a[1]) * (k + 1) / n};
                    if (leftOut_ && leftOut_->covers(p)) continue;
                    const double hp = height(p) - 0.002, hq = height(q) - 0.002, sp = s + l * k / n, sq = s + l * (k + 1) / n;
                    const uint32_t v0 = vertex(p, hp, out, sp, 0), v1 = vertex(q, hq, out, sq, 0), v2 = vertex(q, hq - deep, out, sq, deep), v3 = vertex(p, hp - deep, out, sp, deep);
                    if (sign > 0) { m_.t.push_back({v0, v3, v2, mat}); m_.t.push_back({v0, v2, v1, mat}); }
                    else { m_.t.push_back({v0, v2, v3, mat}); m_.t.push_back({v0, v1, v2, mat}); }
                }
                s += l;
            }
        }
        return true;
    }
    const std::map<uint32_t, Pt>* where_ = nullptr;
    void tri(uint32_t a, uint32_t b, uint32_t c, const Road& r) {
        if (leftOut_ && !leftOut_->empty()) {
            const Pt &p = where_->at(a), &q = where_->at(b), &s = where_->at(c);
            if (leftOut_->covers({(p[0] + q[0] + s[0]) / 3, (p[1] + q[1] + s[1]) / 3})) return;
        }
        m_.t.push_back({a, b, c, r.surface});
    }
    // The kerb around the island of a roundabout: a face to the carriageway, 25 cm of stone, a face to the inside.
    template <class H> void kerbRing(Line ring, const Enu& f, const H& height) {
        if (ringArea(ring) < 0) std::reverse(ring.begin(), ring.end());
        Line pts;
        for (size_t i = 0; i < ring.size(); ++i) {
            const Pt a = ring[i], b = ring[(i + 1) % ring.size()];
            const double l = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (l < 0.02) continue;
            const int n = std::max(1, int(std::ceil(l / 2.0)));
            for (int k = 0; k < n; ++k) pts.push_back({a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n});
        }
        const int mat = st_.kerb >= 0 ? st_.kerb : std::max(st_.concrete, 0);
        const size_t n = pts.size();
        std::vector<std::array<uint32_t, 6>> ids;
        double s = 0;
        for (size_t i = 0; i <= n; ++i) {
            const Pt &p = pts[i % n], &a = pts[(i + n - 1) % n], &b = pts[(i + 1) % n];
            const double l = std::hypot(b[0] - a[0], b[1] - a[1]);
            const Pt in{-(b[1] - a[1]) / l, (b[0] - a[0]) / l};  // to the left: into the island
            const Vec3 inward = normalize(f.east * in[0] + f.north * in[1]);
            const Pt q{p[0] + in[0] * 0.25, p[1] + in[1] * 0.25};
            const double h = height(p), top = h + 0.14;
            if (i) s += std::hypot(p[0] - pts[i - 1][0], p[1] - pts[i - 1][1]);
            ids.push_back({vertex(p, h - 0.3, inward * -1.0, s, 0), vertex(p, top, inward * -1.0, s, 0.2), vertex(p, top, f.up, s, 0.2), vertex(q, top, f.up, s, 0.45),
                           vertex(q, top, inward, s, 0.45), vertex(q, h - 0.8, inward, s, 1.4)});
        }
        for (size_t i = 0; i < n; ++i) {
            if (leftOut_ && leftOut_->covers(pts[i])) continue;
            for (int k : {0, 2, 4}) {
                const uint32_t a = ids[i][k], b = ids[i + 1][k], c = ids[i + 1][k + 1], d = ids[i][k + 1];
                m_.t.push_back({a, b, c, mat});
                m_.t.push_back({a, c, d, mat});
            }
        }
    }

    // Strip between columns c0..c1 (column units, -1..1) over [s0, s1]. full: use the station columns in between.
    void ribbon(double s0, double s1, double c0, double c1, int mat, double lift, bool full) {
        if (s1 - s0 < 0.05) return;
        std::vector<Station> seq;
        seq.push_back(at(s0));
        for (auto& st : sts_)
            if (st.s > s0 + 1e-6 && st.s < s1 - 1e-6) seq.push_back(st);
        seq.push_back(at(s1));
        std::vector<double> cs;
        if (full) {
            cs = cols_;
        } else {
            cs = {c0, c1};
        }
        std::vector<std::vector<uint32_t>> ids(seq.size());
        for (size_t i = 0; i < seq.size(); ++i) {
            const Station& st = seq[i];
            const Station& sa = seq[i > 0 ? i - 1 : i];
            const Station& sb = seq[i + 1 < seq.size() ? i + 1 : i];
            for (double c : cs) {
                const Pt p = across(st, c);
                const double h = heightAt(st, c) + lift;
                const double ds = sb.s - sa.s;
                const double dhds = ds > 1e-6 ? (heightAt(sb, c) - heightAt(sa, c)) / ds : 0;
                const double dc = 0.25;
                const double dhdt = (heightAt(st, std::min(c + dc, 1.0)) - heightAt(st, std::max(c - dc, -1.0))) /
                                    ((std::min(c + dc, 1.0) - std::max(c - dc, -1.0)) * half_ * st.miter);
                const Vec3 n = slopeNormal(p, st, dhds, dhdt);
                ids[i].push_back(vertex(p, h, n, c * half_, st.s));
            }
        }
        for (size_t i = 0; i + 1 < seq.size(); ++i)
            for (size_t k = 0; k + 1 < cs.size(); ++k) {
                // columns grow to the left of the direction of travel: (i,k) (i+1,k) (i+1,k+1) is CCW from above
                const uint32_t a = ids[i][k], b = ids[i + 1][k], c = ids[i + 1][k + 1], d = ids[i][k + 1];
                m_.t.push_back({a, b, c, mat});
                m_.t.push_back({a, c, d, mat});
            }
    }

    // A farm track: the wheels have worn two ruts, grass stands between them, and the edges run out into the field. The section goes over
    // into a flat one towards both ends, where it meets other roads.
    void track() {
        struct Col { double x, h; };  // metres from the middle (of a track 3.9 m wide or less), height over the plain surface
        static constexpr Col section[] = {{-1.95, -0.05}, {-1.30, 0.02}, {-1.02, -0.02}, {-0.88, -0.10}, {-0.62, -0.10}, {-0.48, -0.02}, {0, 0.035},
                                          {0.48, -0.02}, {0.62, -0.10}, {0.88, -0.10}, {1.02, -0.02}, {1.30, 0.02}, {1.95, -0.05}};
        const double L = sts_.back().s, wide = std::max(1.0, half_ / 1.95), out = 0.45;
        struct Row { Station st; std::vector<double> x, h; };
        std::vector<Row> rows;
        for (const Station& st : sts_) {
            Row row{st, {}, {}};
            const double worn = std::clamp(std::min(st.s, L - st.s) / 4.0, 0.0, 1.0) * (0.8 + 0.2 * std::sin(st.s * 0.37 + road_));
            auto col = [&](double x, double h) { row.x.push_back(x); row.h.push_back(heightAt(st, std::clamp(x / half_, -1.0, 1.0)) + h); };
            col(-half_ - out, -lift_ - 0.06);
            col(-half_, -0.05 * worn);
            for (const Col& c : section)
                if (std::abs(c.x) * wide < half_ - 0.08) col(c.x * wide, c.h * worn);
            col(half_, -0.05 * worn);
            col(half_ + out, -lift_ - 0.06);
            rows.push_back(std::move(row));
        }
        std::vector<uint32_t> before;
        for (size_t i = 0; i < rows.size(); ++i) {
            const Row &r = rows[i], &a = rows[i > 0 ? i - 1 : i], &b = rows[i + 1 < rows.size() ? i + 1 : i];
            const double ds = b.st.s - a.st.s;
            std::vector<uint32_t> ids;
            for (size_t k = 0; k < r.x.size(); ++k) {
                const size_t k0 = k > 0 ? k - 1 : k, k1 = k + 1 < r.x.size() ? k + 1 : k;
                const Pt p{r.st.c[0] + r.st.n[0] * r.x[k] * r.st.miter, r.st.c[1] + r.st.n[1] * r.x[k] * r.st.miter};
                const Vec3 n = slopeNormal(p, r.st, ds > 1e-6 ? (b.h[k] - a.h[k]) / ds : 0, (r.h[k1] - r.h[k0]) / std::max((r.x[k1] - r.x[k0]) * r.st.miter, 1e-6));
                ids.push_back(vertex(p, r.h[k], n, r.x[k] / wide, r.st.s / 2));  // (the picture is twice as long as wide)
            }
            for (size_t k = 0; i > 0 && k + 1 < ids.size(); ++k) {
                m_.t.push_back({before[k], ids[k], ids[k + 1], st_.track});
                m_.t.push_back({before[k], ids[k + 1], before[k + 1], st_.track});
            }
            before = std::move(ids);
        }
    }
    static constexpr double kTrackMin = 2.2;  // m; narrower ones are paths

    // Half disc closing an end (dir -1: start, +1: end).
    void cap(const Station& st, int dir, int mat) {
        const int seg = 8;
        const double hc = heightAt(st, 0);
        double lon = st.c[0], lat = st.c[1];
        proj_.toGeo(lon, lat);
        const Vec3 up = ellipsoidNormal(lon, lat);
        const uint32_t centre = vertex(st.c, hc, up, 0, st.s);
        std::vector<uint32_t> rim;
        for (int i = 0; i <= seg; ++i) {
            // from the left edge (+n) around the end to the right edge (-n)
            const double a = std::numbers::pi * i / seg;
            const double cx = std::cos(a), sx = std::sin(a);  // cx: across (+1 left), sx: along the end direction
            const Pt p{st.c[0] + (st.n[0] * cx + st.t[0] * dir * sx) * half_, st.c[1] + (st.n[1] * cx + st.t[1] * dir * sx) * half_};
            double h = bridge_ ? hc : dem(p) + lift_;
            if (!std::isfinite(h)) h = hc;
            if (i == 0) h = heightAt(st, 1);
            if (i == seg) h = heightAt(st, -1);
            rim.push_back(vertex(p, h, up, cx * half_, st.s + dir * sx * half_));
        }
        for (int i = 0; i < seg; ++i) {
            // the end cap at the start runs clockwise seen from above in this order: flip it there
            if (dir > 0) m_.t.push_back({centre, rim[i + 1], rim[i], mat});
            else m_.t.push_back({centre, rim[i], rim[i + 1], mat});
        }
    }

    // Raised sidewalk on one side (+1 left, -1 right): a kerb face up from the road edge, the paved top, an outer face
    // down into the ground, and closed ends. Only where buildings stand within reach of the edge and no other road
    // surface is crossed. Returns the metres of sidewalk made.
    double sidewalk(int side) {
        const SidewalkEnv& env = *sw_.env;
        const size_t n = sts_.size();
        std::vector<double> w(n, 0.0);
        std::vector<char> junction(n, 0);
        for (size_t i = 0; i < n; ++i) {
            const Station& st = sts_[i];
            const Pt dir{st.n[0] * side, st.n[1] * side};
            auto off = [&](double d) {  // d metres beyond the road edge
                const double k = (half_ + d) * st.miter;
                return Pt{st.c[0] + dir[0] * k, st.c[1] + dir[1] * k};
            };
            if (env.inOtherRoad(off(0.0), road_, 0.2)) { junction[i] = 1; continue; }
            double db = -1;
            for (double d = 0.5; d <= sw_.reach + 1e-9; d += 0.5)
                if (env.inBuilding(off(d))) { db = d; break; }
            if (db < 0) continue;
            const double ww = std::min(sw_.width, db - 0.2);
            if (ww < 0.8) continue;
            if (env.inOtherRoad(off(ww), road_, 0.0) || env.inOtherRoad(off(ww / 2), road_, 0.0)) {
                junction[i] = 1;
                continue;
            }
            w[i] = ww;
        }
        // a street keeps its sidewalk past a gap between buildings (up to ~12 m), not across a junction
        for (size_t i = 1; i < n;) {
            if (w[i] > 0 || w[i - 1] <= 0) { ++i; continue; }
            size_t j = i;
            bool cross = false;
            while (j < n && w[j] <= 0) cross |= junction[j++] != 0;
            if (j < n && !cross && sts_[j].s - sts_[i - 1].s <= 16.0)
                for (size_t k = i; k < j; ++k) w[k] = std::min(w[i - 1], w[j]);
            i = j;
        }
        double made = 0;
        for (size_t i0 = 0; i0 < n;) {
            if (w[i0] <= 0) { ++i0; continue; }
            size_t i1 = i0;
            while (i1 + 1 < n && w[i1 + 1] > 0) ++i1;
            if (i1 > i0 && sts_[i1].s - sts_[i0].s >= 8.0) {  // no stubs
                std::vector<double> ws(w.begin() + long(i0), w.begin() + long(i1) + 1);
                for (size_t k = 1; k + 1 < ws.size(); ++k)  // smooth single-station dips and peaks
                    ws[k] = std::clamp(ws[k], std::min(ws[k - 1], ws[k + 1]), std::max(ws[k - 1], ws[k + 1]));
                sidewalkRun(i0, i1, ws, side);
                made += sts_[i1].s - sts_[i0].s;
            }
            i0 = i1 + 1;
        }
        return made;
    }

    void sidewalkRun(size_t i0, size_t i1, const std::vector<double>& ws, int side) {
        struct Sec { uint32_t kb, kt, ti, to, ot, ob; Pt pi, po; double hb, ht, hq, hg; Vec3 out, up; };
        std::vector<Sec> secs;
        for (size_t i = i0; i <= i1; ++i) {
            const Station& st = sts_[i];
            const double w = ws[i - i0];
            const Pt dir{st.n[0] * side, st.n[1] * side};
            const Pt pi{st.c[0] + dir[0] * half_ * st.miter, st.c[1] + dir[1] * half_ * st.miter};
            const Pt po{st.c[0] + dir[0] * (half_ + w) * st.miter, st.c[1] + dir[1] * (half_ + w) * st.miter};
            const double he = heightAt(st, double(side));         // road surface at the edge
            const double ht = he + sw_.kerb;                       // kerb top
            double g = dem(po);
            if (!std::isfinite(g)) g = he - offset_;
            const double hq = std::max(ht, g + offset_ + 0.02);    // outer edge of the top, never under the ground
            double lon = st.c[0], lat = st.c[1];
            proj_.toGeo(lon, lat);
            const Enu f = enuFrame(lon, lat, 0);
            const Vec3 out = normalize(f.east * dir[0] + f.north * dir[1]);
            Sec s{};
            s.pi = pi; s.po = po; s.hb = he - 0.05; s.ht = ht; s.hq = hq; s.hg = std::min(g, he) - 0.3;
            s.out = out; s.up = f.up;
            // kerb face (faces the road), top (up), outer face (faces away)
            s.kb = vertex(pi, s.hb, out * -1.0, st.s, 0);
            s.kt = vertex(pi, ht, out * -1.0, st.s, sw_.kerb + 0.05);
            s.ti = vertex(pi, ht, f.up, 0, st.s);
            s.to = vertex(po, hq, f.up, w, st.s);
            s.ot = vertex(po, hq, out, st.s, 0);
            s.ob = vertex(po, s.hg, out, st.s, hq - s.hg);
            secs.push_back(s);
        }
        // winding: + side runs with the tangent, so its CCW order flips with the side
        auto quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d, int mat) {  // a,b along at one edge; d,c the other
            if (side > 0) { m_.t.push_back({a, b, c, mat}); m_.t.push_back({a, c, d, mat}); }
            else { m_.t.push_back({a, c, b, mat}); m_.t.push_back({a, d, c, mat}); }
        };
        for (size_t k = 0; k + 1 < secs.size(); ++k) {
            const Sec& a = secs[k];
            const Sec& b = secs[k + 1];
            quad(a.kb, b.kb, b.kt, a.kt, sw_.kerbSurface);  // kerb: bottom -> top is towards +out
            quad(a.ti, b.ti, b.to, a.to, sw_.surface);      // top: inner -> outer
            quad(a.ot, b.ot, b.ob, a.ob, sw_.kerbSurface);  // outer face: top -> bottom
        }
        // ends: a plate across the section (inner bottom, inner top, outer top, outer bottom)
        for (int e : {0, 1}) {
            const Sec& s = e == 0 ? secs.front() : secs.back();
            const Station& st = sts_[e == 0 ? i0 : i1];
            double lon = st.c[0], lat = st.c[1];
            proj_.toGeo(lon, lat);
            const Enu f = enuFrame(lon, lat, 0);
            const Vec3 nrm = normalize((f.east * st.t[0] + f.north * st.t[1]) * (e == 0 ? -1.0 : 1.0));
            const uint32_t a = vertex(s.pi, s.hb, nrm, 0, 0), b = vertex(s.pi, s.ht, nrm, 0, s.ht - s.hb);
            const uint32_t c = vertex(s.po, s.hq, nrm, 1, s.hq - s.hb), d = vertex(s.po, s.hg, nrm, 1, 0);
            // seen from outside the end, inner->outer runs to the right on the + side at the far end
            const bool flip = (side > 0) != (e == 1);
            if (flip) { m_.t.push_back({a, b, c, sw_.kerbSurface}); m_.t.push_back({a, c, d, sw_.kerbSurface}); }
            else { m_.t.push_back({a, c, b, sw_.kerbSurface}); m_.t.push_back({a, d, c, sw_.kerbSurface}); }
        }
    }

    // Concrete sides and underside of a bridge deck (1.2 m thick).
    void bridgeSides(int mat) {
        const double depth = 1.2;
        std::vector<std::array<uint32_t, 6>> ids;  // left top/bottom, right top/bottom, under left/right
        for (auto& st : sts_) {
            const Pt l = across(st, 1), r = across(st, -1);
            const double hl = st.h.back(), hr = st.h.front();
            double lon = st.c[0], lat = st.c[1];
            proj_.toGeo(lon, lat);
            const Enu f = enuFrame(lon, lat, 0);
            const Vec3 nl = normalize(f.east * st.n[0] + f.north * st.n[1]), nr = nl * -1.0, down = f.up * -1.0;
            ids.push_back({vertex(l, hl, nl, st.s, 0), vertex(l, hl - depth, nl, st.s, depth),
                           vertex(r, hr, nr, st.s, 0), vertex(r, hr - depth, nr, st.s, depth),
                           vertex(l, hl - depth, down, half_, st.s), vertex(r, hr - depth, down, -half_, st.s)});
        }
        for (size_t i = 0; i + 1 < ids.size(); ++i) {
            const auto& a = ids[i];
            const auto& b = ids[i + 1];
            // left side faces +n, right side faces -n, underside faces down
            m_.t.push_back({a[0], b[0], b[1], mat});
            m_.t.push_back({a[0], b[1], a[1], mat});
            m_.t.push_back({a[2], b[3], b[2], mat});
            m_.t.push_back({a[2], a[3], b[3], mat});
            m_.t.push_back({a[4], b[4], b[5], mat});
            m_.t.push_back({a[4], b[5], a[5], mat});
        }
    }
};

// Marked crossings (osm_street_furniture, kind highway=crossing) go to the highest-ranked way through the node.
bool markedCrossing(const json& t) {
    const std::string m = t.value("crossing:markings", std::string()), c = t.value("crossing", std::string());
    if (m == "no" || c == "unmarked" || c == "no") return false;
    return (!m.empty()) || c == "zebra" || c == "marked" || c == "uncontrolled" || c == "traffic_signals" ||
           t.value("crossing_ref", std::string()) == "zebra";
}
size_t attachCrossings(const Workspace& ws, std::vector<Road>& roads) {
    const VectorFile db(ws.db());
    OGRLayer* furniture = db.table("osm_street_furniture");
    if (!furniture) return 0;
    furniture->SetAttributeFilter("kind = 'highway=crossing'");
    size_t n = 0;
    VectorFile::each(furniture, [&](const OGRFeature* f, const OGRGeometry* geom) {
        if (wkbFlatten(geom->getGeometryType()) != wkbPoint) return;
        const std::string written = text(f, "tags");
        const json tags = json::parse(written.empty() ? "{}" : written, nullptr, false);
        if (tags.is_discarded() || !markedCrossing(tags)) return;
        const Pt p{geom->toPoint()->getX(), geom->toPoint()->getY()};
        Road* best = nullptr;
        double bestAlong = 0;
        for (auto& r : roads) {
            if (best && r.rank <= best->rank) continue;
            double chain = 0;
            for (size_t i = 0; i + 1 < r.line.size(); ++i) {
                const Pt a = r.line[i], b = r.line[i + 1];
                const double dx = b[0] - a[0], dy = b[1] - a[1], len = std::hypot(dx, dy);
                if (len > 1e-6) {
                    const double s = std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (len * len), 0.0, 1.0);
                    if (std::hypot(p[0] - a[0] - s * dx, p[1] - a[1] - s * dy) < 1.0) {
                        best = &r;
                        bestAlong = chain + s * len;
                        break;
                    }
                }
                chain += len;
            }
        }
        if (best) { best->crossings.push_back(bestAlong); ++n; }
    });
    return n;
}

std::vector<uint8_t> buildGlb(const Mesh& mesh, const std::vector<uint32_t>& tris, const std::vector<Road>& roads,
                              const RoadStyle& style, const std::string& assetPrefix) {
    std::map<int, uint32_t> featureOf;
    std::vector<int> features;
    Vec3 center{0, 0, 0};
    size_t nv = 0;
    for (uint32_t ti : tris)
        for (uint32_t vi : {mesh.t[ti].a, mesh.t[ti].b, mesh.t[ti].c}) {
            const Vtx& x = mesh.v[vi];
            if (!featureOf.count(x.road)) {
                featureOf[x.road] = uint32_t(features.size());
                features.push_back(x.road);
            }
            center = center + geodeticToEcef(x.lon, x.lat, x.h);
            ++nv;
        }
    center = center * (1.0 / double(nv));

    // Ribbons draped on the ground cast no visible shadow; a client may skip them in its shadow passes (one draw per
    // cascade). Tiles with a bridge keep their shadows.
    const bool anyBridge = std::any_of(features.begin(), features.end(), [&](int r) { return roads[r].bridge; });

    GltfBuilder g;
    const bool textured = !style.dir.empty();
    const int sampler = textured ? g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497) : -1;
    std::map<int, std::vector<uint32_t>> byMat;
    for (uint32_t ti : tris) byMat[mesh.t[ti].mat].push_back(ti);
    json prims = json::array();
    for (auto& [mat, list] : byMat) {
        std::vector<float> pos, nrm, uv, col, fid;
        std::vector<uint32_t> idx;
        std::map<uint32_t, uint32_t> local;
        const Surface* sf = mat >= 0 ? &style.surfaces[mat] : nullptr;
        const double tex = sf ? sf->size : 1.0;
        for (uint32_t ti : list)
            for (uint32_t vi : {mesh.t[ti].a, mesh.t[ti].b, mesh.t[ti].c}) {
                auto it = local.find(vi);
                if (it == local.end()) {
                    const Vtx& x = mesh.v[vi];
                    const Vec3 p = toYUp(geodeticToEcef(x.lon, x.lat, x.h) - center);
                    const Vec3 n = toYUp(x.n);
                    pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
                    nrm.insert(nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
                    uv.insert(uv.end(), {float(x.u / tex), float(x.v / tex)});
                    fid.push_back(float(featureOf[x.road]));
                    it = local.emplace(vi, uint32_t(pos.size() / 3 - 1)).first;
                }
                idx.push_back(it->second);
            }
        json m;
        if (mat < 0) {
            const auto& c = style.lineColor;
            m = {{"name", "road_marking"},
                 {"pbrMetallicRoughness", {{"baseColorFactor", {c[0], c[1], c[2], 1.0}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.6}}}};
        } else if (textured) {
            auto tex = [&](const std::string& file) {
                const int img = g.addImageUri(assetPrefix + assetFile(style, file));
                return style.ktx2 ? g.addTextureBasisu(img, sampler) : g.addTexture(img, sampler);
            };
            m = {{"name", "road_" + sf->name},
                 {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", tex(sf->file)}}}, {"metallicFactor", 0.0},
                                          {"roughnessFactor", sf->roughness}}}};
            if (!sf->normalFile.empty()) m["normalTexture"] = {{"index", tex(sf->normalFile)}};
        } else {
            m = {{"name", "road_" + sf->name},
                 {"pbrMetallicRoughness", {{"baseColorFactor", {sf->avg[0], sf->avg[1], sf->avg[2], 1.0}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}}};
        }
        if (!anyBridge) m["extras"] = {{"cast_shadows", false}};
        json attrs = {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nrm, false)}, {"_FEATURE_ID_0", g.addScalarF(fid)}};
        if (mat >= 0 && textured) {
            attrs["TEXCOORD_0"] = g.addVec2(uv);
            if (!sf->normalFile.empty()) attrs["TANGENT"] = g.addVec4(computeTangents(pos, nrm, uv, idx));
        }
        prims.push_back({{"attributes", attrs},
                         {"indices", g.addIndices(idx, uint32_t(pos.size() / 3))},
                         {"material", g.addMaterial(m)},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", features.size()}, {"attribute", 0},
                                                          {"propertyTable", 0}, {"label", "road"}}})}}}}}});
    }

    std::vector<std::string> ids, networkIds, highways, names, surfaces, types, oneways;
    std::vector<float> widths, lanes, layers;
    std::vector<bool> bridges;
    for (int ri : features) {
        const Road& r = roads[ri];
        ids.push_back(r.osmId);
        networkIds.push_back(r.id);
        highways.push_back(r.highway);
        names.push_back(r.name);
        surfaces.push_back(r.surfaceTag);
        types.push_back(style.surfaces[r.surface].name);
        oneways.push_back(r.oneway);
        widths.push_back(float(r.width));
        lanes.push_back(std::isnan(r.lanes) ? -1.f : float(r.lanes));
        layers.push_back(float(r.layer));
        bridges.push_back(r.bridge);
    }
    json schema = {{"id", "roads"},
                   {"classes",
                    {{"road",
                      {{"name", "Road"},
                       {"properties",
                        {{"osm_id", {{"type", "STRING"}}},
                         {"road", {{"type", "STRING"}, {"description", "id in roads.xml and the SUMO network (street, junction or roundabout)"}}},
                         {"highway", {{"type", "STRING"}, {"description", "OSM highway=*"}}},
                         {"name", {{"type", "STRING"}}},
                         {"surface", {{"type", "STRING"}, {"description", "OSM surface=* (empty when not tagged)"}}},
                         {"surface_type", {{"type", "STRING"}, {"description", "texture set drawn (textures.json road_surfaces)"}}},
                         {"oneway", {{"type", "STRING"}}},
                         {"width", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m, from tags or the class default"}}},
                         {"lanes", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                         {"layer", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                         {"bridge", {{"type", "BOOLEAN"}}}}}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},
                  {"highway", g.stringColumn(highways)},
                  {"surface_type", g.stringColumn(types)},
                  {"width", g.floatColumn(widths)},
                  {"lanes", g.floatColumn(lanes)},
                  {"layer", g.floatColumn(layers)},
                  {"bridge", g.boolColumn(bridges)}};
    auto anyText = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
    };
    if (anyText(networkIds)) props["road"] = g.stringColumn(networkIds);
    if (anyText(names)) props["name"] = g.stringColumn(names);
    if (anyText(surfaces)) props["surface"] = g.stringColumn(surfaces);
    if (anyText(oneways)) props["oneway"] = g.stringColumn(oneways);
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", schema},
        {"propertyTables", json::array({{{"class", "road"}, {"count", features.size()}, {"properties", props}}})}};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const int meshIdx = g.addMesh({{"name", "roads"}, {"primitives", prims}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", meshIdx}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

double lengthOf(const Line& l) {
    double s = 0;
    for (size_t i = 1; i < l.size(); ++i) s += std::hypot(l[i][0] - l[i - 1][0], l[i][1] - l[i - 1][1]);
    return s;
}

// The ways, and with curated streets (build step roads) their junctions, islands and paint.
struct RoadsRead {
    std::vector<Road> roads;
    bool curated = false;
    size_t tunnels = 0, junctions = 0;
    LandmarkFootprints leftOut;
};
RoadsRead readRoads(const Workspace& ws, const RoadStyle& style) {
    RoadsRead in;
    const VectorFile db(ws.db());
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    const bool curated = in.curated = db.table("road_segments") != nullptr;
    OGRLayer* layer = db.table(curated ? "road_segments" : "osm_roads");
    if (!layer) throw std::runtime_error("no osm_roads layer in the workspace database");
    const bool hasBridge = layer->GetLayerDefn()->GetFieldIndex("bridge") >= 0;
    const LandmarkFootprints& replaced = in.leftOut = LandmarkFootprints::load(ws, "roads");
    if (!hasBridge) std::printf("roads: osm_roads has no bridge/tunnel fields (re-run the fetcher's build step osm)\n");
    std::map<std::string, std::vector<Mark>> marks;
    if (curated)
        db.each("road_marks", [&](const OGRFeature* f, const OGRGeometry* g) {
            Mark m{text(f, "kind"), text(f, "turns"), number(f, "s0", 0), number(f, "s1", 0), number(f, "off", 0), number(f, "width", 0.1),
                   number(f, "dash", 0), number(f, "gap", 0)};
            if (const std::string road = text(f, "road"); !road.empty()) { marks[road].push_back(std::move(m)); return; }
            // across a junction: a line of its own
            if (wkbFlatten(g->getGeometryType()) != wkbLineString) return;
            Road r;
            r.curated = r.paintOnly = true;
            r.id = text(f, "junction");
            r.highway = "marking";
            r.width = 1;
            r.rank = 7;
            r.line = pointsOf(g->toLineString());
            r.length = lengthOf(r.line);
            r.marks.push_back({"lane", "", 0, r.length, 0, m.width, m.dash, m.gap});
            if (!replaced.covers(r.line[r.line.size() / 2])) in.roads.push_back(std::move(r));
        });
    VectorFile::each(layer, [&](const OGRFeature* f, const OGRGeometry* geom) {
        if (wkbFlatten(geom->getGeometryType()) != wkbLineString) return;
        tunnels::Profile profile = tunnels::profileOf(text(f, "profile"));
        const bool under = !text(f, "tunnel").empty();
        if (under && profile.empty()) { ++in.tunnels; return; }
        Road r;
        r.profile = std::move(profile);
        r.osmId = text(f, "osm_id");
        r.highway = text(f, "highway");
        r.name = text(f, "name");
        r.surfaceTag = text(f, "surface");
        r.oneway = text(f, "oneway");
        r.width = std::clamp(number(f, "width", 4.0), 1.5, 40.0);
        r.lanes = number(f, "lanes", NAN);
        r.layer = number(f, "layer", 0.0);
        r.bridge = !text(f, "bridge").empty();
        r.line = pointsOf(geom->toLineString());
        r.surface = pickSurface(style, r.highway, r.surfaceTag);
        r.rank = rankOf(r.highway) + (r.bridge ? 1 : 0);
        if (auto it = style.markings.find(r.highway); it != style.markings.end()) {
            r.edges = it->second.count("edges") > 0;
            r.centre = it->second.count("centre") > 0;
        }
        r.span = structures::Span::of(r.line, r.line);
        if (curated) {
            r.curated = true;
            r.id = text(f, "road");
            r.span.lift0 = number(f, "lift0", 0.0);
            r.span.lift1 = number(f, "lift1", 0.0);
            r.length = lengthOf(r.line);
            if (auto it = marks.find(r.id); it != marks.end()) r.marks = it->second;
        }
        if (replaced.empty() || under) { in.roads.push_back(std::move(r)); return; }  // (a district stands over its tunnels)
        for (auto& piece : replaced.outside(r.line)) {  // the parts outside placed landmark models
            Road part = r;
            part.span = structures::Span::of(r.line, piece);
            part.span.lift0 = r.span.lift0;
            part.span.lift1 = r.span.lift1;
            part.line = std::move(piece);
            in.roads.push_back(std::move(part));
        }
    });
    for (const char* name : {"road_junctions", "road_islands"}) {
        OGRLayer* l = db.table(name);
        if (!curated || !l) continue;
        const bool island = l->GetLayerDefn()->GetFieldIndex("junction") < 0;
        VectorFile::each(l, [&](const OGRFeature* f, const OGRGeometry* g) {
            Road r;
            r.heights = tunnels::fieldOf(text(f, "heights"));
            const bool under = !text(f, "tunnel").empty();
            if (under && r.heights.empty()) return;
            r.curated = true;
            r.median = island && text(f, "kind") == "median";
            r.island = island && !r.median;
            r.id = text(f, island ? "roundabout" : "junction");
            r.highway = island ? "traffic_island" : text(f, "highway");
            r.surfaceTag = text(f, "surface");
            r.layer = number(f, "layer", 0.0);
            r.bridge = !text(f, "bridge").empty();
            r.lift = number(f, "lift", 0.0);
            r.middle = {number(f, "x", 0.0), number(f, "y", 0.0)};
            r.surface = island && style.kerb >= 0 ? style.kerb : pickSurface(style, r.highway, r.surfaceTag);
            r.rank = rankOf(r.highway);
            if (r.id.empty()) r.id = "island";
            if (r.median) {
                r.id = "median";
                r.rank = 9;
                if (style.sidewalk >= 0) r.surface = style.sidewalk;
                else if (style.concrete >= 0) r.surface = style.concrete;
            }
            r.width = 0;
            eachPolygon(g, [&](const OGRPolygon* p) {
                r.area.clear();
                for (const OGRLinearRing* ring : *p) {
                    Line line;
                    for (int i = 0; i + 1 < ring->getNumPoints(); ++i) {
                        const Pt q{ring->getX(i), ring->getY(i)};
                        if (line.empty() || std::hypot(q[0] - line.back()[0], q[1] - line.back()[1]) > 0.01) line.push_back(q);
                    }
                    if (line.size() >= 3) r.area.push_back(std::move(line));
                    else if (r.area.empty()) return;  // (nothing without its exterior)
                }
                if (r.area.empty()) return;
                in.roads.push_back(r);
                in.junctions += !island;
            });
        });
    }
    return in;
}

// What the sidewalks are laid between: the houses, the streets and the junctions.
void addSurroundings(SidewalkEnv& env, const Workspace& ws, const std::vector<Road>& roads) {
    VectorFile(ws.db()).each("osm_buildings", [&](const OGRFeature*, const OGRGeometry* g) {
        eachPolygon(g, [&](const OGRPolygon* p) {
            if (!p->getExteriorRing() || p->getExteriorRing()->getNumPoints() < 4) return;
            std::vector<Line> rings;
            for (const OGRLinearRing* r : *p) rings.push_back(pointsOf(r));
            env.addBuilding(std::move(rings));
        });
    });
    for (size_t i = 0; i < roads.size(); ++i) {
        const Road& r = roads[i];
        if (r.bridge) continue;
        if (!r.area.empty()) {
            if (r.id.rfind("rb", 0) != 0) env.addArea(r.area);
        } else if (drivable(r.highway) && !r.paintOnly) env.addRoad(r.line, r.width / 2, int(i));
    }
}

// The pictures, once for the layer; with compression as KTX2: colour as ETC1S (sRGB), normal maps as UASTC (linear), full
// mip chains.
void writeTextures(const fs::path& out, const RoadStyle& style) {
    if (style.dir.empty()) return;
    fs::create_directories(out / "assets");
    fs::copy(style.dir / "roads", out / "assets" / "roads", fs::copy_options::recursive);
    if (fs::exists(style.dir / "LICENSE.txt")) fs::copy_file(style.dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
    if (style.ktx2) {
        for (const Surface& sf : style.surfaces) {
            writeFile(out / "assets" / assetFile(style, sf.file), jpegToKtx2(style.dir / sf.file, false));
            if (!sf.normalFile.empty())
                writeFile(out / "assets" / assetFile(style, sf.normalFile), jpegToKtx2(style.dir / sf.normalFile, true));
        }
    }
}

}  // namespace

int runRoads(const RoadsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "roads";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    RoadStyle style = loadStyle(o.textures);
    style.ktx2 = Compression::ktx2 && !style.dir.empty();
    if (!o.normalMaps)
        for (Surface& sf : style.surfaces) sf.normalFile.clear();

    RoadsRead in = readRoads(ws, style);
    std::vector<Road>& roads = in.roads;
    const bool curated = in.curated;
    if (roads.empty()) {
        std::printf("roads: no roads in the workspace, layer not written\n");
        return 0;
    }

    size_t zebras = curated ? 0 : attachCrossings(ws, roads);
    for (const Road& r : roads)
        for (const Mark& m : r.marks) zebras += m.kind == "zebra";

    // Mesh every way.
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    Mesh mesh;
    RoadMesher mesher(proj, dem, style, mesh, o.step, o.surfaceOffset, o.rankOffset, o.lineLift);
    const std::vector<waterworks::Dam> dams = waterworks::loadDams(ws, sampler, dem);
    if (!dams.empty()) mesher.setDams(&dams);
    mesher.setLeftOut(&in.leftOut);
    SidewalkEnv swEnv;
    if (o.sidewalks) {
        addSurroundings(swEnv, ws, roads);
        SidewalkParams sp;
        sp.env = &swEnv;
        sp.width = o.sidewalkWidth;
        sp.kerb = o.kerbHeight;
        sp.reach = o.sidewalkReach;
        const int fallback = style.concrete >= 0 ? style.concrete : 0;
        sp.surface = style.sidewalk >= 0 ? style.sidewalk : fallback;
        sp.kerbSurface = style.kerb >= 0 ? style.kerb : fallback;
        mesher.setSidewalks(sp);
        std::printf("roads: sidewalks along streets with buildings within %.0f m (%zu footprints)\n", o.sidewalkReach,
                    swEnv.buildings());
    }
    size_t meshed = 0, bridges = 0;
    std::map<std::string, size_t> perSurface;
    for (size_t i = 0; i < roads.size(); ++i)
        if (mesher.add(roads[i], int(i))) {
            if (roads[i].paintOnly || !roads[i].area.empty()) continue;
            ++meshed;
            bridges += roads[i].bridge;
            ++perSurface[style.surfaces[roads[i].surface].name];
        }

    if (o.sidewalks) std::printf("roads: %.1f km of sidewalk\n", mesher.sidewalkMetres() / 1000.0);

    // Content tiles by triangle centroid, inside the buffered AOI (where the terrain is).
    std::map<TileId, std::vector<uint32_t>> tiles;
    for (uint32_t i = 0; i < mesh.t.size(); ++i) {
        const Tri& t = mesh.t[i];
        const double lon = (mesh.v[t.a].lon + mesh.v[t.b].lon + mesh.v[t.c].lon) / 3;
        const double lat = (mesh.v[t.a].lat + mesh.v[t.b].lat + mesh.v[t.c].lat) / 3;
        if (!ws.aoiBuffered.contains(lon, lat)) continue;
        tiles[tileAt(o.contentLevel, lon, lat)].push_back(i);
    }
    if (tiles.empty()) {
        std::printf("roads: no road surface inside the AOI, layer not written\n");
        return 0;
    }
    fs::create_directories(out);
    writeTextures(out, style);

    std::vector<std::pair<TileId, std::vector<uint32_t>>> jobs(tiles.begin(), tiles.end());
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, tris] = jobs[i];
        // tiles are at roads/{z}/{x}/{y}.glb: the shared textures are two folders up
        writeFile(out / (id.path() + ".glb"), buildGlb(mesh, tris, roads, style, "../../assets/"));
        Region r;
        for (uint32_t ti : tris)
            for (uint32_t vi : {mesh.t[ti].a, mesh.t[ti].b, mesh.t[ti].c}) {
                const Vtx& x = mesh.v[vi];
                r.addRect({x.lon, x.lat, x.lon, x.lat});
                r.addHeight(x.h);
            }
        r.lo -= 1.0;
        r.hi += 1.0;
        regions[i] = r;
    });

    // Tree: root (contentless placeholder, error = the area's size, so cesium-native refines through it)
    //   -> one contentless parent per content tile, error viewError: a "hole" until the camera is within
    //      ~29 x viewError (720 px, SSE 16), so only nearby road tiles load
    //   -> the content tile (error 0).
    Region total;
    json children = json::array();
    for (size_t i = 0; i < jobs.size(); ++i) {
        total.add(regions[i]);
        json leaf = {{"boundingVolume", regions[i].toJson()}, {"geometricError", 0.0},
                     {"content", {{"uri", jobs[i].first.path() + ".glb"}}}};
        children.push_back({{"boundingVolume", regions[i].toJson()}, {"geometricError", o.viewError},
                            {"refine", "REPLACE"}, {"children", json::array({leaf})}});
    }
    const double rootErr = std::max(100.0, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json extras = {{"layer", "roads"},
                   {"material", "road"},
                   {"ways", meshed},
                   {"bridges", bridges},
                   {"curated", curated},
                   {"junctions", in.junctions},
                   {"tunnels_skipped", in.tunnels},
                   {"zebra_crossings", zebras},
                   {"content_level", o.contentLevel},
                   {"view_error", o.viewError},
                   {"surface_offset_m", o.surfaceOffset},
                   {"rank_offset_m", o.rankOffset},
                   {"textured", !style.dir.empty()},
                   {"normal_maps", !style.dir.empty() && o.normalMaps}};
    if (!style.dir.empty()) extras["credits"] = json::array({"Road textures: ambientCG (ambientcg.com), CC0 1.0"});
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));
    if (curated) std::printf("roads: curated streets, %zu junctions\n", in.junctions);
    std::printf("roads: %zu ways (%zu bridges, %zu tunnels skipped, %zu zebra crossings);", meshed, bridges, in.tunnels, zebras);
    for (auto& [s, n] : perSurface) std::printf(" %s %zu;", s.c_str(), n);
    std::printf(" %zu triangles in %zu tiles, %.1fs\n", mesh.t.size(), jobs.size(), timer.seconds());
    return 0;
}

}  // namespace st
