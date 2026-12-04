// spain-tiler roads: OSM highway lines as textured ribbons draped on the DEM, with painted lines and bridge decks.
//
// Each way is densified to short stations. A station carries the centre point, the miter normal and the surface
// height at a few points across the width (DEM, ellipsoidal, plus an offset that grows with the road's rank, so
// crossing roads don't z-fight and major roads draw on top). The ribbon is meshed between stations; round caps
// close the ends, so junctions have no gaps. Bridges (OSM bridge=*) don't follow the DEM: the deck runs straight
// between the heights at its two ends, with concrete sides and underside. Tunnels are left out.
//
// Surfaces are textured in metres (u across the road, v along it) with the road sets of assets/textures; painted
// lines are separate thin strips (white material), placed with the same height function as the surface.
//
// Tiles: triangles go to content tiles by centroid. Each content tile sits under a contentless parent whose
// geometric error sets the view distance (~1.2 km): beyond it cesium-native draws nothing for the roads (the
// terrain imagery already shows them), and only the nearby tiles are loaded.
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <set>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // EPSG:25830
using Line = std::vector<Pt>;

// --- textures (assets/textures/textures.json: road_surfaces, road_rules, road_markings) -------------------------
struct Surface {
    std::string name, file;
    double size = 4;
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
    double lineWidth = 0.15, edgeInset = 0.3, dash = 3.5, gap = 9.0, endTrim = 5.0, minMarkedWidth = 5.0;
    std::array<float, 3> lineColor{0.8f, 0.8f, 0.78f};
    std::map<std::string, std::set<std::string>> markings;  // highway -> {"edges", "centre"}
    fs::path dir;
};

RoadStyle loadStyle(const fs::path& dir) {
    RoadStyle s;
    const fs::path manifest = dir / "textures.json";
    if (dir.empty() || !fs::exists(manifest)) {
        // untextured fallback: one grey asphalt-coloured surface, no painted lines
        s.surfaces.push_back({"asphalt", "", 4, {0.05f, 0.05f, 0.05f}});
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
        if (!fs::exists(dir / sf.file)) throw std::runtime_error("texture missing: " + (dir / sf.file).string());
        idx[name] = int(s.surfaces.size());
        s.surfaces.push_back(sf);
    }
    if (idx.count("concrete")) s.concrete = idx["concrete"];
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
    for (auto& [hw, kinds] : m.value("by_highway", json::object()).items())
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

struct Road {
    std::string osmId, highway, name, surfaceTag, oneway;
    double width = 4, lanes = NAN, layer = 0;
    bool bridge = false;
    Line line;
    int surface = 0, rank = 0;
    bool edges = false, centre = false;
    std::vector<double> crossings;  // zebra crossings: distance along the way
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
        half_ = r.width / 2;
        cols_ = r.width > 8 ? std::vector<double>{-1, -0.5, 0, 0.5, 1} : std::vector<double>{-1, 0, 1};
        lift_ = offset_ + rankOffset_ * r.rank;
        if (!stations(r)) return false;
        if (sts_.size() < 2) return false;
        const int mat = r.surface;
        ribbon(0, sts_.back().s, -1, 1, mat, 0.0, true);
        cap(sts_.front(), -1, mat);
        cap(sts_.back(), 1, mat);
        if (r.bridge && st_.concrete >= 0) bridgeSides(st_.concrete);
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

private:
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
                const Pt& q = pts.back();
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
            h0_ = dem(pts.front());
            h1_ = dem(pts.back());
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
        for (auto& st : sts_) {
            for (double c : cols_) {
                double h;
                if (bridge_) h = h0_ + (h1_ - h0_) * (L > 0 ? st.s / L : 0);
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
    GDALDataset* db = GDALDataset::FromHandle(
        GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!db) return 0;
    size_t n = 0;
    if (OGRLayer* layer = db->GetLayerByName("osm_street_furniture")) {
        layer->SetAttributeFilter("kind = 'highway=crossing'");
        for (auto& f : *layer) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom || wkbFlatten(geom->getGeometryType()) != wkbPoint) continue;
            const int ti = f->GetFieldIndex("tags");
            const json tags = json::parse(ti >= 0 ? f->GetFieldAsString(ti) : "{}", nullptr, false);
            if (tags.is_discarded() || !markedCrossing(tags)) continue;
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
        }
    }
    GDALClose(db);
    return n;
}

double field(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return fallback;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : fallback;
}
std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i < 0 || !f->IsFieldSetAndNotNull(i) ? std::string() : std::string(f->GetFieldAsString(i));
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
            const int t = g.addTexture(g.addImageUri(assetPrefix + sf->file), sampler);
            m = {{"name", "road_" + sf->name},
                 {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", t}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}}};
        } else {
            m = {{"name", "road_" + sf->name},
                 {"pbrMetallicRoughness", {{"baseColorFactor", {sf->avg[0], sf->avg[1], sf->avg[2], 1.0}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}}};
        }
        if (!anyBridge) m["extras"] = {{"cast_shadows", false}};
        json attrs = {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nrm, false)}, {"_FEATURE_ID_0", g.addScalarF(fid)}};
        if (mat >= 0 && textured) attrs["TEXCOORD_0"] = g.addVec2(uv);
        prims.push_back({{"attributes", attrs},
                         {"indices", g.addIndices(idx, uint32_t(pos.size() / 3))},
                         {"material", g.addMaterial(m)},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", features.size()}, {"attribute", 0},
                                                          {"propertyTable", 0}, {"label", "road"}}})}}}}}});
    }

    std::vector<std::string> ids, highways, names, surfaces, types, oneways;
    std::vector<float> widths, lanes, layers;
    std::vector<bool> bridges;
    for (int ri : features) {
        const Road& r = roads[ri];
        ids.push_back(r.osmId);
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
    json schema = {{"id", "spain_roads"},
                   {"classes",
                    {{"road",
                      {{"name", "Road"},
                       {"properties",
                        {{"osm_id", {{"type", "STRING"}}},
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

}  // namespace

int runRoads(const RoadsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "roads";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    const RoadStyle style = loadStyle(o.textures);

    // Read the ways.
    std::vector<Road> roads;
    size_t tunnels = 0;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* layer = db->GetLayerByName("osm_roads");
        if (!layer) throw std::runtime_error("no osm_roads layer in the workspace database");
        const bool hasBridge = layer->GetLayerDefn()->GetFieldIndex("bridge") >= 0;
        if (!hasBridge) std::printf("roads: osm_roads has no bridge/tunnel fields (re-run spain-fetch build --steps osm)\n");
        for (auto& f : *layer) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom || wkbFlatten(geom->getGeometryType()) != wkbLineString) continue;
            if (!text(f.get(), "tunnel").empty()) { ++tunnels; continue; }
            Road r;
            r.osmId = text(f.get(), "osm_id");
            r.highway = text(f.get(), "highway");
            r.name = text(f.get(), "name");
            r.surfaceTag = text(f.get(), "surface");
            r.oneway = text(f.get(), "oneway");
            r.width = std::clamp(field(f.get(), "width", 4.0), 1.5, 40.0);
            r.lanes = field(f.get(), "lanes", NAN);
            r.layer = field(f.get(), "layer", 0.0);
            r.bridge = !text(f.get(), "bridge").empty();
            const OGRLineString* ls = geom->toLineString();
            for (int i = 0; i < ls->getNumPoints(); ++i) r.line.push_back({ls->getX(i), ls->getY(i)});
            r.surface = pickSurface(style, r.highway, r.surfaceTag);
            r.rank = rankOf(r.highway) + (r.bridge ? 1 : 0);
            if (auto it = style.markings.find(r.highway); it != style.markings.end()) {
                r.edges = it->second.count("edges") > 0;
                r.centre = it->second.count("centre") > 0;
            }
            roads.push_back(std::move(r));
        }
        GDALClose(db);
    }
    if (roads.empty()) {
        std::printf("roads: no roads in the workspace, layer not written\n");
        return 0;
    }

    const size_t zebras = attachCrossings(ws, roads);

    // Mesh every way.
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj;
    Mesh mesh;
    RoadMesher mesher(proj, dem, style, mesh, o.step, o.surfaceOffset, o.rankOffset, o.lineLift);
    size_t meshed = 0, bridges = 0;
    std::map<std::string, size_t> perSurface;
    for (size_t i = 0; i < roads.size(); ++i)
        if (mesher.add(roads[i], int(i))) {
            ++meshed;
            bridges += roads[i].bridge;
            ++perSurface[style.surfaces[roads[i].surface].name];
        }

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
    if (!style.dir.empty()) {
        fs::create_directories(out / "assets");
        fs::copy(style.dir / "roads", out / "assets" / "roads", fs::copy_options::recursive);
        if (fs::exists(style.dir / "LICENSE.txt")) fs::copy_file(style.dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
    }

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
                   {"tunnels_skipped", tunnels},
                   {"zebra_crossings", zebras},
                   {"content_level", o.contentLevel},
                   {"view_error", o.viewError},
                   {"surface_offset_m", o.surfaceOffset},
                   {"rank_offset_m", o.rankOffset},
                   {"textured", !style.dir.empty()}};
    if (!style.dir.empty()) extras["credits"] = json::array({"Road textures: ambientCG (ambientcg.com), CC0 1.0"});
    writeJson(out / "tileset.json", tilesetDoc(root, rootErr, extras), 1);
    std::printf("roads: %zu ways (%zu bridges, %zu tunnels skipped, %zu zebra crossings);", meshed, bridges, tunnels, zebras);
    for (auto& [s, n] : perSurface) std::printf(" %s %zu;", s.c_str(), n);
    std::printf(" %zu triangles in %zu tiles, %.1fs\n", mesh.t.size(), jobs.size(), timer.seconds());
    return 0;
}

}  // namespace st
