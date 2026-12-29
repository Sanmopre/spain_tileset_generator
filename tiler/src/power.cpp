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
// Tiles: one level of content tiles (level 15), each under a contentless parent whose geometric error sets the view
// distance (as furniture). Geometry is vertex coloured, one material; EXT_mesh_features + EXT_structural_metadata give
// every triangle its line's OSM properties.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <unordered_map>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "lights.hpp"
#include "power_layout.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using power::Class;
using Pt = power::Pt;
using V3 = std::array<double, 3>;  // workspace CRS x, y and ellipsoidal height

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
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : NAN;
}
uint64_t key(double x, double y) {
    return (uint64_t(int64_t(std::llround(x * 100))) << 32) ^ uint64_t(uint32_t(int64_t(std::llround(y * 100))));
}

// --- mesh in workspace coordinates ---------------------------------------------------------------------------------
using Rgb = std::array<float, 3>;
const Rgb kSteel = {0.50f, 0.52f, 0.53f}, kConcrete = {0.60f, 0.58f, 0.54f}, kWood = {0.33f, 0.25f, 0.17f},
          kGlass = {0.22f, 0.32f, 0.30f}, kPorcelain = {0.55f, 0.36f, 0.24f}, kConductor = {0.40f, 0.41f, 0.42f},
          kEarth = {0.30f, 0.30f, 0.31f}, kBundle = {0.06f, 0.06f, 0.06f};

V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 crs(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 unitv(const V3& a) {
    const double n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return n > 0 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 1};
}

struct Mesh {
    std::vector<V3> pos, nrm;
    std::vector<Rgb> col;
    std::vector<float> fid;
    std::vector<uint32_t> idx;
    float feature = 0;
    uint32_t vert(const V3& p, const V3& n, const Rgb& c) {
        pos.push_back(p); nrm.push_back(n); col.push_back(c); fid.push_back(feature);
        return uint32_t(pos.size() - 1);
    }
    // Square-section bar from a to b, half-thickness ta at a and tb at b (side faces only).
    void beam(const V3& a, const V3& b, double ta, double tb, const Rgb& c) {
        const V3 d = unitv(sub(b, a));
        const V3 ref = std::abs(d[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
        const V3 u = unitv(crs(d, ref)), v = crs(d, u);
        const double su[4] = {1, -1, -1, 1}, sv[4] = {1, 1, -1, -1};
        for (int f = 0; f < 4; ++f) {
            const int g = (f + 1) % 4;
            auto corner = [&](const V3& o, double t, int k) {
                return V3{o[0] + (u[0] * su[k] + v[0] * sv[k]) * t, o[1] + (u[1] * su[k] + v[1] * sv[k]) * t,
                          o[2] + (u[2] * su[k] + v[2] * sv[k]) * t};
            };
            const V3 n = unitv({u[0] * (su[f] + su[g]) + v[0] * (sv[f] + sv[g]), u[1] * (su[f] + su[g]) + v[1] * (sv[f] + sv[g]),
                              u[2] * (su[f] + su[g]) + v[2] * (sv[f] + sv[g])});
            const uint32_t i0 = vert(corner(a, ta, f), n, c), i1 = vert(corner(a, ta, g), n, c),
                           i2 = vert(corner(b, tb, g), n, c), i3 = vert(corner(b, tb, f), n, c);
            idx.insert(idx.end(), {i0, i1, i2, i0, i2, i3});
        }
    }
    // Three-sided tube along a polyline (conductors).
    void tube(const std::vector<V3>& line, double r, const Rgb& c) {
        const size_t n = line.size();
        if (n < 2) return;
        const uint32_t base = uint32_t(pos.size());
        for (size_t i = 0; i < n; ++i) {
            const V3 d = unitv(sub(line[std::min(i + 1, n - 1)], line[i == 0 ? 0 : i - 1]));
            const V3 u = unitv(crs(d, {0, 0, 1})), v = crs(u, d);
            for (int k = 0; k < 3; ++k) {
                const double a = k * 2.0943951023931953 + 1.5707963267948966;
                const V3 o = {u[0] * std::cos(a) + v[0] * std::sin(a), u[1] * std::cos(a) + v[1] * std::sin(a),
                              u[2] * std::cos(a) + v[2] * std::sin(a)};
                vert({line[i][0] + o[0] * r, line[i][1] + o[1] * r, line[i][2] + o[2] * r}, o, c);
            }
        }
        for (uint32_t i = 0; i + 1 < n; ++i)
            for (uint32_t k = 0; k < 3; ++k) {
                const uint32_t a0 = base + i * 3 + k, a1 = base + i * 3 + (k + 1) % 3, b0 = a0 + 3, b1 = a1 + 3;
                idx.insert(idx.end(), {a0, a1, b1, a0, b1, b0});
            }
    }
};

// Local support frame: s across (left of travel), a along, z up from the ground.
struct Frame {
    Pt p, ac, al;
    double z0;
    V3 at(double s, double a, double z) const {
        return {p[0] + ac[0] * s + al[0] * a, p[1] + ac[1] * s + al[1] * a, z0 + z};
    }
};

void latticeTower(Mesh& m, const Frame& F, const power::Layout& L, Class c, double H) {
    const double bw = std::max(1.2, (c == Class::HV ? 0.11 : 0.10) * H);  // half-width at the base
    const double tw = std::max(0.6, 0.032 * H);                             // ... above the waist
    const double zw = std::max(2.0, L.arms.front().z - 2.0);              // the waist, below the lowest arm
    auto hw = [&](double z) { return z < zw ? bw + (tw - bw) * z / zw : tw; };
    const double leg = c == Class::HV ? 0.13 : 0.09, brace = c == Class::HV ? 0.05 : 0.04;

    std::vector<double> zs = {0.0};
    for (double z = 0; z < zw;) {
        z += std::max(1.5, 1.5 * hw(z));
        if (z < zw - 0.8) zs.push_back(z);
        else break;
    }
    zs.push_back(zw);
    for (auto& a : L.arms) zs.push_back(a.z);
    for (auto& a : L.arms) zs.push_back(a.z + std::clamp(0.12 * std::max(a.reachL, a.reachR), 1.0, 2.6));
    zs.push_back(L.bodyTop);
    std::sort(zs.begin(), zs.end());
    std::vector<double> lv;
    for (double z : zs)
        if (z <= L.bodyTop + 1e-6 && (lv.empty() || z - lv.back() > 0.7)) lv.push_back(z);
    if (lv.back() < L.bodyTop - 1e-6) lv.back() = L.bodyTop;

    const double cs[4] = {1, -1, -1, 1}, ca[4] = {1, 1, -1, -1};
    auto corner = [&](int k, double z) { return F.at(cs[k] * hw(z), ca[k] * hw(z), z); };
    for (size_t i = 0; i + 1 < lv.size(); ++i) {
        const double z1 = lv[i], z2 = lv[i + 1];
        for (int k = 0; k < 4; ++k) {
            const int k2 = (k + 1) % 4;
            m.beam(corner(k, z1), corner(k, z2), leg, leg, kSteel);
            m.beam(corner(k, z2), corner(k2, z2), brace, brace, kSteel);
            if (i % 2 == 0) m.beam(corner(k, z1), corner(k2, z2), brace, brace, kSteel);
            else m.beam(corner(k2, z1), corner(k, z2), brace, brace, kSteel);
        }
    }
    // peak for the earth wire
    for (int k = 0; k < 4; ++k) m.beam(corner(k, L.bodyTop), F.at(0, 0, H), brace * 1.4, brace, kSteel);
    // arms: a truss of two lower and two upper chords converging on the tip
    for (auto& a : L.arms) {
        const double depth = std::clamp(0.12 * std::max(a.reachL, a.reachR), 1.0, 2.6);
        for (double side : {1.0, -1.0}) {
            const double r = side > 0 ? a.reachL : a.reachR;
            if (r <= 0) continue;
            const double h0 = hw(a.z), h1 = hw(a.z + depth);
            const V3 tip = F.at(side * r, 0, a.z);
            for (double sa : {1.0, -1.0}) {
                m.beam(F.at(side * h0, sa * h0, a.z), tip, brace * 1.6, brace, kSteel);
                m.beam(F.at(side * h1, sa * h1, a.z + depth), tip, brace * 1.6, brace, kSteel);
            }
        }
    }
    // suspension insulator strings
    const double ins = c == Class::HV ? 0.14 : 0.10;
    for (auto& w : L.wires)
        if (!w.earth) m.beam(F.at(w.x, 0, w.z + L.insulator), F.at(w.x, 0, w.z), ins, ins, kGlass);
}

void pole(Mesh& m, const Frame& F, const power::Layout& L, Class c, double H) {
    if (c == Class::Dist) {
        m.beam(F.at(0, 0, 0), F.at(0, 0, H), 0.20, 0.10, kConcrete);
        const auto& a = L.arms.front();
        m.beam(F.at(a.reachL, 0, a.z), F.at(-a.reachR, 0, a.z), 0.06, 0.06, kSteel);
        for (auto& w : L.wires) {
            const double z0 = w.x == 0 ? H : a.z + 0.06;
            m.beam(F.at(w.x, 0, z0), F.at(w.x, 0, w.z), 0.07, 0.05, kPorcelain);
        }
    } else {
        m.beam(F.at(0, 0, 0), F.at(0, 0, H), 0.14, 0.09, kWood);
        for (auto& w : L.wires) m.beam(F.at(0, 0, w.z), F.at(w.x, 0, w.z), 0.03, 0.03, kSteel);
    }
}

double wireRadius(Class c, bool earth) {
    if (earth) return 0.04;
    return c == Class::HV ? 0.07 : c == Class::MV ? 0.05 : c == Class::Dist ? 0.03 : 0.035;
}

struct TileOut {
    std::vector<uint8_t> glb;
    Region region;
    size_t tris = 0;
};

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
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* ll = db->GetLayerByName("osm_power_lines");
        if (!ll) {
            GDALClose(db);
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
        if (OGRLayer* sl = db->GetLayerByName("osm_power_supports"))
            for (auto& f : *sl) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
                const double h = number(f.get(), "height");
                supportHeight[key(g->toPoint()->getX(), g->toPoint()->getY())] = h >= 4 && h <= 150 ? h : NAN;
            }
        GDALClose(db);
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
        int prev = -1;
        Pt prevAc{};
        for (const auto& s : plan) {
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
            if (id >= 0 && prev >= 0 && id != prev) {
                const Pt a = supports[prev].p, b = supports[id].p;
                const double gm = dem.ell((a[0] + b[0]) / 2, (a[1] + b[1]) / 2);
                spans.push_back({prev, id, prevAc, s.across, gm, li});
            }
            prev = id;
            prevAc = s.across;
        }
    }
    if (supports.empty()) {
        std::printf("power: no supports inside the AOI, layer not written\n");
        return 0;
    }

    // ---- content tiles -------------------------------------------------------------------------------------------
    std::map<TileId, std::pair<std::vector<int>, std::vector<int>>> tiles;  // supports, spans
    auto tileOf = [&](Pt p) {
        double lon = p[0], lat = p[1];
        proj.toGeo(lon, lat);
        return tileAt(o.contentLevel, lon, lat);
    };
    for (int i = 0; i < int(supports.size()); ++i) tiles[tileOf(supports[i].p)].first.push_back(i);
    for (int i = 0; i < int(spans.size()); ++i) {
        const Pt a = supports[spans[i].a].p, b = supports[spans[i].b].p;
        tiles[tileOf({(a[0] + b[0]) / 2, (a[1] + b[1]) / 2})].second.push_back(i);
    }
    std::vector<std::pair<TileId, std::pair<std::vector<int>, std::vector<int>>>> jobs(tiles.begin(), tiles.end());
    std::vector<TileOut> results(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned t = 0; t < threads; ++t) projs.push_back(std::make_unique<Projector>(ws));

    auto layoutAt = [&](const Support& s, const Line& l) {
        // a line hanging from another line's support uses its own arm layout at that support's height
        const Line& owner = lines[s.line];
        const double H = owner.cls == l.cls ? s.H : power::defaultHeight(l.cls, l.spec.voltage);
        return std::pair{power::layout(l.cls, l.circuits, H), H};
    };

    parallelFor(jobs.size(), threads, [&](size_t ji, unsigned t) {
        const Projector& pj = *projs[t];
        const auto& [id, content] = jobs[ji];
        Mesh m;
        std::vector<int> rows;  // property table rows: line indices
        std::map<int, int> rowOf;
        auto feature = [&](int line) {
            auto [it, fresh] = rowOf.try_emplace(line, int(rows.size()));
            if (fresh) rows.push_back(line);
            m.feature = float(it->second);
        };
        for (int si : content.first) {
            const Support& s = supports[si];
            const Line& l = lines[s.line];
            feature(s.line);
            const Frame F{s.p, s.across, {s.across[1], -s.across[0]}, s.ground};
            const auto L = power::layout(l.cls, l.circuits, s.H);
            if (power::lattice(l.cls)) latticeTower(m, F, L, l.cls, s.H);
            else pole(m, F, L, l.cls, s.H);
        }
        for (int pi : content.second) {
            const Span& sp = spans[pi];
            const Line& l = lines[sp.line];
            const Support &A = supports[sp.a], &B = supports[sp.b];
            feature(sp.line);
            const auto [LA, HA] = layoutAt(A, l);
            const auto [LB, HB] = layoutAt(B, l);
            const Frame FA{A.p, sp.acA, {sp.acA[1], -sp.acA[0]}, A.ground}, FB{B.p, sp.acB, {sp.acB[1], -sp.acB[0]}, B.ground};
            const double len = std::hypot(B.p[0] - A.p[0], B.p[1] - A.p[1]);
            const int segs = std::clamp(int(len / 25.0), 6, 20);
            for (size_t w = 0; w < LA.wires.size() && w < LB.wires.size(); ++w) {
                const auto &wa = LA.wires[w], &wb = LB.wires[w];
                const V3 pa = FA.at(wa.x, 0, wa.z), pb = FB.at(wb.x, 0, wb.z);
                const double ground = std::isfinite(sp.groundMid) ? sp.groundMid : (A.ground + B.ground) / 2;
                const double s = power::sag(l.cls, len, (pa[2] + pb[2]) / 2 - ground);
                std::vector<V3> pts;
                for (int k = 0; k <= segs; ++k) {
                    const double tt = double(k) / segs;
                    pts.push_back({pa[0] + (pb[0] - pa[0]) * tt, pa[1] + (pb[1] - pa[1]) * tt, power::sagZ(pa[2], pb[2], s, tt)});
                }
                m.tube(pts, wireRadius(l.cls, wa.earth), wa.earth ? kEarth : l.cls == Class::LV ? kBundle : kConductor);
            }
        }
        if (m.idx.empty()) return;

        // workspace coordinates -> ECEF, relative to the tile's centre
        TileOut& r = results[ji];
        std::vector<Vec3> ecef(m.pos.size());
        double clon = 0, clat = 0, ch = 0;
        for (size_t i = 0; i < m.pos.size(); ++i) {
            double lon = m.pos[i][0], lat = m.pos[i][1];
            pj.toGeo(lon, lat);
            ecef[i] = geodeticToEcef(lon, lat, m.pos[i][2]);
            r.region.addRect({lon, lat, lon, lat});
            r.region.addHeight(m.pos[i][2]);
            clon += lon; clat += lat; ch += m.pos[i][2];
        }
        const double n = double(m.pos.size());
        const Enu f = enuFrame(clon / n, clat / n, ch / n);
        std::vector<float> pos, nr, col, fid(m.fid);
        for (size_t i = 0; i < m.pos.size(); ++i) {
            const Vec3 p = toYUp(ecef[i] - f.origin);
            const Vec3 nn = toYUp(normalize(f.east * m.nrm[i][0] + f.north * m.nrm[i][1] + f.up * m.nrm[i][2]));
            pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
            nr.insert(nr.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
            col.insert(col.end(), m.col[i].begin(), m.col[i].end());
        }
        const double padLat = 1.0 / 111320.0 * kDeg, padLon = padLat / std::cos(r.region.s);
        r.region.w -= padLon; r.region.e += padLon; r.region.s -= padLat; r.region.n += padLat;
        r.region.lo -= 1.0; r.region.hi += 1.0;
        r.tris = m.idx.size() / 3;

        GltfBuilder g;
        const int mat = g.addMaterial({{"name", "power"},
                                       {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.3}, {"roughnessFactor", 0.7}}}});
        json prim = {{"attributes", {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nr, false)},
                                     {"COLOR_0", g.addVec3(col, false)}, {"_FEATURE_ID_0", g.addScalarF(fid)}}},
                     {"indices", g.addIndices(m.idx, uint32_t(m.pos.size()))},
                     {"material", mat},
                     {"mode", 4},
                     {"extensions", {{"EXT_mesh_features", {{"featureIds", json::array({{{"featureCount", rows.size()}, {"attribute", 0},
                                                                                           {"propertyTable", 0}, {"label", "power_line"}}})}}}}}};
        g.useExtension("EXT_mesh_features");
        g.useExtension("EXT_structural_metadata");
        std::vector<std::string> ids, kinds, names, ops, classes;
        std::vector<float> volts, circuits;
        for (int li : rows) {
            const Line& l = lines[li];
            ids.push_back(l.osmId);
            kinds.push_back(l.power);
            names.push_back(l.name);
            ops.push_back(l.op);
            classes.push_back(power::className(l.cls));
            volts.push_back(std::isfinite(l.spec.voltage) ? float(l.spec.voltage) : -1.f);
            circuits.push_back(float(l.circuits));
        }
        json classProps = {{"osm_id", {{"type", "STRING"}}},
                           {"power", {{"type", "STRING"}, {"description", "line, minor_line or cable (OSM power=*)"}}},
                           {"voltage", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}, {"description", "highest voltage, V"}}},
                           {"circuits", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "circuits drawn"}}},
                           {"support_class", {{"type", "STRING"}, {"description", "transmission, subtransmission, distribution or low_voltage"}}},
                           {"name", {{"type", "STRING"}}},
                           {"operator", {{"type", "STRING"}}}};
        json props = {{"osm_id", g.stringColumn(ids)}, {"power", g.stringColumn(kinds)}, {"voltage", g.floatColumn(volts)},
                      {"circuits", g.floatColumn(circuits)}, {"support_class", g.stringColumn(classes)}};
        auto anyText = [](const std::vector<std::string>& v) {
            return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
        };
        if (anyText(names)) props["name"] = g.stringColumn(names);
        if (anyText(ops)) props["operator"] = g.stringColumn(ops);
        g.doc()["extensions"]["EXT_structural_metadata"] = {
            {"schema", {{"id", "power"}, {"classes", {{"power_line", {{"name", "Power line"}, {"properties", classProps}}}}}}},
            {"propertyTables", json::array({{{"class", "power_line"}, {"count", rows.size()}, {"properties", props}}})}};
        const int mesh = g.addMesh({{"name", "power"}, {"primitives", json::array({prim})}});
        const Vec3 c3 = toYUp(f.origin);  // positions are ECEF offsets (y-up): the node only translates
        g.addNode({{"mesh", mesh}, {"translation", {c3[0], c3[1], c3[2]}}});
        r.glb = g.toGlb();
    });

    // ---- tileset -------------------------------------------------------------------------------------------------
    Region total;
    json children = json::array();
    size_t tris = 0, written = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        TileOut& r = results[i];
        if (r.glb.empty()) continue;
        writeFile(out / (jobs[i].first.path() + ".glb"), r.glb);
        total.add(r.region);
        tris += r.tris;
        ++written;
        json leaf = {{"boundingVolume", r.region.toJson()}, {"geometricError", 0.0},
                     {"content", {{"uri", jobs[i].first.path() + ".glb"}}}};
        children.push_back({{"boundingVolume", r.region.toJson()}, {"geometricError", o.viewError},
                            {"refine", "REPLACE"}, {"children", json::array({leaf})}});
    }
    // warning lights on the tall towers, and on every transmission tower within 4 km of a runway (its wires are hard to
    // see): on the peak, and on the legs half-way up
    std::vector<lights::Lamp> lamps;
    const lights::Obstacles obstacles(ws);
    size_t lit = 0;
    for (const Support& s : supports) {
        const Class c = lines[s.line].cls;
        if (!power::lattice(c) || !(obstacles.lit(s.p, s.H) || (c == Class::HV && obstacles.nearRunway(s.p, 4000)))) continue;
        ++lit;
        const double half = std::max(0.6, 0.032 * s.H);  // of the body above the waist (latticeTower)
        lights::warningLamps(lamps, "power_line", s.H, false, [&](double z) {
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
    for (json& node : lights::writeLampTiles(ws, out, lamps, total)) children.push_back(std::move(node));
    const double rootErr = std::max(lamps.empty() ? 100.0 : 2 * lights::kLampError, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json extras = {{"layer", "power"},
                   {"material", "power"},
                   {"lines", lines.size()},
                   {"supports", supports.size()},
                   {"spans", spans.size()},
                   {"warning_lit", lit},
                   {"content_level", o.contentLevel},
                   {"view_error", o.viewError},
                   {"credits", json::array({"Power lines: OpenStreetMap contributors, ODbL; models procedural"})}};
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));
    std::printf("power: %zu lines, %zu supports (%zu mapped, %zu added; transmission %zu, subtransmission %zu, "
                "distribution %zu, low voltage %zu), %zu spans, %zu outside the AOI; %zu tiles, %.2f M triangles; %.1fs\n",
                lines.size(), supports.size(), mapped, supports.size() - mapped, perClass[0], perClass[1], perClass[2],
                perClass[3], spans.size(), outside, written, tris / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
