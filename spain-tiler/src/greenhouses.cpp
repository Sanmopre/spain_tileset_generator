// spain-tiler greenhouses: OSM greenhouses (building=greenhouse) and greenhouse farmland
// (landuse=greenhouse_horticulture) in translucent plastic film.
//
// A greenhouse building is a hall on its footprint: film walls to the eaves (height=* or 3.5 m) and a roof of parallel
// arched bays along the footprint's long axis. Greenhouse farmland is filled with rows of macro-tunnels (the Huelva
// strawberry and berry tunnels): semicircular film arches 8 m wide and 3.5 m high, side by side along the field's long
// axis, clipped to the field with a 2 m margin, following the ground. The film material is semi-transparent and
// double sided (materials: plastic_film).
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "objmesh.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;
using Ring = std::vector<Pt>;

const Rgb kFilm = {0.88f, 0.90f, 0.90f}, kFrame = {0.55f, 0.56f, 0.56f};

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

// A tunnel: along ax from t0 to t1 at offset c, half width hw, height h; follows the DEM every ~10 m.
void tunnel(obj::Mesh& m, DemCache& dem, const Pt& o, const Pt& ax, const Pt& n, double c, double t0, double t1, double hw,
            double h) {
    const int arcs = 8;
    const int segs = std::max(1, int(std::ceil((t1 - t0) / 10.0)));
    obj::Part& p = m.part("plastic_film");
    const uint32_t base = uint32_t(p.pos.size());
    std::vector<double> zs;
    for (int k = 0; k <= segs; ++k) {
        const double t = t0 + (t1 - t0) * k / segs;
        const Pt q{o[0] + ax[0] * t + n[0] * c, o[1] + ax[1] * t + n[1] * c};
        double z = dem.ell(q[0], q[1]);
        if (!std::isfinite(z)) z = zs.empty() ? NAN : zs.back();
        zs.push_back(z);
        for (int a = 0; a <= arcs; ++a) {
            const double ang = 3.14159265358979 * a / arcs;  // 0: right side (-n) .. pi: left side (+n)
            const double x = -std::cos(ang), y = std::sin(ang);
            const V3 nn = obj::unit({n[0] * x, n[1] * x, y});
            m.vert(p, {q[0] + n[0] * hw * x, q[1] + n[1] * hw * x, z + h * y - 0.1}, nn, kFilm);
        }
    }
    if (std::any_of(zs.begin(), zs.end(), [](double z) { return !std::isfinite(z); })) {
        p.pos.resize(base); p.nrm.resize(base); p.col.resize(base); p.fid.resize(base);
        return;
    }
    const uint32_t row = arcs + 1;
    for (uint32_t k = 0; k < uint32_t(segs); ++k)
        for (uint32_t a = 0; a < uint32_t(arcs); ++a) {
            const uint32_t i = base + k * row + a, j = i + row;
            p.idx.insert(p.idx.end(), {i, j + 1, i + 1, i, j, j + 1});  // outward
        }
    // end walls: fans
    for (int end : {0, segs}) {
        const uint32_t r0 = base + uint32_t(end) * row;
        const V3 ctr = {(p.pos[r0][0] + p.pos[r0 + arcs][0]) / 2, (p.pos[r0][1] + p.pos[r0 + arcs][1]) / 2, p.pos[r0][2]};
        const uint32_t ci = m.vert(p, ctr, {ax[0] * (end ? 1 : -1), ax[1] * (end ? 1 : -1), 0}, kFilm);
        for (uint32_t a = 0; a < uint32_t(arcs); ++a)
            if (end) p.idx.insert(p.idx.end(), {ci, r0 + a + 1, r0 + a});
            else p.idx.insert(p.idx.end(), {ci, r0 + a, r0 + a + 1});
    }
}

void field(obj::Mesh& m, DemCache& dem, const House& h) {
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
                if (t1 - t0 >= 8.0) tunnel(m, dem, o, ax, n, c, t0, t1, span / 2, height);
            }
        }
    }
}

void hall(obj::Mesh& m, DemCache& dem, const House& h) {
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
            std::vector<double> z0(loop.size(), g - 0.3), z1(loop.size(), g + eave);
            m.wall("plastic_film", loop, z0, z1, 0.02, kFilm);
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
                obj::Part& p = m.part("plastic_film");
                const uint32_t base = uint32_t(p.pos.size());
                const int arcs = 6;
                for (double t : {t0, t1})
                    for (int a = 0; a <= arcs; ++a) {
                        const double ang = 3.14159265358979 * a / arcs, x = -std::cos(ang), y = std::sin(ang);
                        const Pt q{o[0] + ax[0] * t + n[0] * (c + x * bay / 2), o[1] + ax[1] * t + n[1] * (c + x * bay / 2)};
                        m.vert(p, {q[0], q[1], g + eave + 1.2 * y}, obj::unit({n[0] * x, n[1] * x, y}), kFilm);
                    }
                for (uint32_t a = 0; a < uint32_t(arcs); ++a) {
                    const uint32_t i = base + a, j = base + arcs + 1 + a;
                    p.idx.insert(p.idx.end(), {i, j + 1, i + 1, i, j, j + 1});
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
            std::printf("greenhouses: no osm_greenhouses layer (re-run spain-fetch build --steps osm), layer not written\n");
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
    spec.schemaId = "spain_greenhouses";
    spec.className = "greenhouse";
    spec.label = "greenhouse";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = houses.size();
    spec.anchor = [&](size_t i) { return houses[i].centre; };
    spec.featureOf = [&](size_t i) { return int(i); };
    spec.emit = [&](size_t i, obj::Mesh& m) {
        if (houses[i].kind == "landuse") field(m, dem, houses[i]);
        else hall(m, dem, houses[i]);
    };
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
