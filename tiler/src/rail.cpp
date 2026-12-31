// tiler rail: OSM railway tracks as 3D track beds.
//
// Input: osm_railways (the build step osm). Each way is sampled every kStep metres; its height follows the DEM
// smoothed along the track (track beds are graded: no 5 m DEM noise), except on bridges, where the deck runs straight
// between the heights at its two ends on a concrete deck with piers and railings. A track is a bed of ballast, sleepers with
// their fastenings (concrete; timber on sidings, narrow gauge and preserved lines) and two rails at the way's gauge (unless
// tagged: the workspace's region.rail_gauge_m for main lines); tramways lie in a paved strip, level with the ground.
// Electrified lines (electrified=contact_line) get masts every 50 m, on the side where no other track is in the way, with a
// cantilever, a contact wire that goes from side to side and a carrying wire that sags between the masts, joined by droppers.
// Tunnels are not drawn; their ends get a concrete portal with a dark mouth (structures.hpp).
//
// Tiles: ways cut into pieces of about 60 m, each in the content tile of its middle; one property-table row per way. Close up
// (detailError) a second version of the tile, with the profile of the rails, stands in place of the simple one; sleepers, masts and
// arms are models of the library with levels of their own.
#include <cmath>
#include <cstdio>

#include "commands.hpp"
#include "fences.hpp"
#include "objmesh.hpp"
#include "plots.hpp"
#include "structures.hpp"
#include "vectors.hpp"
#include "waterside.hpp"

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

constexpr double kReach = 3.2;       // m from a mast to the middle of its track (as models/rail.py draws the arm)
constexpr double kFoot = 0.45;       // rail foot above the ground profile
constexpr double kHead = 0.172;      // height of a rail

const Rgb kBallast = {0.46f, 0.42f, 0.38f}, kRail = {0.115f, 0.078f, 0.055f}, kRailHead = {0.62f, 0.62f, 0.62f},
          kWire = {0.35f, 0.25f, 0.18f}, kDeck = {0.62f, 0.61f, 0.58f}, kPaint = {0.33f, 0.36f, 0.37f};

struct Mast { double s = 0, side = 1; bool stands = false; };  // of one track: metres along, +1: on the left

struct Way {
    std::string osmId, railway, name, usage, service, electrified;
    double gauge = 1.435, voltage = NAN, layer = 0;
    int tracks = 1;
    bool bridge = false, tunnel = false;
    std::vector<Pt> c;           // stations
    std::vector<Pt> n;           // left normals
    std::vector<double> s, z;    // distance, track bed height (ellipsoidal, rail foot level)
    std::vector<double> ground;  // DEM at the station
    std::vector<double> drop;    // how far the bed of the water under it lies below that
    std::vector<std::vector<Mast>> masts;  // per track
};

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

double offsetOf(const Way& w, int t) { return (t - (w.tracks - 1) / 2.0) * 4.3; }

// Where every track runs, to keep masts off the neighbours.
class Tracks {
public:
    void add(const Way& w) {
        const fences::Path p = fences::path(w.c, w.z);
        for (int t = 0; t < w.tracks; ++t)
            for (size_t i = 0; i < p.c.size(); ++i) {
                const double o = offsetOf(w, t);
                const Pt q{p.c[i][0] + p.n[i][0] * o, p.c[i][1] + p.n[i][1] * o};
                cells_[key(q)].push_back(q);
            }
    }
    bool clear(const Pt& p, double r) const {
        const auto k = key(p);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (auto it = cells_.find({k[0] + dx, k[1] + dy}); it != cells_.end())
                    for (const Pt& q : it->second)
                        if (std::hypot(q[0] - p[0], q[1] - p[1]) < r) return false;
        return true;
    }

private:
    std::map<std::array<int, 2>, std::vector<Pt>> cells_;
    static std::array<int, 2> key(const Pt& p) { return {int(std::floor(p[0] / 8)), int(std::floor(p[1] / 8))}; }
};

void placeMasts(Way& w, const Tracks& tracks) {
    if (w.electrified != "contact_line" || w.s.back() < 12) return;
    const fences::Path p = fences::path(w.c, w.z);
    const int n = std::max(1, int(std::round((w.s.back() - 10) / kMastGap)));
    for (int t = 0; t < w.tracks; ++t) {
        w.masts.emplace_back();
        const double o = offsetOf(w, t);
        for (int k = 0; k <= n; ++k) {
            Mast m;
            m.s = 5 + (w.s.back() - 10) * k / n;
            const fences::Path q = fences::cut(p, m.s, std::min(m.s + 0.5, w.s.back()));
            for (const double side : o < 0 ? std::array<double, 2>{-1, 1} : std::array<double, 2>{1, -1}) {
                const double d = o + side * kReach;
                // (stations are up to 3 m apart: 2.1 m to the nearest one keeps 1.45 m to the track's middle at the worst)
                if (m.stands || !tracks.clear({q.c[0][0] + q.n[0][0] * d, q.c[0][1] + q.n[0][1] * d}, 2.35)) continue;
                m.side = side;
                m.stands = true;
            }
            w.masts.back().push_back(m);
        }
    }
}

fences::Path shifted(fences::Path p, double left, double up) {
    for (size_t i = 0; i < p.c.size(); ++i) {
        p.c[i] = {p.c[i][0] + p.n[i][0] * left, p.c[i][1] + p.n[i][1] * left};
        p.z[i] += up;
    }
    return p;
}

// Rail UIC 60 (its foot at the path's height); from further away five faces.
void drawRail(obj::Mesh& m, const fences::Path& p, bool close) {
    if (close) {
        fences::sweep(m, "steel#rust", p, {{0.075, 0}, {0.075, 0.012}, {0.012, 0.033}, {0.008, 0.08}, {0.012, 0.122}, {0.036, 0.136}, {0.036, 0.158}}, kRail, false);
        fences::sweep(m, "steel", p, {{0.036, 0.158}, {0.026, 0.170}, {0.010, kHead}, {-0.010, kHead}, {-0.026, 0.170}, {-0.036, 0.158}}, kRailHead, false, true);
        fences::sweep(m, "steel#rust", p, {{-0.036, 0.158}, {-0.036, 0.136}, {-0.012, 0.122}, {-0.008, 0.08}, {-0.012, 0.033}, {-0.075, 0.012}, {-0.075, 0}}, kRail, false);
        return;
    }
    fences::sweep(m, "steel#rust", p, {{0.05, 0}, {0.036, kHead}}, kRail, false);
    fences::sweep(m, "steel", p, {{0.036, kHead}, {-0.036, kHead}}, kRailHead, false);
    fences::sweep(m, "steel#rust", p, {{-0.036, kHead}, {-0.05, 0}}, kRail, false);
}

// The wires over a track between two stations: the carrying wire sags, the contact wire goes from side to side.
void wires(obj::Mesh& m, const Way& w, int t, const fences::Path& whole, double s0, double s1, bool close) {
    const double o = offsetOf(w, t), rail = kFoot + kHead;
    const std::vector<Mast>& ms = w.masts[size_t(t)];
    auto point = [&](double s, double left, double up) {
        const fences::Path q = fences::cut(whole, std::min(s, whole.s.back() - 0.05), whole.s.back());
        return V3{q.c[0][0] + q.n[0][0] * (o + left), q.c[0][1] + q.n[0][1] * (o + left), q.z[0] + rail + up};
    };
    for (size_t k = 0; k + 1 < ms.size(); ++k) {
        const Mast &a = ms[k], &b = ms[k + 1];
        if (b.s <= s0 || a.s >= s1) continue;
        const double l = b.s - a.s, u0 = std::max(s0, a.s), u1 = std::min(s1, b.s);
        const int n = std::max(1, int(std::ceil((u1 - u0) / 3.0)));
        std::vector<V3> low, high;
        auto carry = [&](double s) { const double f = (s - a.s) / l; return 6.7 - 4 * f * (1 - f) * std::min(1.0, l * l / 3500); };
        auto stagger = [&](double s) { const double f = (s - a.s) / l, z = k % 2 ? -0.2 : 0.2; return z * (1 - 2 * f); };
        for (int i = 0; i <= n; ++i) {
            const double s = u0 + (u1 - u0) * i / n;
            low.push_back(point(s, stagger(s), 5.3));
            high.push_back(point(s, 0, carry(s)));
        }
        m.tube("steel#copper", low, close ? 0.0065 : 0.011, kWire, close ? 5 : 3);
        m.tube("steel#copper", high, close ? 0.007 : 0.011, kWire, close ? 5 : 3);
        if (!close) continue;
        const int drops = std::max(2, int(std::round(l / 6.5)));
        for (int i = 0; i < drops; ++i) {
            const double s = a.s + l * (i + 0.5) / drops;
            if (s >= u0 && s < u1) m.tube("steel#copper", {point(s, stagger(s), 5.3), point(s, 0, carry(s))}, 0.003, kWire, 3);
        }
    }
}

// Things of the library: sleepers, masts and arms between two stations.
void furnish(const Way& w, const fences::Path& whole, double s0, double s1, obj::Mesh& m) {
    if (!tram(w)) {
        const bool timber = w.railway == "preserved" || w.railway == "narrow_gauge" || w.railway == "funicular" || w.service == "siding" || w.service == "yard" || w.service == "spur";
        const bool iberian = w.gauge > 1.55;
        const std::string name = std::string("sleeper_") + (timber ? "timber" : "concrete") + (iberian ? "_iberian" : "_standard");
        const float wide = float(w.gauge / (iberian ? 1.668 : 1.435));
        for (double s = (std::floor(s0 / kSleeperGap) + 1) * kSleeperGap; s <= s1; s += kSleeperGap) {
            const fences::Path q = fences::cut(whole, s - 0.1, std::min(s + 0.1, whole.s.back()));
            const Pt &a = q.c.front(), &b = q.c.back();
            const double l = std::hypot(b[0] - a[0], b[1] - a[1]), l3 = std::hypot(l, q.z.back() - q.z.front());
            if (l < 1e-6) continue;
            const V3 along{(b[0] - a[0]) / l3, (b[1] - a[1]) / l3, (q.z.back() - q.z.front()) / l3};
            const V3 up{-along[0] * along[2] * l3 / l, -along[1] * along[2] * l3 / l, l / l3};
            for (int t = 0; t < w.tracks; ++t) {
                const double o = offsetOf(w, t);
                m.modelAlong(name, {(a[0] + b[0]) / 2 + q.n[0][0] * o, (a[1] + b[1]) / 2 + q.n[0][1] * o, (q.z.front() + q.z.back()) / 2 + kFoot}, up, along, {wide, 1, 1});
            }
        }
    }
    for (int t = 0; t < int(w.masts.size()); ++t)
        for (const Mast& mast : w.masts[size_t(t)]) {
            if (!mast.stands || mast.s <= s0 || mast.s > s1) continue;
            const fences::Path q = fences::cut(whole, mast.s, std::min(mast.s + 0.5, whole.s.back()));
            const double d = offsetOf(w, t) + mast.side * kReach;
            const V3 foot{q.c[0][0] + q.n[0][0] * d, q.c[0][1] + q.n[0][1] * d, q.z[0] + kFoot + kHead};
            const Pt front{-q.n[0][0] * mast.side, -q.n[0][1] * mast.side};
            m.model("catenary_mast", foot, front);
            m.model("catenary_arm", foot, front);
        }
}

// One piece of a way: stations i0..i1.
void emitPiece(const Way& w, size_t i0, size_t i1, obj::Mesh& m, bool close) {
    const bool tr = tram(w);
    const fences::Path whole = fences::path(w.c, w.z), p = fences::cut(whole, w.s[i0], w.s[i1]);
    const double half = w.gauge / 2 + 0.036, spread = (w.tracks - 1) * 2.15;

    if (w.bridge) {
        // deck: concrete slab under the bed, 1.6 m deep, with kerbs, railings and piers
        const double hw = spread + 2.9;
        fences::sweep(m, "concrete", p, {{hw - 0.9, -1.5}, {hw - 0.8, -0.55}, {hw, -0.35}, {hw, 0.45}, {hw - 0.3, 0.45}, {hw - 0.3, 0.1}, {-hw + 0.3, 0.1}, {-hw + 0.3, 0.45}, {-hw, 0.45}, {-hw, -0.35}, {-hw + 0.8, -0.55}, {-hw + 0.9, -1.5}, {hw - 0.9, -1.5}}, kDeck);
        for (const double side : {1.0, -1.0}) {
            const fences::Path e = shifted(p, side * (hw - 0.15), 0.45);
            for (const double y : close ? std::vector<double>{0.35, 0.70, 1.05} : std::vector<double>{1.05}) {
                std::vector<V3> line;
                for (size_t i = 0; i < e.c.size(); ++i) line.push_back({e.c[i][0], e.c[i][1], e.z[i] + y});
                m.tube("painted_metal", line, 0.022, kPaint, close ? 6 : 3);
            }
            for (double s = (std::floor(p.s.front() / 2) + 1) * 2; s <= p.s.back(); s += 2) {
                const fences::Path q = fences::cut(e, s, p.s.back() + 0.01);
                m.beam("painted_metal", {q.c[0][0], q.c[0][1], q.z[0]}, {q.c[0][0], q.c[0][1], q.z[0] + 1.05}, 0.025, 0.025, kPaint);
            }
        }
        for (size_t i = i0; i <= i1; ++i) {
            if (i == 0 || i + 1 == w.c.size()) continue;
            const double clear = w.z[i] - 1.5 - w.ground[i];
            const bool due = std::fmod(w.s[i], 30.0) < kStep && w.s[i] > 10 && w.s.back() - w.s[i] > 10;
            if (due && clear > 2.0)
                structures::pier(m, w.c[i], {w.n[i][1], -w.n[i][0]}, hw * 0.7, w.ground[i] - w.drop[i] - 0.5, w.z[i] - 1.5, close);
        }
    }
    if (tr) {  // paved strip with the rails in it
        const double hw = spread + 1.25, h = 0.075;
        fences::sweep(m, "stone#setts", p, {{hw + 0.12, -0.25}, {hw, h}, {-hw, h}, {-hw - 0.12, -0.25}}, {0.62f, 0.60f, 0.57f}, false);
    } else {   // one bed for all tracks of the way
        const double top = kFoot - 0.095, hw = spread + 1.75, foot = w.bridge ? 0.09 : -0.35, out = w.bridge ? hw + 0.7 : hw + 1.1;
        std::vector<Pt> sec{{out, foot}, {hw + 0.05, top - 0.03}, {hw - 0.12, top + 0.03}};
        if (close)  // the ballast lies a little lower between the rails than at the ends of the sleepers
            for (int t = w.tracks - 1; t >= 0; --t) { const double o = offsetOf(w, t); sec.insert(sec.end(), {{o + 1.25, top}, {o + 0.55, top - 0.02}, {o - 0.55, top - 0.02}, {o - 1.25, top}}); }
        sec.insert(sec.end(), {{-hw + 0.12, top + 0.03}, {-hw - 0.05, top - 0.03}, {-out, foot}});
        fences::Path bed = p;
        if (close && p.s.back() - p.s.front() > 2 && !w.bridge) {  // the shoulders waver a little
            const fences::Path fine = p;
            bed = {};
            const int n = int(std::ceil((p.s.back() - p.s.front()) / 1.5));
            for (int i = 0; i <= n; ++i) {
                const double s = p.s.front() + (p.s.back() - p.s.front()) * i / n;
                fences::Path q = fences::cut(fine, s, p.s.back() + 0.01);
                const double k = i == 0 || i == n ? 1 : 1 + 0.02 * std::sin(s * 2.1) + 0.015 * std::sin(s * 4.7);
                bed.c.push_back(q.c[0]); bed.n.push_back({q.n[0][0] * k, q.n[0][1] * k}); bed.z.push_back(q.z[0]); bed.s.push_back(s);
            }
        }
        fences::sweep(m, "gravel", bed, sec, kBallast, false);
    }
    for (int t = 0; t < w.tracks; ++t) {
        const double o = offsetOf(w, t);
        for (const double side : {1.0, -1.0}) {
            const fences::Path r = shifted(p, o + side * half, 0);
            if (!tr) { drawRail(m, shifted(r, 0, kFoot), close); continue; }
            // grooved rail: a bright head and the groove on its inner side
            fences::sweep(m, "steel", shifted(r, 0, 0.079), {{0.030, 0}, {-0.030, 0}}, kRailHead, false);
            fences::sweep(m, "steel#rust", shifted(r, -side * 0.055, 0.078), {{0.024, 0}, {-0.024, 0}}, {0.03f, 0.028f, 0.025f}, false);
        }
        if (!w.masts.empty()) wires(m, w, t, whole, w.s[i0], w.s[i1], close);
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
        const VectorFile db(ws.db());
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db.table("osm_railways");
        if (!l) {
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
            w.service = text(f.get(), "service");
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
            std::vector<Pt2> line = pointsOf(g->toLineString());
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
    }
    for (auto& [line, hw] : tunnelLines)
        for (auto& p : structures::portalsAt(line, hw, 6.4, dem, &tunnelEnds)) portals.push_back(p);
    Tracks tracks;
    for (const Way& w : ways) tracks.add(w);
    for (Way& w : ways) placeMasts(w, tracks);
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
    spec.farLevel = 15;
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
    const models::Library library = models::Library::load(o.assets / "models.json");
    spec.library = &library;
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"gravel"});
    if (!spec.textures.empty()) {
        spec.textures["concrete"] = {"roads/concrete.jpg", "roads/concrete_n.jpg", 3.0, 0.9};
        spec.textures["stone#setts"] = {"roads/setts.jpg", "roads/setts_n.jpg", 2.0, 0.85};
    }
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    spec.emit = [&](size_t i, obj::Mesh& m) {
        const Item& it = items[i];
        if (it.way < 0) return structures::portal(m, portals[it.portal]);
        const Way& w = ways[it.way];
        emitPiece(w, it.i0, it.i1, m, false);
        furnish(w, fences::path(w.c, w.z), w.s[it.i0], w.s[it.i1], m);
    };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) {
        const Item& it = items[i];
        if (it.way < 0) structures::portal(m, portals[it.portal], true);
        else emitPiece(ways[it.way], it.i0, it.i1, m, true);
    };
    std::vector<std::string> inWater(ways.size());
    if (sampler.hasWater()) {
        const Projector proj(ws);
        for (size_t i = 0; i < ways.size(); ++i) {
            const Way& w = ways[i];
            if (!w.bridge || std::none_of(w.c.begin(), w.c.end(), [&](const Pt& q) { return std::isfinite(dem.waterLevel(q[0], q[1])); })) continue;
            obj::Mesh m;
            std::vector<std::array<double, 3>> columns;
            m.columns = &columns;
            emitPiece(w, 0, w.c.size() - 1, m, false);
            inWater[i] = structures::pillarsInWater(columns, dem, proj);
        }
    }
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"railway", {{"type", "STRING"}, {"description", "OSM railway=* (rail, tram, ...), 'portal' for tunnel portals"}}},
                       {"name", {{"type", "STRING"}}},
                       {"usage", {{"type", "STRING"}}},
                       {"electrified", {{"type", "STRING"}}},
                       {"gauge", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m"}}},
                       {"tracks", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                       {"bridge", {{"type", "BOOLEAN"}}},
                       {"in_water", {{"type", "STRING"}, {"description", waterside::kInWaterMeaning}}}};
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
        if (std::vector<std::string> water; !inWater.empty()) {
            for (int r : rows) water.push_back(r < int(ways.size()) ? inWater[size_t(r)] : "");
            if (obj::anyText(water)) p["in_water"] = g.stringColumn(water);
        }
        if (obj::anyText(usages)) p["usage"] = g.stringColumn(usages);
        if (obj::anyText(el)) p["electrified"] = g.stringColumn(el);
        return p;
    };
    spec.extras = {{"ways", ways.size()}, {"bridges", bridges}, {"tunnel_portals", portals.size()},
                   {"credits", json::array({"Railways: OpenStreetMap contributors, ODbL; textures Poly Haven, CC0"})}};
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
