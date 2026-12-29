#include "structures.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace st::structures {

using obj::Pt;
using obj::Rgb;
using obj::V3;

namespace {
const Rgb kConcrete = {0.56f, 0.55f, 0.52f}, kMouth = {0.015f, 0.015f, 0.018f};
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

void portal(obj::Mesh& m, const Portal& p) {
    const Pt d = p.out, n = {-d[1], d[0]};  // n: across the opening
    const double hw = p.halfWidth + 1.6, H = p.height + 2.6, T = 1.0;
    auto at = [&](double across, double along, double z) {
        return V3{p.p[0] + n[0] * across + d[0] * along, p.p[1] + n[1] * across + d[1] * along, p.ground + z};
    };
    // headwall: a box from 1 m behind the portal point to the point
    m.box("concrete", {p.p[0] - d[0] * T / 2, p.p[1] - d[1] * T / 2, p.ground - 1.0}, n, hw, T / 2, H + 1.0, kConcrete);
    // wing walls, splayed outwards, sloping down to the road
    for (double side : {1.0, -1.0}) {
        const double a0 = side * hw, a1 = side * (hw + 4.0);
        const V3 b0 = at(a0, 0.0, -1.0), b1 = at(a1, 6.0, -1.0), t0 = at(a0, 0.0, H), t1 = at(a1, 6.0, 1.2);
        if (side > 0) m.quad("concrete", b0, b1, t1, t0, kConcrete), m.quad("concrete", b1, b0, t0, t1, kConcrete);
        else m.quad("concrete", b1, b0, t0, t1, kConcrete), m.quad("concrete", b0, b1, t1, t0, kConcrete);
    }
    // the opening: a dark arch just in front of the outer face, fan from the bottom centre
    const double w = p.halfWidth, spring = p.height * 0.55, f = 0.03;
    std::vector<V3> rim = {at(w, f, 0)};
    for (int k = 0; k <= 10; ++k) {
        const double a = 3.14159265358979 * k / 10;
        rim.push_back(at(w * std::cos(a), f, spring + (p.height - spring) * std::sin(a)));
    }
    rim.push_back(at(-w, f, 0));
    const V3 c = at(0, f, 0);
    for (size_t k = 0; k + 1 < rim.size(); ++k) m.tri("concrete", c, rim[k], rim[k + 1], kMouth);  // faces `out`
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

void pier(obj::Mesh& m, const Pt& c, const Pt& along, double halfAcross, double z0, double z1) {
    const Pt n = {-along[1], along[0]};
    m.box("concrete", {c[0], c[1], z0}, n, std::max(0.8, halfAcross), 0.6, z1 - z0, kConcrete);
}

}  // namespace st::structures

// ---- tiler structures: road bridge piers and parapets, road tunnel portals -----------------------------------
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "landmarks.hpp"

namespace st {

namespace {

using structures::Portal;

struct RoadPiece {
    std::string osmId, highway, name, kind;  // kind: bridge or tunnel
    double width = 6;
    std::vector<obj::Pt> line;
    structures::Span span;  // bridges: the way it is a piece of
};

std::string field(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}

// The roads layer's deck: straight between the DEM at the two ends but never below the ground across it, 0.25 m +
// rank lift above that; 1.2 m deep.
void bridge(obj::Mesh& m, DemCache& dem, const RoadPiece& r) {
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
    auto deck = [&](size_t i) { return deckH[i]; };
    // parapets on both edges
    for (double side : {1.0, -1.0}) {
        std::vector<obj::Pt> e;
        std::vector<double> z0, z1;
        for (size_t i = 0; i < pts.size(); ++i) {
            e.push_back({pts[i][0] + nrm[i][0] * (half + 0.15) * side, pts[i][1] + nrm[i][1] * (half + 0.15) * side});
            z0.push_back(deck(i) - 1.2);
            z1.push_back(deck(i) + 1.0);
        }
        m.wall("concrete", e, z0, z1, 0.15, {0.60f, 0.59f, 0.56f});
    }
    // piers every ~30 m where the deck is high enough above the ground
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        if (std::floor(s[i] / 30.0) == std::floor(s[i - 1] / 30.0) || s[i] < 8 || len - s[i] < 8) continue;
        const double g = dem.ell(pts[i][0], pts[i][1]);
        if (!std::isfinite(g) || deck(i) - 1.2 - g < 2.5) continue;
        structures::pier(m, pts[i], {nrm[i][1], -nrm[i][0]}, half * 0.6, dem.bed(pts[i][0], pts[i][1]) - 0.5, deck(i) - 1.2);
    }
}

}  // namespace

int runStructures(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<RoadPiece> roads;
    std::vector<Portal> portals;
    std::vector<int> portalRoad;
    structures::TunnelEnds ends;
    Sampler sampler(ws);
    DemCache dem(sampler);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "roads");  // (what the roads layer leaves out)
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        // bridges of the curated streets (build step roadnet) when the workspace has them: that is what the roads layer draws
        OGRLayer* curated = db->GetLayerByName("road_segments");
        for (OGRLayer* l : {db->GetLayerByName("osm_roads"), curated}) {
            if (!l || l->GetLayerDefn()->GetFieldIndex("bridge") < 0) continue;
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
                const std::string br = field(f.get(), "bridge"), tu = field(f.get(), "tunnel");
                if (br.empty() && tu.empty()) {
                    if (l == curated) continue;
                    const std::string layer = field(f.get(), "layer");
                    if (layer.empty() || std::atoi(layer.c_str()) >= 0) {
                        const OGRLineString* ls = g->toLineString();
                        if (ls->getNumPoints() >= 2)
                            ends.addSurface({{ls->getX(0), ls->getY(0)},
                                             {ls->getX(ls->getNumPoints() - 1), ls->getY(ls->getNumPoints() - 1)}});
                    }
                    continue;
                }
                if (curated && (l == curated) != !br.empty()) continue;
                // building passages and culverts are not tunnels through the ground
                if (!tu.empty() && (tu == "building_passage" || tu == "culvert" || tu == "avalanche_protector")) continue;
                RoadPiece r;
                r.osmId = field(f.get(), "osm_id");
                r.highway = field(f.get(), "highway");
                r.name = field(f.get(), "name");
                r.kind = br.empty() ? "tunnel" : "bridge";
                const int wi = f->GetFieldIndex("width");
                r.width = wi >= 0 ? std::clamp(f->GetFieldAsDouble(wi), 2.0, 40.0) : 6.0;
                const OGRLineString* ls = g->toLineString();
                for (int i = 0; i < ls->getNumPoints(); ++i) r.line.push_back({ls->getX(i), ls->getY(i)});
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
                        part.span.lift0 = f->GetFieldAsDouble(f->GetFieldIndex("lift0"));
                        part.span.lift1 = f->GetFieldAsDouble(f->GetFieldIndex("lift1"));
                    }
                    part.line = std::move(piece);
                    roads.push_back(std::move(part));
                }
            }
        }
        GDALClose(db);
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
        if (i < nB) bridge(m, dem, roads[bridgeIdx[i]]);
        else structures::portal(m, portals[i - nB]);
    };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"structure", {{"type", "STRING"}, {"description", "bridge (piers and parapets) or tunnel (portal)"}}},
                       {"highway", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, hw, names;
        for (int r : rows) {
            ids.push_back(roads[r].osmId); kinds.push_back(roads[r].kind); hw.push_back(roads[r].highway);
            names.push_back(roads[r].name);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"structure", g.stringColumn(kinds)}, {"highway", g.stringColumn(hw)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{"road_bridges", nB}, {"tunnel_portals", portals.size()},
                   {"credits", json::array({"Bridges and tunnels: OpenStreetMap contributors, ODbL; models procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("structures: %zu road bridges (piers, parapets), %zu tunnel portals; %zu tiles, %.2f M triangles; %.1fs\n",
                nB, portals.size(), r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
