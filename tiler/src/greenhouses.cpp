// tiler greenhouses: OSM greenhouses (building=greenhouse) and greenhouse farmland
// (landuse=greenhouse_horticulture) in translucent plastic film.
//
// A greenhouse building is a hall on its footprint: film walls to the eaves (height=* or 3.5 m) and a roof of parallel
// arched bays along the footprint's long axis. Greenhouse farmland is filled with rows of macro-tunnels (the
// strawberry and berry tunnels): semicircular film arches 8 m wide and 3.5 m high, side by side along the field's long
// axis, clipped to the field with a 2 m margin, following the ground. The film material is semi-transparent and
// double sided (materials: plastic_film). Close up (detailError) a second version of the tile stands in its place, with the steel
// under the film (hoops, purlins, posts, gutters, door frames) and the rows of plants on their ridges.
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "fences.hpp"
#include "objmesh.hpp"
#include "plots.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;
using Ring = std::vector<Pt>;

const Rgb kFilm = {0.88f, 0.90f, 0.90f}, kFrame = {0.45f, 0.47f, 0.47f}, kRidge = {0.10f, 0.095f, 0.09f}, kCrop = {0.16f, 0.27f, 0.09f};
constexpr double kPi = 3.14159265358979;

struct House {
    std::string osmId, kind, name;
    double height = NAN, area = 0;
    std::vector<std::vector<Ring>> polys;  // polygons, each: exterior then holes
    Pt centre{};
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}

Ring ringOf(const OGRLinearRing* r) {
    Ring out;
    for (int i = 0; i + 1 < r->getNumPoints(); ++i) out.push_back({r->getX(i), r->getY(i)});
    return out;
}

// Long axis: the direction of the longest edge of the exterior (fields are mostly rectangles).
Pt longAxis(const Ring& r) {
    Pt best{1, 0};
    double bl = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt a = r[i], b = r[(i + 1) % r.size()];
        const double l = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (l > bl) { bl = l; best = {(b[0] - a[0]) / l, (b[1] - a[1]) / l}; }
    }
    return best;
}

// Intervals of the line {p = o + t * ax + c * n} inside the polygon (even-odd over all rings).
std::vector<std::pair<double, double>> scan(const std::vector<Ring>& rings, const Pt& o, const Pt& ax, const Pt& n, double c) {
    std::vector<double> ts;
    for (const Ring& r : rings)
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt a = r[i], b = r[(i + 1) % r.size()];
            // local coordinates
            const double at = (a[0] - o[0]) * ax[0] + (a[1] - o[1]) * ax[1], ac = (a[0] - o[0]) * n[0] + (a[1] - o[1]) * n[1];
            const double bt = (b[0] - o[0]) * ax[0] + (b[1] - o[1]) * ax[1], bc = (b[0] - o[0]) * n[0] + (b[1] - o[1]) * n[1];
            if ((ac <= c) == (bc <= c)) continue;
            ts.push_back(at + (bt - at) * (c - ac) / (bc - ac));
        }
    std::sort(ts.begin(), ts.end());
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i + 1 < ts.size(); i += 2) out.push_back({ts[i], ts[i + 1]});
    return out;
}

// Rows of plants on ridges along ax, between offsets c0 and c1.
void rows(obj::Mesh& m, const std::vector<double>& ts, const std::vector<double>& zs, const Pt& o, const Pt& ax, const Pt& n, double c0, double c1) {
    const int k = std::max(1, int((c1 - c0) / 1.25));
    for (int i = 0; i < k; ++i) {
        const double c = c0 + (c1 - c0) * (i + 0.5) / k;
        std::vector<Pt> line;
        for (const double t : ts) line.push_back({o[0] + ax[0] * t + n[0] * c, o[1] + ax[1] * t + n[1] * c});
        const fences::Path p = fences::path(line, zs);
        fences::sweep(m, "soil", p, {{0.38, -0.05}, {0.24, 0.24}, {-0.24, 0.24}, {-0.38, -0.05}}, kRidge);
        fences::sweep(m, "vegetation", p, {{0.27, 0.20}, {0.24, 0.42}, {0.06, 0.52}, {-0.08, 0.50}, {-0.25, 0.40}, {-0.26, 0.20}}, kCrop, true, true);
    }
}

// A frame for a door in an end wall: middle of its foot, across, outwards.
void door(obj::Mesh& m, const V3& p, const Pt& across, const Pt& out, double wide, double high) {
    auto at = [&](double a, double b, double z) { return V3{p[0] + across[0] * a + out[0] * b, p[1] + across[1] * a + out[1] * b, p[2] + z}; };
    const double w = wide / 2;
    for (const double x : {-w, 0.0, w}) m.beam("steel", at(x, 0.03, 0), at(x, 0.03, high), 0.025, 0.025, kFrame);
    for (const double z : {0.08, 1.0, high}) m.beam("steel", at(-w, 0.03, z), at(w, 0.03, z), 0.02, 0.02, kFrame);
    m.beam("steel", at(-w, 0.05, high + 0.08), at(w * 2.4, 0.05, high + 0.08), 0.03, 0.03, kFrame);  // the rail it slides on
}

// A tunnel: along ax from t0 to t1 at offset c, half width hw, height h; follows the DEM every ~10 m.
void tunnel(obj::Mesh& m, DemCache& dem, const Pt& o, const Pt& ax, const Pt& n, double c, double t0, double t1, double hw,
            double h, bool close) {
    const int arcs = close ? 14 : 8;
    const int segs = std::max(1, int(std::ceil((t1 - t0) / 10.0)));
    std::vector<double> zs, ts;
    for (int k = 0; k <= segs; ++k) {
        const double t = t0 + (t1 - t0) * k / segs;
        const Pt q{o[0] + ax[0] * t + n[0] * c, o[1] + ax[1] * t + n[1] * c};
        double z = dem.ell(q[0], q[1]);
        if (!std::isfinite(z)) z = zs.empty() ? NAN : zs.back();
        zs.push_back(z);
        ts.push_back(t);
    }
    if (std::any_of(zs.begin(), zs.end(), [](double z) { return !std::isfinite(z); })) return;
    // (an arch with steep sides, 0: right foot .. arcs: left foot)
    auto arch = [&](int a, int of) { const double g = kPi * a / of; return Pt{-std::copysign(std::pow(std::abs(std::cos(g)), 0.85), std::cos(g)), std::pow(std::sin(g), 0.85)}; };
    auto point = [&](double t, double z, const Pt& e, double grow = 0) {
        return V3{o[0] + ax[0] * t + n[0] * (c + e[0] * (hw + grow)), o[1] + ax[1] * t + n[1] * (c + e[0] * (hw + grow)), z - 0.1 + e[1] * (h + grow)};
    };
    obj::Part& p = m.part("plastic_film");
    const uint32_t base = uint32_t(p.pos.size()), row = uint32_t(arcs) + 1;
    for (int k = 0; k <= segs; ++k) {
        double run = 0;
        for (int a = 0; a <= arcs; ++a) {
            const Pt e = arch(a, arcs), f = arch(std::max(a - 1, 0), arcs);
            run += std::hypot((e[0] - f[0]) * hw, (e[1] - f[1]) * h);
            m.vert(p, point(ts[size_t(k)], zs[size_t(k)], e), obj::unit({n[0] * e[0] / hw, n[1] * e[0] / hw, e[1] / h}), kFilm, {ts[size_t(k)] - t0, run});
        }
    }
    for (uint32_t k = 0; k < uint32_t(segs); ++k)
        for (uint32_t a = 0; a < uint32_t(arcs); ++a) {
            const uint32_t i = base + k * row + a, j = i + row;
            p.idx.insert(p.idx.end(), {i, j + 1, i + 1, i, j, j + 1});  // outward
        }
    for (const int end : {0, segs}) {  // end walls
        const double t = ts[size_t(end)], z = zs[size_t(end)];
        const V3 out{ax[0] * (end ? 1 : -1), ax[1] * (end ? 1 : -1), 0};
        const uint32_t ci = m.vert(p, point(t, z, {0, 0}), out, kFilm, {0, 0});
        for (int a = 0; a <= arcs; ++a) { const Pt e = arch(a, arcs); m.vert(p, point(t, z, e), out, kFilm, {e[0] * hw, -e[1] * h}); }
        for (uint32_t a = 0; a < uint32_t(arcs); ++a)
            if (end) p.idx.insert(p.idx.end(), {ci, ci + a + 2, ci + a + 1});
            else p.idx.insert(p.idx.end(), {ci, ci + a + 1, ci + a + 2});
        if (close) door(m, point(t, z + 0.1, {0, 0}), n, {out[0], out[1]}, 2.4, 2.2);
    }
    if (!close) return;
    const int hoops = std::max(1, int(std::round((t1 - t0) / 2.0)));
    auto ground = [&](double t) { const double f = (t - t0) / (t1 - t0) * segs; const size_t k = std::min(size_t(f), size_t(segs) - 1); return zs[k] + (zs[k + 1] - zs[k]) * (f - double(k)); };
    for (int k = 0; k <= hoops; ++k) {
        const double t = t0 + (t1 - t0) * k / hoops;
        std::vector<V3> hoop;
        for (int a = 0; a <= 14; ++a) hoop.push_back(point(t, ground(t), arch(a, 14), -0.05));
        m.tube("steel", hoop, 0.024, kFrame, 4);
    }
    for (const int a : {4, 7, 10}) {  // purlins
        std::vector<V3> line;
        for (size_t k = 0; k < ts.size(); ++k) line.push_back(point(ts[k], zs[k], arch(a, 14), -0.09));
        m.tube("steel", line, 0.018, kFrame, 4);
    }
    std::vector<double> inner = ts;
    inner.front() += 1.5; inner.back() -= 1.5;
    if (inner.back() - inner.front() > 3) rows(m, inner, zs, o, ax, n, c - hw + 0.7, c + hw - 0.7);
}

void field(obj::Mesh& m, DemCache& dem, const House& h, bool close) {
    const double span = 8.0, gap = 0.6, height = std::isfinite(h.height) ? std::clamp(h.height, 2.0, 6.0) : 3.5;
    for (const auto& rings : h.polys) {
        const Pt ax = longAxis(rings[0]), n{-ax[1], ax[0]};
        const Pt o = rings[0][0];
        double cmin = 1e18, cmax = -1e18;
        for (const Pt& p : rings[0]) {
            const double c = (p[0] - o[0]) * n[0] + (p[1] - o[1]) * n[1];
            cmin = std::min(cmin, c); cmax = std::max(cmax, c);
        }
        for (double c = cmin + 2.0 + span / 2; c <= cmax - 2.0 - span / 2; c += span + gap) {
            // the tunnel's whole width inside: intersect the scans of both edges and the centre
            auto a = scan(rings, o, ax, n, c - span / 2), b = scan(rings, o, ax, n, c), d = scan(rings, o, ax, n, c + span / 2);
            for (auto [t0, t1] : b) {
                for (auto& iv : {a, d}) {
                    double best0 = t0, best1 = t1;
                    bool hit = false;
                    for (auto [u0, u1] : iv)
                        if (u1 > t0 && u0 < t1) { best0 = std::max(t0, u0); best1 = std::min(t1, u1); hit = true; break; }
                    if (!hit) { t1 = t0; break; }
                    t0 = best0; t1 = best1;
                }
                t0 += 2.0; t1 -= 2.0;
                if (t1 - t0 >= 8.0) tunnel(m, dem, o, ax, n, c, t0, t1, span / 2, height, close);
            }
        }
    }
}

void hall(obj::Mesh& m, DemCache& dem, const House& h, bool close) {
    const double eave = std::isfinite(h.height) ? std::clamp(h.height - 1.2, 2.5, 8.0) : 3.2;
    for (const auto& rings : h.polys) {
        // ground: the lowest DEM of the footprint corners
        double g = 1e18;
        for (const Pt& p : rings[0]) {
            const double z = dem.ell(p[0], p[1]);
            if (std::isfinite(z)) g = std::min(g, z);
        }
        if (g > 1e17) continue;
        for (const Ring& r : rings) {
            std::vector<Pt> loop(r.begin(), r.end());
            loop.push_back(r.front());
            fences::Line l;
            for (size_t i = 0; i < loop.size(); ++i) {
                l.s.push_back(i ? l.s.back() + std::hypot(loop[i][0] - loop[i - 1][0], loop[i][1] - loop[i - 1][1]) : 0);
                l.ground.push_back(g);
            }
            l.c = loop;
            fences::net(m, l, "plastic_film", 0, l.length(), 0.35, eave, kFilm);
            fences::strip(m, l, "concrete", 0, l.length(), -0.4, 0.35, 0.06, {0.60f, 0.59f, 0.56f});
            if (!close) continue;
            for (const double y : {1.4, eave - 0.05}) fences::rail(m, l, "steel", 0, l.length(), y, 0.03, kFrame);
            for (size_t i = 0; i + 1 < loop.size(); ++i)
                for (const double s : fences::posts(l.s[i], l.s[i + 1], 3.0))
                    if (s < l.s[i + 1] - 0.01) fences::upright(m, l, "steel", s, 0.3, eave, 0.04, kFrame, 4);
        }
        // roof: arched bays along the long axis, clipped to the footprint like the tunnels, on top of the walls
        const Pt ax = longAxis(rings[0]), n{-ax[1], ax[0]};
        const Pt o = rings[0][0];
        double cmin = 1e18, cmax = -1e18;
        for (const Pt& p : rings[0]) {
            const double c = (p[0] - o[0]) * n[0] + (p[1] - o[1]) * n[1];
            cmin = std::min(cmin, c); cmax = std::max(cmax, c);
        }
        const double bay = std::clamp((cmax - cmin) / std::max(1.0, std::round((cmax - cmin) / 8.0)), 4.0, 10.0);
        for (double c = cmin + bay / 2; c < cmax; c += bay)
            for (auto [t0, t1] : scan(rings, o, ax, n, c)) {
                if (t1 - t0 < 1.0) continue;
                const int arcs = close ? 10 : 6;
                auto at = [&](double t, int a, double grow = 0) {
                    const double ang = kPi * a / arcs, x = -std::cos(ang), y = std::sin(ang), d = c + x * (bay / 2 + grow);
                    return V3{o[0] + ax[0] * t + n[0] * d, o[1] + ax[1] * t + n[1] * d, g + eave + (1.2 + grow) * y};
                };
                obj::Part& p = m.part("plastic_film");
                const uint32_t base = uint32_t(p.pos.size());
                for (const double t : {t0, t1})
                    for (int a = 0; a <= arcs; ++a) {
                        const double ang = kPi * a / arcs, x = -std::cos(ang), y = std::sin(ang);
                        m.vert(p, at(t, a), obj::unit({n[0] * x * 1.2, n[1] * x * 1.2, y * bay / 2}), kFilm, {t - t0, bay * 0.55 * a / arcs});
                    }
                for (uint32_t a = 0; a < uint32_t(arcs); ++a) {
                    const uint32_t i = base + a, j = base + uint32_t(arcs) + 1 + a;
                    p.idx.insert(p.idx.end(), {i, j + 1, i + 1, i, j, j + 1});
                }
                for (const bool end : {false, true}) {  // gables
                    const V3 out{ax[0] * (end ? 1 : -1), ax[1] * (end ? 1 : -1), 0};
                    const uint32_t first = uint32_t(p.pos.size());
                    for (int a = 0; a <= arcs; ++a) { const double ang = kPi * a / arcs; m.vert(p, at(end ? t1 : t0, a), out, kFilm, {-std::cos(ang) * bay / 2, -1.2 * std::sin(ang)}); }
                    for (uint32_t a = 1; a + 1 <= uint32_t(arcs); ++a)
                        if (end) p.idx.insert(p.idx.end(), {first, first + a + 1, first + a});
                        else p.idx.insert(p.idx.end(), {first, first + a, first + a + 1});
                    if (close && std::abs(c - (cmin + cmax) / 2) <= bay / 2)
                        door(m, {o[0] + ax[0] * (end ? t1 : t0) + n[0] * c, o[1] + ax[1] * (end ? t1 : t0) + n[1] * c, g}, n, {out[0], out[1]}, 3.0, std::min(2.6, eave - 0.2));
                }
                if (close) {
                    const int frames = std::max(1, int(std::round((t1 - t0) / 3.0)));
                    for (int k = 0; k <= frames; ++k) {
                        const double t = t0 + (t1 - t0) * k / frames;
                        std::vector<V3> hoop;
                        for (int a = 0; a <= arcs; ++a) hoop.push_back(at(t, a, -0.04));
                        m.tube("steel", hoop, 0.026, kFrame, 4);
                        m.beam("steel", at(t, 0), at(t, arcs), 0.02, 0.02, kFrame);   // tie
                        if (k > 0 && k < frames && c - bay / 2 > cmin + 1) {           // posts under the gutter
                            const V3 q = at(t, 0);
                            m.beam("steel", {q[0], q[1], g - 0.1}, q, 0.04, 0.04, kFrame);
                        }
                    }
                    for (const int a : {3, 5, 7}) m.tube("steel", {at(t0, a, -0.08), at(t1, a, -0.08)}, 0.016, kFrame, 3);
                    if (t1 - t0 > 8) rows(m, {t0 + 2.5, t1 - 2.5}, {g, g}, o, ax, n, c - bay / 2 + 0.6, c + bay / 2 - 0.6);
                }
                // gutter beam between bays
                const Pt q0{o[0] + ax[0] * t0 + n[0] * (c - bay / 2), o[1] + ax[1] * t0 + n[1] * (c - bay / 2)};
                const Pt q1{o[0] + ax[0] * t1 + n[0] * (c - bay / 2), o[1] + ax[1] * t1 + n[1] * (c - bay / 2)};
                m.beam("steel", {q0[0], q0[1], g + eave}, {q1[0], q1[1], g + eave}, 0.06, 0.06, kFrame);
            }
    }
}

}  // namespace

int runGreenhouses(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    std::vector<House> houses;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("osm_greenhouses");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "greenhouses");
            std::printf("greenhouses: no osm_greenhouses layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        for (auto& f : *l) {
            OGRGeometry* g = f->GetGeometryRef();
            if (!g) continue;
            House h;
            h.osmId = text(f.get(), "osm_id");
            h.kind = text(f.get(), "kind");
            h.name = text(f.get(), "name");
            const int hi = f->GetFieldIndex("height");
            h.height = hi >= 0 && f->IsFieldSetAndNotNull(hi) ? f->GetFieldAsDouble(hi) : NAN;
            auto add = [&](const OGRPolygon* p) {
                std::vector<Ring> rings = {ringOf(p->getExteriorRing())};
                for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(ringOf(p->getInteriorRing(i)));
                if (rings[0].size() >= 3) h.polys.push_back(std::move(rings));
            };
            if (wkbFlatten(g->getGeometryType()) == wkbPolygon) add(g->toPolygon());
            else if (wkbFlatten(g->getGeometryType()) == wkbMultiPolygon)
                for (auto* p : *g->toMultiPolygon()) add(p);
            if (h.polys.empty()) continue;
            OGREnvelope env;  // tile anchor (OGR's Centroid() needs GEOS, not built in)
            g->getEnvelope(&env);
            h.centre = {(env.MinX + env.MaxX) / 2, (env.MinY + env.MaxY) / 2};
            const int ai = f->GetFieldIndex("area_m2");
            h.area = ai >= 0 ? f->GetFieldAsDouble(ai) : 0;
            houses.push_back(std::move(h));
        }
        GDALClose(db);
    }
    if (houses.empty()) {
        fs::remove_all(fs::absolute(o.out) / "greenhouses");
        std::printf("greenhouses: none in the workspace, layer not written\n");
        return 0;
    }
    Sampler sampler(ws);
    DemCache dem(sampler);
    size_t fields = 0, halls = 0;
    for (auto& h : houses) (h.kind == "landuse" ? fields : halls)++;

    obj::LayerSpec spec;
    spec.layer = "greenhouses";
    spec.schemaId = "greenhouses";
    spec.className = "greenhouse";
    spec.label = "greenhouse";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = houses.size();
    spec.anchor = [&](size_t i) { return houses[i].centre; };
    spec.featureOf = [&](size_t i) { return int(i); };
    spec.textureDir = o.textures;
    spec.textures = plots::textures(o.textures, {"plastic_film", "vegetation"});
    spec.detailError = o.detailError;
    spec.detailReplaces = true;
    auto draw = [&](size_t i, obj::Mesh& m, bool close) {
        if (houses[i].kind == "landuse") field(m, dem, houses[i], close);
        else hall(m, dem, houses[i], close);
    };
    spec.emit = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, false); };
    spec.emitDetail = [&, draw](size_t i, obj::Mesh& m) { draw(i, m, true); };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", "building (building=greenhouse) or landuse (landuse=greenhouse_horticulture, drawn as tunnels)"}}},
                       {"name", {{"type", "STRING"}}},
                       {"area_m2", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, names;
        std::vector<float> areas;
        for (int r : rows) {
            ids.push_back(houses[r].osmId); kinds.push_back(houses[r].kind); names.push_back(houses[r].name);
            areas.push_back(float(houses[r].area));
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"kind", g.stringColumn(kinds)}, {"area_m2", g.floatColumn(areas)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    spec.extras = {{"greenhouse_buildings", halls}, {"greenhouse_fields", fields},
                   {"credits", json::array({"Greenhouses: OpenStreetMap contributors, ODbL; models procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("greenhouses: %zu buildings, %zu fields of tunnels; %zu tiles, %.2f M triangles; %.1fs\n", halls, fields,
                r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
