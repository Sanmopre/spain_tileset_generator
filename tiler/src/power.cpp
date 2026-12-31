// tiler power: overhead power lines as 3D supports and sagging conductors.
//
// Input: osm_power_lines (power=line / minor_line / overhead cable) and osm_power_supports (the tower, pole, portal and
// terminal nodes on them) of the workspace (the build step osm).
//
// Each line gets a support class from its voltage (power_layout.hpp): lattice towers with suspension insulators for
// transmission (>= 110 kV) and sub-transmission (>= 30 kV) lines, single circuit ("triangle") or double circuit
// (three arms a side, from circuits=* or cables >= 6), concrete poles with a cross-arm and pin insulators for
// distribution lines, wooden poles with one bundled cable for low voltage. Supports stand on the mapped tower and pole
// nodes (heights from height=* or the class), on the line ends, and where the mapping leaves gaps on its other vertices
// and evenly spaced. Cross-arms halve the angle of a bend. Conductors hang between the matching attachment points as
// parabolas with the class's sag, kept clear of the ground at mid-span. A support shared by several lines (a junction)
// is drawn once, by the highest-voltage line.
//
// Lattice towers hold the wires on hanging strings of insulators; where a line bends or ends, strings in line with each span
// take the pull, and a loop of wire passes below the arm. The two wires of a phase from 220 kV on have spacers.
//
// Towers, poles, insulators and fittings are models of assets/models (tools/models/power.py) with levels of detail of their own;
// the wires are drawn here, thicker from far away. Tiles as in objmesh.hpp; a table row per line.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <unordered_map>

#include "commands.hpp"
#include "common.hpp"
#include "lights.hpp"
#include "objmesh.hpp"
#include "power_layout.hpp"
#include "vectors.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using power::Class;
using Pt = power::Pt;
using obj::Rgb;
using obj::V3;

struct Line {
    std::string osmId, power, name, op;
    power::LineSpec spec;
    Class cls;
    int circuits;
    std::vector<Pt> pts;
};

struct Support {
    Pt p, across;
    double ground, H;
    int line;  // the line that draws it
    bool tagged;
};

struct Span {
    int a, b;          // supports
    Pt acA, acB;       // the cross-arm direction of this line at each end
    double groundMid;  // DEM at mid-span
    int line;
    bool pullA, pullB;  // the strings of insulators are in line with the span at that end
};

// A line at a support.
struct Hang {
    int support, line;
    Pt across;
    bool strings;       // hanging ones, drawn here
    int before, after;  // spans joined by loops of wire, or -1
};

uint64_t key(double x, double y) {
    return (uint64_t(int64_t(std::llround(x * 100))) << 32) ^ uint64_t(uint32_t(int64_t(std::llround(y * 100))));
}

constexpr Rgb kConductor = {0.36f, 0.37f, 0.38f}, kEarth = {0.30f, 0.30f, 0.31f}, kBundle = {0.03f, 0.03f, 0.03f};

// Local support frame: s across (left of travel), a along, z up from the ground.
struct Frame {
    Pt p, ac, al;
    double z0;
    V3 at(double s, double a, double z) const {
        return {p[0] + ac[0] * s + al[0] * a, p[1] + ac[1] * s + al[1] * a, z0 + z};
    }
};

double wireRadius(Class c, bool earth) {  // from far away
    if (earth) return 0.035;
    return c == Class::HV ? 0.06 : c == Class::MV ? 0.045 : c == Class::Dist ? 0.03 : 0.035;
}

}  // namespace

int runPower(const PowerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "power";
    fs::remove_all(out);

    // ---- read ----------------------------------------------------------------------------------------------------
    std::vector<Line> lines;
    std::unordered_map<uint64_t, double> supportHeight;  // mapped supports: tagged height or NaN
    {
        const VectorFile db(ws.db());
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* ll = db.table("osm_power_lines");
        if (!ll) {
            std::printf("power: no osm_power_lines layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        for (auto& f : *ll) {
            OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbLineString) continue;
            Line l;
            l.osmId = text(f.get(), "osm_id");
            l.power = text(f.get(), "power");
            l.name = text(f.get(), "name");
            l.op = text(f.get(), "operator");
            l.spec = {l.power, number(f.get(), "voltage"), number(f.get(), "cables"), number(f.get(), "circuits")};
            l.cls = power::classify(l.spec);
            l.circuits = power::circuitsOf(l.spec, l.cls);
            const OGRLineString* ls = g->toLineString();
            for (int i = 0; i < ls->getNumPoints(); ++i) {
                const Pt p{ls->getX(i), ls->getY(i)};
                if (l.pts.empty() || std::hypot(p[0] - l.pts.back()[0], p[1] - l.pts.back()[1]) > 0.5) l.pts.push_back(p);
            }
            if (l.pts.size() >= 2) lines.push_back(std::move(l));
        }
        if (OGRLayer* sl = db.table("osm_power_supports"))
            for (auto& f : *sl) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
                const double h = number(f.get(), "height");
                supportHeight[key(g->toPoint()->getX(), g->toPoint()->getY())] = h >= 4 && h <= 150 ? h : NAN;
            }
    }
    if (lines.empty()) {
        std::printf("power: no overhead power lines in the workspace, layer not written\n");
        return 0;
    }
    // the highest voltage first: it draws the supports lines share
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return int(a.cls) < int(b.cls); });

    // ---- plan supports and spans ---------------------------------------------------------------------------------
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    std::vector<Support> supports;
    std::vector<Span> spans;
    std::vector<Hang> hangs;
    std::unordered_map<uint64_t, int> supportAt;
    size_t outside = 0, mapped = 0;
    std::array<size_t, 4> perClass{};
    auto inAoi = [&](Pt p) {
        double lon = p[0], lat = p[1];
        return proj.toGeo(lon, lat) && ws.aoiBuffered.contains(lon, lat);
    };
    for (int li = 0; li < int(lines.size()); ++li) {
        const Line& l = lines[li];
        std::vector<char> tagged(l.pts.size());
        for (size_t i = 0; i < l.pts.size(); ++i) tagged[i] = supportHeight.count(key(l.pts[i][0], l.pts[i][1])) ? 1 : 0;
        const auto plan = power::planSupports(l.pts, tagged, l.cls);
        int prev = -1, prevHang = -1;
        bool prevPull = false;
        Pt prevAc{};
        for (size_t pi = 0; pi < plan.size(); ++pi) {
            const auto& s = plan[pi];
            // a bend or an end of the line
            bool pull = pi == 0 || pi + 1 == plan.size();
            if (!pull) {
                const Pt u{s.p[0] - plan[pi - 1].p[0], s.p[1] - plan[pi - 1].p[1]}, v{plan[pi + 1].p[0] - s.p[0], plan[pi + 1].p[1] - s.p[1]};
                pull = std::abs(std::atan2(u[0] * v[1] - u[1] * v[0], u[0] * v[0] + u[1] * v[1])) > 10 * kDeg;
            }
            pull = pull && power::lattice(l.cls);
            const uint64_t k = key(s.p[0], s.p[1]);
            int id = -1;
            if (auto it = supportAt.find(k); it != supportAt.end()) id = it->second;
            else {
                const double g = dem.ell(s.p[0], s.p[1]);
                if (std::isfinite(g) && inAoi(s.p)) {
                    double H = power::defaultHeight(l.cls, l.spec.voltage);
                    if (s.tagged)
                        if (auto h = supportHeight.find(k); h != supportHeight.end() && std::isfinite(h->second)) H = h->second;
                    id = int(supports.size());
                    supports.push_back({s.p, s.across, g, H, li, s.tagged});
                    supportAt[k] = id;
                    ++perClass[int(l.cls)];
                    if (s.tagged) ++mapped;
                } else {
                    ++outside;
                }
            }
            int span = -1;
            if (id >= 0 && prev >= 0 && id != prev) {
                const Pt a = supports[prev].p, b = supports[id].p;
                const double gm = dem.ell((a[0] + b[0]) / 2, (a[1] + b[1]) / 2);
                span = int(spans.size());
                spans.push_back({prev, id, prevAc, s.across, gm, li, prevPull, pull});
            }
            if (id >= 0) {
                if (prevHang >= 0 && span >= 0) hangs[size_t(prevHang)].after = span;
                // (a line that ends at another line's support uses its strings)
                const bool first = std::none_of(hangs.begin(), hangs.end(), [&](const Hang& h) { return h.support == id && lines[size_t(h.line)].cls == l.cls; });
                hangs.push_back({id, li, s.across, power::lattice(l.cls) && !pull && first, pull ? span : -1, -1});
            }
            prevHang = id >= 0 && pull ? int(hangs.size()) - 1 : -1;
            prev = id;
            prevPull = pull;
            prevAc = s.across;
        }
    }
    if (supports.empty()) {
        std::printf("power: no supports inside the AOI, layer not written\n");
        return 0;
    }

    // ---- geometry ------------------------------------------------------------------------------------------------
    auto layoutAt = [&](const Support& s, const Line& l) {
        // a line hanging from another line's support uses its own arm layout at that support's height
        const Line& owner = lines[size_t(s.line)];
        const double H = owner.cls == l.cls ? s.H : power::defaultHeight(l.cls, l.spec.voltage);
        return power::layout(l.cls, l.circuits, H);
    };
    // the wire w of a span: its points, and which way it leaves each end
    struct Wire {
        std::vector<V3> pts;
        std::vector<Pt> swing;  // of each point: metres below the straight line between the ends, the span's own moment (0..1)
        V3 dirA, dirB;  // unit, away from the support
        bool earth;
    };
    auto wireOf = [&](const Span& sp, size_t w, int segs) {
        const Line& l = lines[size_t(sp.line)];
        const Support &A = supports[size_t(sp.a)], &B = supports[size_t(sp.b)];
        const power::Layout LA = layoutAt(A, l), LB = layoutAt(B, l);
        Wire r;
        if (w >= LA.wires.size() || w >= LB.wires.size()) return r;
        const Frame FA{A.p, sp.acA, {sp.acA[1], -sp.acA[0]}, A.ground}, FB{B.p, sp.acB, {sp.acB[1], -sp.acB[0]}, B.ground};
        const auto &wa = LA.wires[w], &wb = LB.wires[w];
        r.earth = wa.earth;
        const bool pullA = sp.pullA && !wa.earth, pullB = sp.pullB && !wa.earth;
        V3 pa = FA.at(wa.x, 0, wa.z + (pullA ? LA.insulator - 0.12 : 0)), pb = FB.at(wb.x, 0, wb.z + (pullB ? LB.insulator - 0.12 : 0));
        const double len = std::hypot(pb[0] - pa[0], pb[1] - pa[1]);
        const double ground = std::isfinite(sp.groundMid) ? sp.groundMid : (A.ground + B.ground) / 2;
        const double s = power::sag(l.cls, len, (pa[2] + pb[2]) / 2 - ground);
        r.dirA = obj::unit({pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] - 4 * s});
        r.dirB = obj::unit({pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2] - 4 * s});
        if (pullA) pa = obj::add(pa, obj::mul(r.dirA, LA.insulator));
        if (pullB) pb = obj::add(pb, obj::mul(r.dirB, LB.insulator));
        // from the place of the span, whole metres: the same in both levels and in every tile
        const double moment = std::fmod(std::floor(std::fabs(A.p[0] + B.p[0])) * 0.137 + std::floor(std::fabs(A.p[1] + B.p[1])) * 0.071, 1.0);
        for (int k = 0; k <= segs; ++k) {
            const double t = double(k) / segs;
            r.pts.push_back({pa[0] + (pb[0] - pa[0]) * t, pa[1] + (pb[1] - pa[1]) * t, power::sagZ(pa[2], pb[2], s, t)});
            r.swing.push_back({4 * s * t * (1 - t), moment});
        }
        return r;
    };
    // What sits on a wire swings with it: its size, a hair more than 1, carries the numbers of its point (motion "on_wire")
    auto carried = [](const Wire& w, int k) {
        const Pt& s = w.swing[size_t(k)];
        return std::array<float, 3>{float(1 + s[0] * 0.001), float(1 + s[1] * 0.01), 1.0f};
    };
    auto twin = [](const Line& l) { return l.cls == Class::HV && power::defaultHeight(l.cls, l.spec.voltage) >= 36; };
    const lights::Obstacles obstacles(ws);
    auto lit = [&](const Support& s) {
        const Class c = lines[size_t(s.line)].cls;
        return power::lattice(c) && (obstacles.lit(s.p, s.H) || (c == Class::HV && obstacles.nearRunway(s.p, 4000)));
    };
    auto wires = [&](size_t i, obj::Mesh& m, bool close) {
        if (i < supports.size()) return;
        i -= supports.size();
        if (i < spans.size()) {
            const Span& sp = spans[i];
            const Line& l = lines[size_t(sp.line)];
            const Pt a = supports[size_t(sp.a)].p, b = supports[size_t(sp.b)].p;
            const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
            const int segs = close ? std::clamp(int(len / 9.0), 8, 48) : std::clamp(int(len / 25.0), 6, 20);
            const Pt side{(b[1] - a[1]) / len, (a[0] - b[0]) / len};
            for (size_t w = 0;; ++w) {
                const Wire line = wireOf(sp, w, segs);
                if (line.pts.empty()) break;
                const char* mat = line.earth ? "steel#wire" : l.cls == Class::LV ? "rubber#wire" : "aluminium#wire";
                const Rgb& c = line.earth ? kEarth : l.cls == Class::LV ? kBundle : kConductor;
                if (!close) { m.tube(mat, line.pts, wireRadius(l.cls, line.earth), c, 3, &line.swing); continue; }
                if (twin(l) && !line.earth)
                    for (double k : {-0.2, 0.2}) {
                        std::vector<V3> p = line.pts;
                        for (V3& q : p) q = {q[0] + side[0] * k, q[1] + side[1] * k, q[2]};
                        m.tube(mat, p, 0.02, c, 5, &line.swing);
                    }
                else m.tube(mat, line.pts, line.earth ? 0.014 : l.cls == Class::LV ? 0.025 : l.cls == Class::Dist ? 0.012 : 0.022, c, 5, &line.swing);
            }
            return;
        }
        // loops of wire below the arm
        const Hang& h = hangs[i - spans.size()];
        if (h.before < 0 || h.after < 0) return;
        const Line& l = lines[size_t(h.line)];
        const double drop = layoutAt(supports[size_t(h.support)], l).insulator * 0.9;
        for (size_t w = 0;; ++w) {
            const Wire a = wireOf(spans[size_t(h.before)], w, 1), b = wireOf(spans[size_t(h.after)], w, 1);
            if (a.pts.empty() || b.pts.empty()) break;
            if (a.earth) continue;
            const V3 p = a.pts.back(), q = b.pts.front();
            const int n = close ? 10 : 4;
            std::vector<V3> loop;
            for (int k = 0; k <= n; ++k) {
                const double t = double(k) / n;
                loop.push_back({p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t, power::sagZ(p[2], q[2], drop, t)});
            }
            if (close) m.tube("aluminium", loop, 0.022, kConductor, 5);
            else m.tube("aluminium", loop, wireRadius(l.cls, false), kConductor);
        }
    };
    auto fittings = [&](size_t i, obj::Mesh& m) {
        if (i < supports.size()) {
            const Support& s = supports[i];
            const Line& l = lines[size_t(s.line)];
            const V3 foot{s.p[0], s.p[1], s.ground};
            const Pt al{s.across[1], -s.across[0]};
            const float k = float(s.H / (l.cls == Class::HV ? 36.0 : l.cls == Class::MV ? 22.0 : l.cls == Class::Dist ? 12.0 : 8.0));
            if (power::lattice(l.cls)) m.model(std::string(l.cls == Class::HV ? "tower_hv_" : "tower_mv_") + (l.circuits >= 2 ? "2" : "1"), foot, al, {k, k, k});
            else {
                const bool concrete = l.cls == Class::Dist;
                m.model(concrete ? "pole_concrete" : "pole_timber", foot, al, {1, k, 1});
                m.model(concrete ? "pole_concrete_head" : "pole_timber_head", {foot[0], foot[1], foot[2] + s.H - (concrete ? 1.0 : 0.5)}, al);
            }
            return;
        }
        i -= supports.size();
        if (i >= spans.size()) {
            const Hang& h = hangs[i - spans.size()];
            if (!h.strings) return;
            const Support& s = supports[size_t(h.support)];
            const Line& l = lines[size_t(h.line)];
            const power::Layout L = layoutAt(s, l);
            const Pt al{h.across[1], -h.across[0]};
            const Frame F{s.p, h.across, al, s.ground};
            const bool hv = l.cls == Class::HV;
            for (const auto& w : L.wires) {
                if (w.earth) continue;
                m.model(hv ? "string_hv" : "string_mv", F.at(w.x, 0, w.z), al, {1, float(L.insulator / (hv ? 2.7 : 1.4)), 1});
                if (twin(l)) m.model("wire_spacer", F.at(w.x, 0, w.z), al);
            }
            return;
        }
        const Span& sp = spans[i];
        const Line& l = lines[size_t(sp.line)];
        if (!power::lattice(l.cls)) return;
        const Support &A = supports[size_t(sp.a)], &B = supports[size_t(sp.b)];
        const double len = std::hypot(B.p[0] - A.p[0], B.p[1] - A.p[1]);
        const Pt along{(B.p[0] - A.p[0]) / len, (B.p[1] - A.p[1]) / len}, side{along[1], -along[0]};
        const bool hv = l.cls == Class::HV, two = twin(l);
        for (size_t w = 0;; ++w) {
            const int n = std::max(2, int(std::round(len / 55.0)));
            const Wire line = wireOf(sp, w, n);
            if (line.pts.empty()) break;
            if (line.earth) {  // balls that pilots see
                if (lit(A) || lit(B))
                    for (int k = 1; k < n; ++k) m.model("wire_ball", line.pts[size_t(k)], along, carried(line, k));
                continue;
            }
            for (bool atA : {true, false}) {
                const V3 &end = atA ? line.pts.front() : line.pts.back(), &dir = atA ? line.dirA : line.dirB;
                const double ins = layoutAt(atA ? A : B, l).insulator;
                if (atA ? sp.pullA : sp.pullB) {
                    m.modelAlong(hv ? "strain_hv" : "strain_mv", end, obj::mul(dir, -1), {0, 0, 1}, {1, float(ins / (hv ? 2.7 : 1.4)), 1});
                    if (two) m.modelAlong("wire_spacer", end, {0, 0, 1}, dir);
                }
                const V3 at = obj::add(end, obj::mul(dir, 1.4));
                for (double k : two ? std::vector<double>{-0.2, 0.2} : std::vector<double>{0.0})
                    m.modelAlong("wire_damper", {at[0] + side[0] * k, at[1] + side[1] * k, at[2]}, {0, 0, 1}, dir);
            }
            if (two)
                for (int k = 1; k < n; ++k) m.model("wire_spacer", line.pts[size_t(k)], along, carried(line, k));
        }
    };

    // ---- layer ---------------------------------------------------------------------------------------------------
    const models::Library library = models::Library::load(o.assets / "models.json");
    obj::LayerSpec spec;
    spec.layer = "power";
    spec.schemaId = "power";
    spec.className = spec.label = "power_line";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.library = &library;
    spec.items = supports.size() + spans.size() + hangs.size();
    spec.anchor = [&](size_t i) {
        if (i < supports.size()) return supports[i].p;
        i -= supports.size();
        if (i >= spans.size()) return supports[size_t(hangs[i - spans.size()].support)].p;
        const Pt a = supports[size_t(spans[i].a)].p, b = supports[size_t(spans[i].b)].p;
        return Pt{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2};
    };
    spec.featureOf = [&](size_t i) {
        return i < supports.size() ? supports[i].line : i < supports.size() + spans.size() ? spans[i - supports.size()].line : hangs[i - supports.size() - spans.size()].line;
    };
    spec.emit = [&](size_t i, obj::Mesh& m) { fittings(i, m); wires(i, m, false); };
    spec.emitDetail = [&](size_t i, obj::Mesh& m) { wires(i, m, true); };
    spec.detailError = 1.4;  // to ~60 m
    spec.detailReplaces = true;
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"power", {{"type", "STRING"}, {"description", "line, minor_line or cable (OSM power=*)"}}},
                       {"voltage", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}, {"description", "highest voltage, V"}}},
                       {"circuits", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "circuits drawn"}}},
                       {"support_class", {{"type", "STRING"}, {"description", "transmission, subtransmission, distribution or low_voltage"}}},
                       {"name", {{"type", "STRING"}}},
                       {"operator", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, names, ops, classes;
        std::vector<float> volts, circuits;
        for (int li : rows) {
            const Line& l = lines[size_t(li)];
            ids.push_back(l.osmId);
            kinds.push_back(l.power);
            names.push_back(l.name);
            ops.push_back(l.op);
            classes.push_back(power::className(l.cls));
            volts.push_back(std::isfinite(l.spec.voltage) ? float(l.spec.voltage) : -1.f);
            circuits.push_back(float(l.circuits));
        }
        json props = {{"osm_id", g.stringColumn(ids)}, {"power", g.stringColumn(kinds)}, {"voltage", g.floatColumn(volts)},
                      {"circuits", g.floatColumn(circuits)}, {"support_class", g.stringColumn(classes)}};
        if (obj::anyText(names)) props["name"] = g.stringColumn(names);
        if (obj::anyText(ops)) props["operator"] = g.stringColumn(ops);
        return props;
    };
    // warning lights on the tall towers, and on every transmission tower within 4 km of a runway (its wires are hard to
    // see): on the peak, and on the legs half-way up
    size_t warned = 0;
    for (const Support& s : supports) {
        if (!lit(s)) continue;
        ++warned;
        const double half = std::max(0.6, 0.032 * s.H);  // of the body above the waist (tools/models/power.py)
        lights::warningLamps(spec.lamps, "power_line", s.H, false, [&](double z) {
            const Pt al{s.across[1], -s.across[0]};
            std::vector<V3> at;
            if (z >= s.H) at.push_back({s.p[0], s.p[1], s.ground + s.H + 0.2});
            else {
                const auto L = power::layout(lines[s.line].cls, lines[s.line].circuits, s.H);
                const double base = std::max(1.2, (lines[s.line].cls == Class::HV ? 0.11 : 0.10) * s.H),
                             waist = std::max(2.0, L.arms.front().z - 2.0),
                             w = (z < waist ? base + (half - base) * z / waist : half) + 0.15;
                for (double k : {1.0, -1.0})
                    at.push_back({s.p[0] + k * w * (s.across[0] + al[0]), s.p[1] + k * w * (s.across[1] + al[1]), s.ground + z});
            }
            return at;
        });
    }
    spec.extras = {{"material", "power"}, {"lines", lines.size()}, {"supports", supports.size()}, {"spans", spans.size()}, {"warning_lit", warned},
                   {"credits", json::array({"Power lines: OpenStreetMap contributors, ODbL"})}};
    const auto made = obj::writeLayer(ws, o.out, spec);
    std::printf("power: %zu lines, %zu supports (%zu mapped, %zu added; transmission %zu, subtransmission %zu, "
                "distribution %zu, low voltage %zu), %zu spans, %zu outside the AOI; %zu tiles, %.2f M triangles; %.1fs\n",
                lines.size(), supports.size(), mapped, supports.size() - mapped, perClass[0], perClass[1], perClass[2],
                perClass[3], spans.size(), outside, made.tiles, made.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
