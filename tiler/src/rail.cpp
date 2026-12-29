// tiler rail: OSM railway tracks as 3D track beds.
//
// Input: osm_railways (the build step osm). Each way is sampled every kStep metres; its height follows the DEM
// smoothed along the track (track beds are graded: no 5 m DEM noise), except on bridges, where the deck runs straight
// between the heights at its two ends on a concrete deck with piers. A track is a ballast bed (trapezoid), concrete
// sleepers and two rails at the way's gauge (unless tagged: the workspace's region.rail_gauge_m for main lines); tramways have neither ballast nor
// sleepers. Electrified lines (electrified=contact_line) get masts every 50 m with a cantilever, the contact wire and
// the messenger wire. Tunnels are not drawn; their ends get a concrete portal with a dark mouth (structures.hpp).
//
// Tiles: ways cut into pieces of about 60 m, each in the content tile of its middle; one property-table row per way.
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "objmesh.hpp"
#include "structures.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kStep = 3.0;        // m between stations
constexpr int kPiece = 20;           // stations per item
constexpr double kSmooth = 15.0;     // m, half window of the profile smoothing
constexpr double kSleeperGap = 0.6;  // m between sleeper centres
constexpr double kMastGap = 50.0;

const Rgb kBallast = {0.36f, 0.34f, 0.31f}, kSleeper = {0.55f, 0.54f, 0.51f}, kRail = {0.30f, 0.27f, 0.24f},
          kRailHead = {0.62f, 0.62f, 0.62f}, kMast = {0.45f, 0.47f, 0.47f}, kWire = {0.35f, 0.30f, 0.22f},
          kDeck = {0.58f, 0.57f, 0.54f};

struct Way {
    std::string osmId, railway, name, usage, electrified;
    double gauge = 1.435, voltage = NAN, layer = 0;
    int tracks = 1;
    bool bridge = false, tunnel = false;
    std::vector<Pt> c;           // stations
    std::vector<Pt> n;           // left normals
    std::vector<double> s, z;    // distance, track bed height (ellipsoidal, rail foot level)
    std::vector<double> ground;  // DEM at the station
    std::vector<double> drop;    // how far the bed of the water under it lies below that
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : NAN;
}

bool tram(const Way& w) { return w.railway == "tram"; }

// Stations along the way, its normals and height profile. False: no DEM under it.
bool profile(Way& w, const std::vector<Pt>& line, DemCache& dem) {
    std::vector<Pt> pts;
    for (size_t i = 0; i < line.size(); ++i) {
        if (!pts.empty()) {
            const Pt q = pts.back();
            const double d = std::hypot(line[i][0] - q[0], line[i][1] - q[1]);
            if (d < 0.05) continue;
            const int k = int(std::ceil(d / kStep));
            for (int j = 1; j < k; ++j) pts.push_back({q[0] + (line[i][0] - q[0]) * j / k, q[1] + (line[i][1] - q[1]) * j / k});
        }
        pts.push_back(line[i]);
    }
    if (pts.size() < 2) return false;
    w.c = pts;
    double s = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i) s += std::hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]);
        w.s.push_back(s);
        const Pt a = pts[i > 0 ? i - 1 : 0], b = pts[std::min(i + 1, pts.size() - 1)];
        const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
        w.n.push_back(l > 1e-9 ? Pt{-dy / l, dx / l} : Pt{0, 1});
        w.ground.push_back(dem.ell(pts[i][0], pts[i][1]));
        w.drop.push_back(dem.drop(pts[i][0], pts[i][1]));
    }
    // fill gaps in the DEM from the neighbours
    std::vector<double> g = w.ground;
    size_t ok = 0;
    for (double v : g) ok += std::isfinite(v);
    if (ok < 2) return false;
    for (size_t i = 0; i < g.size(); ++i)
        if (!std::isfinite(g[i])) {
            size_t a = i, b = i;
            while (a > 0 && !std::isfinite(g[a])) --a;
            while (b + 1 < g.size() && !std::isfinite(g[b])) ++b;
            g[i] = std::isfinite(g[a]) ? g[a] : g[b];
        }
    w.ground = g;
    const double L = w.s.back();
    if (w.bridge) {
        for (size_t i = 0; i < g.size(); ++i) w.z.push_back(g.front() + (g.back() - g.front()) * (L > 0 ? w.s[i] / L : 0));
    } else {
        // moving average over +-kSmooth (track beds do not follow every bump)
        for (size_t i = 0; i < g.size(); ++i) {
            double sum = 0, wsum = 0;
            for (size_t j = i; j < g.size() && w.s[j] - w.s[i] <= kSmooth; ++j) { sum += g[j]; wsum += 1; }
            for (size_t j = i; j-- > 0 && w.s[i] - w.s[j] <= kSmooth;) { sum += g[j]; wsum += 1; }
            w.z.push_back(sum / wsum);
        }
    }
    return true;
}

Pt off(const Way& w, size_t i, double d) { return {w.c[i][0] + w.n[i][0] * d, w.c[i][1] + w.n[i][1] * d}; }

// One piece of a way: stations i0..i1.
void emitPiece(const Way& w, size_t i0, size_t i1, obj::Mesh& m) {
    const bool tr = tram(w);
    const double bed = tr ? 0.12 : 0.45;  // rail foot above the ground profile
    std::vector<double> offsets;
    for (int t = 0; t < w.tracks; ++t) offsets.push_back((t - (w.tracks - 1) / 2.0) * 4.3);
    const double half = w.gauge / 2 + 0.035;

    if (w.bridge) {
        // deck: concrete slab under the bed, 1.6 m deep, with piers
        const double hw = (w.tracks - 1) * 2.15 + 2.6;
        std::vector<Pt> line(w.c.begin() + i0, w.c.begin() + i1 + 1);
        std::vector<double> top, bot;
        for (size_t i = i0; i <= i1; ++i) { top.push_back(w.z[i] + 0.1); bot.push_back(w.z[i] - 1.5); }
        m.wall("concrete", line, bot, top, hw, kDeck);
        for (size_t i = i0; i <= i1; ++i) {
            if (i == 0 || i + 1 == w.c.size()) continue;
            const double clear = w.z[i] - 1.5 - w.ground[i];
            const bool due = std::fmod(w.s[i], 30.0) < kStep && w.s[i] > 10 && w.s.back() - w.s[i] > 10;
            if (due && clear > 2.0)
                structures::pier(m, w.c[i], {w.n[i][1], -w.n[i][0]}, hw * 0.7, w.ground[i] - w.drop[i] - 0.5, w.z[i] - 1.5);
        }
    }
    for (double o : offsets) {
        if (!tr) {
            // ballast: a trapezoid prism, top 1.6 m either side of the track centre
            std::vector<double> zt, zb;
            std::vector<Pt> cl;
            for (size_t i = i0; i <= i1; ++i) {
                cl.push_back(off(w, i, o));
                zt.push_back(w.z[i] + bed - 0.22);
                zb.push_back(w.bridge ? w.z[i] + 0.05 : w.z[i] - 0.3);
            }
            obj::Part& p = m.part("gravel");
            const uint32_t base = uint32_t(p.pos.size());
            for (size_t k = 0; k < cl.size(); ++k) {
                const size_t i = i0 + k;
                const Pt n = w.n[i];
                auto at = [&](double d, double z) { return V3{cl[k][0] + n[0] * d, cl[k][1] + n[1] * d, z}; };
                const double topH = 1.6, botH = 2.4;
                const V3 nl = obj::unit({n[0], n[1], 1.2}), nr = obj::unit({-n[0], -n[1], 1.2});
                m.vert(p, at(botH, zb[k]), nl, kBallast);
                m.vert(p, at(topH, zt[k]), nl, kBallast);
                m.vert(p, at(topH, zt[k]), {0, 0, 1}, kBallast);
                m.vert(p, at(-topH, zt[k]), {0, 0, 1}, kBallast);
                m.vert(p, at(-topH, zt[k]), nr, kBallast);
                m.vert(p, at(-botH, zb[k]), nr, kBallast);
            }
            for (uint32_t k = 0; k + 1 < cl.size(); ++k) {
                const uint32_t a = base + 6 * k, b = a + 6;
                // left slope (0,1), top (2,3), right slope (4,5); columns run left to right
                for (uint32_t q : {0u, 2u, 4u}) p.idx.insert(p.idx.end(), {a + q, b + q + 1, b + q, a + q, a + q + 1, b + q + 1});
            }
            // sleepers: top and both long sides
            for (size_t k = 0; k + 1 < cl.size(); ++k) {
                const size_t i = i0 + k;
                const double s0 = w.s[i], s1 = w.s[i + 1];
                for (double s = std::ceil(s0 / kSleeperGap) * kSleeperGap; s < s1; s += kSleeperGap) {
                    const double f = (s - s0) / std::max(s1 - s0, 1e-9);
                    const Pt c{cl[k][0] + (cl[k + 1][0] - cl[k][0]) * f, cl[k][1] + (cl[k + 1][1] - cl[k][1]) * f};
                    const double z = zt[k] + (zt[k + 1] - zt[k]) * f;
                    const Pt n = w.n[i], t{n[1], -n[0]};
                    const double hl = 1.3, hw = 0.13, h = 0.2;
                    auto P = [&](double a, double b, double zz) { return V3{c[0] + n[0] * a + t[0] * b, c[1] + n[1] * a + t[1] * b, zz}; };
                    m.quad("concrete", P(hl, -hw, z + h), P(-hl, -hw, z + h), P(-hl, hw, z + h), P(hl, hw, z + h), kSleeper);
                    m.quad("concrete", P(hl, -hw, z), P(-hl, -hw, z), P(-hl, -hw, z + h), P(hl, -hw, z + h), kSleeper);
                    m.quad("concrete", P(-hl, hw, z), P(hl, hw, z), P(hl, hw, z + h), P(-hl, hw, z + h), kSleeper);
                }
            }
        }
        // rails
        for (double side : {1.0, -1.0}) {
            std::vector<Pt> rl;
            std::vector<double> z0, z1;
            for (size_t i = i0; i <= i1; ++i) {
                rl.push_back(off(w, i, o + side * half));
                z0.push_back(w.z[i] + bed - 0.04);
                z1.push_back(w.z[i] + bed + 0.15);
            }
            m.wall("steel", rl, z0, z1, 0.036, kRail);
        }
        // overhead line
        if (w.electrified == "contact_line") {
            std::vector<V3> contact, messenger;
            for (size_t i = i0; i <= i1; ++i) {
                const Pt c = off(w, i, o);
                contact.push_back({c[0], c[1], w.z[i] + bed + 5.5});
                messenger.push_back({c[0], c[1], w.z[i] + bed + 6.7});
            }
            m.tube("steel", contact, 0.012, kWire);
            m.tube("steel", messenger, 0.012, kWire);
            for (size_t i = i0; i < i1; ++i) {
                const double s0 = w.s[i], s1 = w.s[i + 1];
                const double sm = std::ceil(s0 / kMastGap) * kMastGap;
                if (sm >= s1 || sm < 5 || w.s.back() - sm < 5) continue;
                const double f = (sm - s0) / (s1 - s0);
                const Pt c{w.c[i][0] + (w.c[i + 1][0] - w.c[i][0]) * f, w.c[i][1] + (w.c[i + 1][1] - w.c[i][1]) * f};
                const Pt n = w.n[i];
                const double zb = w.ground[i] + (w.ground[i + 1] - w.ground[i]) * f;
                const double zr = w.z[i] + (w.z[i + 1] - w.z[i]) * f + bed;
                const double side = o >= 0 ? 1 : -1, d = o + side * 3.2;
                const V3 foot{c[0] + n[0] * d, c[1] + n[1] * d, (w.bridge ? zr - 0.5 : zb - 0.3)};
                const V3 top{foot[0], foot[1], zr + 7.4};
                m.beam("steel", foot, top, 0.14, 0.11, kMast);
                const V3 tip{c[0] + n[0] * o, c[1] + n[1] * o, zr + 6.7};
                m.beam("steel", {foot[0], foot[1], zr + 6.7}, tip, 0.04, 0.04, kMast);
                m.beam("steel", {foot[0], foot[1], zr + 5.6}, {tip[0], tip[1], zr + 5.5}, 0.04, 0.04, kMast);
            }
        }
    }
}

}  // namespace

int runRail(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<Way> ways;
    std::vector<structures::Portal> portals;
    Sampler sampler(ws);
    DemCache dem(sampler);
    size_t tunnels = 0, bridges = 0;
    structures::TunnelEnds tunnelEnds;
    std::vector<std::pair<std::vector<Pt>, double>> tunnelLines;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("osm_railways");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "rail");
            std::printf("rail: no osm_railways layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        for (auto& f : *l) {
            OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
            Way w;
            w.osmId = text(f.get(), "osm_id");
            w.railway = text(f.get(), "railway");
            w.name = text(f.get(), "name");
            w.usage = text(f.get(), "usage");
            w.electrified = text(f.get(), "electrified");
            w.voltage = number(f.get(), "voltage");
            const double gauge = number(f.get(), "gauge");
            w.gauge = std::isfinite(gauge) && gauge > 500 && gauge < 2000
                          ? gauge / 1000
                          : (w.railway == "narrow_gauge" ? 1.0 : w.railway == "rail" || w.railway == "preserved" ? ws.region.railGaugeM : 1.435);
            const double tracks = number(f.get(), "tracks");
            w.tracks = std::isfinite(tracks) ? std::clamp(int(tracks), 1, 4) : 1;
            w.bridge = !text(f.get(), "bridge").empty();
            w.tunnel = !text(f.get(), "tunnel").empty();
            const double layer = number(f.get(), "layer");
            w.layer = std::isfinite(layer) ? layer : 0;
            std::vector<Pt> line;
            const OGRLineString* ls = g->toLineString();
            for (int i = 0; i < ls->getNumPoints(); ++i) line.push_back({ls->getX(i), ls->getY(i)});
            if (w.tunnel) {
                ++tunnels;
                tunnelEnds.add(line);
                tunnelLines.push_back({std::move(line), (w.tracks - 1) * 2.15 + 4.2});
                continue;
            }
            if (w.layer >= 0) tunnelEnds.addSurface(line);
            if (!profile(w, line, dem)) continue;
            bridges += w.bridge;
            ways.push_back(std::move(w));
        }
        GDALClose(db);
    }
    for (auto& [line, hw] : tunnelLines)
        for (auto& p : structures::portalsAt(line, hw, 6.4, dem, &tunnelEnds)) portals.push_back(p);
    // items: pieces of ways, then portals
    struct Item {
        int way;  // -1: portal
        size_t i0, i1;
        int portal;
    };
    std::vector<Item> items;
    for (int wi = 0; wi < int(ways.size()); ++wi)
        for (size_t i0 = 0; i0 + 1 < ways[wi].c.size(); i0 += kPiece)
            items.push_back({wi, i0, std::min(i0 + kPiece, ways[wi].c.size() - 1), -1});
    for (int pi = 0; pi < int(portals.size()); ++pi) items.push_back({-1, 0, 0, pi});

    obj::LayerSpec spec;
    spec.layer = "rail";
    spec.schemaId = "rail";
    spec.className = "railway";
    spec.label = "railway";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) -> Pt {
        const Item& it = items[i];
        if (it.way < 0) return portals[it.portal].p;
        const Way& w = ways[it.way];
        return w.c[(it.i0 + it.i1) / 2];
    };
    spec.featureOf = [&](size_t i) { return items[i].way < 0 ? int(ways.size()) : items[i].way; };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        const Item& it = items[i];
        if (it.way < 0) structures::portal(m, portals[it.portal]);
        else emitPiece(ways[it.way], it.i0, it.i1, m);
    };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"railway", {{"type", "STRING"}, {"description", "OSM railway=* (rail, tram, ...), 'portal' for tunnel portals"}}},
                       {"name", {{"type", "STRING"}}},
                       {"usage", {{"type", "STRING"}}},
                       {"electrified", {{"type", "STRING"}}},
                       {"gauge", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m"}}},
                       {"tracks", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"bridge", {{"type", "BOOLEAN"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, names, usages, el;
        std::vector<float> gauges, tracks;
        std::vector<bool> br;
        for (int r : rows) {
            if (r >= int(ways.size())) {
                ids.push_back(""); kinds.push_back("portal"); names.push_back(""); usages.push_back(""); el.push_back("");
                gauges.push_back(0); tracks.push_back(0); br.push_back(false);
                continue;
            }
            const Way& w = ways[r];
            ids.push_back(w.osmId); kinds.push_back(w.railway); names.push_back(w.name); usages.push_back(w.usage);
            el.push_back(w.electrified); gauges.push_back(float(w.gauge)); tracks.push_back(float(w.tracks));
            br.push_back(w.bridge);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"railway", g.stringColumn(kinds)}, {"gauge", g.floatColumn(gauges)},
                  {"tracks", g.floatColumn(tracks)}, {"bridge", g.boolColumn(br)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        if (obj::anyText(usages)) p["usage"] = g.stringColumn(usages);
        if (obj::anyText(el)) p["electrified"] = g.stringColumn(el);
        return p;
    };
    spec.extras = {{"ways", ways.size()}, {"bridges", bridges}, {"tunnel_portals", portals.size()},
                   {"credits", json::array({"Railways: OpenStreetMap contributors, ODbL; models procedural"})}};
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "rail");
        std::printf("rail: no railways in the workspace, layer not written\n");
        return 0;
    }
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("rail: %zu ways (%zu bridges, %zu tunnels: %zu portals); %zu tiles, %.2f M triangles; %.1fs\n",
                ways.size(), bridges, tunnels, portals.size(), r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
