// tiler energy: solar fields, wind turbines and substations (OSM power=plant / generator / substation).
//
// Solar fields (plant:source / generator:source = solar, areas): rows of fixed panel tables running east-west, 4 m of
// modules tilted 25 degrees to the south on posts, 9 m apart north-south, cut to the area with a 3 m margin. A plant whose
// arrays are mapped as generator areas draws only those (no double fill); areas on a mapped building (rooftop panels)
// are left out. Plants get a perimeter fence.
// Wind turbines (generator:source=wind, points): a tapered white tower to the hub height (hub_height=*, height=* or
// 80 m), a nacelle and three blades (rotor:diameter=* or 90 m), turned to a per-turbine heading around the prevailing
// north-westerly. The tall ones (lights.hpp) carry warning lights on the nacelle.
// Substations (areas over 60 m2): a gravel pad, a perimeter fence and equipment on a grid inside: transformers and
// steel gantries.
#include <cmath>
#include <cstdio>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "lights.hpp"
#include "objmesh.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;
using Ring = std::vector<Pt>;

const Rgb kPanel = {0.035f, 0.05f, 0.11f}, kFrame = {0.62f, 0.63f, 0.64f}, kPost = {0.50f, 0.51f, 0.51f},
          kWhite = {0.86f, 0.87f, 0.87f}, kGravel = {0.48f, 0.47f, 0.44f}, kTransformer = {0.30f, 0.33f, 0.32f},
          kFence = {0.32f, 0.34f, 0.33f};

struct Area {
    std::string osmId, power, source, substation, name, op;
    double voltage = NAN, area = 0;
    std::vector<std::vector<Ring>> polys;
    Pt centre{};
    bool skip = false, fenced = false;
};
struct Turbine {
    std::string osmId, name, op;
    Pt p;
    double hub = 80, rotor = 90;
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
double number(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsDouble(i) : NAN;
}
uint32_t hash(const std::string& s) {
    uint32_t h = 2166136261u;
    for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
    return h;
}
Ring ringOf(const OGRLinearRing* r) {
    Ring out;
    for (int i = 0; i + 1 < r->getNumPoints(); ++i) out.push_back({r->getX(i), r->getY(i)});
    return out;
}

// Intervals of the horizontal line y = c inside the rings (even-odd).
std::vector<std::pair<double, double>> scanX(const std::vector<Ring>& rings, double c) {
    std::vector<double> xs;
    for (const Ring& r : rings)
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt a = r[i], b = r[(i + 1) % r.size()];
            if ((a[1] <= c) == (b[1] <= c)) continue;
            xs.push_back(a[0] + (b[0] - a[0]) * (c - a[1]) / (b[1] - a[1]));
        }
    std::sort(xs.begin(), xs.end());
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i + 1 < xs.size(); i += 2) out.push_back({xs[i], xs[i + 1]});
    return out;
}
bool inside(const std::vector<Ring>& rings, const Pt& p) {
    for (auto [a, b] : scanX(rings, p[1]))
        if (p[0] > a && p[0] < b) return true;
    return false;
}

// Area-weighted centroid of the largest polygon's outer ring (GDAL here is built without GEOS).
Pt centroidOf(const std::vector<std::vector<Ring>>& polys) {
    double best = -1;
    Pt c{};
    for (const auto& rings : polys) {
        const Ring& r = rings[0];
        double a = 0, cx = 0, cy = 0;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt p = r[i], q = r[(i + 1) % r.size()];
            const double k = (p[0] - r[0][0]) * (q[1] - r[0][1]) - (q[0] - r[0][0]) * (p[1] - r[0][1]);
            a += k;
            cx += (p[0] + q[0] - 2 * r[0][0]) * k;
            cy += (p[1] + q[1] - 2 * r[0][1]) * k;
        }
        if (std::abs(a) <= best) continue;
        best = std::abs(a);
        c = std::abs(a) > 1e-9 ? Pt{r[0][0] + cx / (3 * a), r[0][1] + cy / (3 * a)} : r[0];
    }
    return c;
}

// Rings of a GDAL polygon or multipolygon.
std::vector<std::vector<Ring>> polysOf(const OGRGeometry* g) {
    std::vector<std::vector<Ring>> out;
    auto add = [&](const OGRPolygon* p) {
        if (!p->getExteriorRing()) return;
        std::vector<Ring> rings = {ringOf(p->getExteriorRing())};
        for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(ringOf(p->getInteriorRing(i)));
        if (rings[0].size() >= 3) out.push_back(std::move(rings));
    };
    if (wkbFlatten(g->getGeometryType()) == wkbPolygon) add(g->toPolygon());
    else if (wkbFlatten(g->getGeometryType()) == wkbMultiPolygon)
        for (auto* p : *g->toMultiPolygon()) add(p);
    return out;
}

void fence(obj::Mesh& m, DemCache& dem, const Ring& r) {
    std::vector<Pt> loop(r.begin(), r.end());
    loop.push_back(r.front());
    std::vector<Pt> line;
    for (size_t i = 0; i + 1 < loop.size(); ++i) {
        const double d = std::hypot(loop[i + 1][0] - loop[i][0], loop[i + 1][1] - loop[i][1]);
        const int k = std::max(1, int(std::ceil(d / 3.0)));
        for (int j = 0; j < k; ++j)
            line.push_back({loop[i][0] + (loop[i + 1][0] - loop[i][0]) * j / k, loop[i][1] + (loop[i + 1][1] - loop[i][1]) * j / k});
    }
    line.push_back(loop.back());
    std::vector<double> lo, hi;
    for (const Pt& p : line) {
        double z = dem.ell(p[0], p[1]);
        if (!std::isfinite(z)) z = lo.empty() ? 0 : lo.back() + 0.05;
        lo.push_back(z + 0.05);
        hi.push_back(z + 2.2);
    }
    if (std::any_of(lo.begin(), lo.end(), [](double z) { return z == 0.05; })) return;
    m.wall("wire_mesh", line, lo, hi, 0.005, kFence);
    for (size_t i = 0; i < line.size(); i += 1)
        m.beam("steel", {line[i][0], line[i][1], lo[i] - 0.3}, {line[i][0], line[i][1], hi[i]}, 0.03, 0.03, kFence);
}

void solar(obj::Mesh& m, DemCache& dem, const Area& a) {
    const double pitch = 9.0, slant = 4.0, tilt = 25.0 * 3.14159265358979 / 180, low = 0.7, margin = 3.0;
    const double depth = slant * std::cos(tilt), rise = slant * std::sin(tilt), table = 24.0, gapT = 0.5;
    for (const auto& rings : a.polys) {
        double y0 = 1e18, y1 = -1e18;
        for (const Pt& p : rings[0]) { y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]); }
        for (double c = y0 + margin + depth / 2; c <= y1 - margin - depth / 2; c += pitch) {
            // the table's whole depth inside: intersect the south edge, centre and north edge scans
            auto s = scanX(rings, c - depth / 2), mid = scanX(rings, c), n = scanX(rings, c + depth / 2);
            for (auto [x0, x1] : mid) {
                for (auto* iv : {&s, &n}) {
                    bool hit = false;
                    for (auto [u0, u1] : *iv)
                        if (u1 > x0 && u0 < x1) { x0 = std::max(x0, u0); x1 = std::min(x1, u1); hit = true; break; }
                    if (!hit) x1 = x0;
                }
                x0 += margin; x1 -= margin;
                for (double t = x0; t + 6.0 <= x1; t += table + gapT) {
                    const double e = std::min(t + table, x1);
                    const double g0 = dem.ell(t, c), g1 = dem.ell(e, c);
                    if (!std::isfinite(g0) || !std::isfinite(g1)) continue;
                    const V3 sw{t, c - depth / 2, g0 + low}, se{e, c - depth / 2, g1 + low};
                    const V3 nw{t, c + depth / 2, g0 + low + rise}, ne{e, c + depth / 2, g1 + low + rise};
                    m.quad("solar_panel", sw, se, ne, nw, kPanel);   // modules, facing up and south
                    m.quad("aluminium", nw, ne, se, sw, kFrame);     // underside
                    for (double x = t + 1.0; x <= e - 0.5; x += 6.0) {
                        const double g = g0 + (g1 - g0) * (x - t) / std::max(e - t, 1e-6);
                        m.beam("steel", {x, c - depth / 2 + 0.4, g - 0.4}, {x, c - depth / 2 + 0.4, g + low + 0.2}, 0.04, 0.04, kPost);
                        m.beam("steel", {x, c + depth / 2 - 0.4, g - 0.4}, {x, c + depth / 2 - 0.4, g + low + rise - 0.25}, 0.04, 0.04, kPost);
                    }
                }
            }
        }
        if (a.fenced) fence(m, dem, rings[0]);
    }
}

double headingOf(const Turbine& t) {  // towards the wind
    return (300.0 + double(hash(t.osmId) % 41) - 20.0) * 3.14159265358979 / 180;
}

void turbine(obj::Mesh& m, DemCache& dem, const Turbine& t) {
    const double g = dem.ell(t.p[0], t.p[1]);
    if (!std::isfinite(g)) return;
    const uint32_t h = hash(t.osmId);
    const double heading = headingOf(t);
    const Pt ax{std::sin(heading), std::cos(heading)}, n{-ax[1], ax[0]};
    const double H = t.hub, R = t.rotor / 2;
    m.column("steel", {t.p[0], t.p[1], g - 1.0}, {t.p[0], t.p[1], g + H - 2.0}, std::max(1.6, H * 0.024), std::max(1.0, H * 0.015), kWhite, 12);
    // nacelle: 10 m long, its front (hub) towards the wind
    const V3 base{t.p[0] - ax[0] * 2.5, t.p[1] - ax[1] * 2.5, g + H - 2.0};
    m.box("steel", base, ax, 5.5, 1.9, 3.9, kWhite, true);
    const V3 hub{t.p[0] + ax[0] * 4.0, t.p[1] + ax[1] * 4.0, g + H};
    m.column("steel", {hub[0] - ax[0] * 1.0, hub[1] - ax[1] * 1.0, hub[2]}, {hub[0] + ax[0] * 1.6, hub[1] + ax[1] * 1.6, hub[2]}, 1.4, 0.4, kWhite, 10);
    const double phase = double((h >> 8) % 120) * 3.14159265358979 / 180;
    for (int b = 0; b < 3; ++b) {
        const double ang = phase + b * 2.0943951023931953;
        const V3 dir{n[0] * std::sin(ang), n[1] * std::sin(ang), std::cos(ang)};
        const V3 root = obj::add(hub, obj::mul(dir, 1.2)), tip = obj::add(hub, obj::mul(dir, R));
        m.beam("rubber", root, tip, 0.75, 0.12, kWhite);
    }
}

// On the back of the nacelle; above 150 m to the blades' tips, also half-way up the tower.
void turbineLamps(std::vector<lights::Lamp>& out, DemCache& dem, const Turbine& t) {
    const double g = dem.ell(t.p[0], t.p[1]), tip = t.hub + t.rotor / 2;
    if (!std::isfinite(g)) return;
    const double a = headingOf(t);
    const V3 back{t.p[0] - std::sin(a) * 6.0, t.p[1] - std::cos(a) * 6.0, g + t.hub + 2.15};
    out.push_back({back, 0.22, lights::warningTop("wind_turbine", tip)});
    out.push_back({{back[0], back[1], back[2] + 0.5}, 0.2, lights::warningDay("wind_turbine")});
    if (tip <= 150) return;
    for (int i = 0; i < 3; ++i) {
        const double b = 2.0943951023931953 * i, r = std::max(1.6, t.hub * 0.024) + 0.1;
        out.push_back({{t.p[0] + std::cos(b) * r, t.p[1] + std::sin(b) * r, g + t.hub / 2}, 0.12, lights::warningMiddle("wind_turbine")});
    }
}

void substation(obj::Mesh& m, DemCache& dem, const Area& a) {
    for (const auto& rings : a.polys) {
        double g = 0;
        int k = 0;
        for (const Pt& p : rings[0]) {
            const double z = dem.ell(p[0], p[1]);
            if (std::isfinite(z)) { g += z; ++k; }
        }
        if (!k) continue;
        g /= k;
        // gravel pad
        std::vector<std::vector<std::array<double, 2>>> poly;
        const Pt o = rings[0][0];
        for (const Ring& r : rings) {
            poly.emplace_back();
            for (const Pt& p : r) poly.back().push_back({p[0] - o[0], p[1] - o[1]});
        }
        const auto idx = mapbox::earcut<uint32_t>(poly);
        std::vector<Pt> flat;
        for (const Ring& r : rings) flat.insert(flat.end(), r.begin(), r.end());
        obj::Part& pad = m.part("gravel");
        const uint32_t base = uint32_t(pad.pos.size());
        for (const Pt& p : flat) m.vert(pad, {p[0], p[1], g + 0.08}, {0, 0, 1}, kGravel);
        for (size_t i = 0; i + 2 < idx.size() + 0; i += 3) {
            const Pt& p0 = flat[idx[i]];
            const Pt& p1 = flat[idx[i + 1]];
            const Pt& p2 = flat[idx[i + 2]];
            const double cr = (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p1[1] - p0[1]) * (p2[0] - p0[0]);
            if (cr >= 0) pad.idx.insert(pad.idx.end(), {base + idx[i], base + idx[i + 1], base + idx[i + 2]});
            else pad.idx.insert(pad.idx.end(), {base + idx[i], base + idx[i + 2], base + idx[i + 1]});
        }
        fence(m, dem, rings[0]);
        // equipment on a grid
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (const Pt& p : rings[0]) { x0 = std::min(x0, p[0]); x1 = std::max(x1, p[0]); y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]); }
        const bool high = std::isfinite(a.voltage) && a.voltage >= 45000;
        const double step = high ? 16.0 : 9.0;
        int n = 0;
        for (double y = y0 + 5; y <= y1 - 5; y += step)
            for (double x = x0 + 5; x <= x1 - 5; x += step) {
                if (!inside(rings, {x, y}) || !inside(rings, {x + 4, y}) || !inside(rings, {x - 4, y}) ||
                    !inside(rings, {x, y + 4}) || !inside(rings, {x, y - 4}))
                    continue;
                const uint32_t hh = hash(a.osmId) + uint32_t(n++) * 2654435761u;
                if (high && (hh >> 7) % 3 != 0) {
                    // gantry: two columns and a cross beam, with insulators hanging
                    const double H = 11.0;
                    for (double s : {-5.0, 5.0}) m.beam("steel", {x + s, y, g - 0.5}, {x + s, y, g + H}, 0.25, 0.18, kPost);
                    m.beam("steel", {x - 5.6, y, g + H - 0.4}, {x + 5.6, y, g + H - 0.4}, 0.3, 0.3, kPost);
                    for (double s : {-3.0, 0.0, 3.0}) m.beam("porcelain", {x + s, y, g + H - 0.7}, {x + s, y, g + H - 2.4}, 0.12, 0.12, {0.55f, 0.36f, 0.24f});
                } else {
                    const double hs = high ? 1.4 : 1.0;
                    m.box("steel", {x, y, g}, {1, 0}, 2.2 * hs, 1.5 * hs, 2.6 * hs, kTransformer);
                    for (double s : {-1.2, 0.0, 1.2})
                        m.beam("porcelain", {x + s * hs, y, g + 2.6 * hs}, {x + s * hs, y, g + 3.6 * hs}, 0.1, 0.07, {0.55f, 0.36f, 0.24f});
                }
            }
        if (n == 0 && a.area >= 60) m.box("steel", {a.centre[0], a.centre[1], g}, {1, 0}, 1.6, 1.1, 2.0, kTransformer);
    }
}

}  // namespace

int runEnergy(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<Area> areas;
    std::vector<Turbine> turbines;
    size_t rooftop = 0;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("osm_energy");
        OGRLayer* lp = db->GetLayerByName("osm_energy_points");
        if (!l && !lp) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "energy");
            std::printf("energy: no osm_energy layers (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        OGRLayer* bl = db->GetLayerByName("osm_buildings");
        if (l)
            for (auto& f : *l) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g) continue;
                Area a;
                a.osmId = text(f.get(), "osm_id");
                a.power = text(f.get(), "power");
                a.source = text(f.get(), "source");
                a.substation = text(f.get(), "substation");
                a.name = text(f.get(), "name");
                a.op = text(f.get(), "operator");
                a.voltage = number(f.get(), "voltage");
                a.area = number(f.get(), "area_m2");
                const bool isSolar = a.source == "solar" && (a.power == "plant" || a.power == "generator");
                if (!isSolar && a.power != "substation") continue;
                if (a.power == "substation" && a.area < 60) continue;
                a.polys = polysOf(g);
                if (a.polys.empty()) continue;
                a.centre = centroidOf(a.polys);
                // panels on a mapped building are rooftop panels: not drawn
                if (isSolar && bl) {
                    bl->SetSpatialFilterRect(a.centre[0] - 0.1, a.centre[1] - 0.1, a.centre[0] + 0.1, a.centre[1] + 0.1);
                    bool onRoof = false;
                    for (auto& b : *bl) {
                        if (!b->GetGeometryRef()) continue;
                        for (const auto& rings : polysOf(b->GetGeometryRef()))
                            if (inside(rings, a.centre)) { onRoof = true; break; }
                        if (onRoof) break;
                    }
                    bl->SetSpatialFilter(nullptr);
                    if (onRoof) { ++rooftop; continue; }
                }
                areas.push_back(std::move(a));
            }
        if (lp)
            for (auto& f : *lp) {
                OGRGeometry* g = f->GetGeometryRef();
                if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
                if (text(f.get(), "power") != "generator" || text(f.get(), "source") != "wind") continue;
                Turbine t;
                t.osmId = text(f.get(), "osm_id");
                t.name = text(f.get(), "name");
                t.op = text(f.get(), "operator");
                t.p = {g->toPoint()->getX(), g->toPoint()->getY()};
                const double hub = number(f.get(), "hub_height"), h = number(f.get(), "height"), r = number(f.get(), "rotor_diameter");
                if (std::isfinite(hub) && hub > 20 && hub < 200) t.hub = hub;
                else if (std::isfinite(h) && h > 20 && h < 200) t.hub = h;
                if (std::isfinite(r) && r > 10 && r < 250) t.rotor = r;
                else t.rotor = std::min(90.0, t.hub * 1.1);
                turbines.push_back(t);
            }
        GDALClose(db);
    }
    // a solar plant with generator areas inside draws only those, and gets the perimeter fence
    for (auto& p : areas) {
        if (p.power != "plant" || p.source != "solar") continue;
        p.fenced = true;
        for (auto& g : areas)
            if (&g != &p && g.power == "generator" && g.source == "solar")
                for (auto& rings : p.polys)
                    if (inside(rings, g.centre)) { p.skip = true; break; }
    }
    size_t fields = 0, subs = 0;
    for (auto& a : areas)
        if (a.power == "substation") ++subs;
        else if (!a.skip) ++fields;

    Sampler sampler(ws);
    DemCache dem(sampler);
    const size_t nA = areas.size();
    obj::LayerSpec spec;
    spec.layer = "energy";
    spec.schemaId = "energy";
    spec.className = "energy";
    spec.label = "energy";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = nA + turbines.size();
    const lights::Obstacles obstacles(ws);
    for (const Turbine& t : turbines)
        if (obstacles.lit(t.p, t.hub + t.rotor / 2)) turbineLamps(spec.lamps, dem, t);
    spec.anchor = [&](size_t i) { return i < nA ? areas[i].centre : turbines[i - nA].p; };
    spec.featureOf = [&](size_t i) { return int(i); };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        if (i >= nA) return turbine(m, dem, turbines[i - nA]);
        const Area& a = areas[i];
        if (a.power == "substation") substation(m, dem, a);
        else if (!a.skip) solar(m, dem, a);
        else for (auto& rings : a.polys) fence(m, dem, rings[0]);
    };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"power", {{"type", "STRING"}, {"description", "plant, generator or substation (OSM power=*)"}}},
                       {"source", {{"type", "STRING"}, {"description", "solar or wind"}}},
                       {"substation", {{"type", "STRING"}}},
                       {"voltage", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                       {"name", {{"type", "STRING"}}},
                       {"operator", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, pw, src, sub, names, ops;
        std::vector<float> volts;
        for (int r : rows) {
            if (size_t(r) >= nA) {
                const Turbine& t = turbines[r - nA];
                ids.push_back(t.osmId); pw.push_back("generator"); src.push_back("wind"); sub.push_back("");
                names.push_back(t.name); ops.push_back(t.op); volts.push_back(-1);
                continue;
            }
            const Area& a = areas[r];
            ids.push_back(a.osmId); pw.push_back(a.power); src.push_back(a.source); sub.push_back(a.substation);
            names.push_back(a.name); ops.push_back(a.op); volts.push_back(std::isfinite(a.voltage) ? float(a.voltage) : -1.f);
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"power", g.stringColumn(pw)}, {"voltage", g.floatColumn(volts)}};
        if (obj::anyText(src)) p["source"] = g.stringColumn(src);
        if (obj::anyText(sub)) p["substation"] = g.stringColumn(sub);
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        if (obj::anyText(ops)) p["operator"] = g.stringColumn(ops);
        return p;
    };
    spec.extras = {{"solar_fields", fields}, {"wind_turbines", turbines.size()}, {"substations", subs},
                   {"rooftop_solar_skipped", rooftop},
                   {"credits", json::array({"Energy: OpenStreetMap contributors, ODbL; models procedural"})}};
    if (spec.items == 0) {
        fs::remove_all(fs::absolute(o.out) / "energy");
        std::printf("energy: no solar fields, wind turbines or substations in the workspace, layer not written\n");
        return 0;
    }
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("energy: %zu solar fields (%zu rooftop skipped), %zu wind turbines, %zu substations; %zu tiles, %.2f M "
                "triangles; %.1fs\n",
                fields, rooftop, turbines.size(), subs, r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
