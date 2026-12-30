// tiler masts: communication towers and masts, chimneys and water towers (OSM man_made=tower / mast /
// communications_tower / chimney / water_tower, layer osm_masts of the workspace), with their warning lights and those of
// tall buildings.
//
// Their shapes are models of assets/models (tools/models/masts.py) with levels of detail, the nearest in height, scaled: lattice
// towers (the default of a communication tower), guyed masts (tower:construction=guyed_lattice / guyed_tube), tubes
// (freestanding, or a low man_made=mast), a concrete television tower, chimneys and water towers. What the rules want lit
// (lights.hpp) is painted in red and white bands, as they also ask. Masts on a mapped building are left out: how they stand on
// the roof is not known.
#include <cmath>
#include <cstdio>
#include <numbers>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "lights.hpp"
#include "objmesh.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::V3;
constexpr double kPi = std::numbers::pi;

struct Mast {
    std::string osmId, kind, construction, name, op;
    Pt p{};
    double height = 40, ground = 0;
    bool lit = false;
    uint32_t seed = 0;

    double part(int salt) const {  // 0..1, always the same for a mast
        uint32_t h = seed ^ (uint32_t(salt) * 2654435761u);
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
        return double(h % 10007) / 10007.0;
    }
    V3 at(double x, double y, double z) const { return {p[0] + x, p[1] + y, ground + z}; }
};
enum class Shape { Tower, Lattice, Guyed, Pole, Chimney, WaterTower };

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
Shape shapeOf(const Mast& m) {
    if (m.kind == "chimney") return Shape::Chimney;
    if (m.kind == "water_tower") return Shape::WaterTower;
    if (m.kind == "communications_tower" && m.construction != "lattice" && !m.construction.starts_with("guyed")) return Shape::Tower;
    if (m.construction.starts_with("guyed")) return Shape::Guyed;
    if (m.construction == "lattice") return Shape::Lattice;
    if (m.construction == "freestanding" || m.construction == "tube") return Shape::Pole;
    return m.kind == "mast" && m.height < 30 ? Shape::Pole : Shape::Lattice;
}
double defaultHeight(const std::string& kind) {
    return kind == "communications_tower" ? 110 : kind == "chimney" ? 40 : kind == "water_tower" ? 26 : kind == "mast" ? 28 : 42;
}

// Half-width of the lattice or radius of the tube at height z.
double halfWidth(const Mast& m, Shape s, double z) {
    const double t = std::clamp(z / m.height, 0.0, 1.0);
    switch (s) {
        case Shape::Tower: return (t < 0.71 ? 2.0 + 0.4 * (1 - t / 0.71) + 3.33 * std::pow(1 - t / 0.71, 1.6) : 1.0) * m.height / 110;
        case Shape::Lattice: { const double base = std::max(1.6, 0.055 * m.height), top = std::max(0.45, 0.010 * m.height);
                               return t < 0.8 ? base + (top - base) * t / 0.8 : top; }
        case Shape::Guyed: return 0.32;
        case Shape::Pole: return std::max(0.28, 0.013 * m.height) * (1.0 - 0.55 * t);
        case Shape::Chimney: return std::max(1.0, 0.045 * m.height) * (1.0 - 0.35 * t);
        case Shape::WaterTower: return std::max(1.3, 0.07 * m.height);
    }
    return 0.5;
}

void emit(obj::Mesh& out, const Mast& m) {
    struct Kind { const char* name; double height; bool painted; };  // painted: there is a red and white one
    static const std::map<Shape, std::vector<Kind>> kinds = {
        {Shape::Lattice, {{"mast_lattice_25", 25, true}, {"mast_lattice_42", 42, true}, {"mast_lattice_75", 75, true}}},
        {Shape::Guyed, {{"mast_guyed", 60, true}}},
        {Shape::Pole, {{"mast_pole", 28, true}}},
        {Shape::Tower, {{"tower_concrete", 110, true}}},
        {Shape::Chimney, {{"chimney_brick", 35, false}, {"chimney_concrete", 45, true}, {"chimney_tall", 130, true}}},
        {Shape::WaterTower, {{"water_tower", 26, false}, {"water_tower_frame", 26, false}}}};
    const Shape s = shapeOf(m);
    const auto& list = kinds.at(s);
    const Kind* best = nullptr;
    double off = 1e9;
    for (const Kind& k : list) {
        double d = std::abs(std::log(m.height / k.height));
        if (s == Shape::Chimney && &k == &list[0]) d += m.lit || m.height > 60 || m.part(3) > 0.6 ? 100 : -0.5;  // low ones are often of brick
        if (s == Shape::WaterTower && &k == &list[1]) d += m.part(3) < 0.5 ? -0.1 : 0.1;
        if (d < off) { off = d; best = &k; }
    }
    const double a = m.part(1) * 2 * kPi;
    // a very different height stretches the model, but not as much sideways
    const double k = m.height / best->height, wide = std::pow(k, 0.8);
    out.model(std::string(best->name) + (m.lit && best->painted ? "_red" : ""), m.at(0, 0, 0), {std::sin(a), std::cos(a)}, {float(wide), float(k), float(wide)});
}

// Where the lamps of the level at z go: on the tip, or around the shaft or lattice.
std::vector<V3> lampsAt(const Mast& m, double z) {
    const Shape s = shapeOf(m);
    const bool wide = s == Shape::Chimney || s == Shape::WaterTower || s == Shape::Tower;
    if (s == Shape::Tower && z >= m.height) return {m.at(0, 0, m.height + 0.2)};
    if (z >= m.height && !wide) return {m.at(0, 0, m.height + 0.2)};
    double r = halfWidth(m, s, std::min(z, m.height)) * (s == Shape::Lattice || s == Shape::Guyed ? 1.42 : 1.0) + 0.15;
    if (z >= m.height && s == Shape::WaterTower) return {m.at(0, 0, m.height + 0.2)};
    std::vector<V3> out;
    const int n = wide ? 3 : 2;
    const double turn = kPi / 4 - m.part(1) * 2 * kPi;  // (a corner of the lattice, as emit turns it)
    for (int i = 0; i < n; ++i) out.push_back(m.at(std::cos(turn + 2 * kPi * i / n) * r, std::sin(turn + 2 * kPi * i / n) * r, std::min(z, m.height)));
    return out;
}

// Lamps on the corners of the roofs of tall buildings (their rectangle's corners, moved to the footprint's nearest vertex).
size_t buildingLamps(const Workspace& ws, GDALDataset* db, DemCache& dem, const lights::Obstacles& obstacles, std::vector<lights::Lamp>& out) {
    size_t count = 0;
    OGRLayer* l = db->GetLayerByName("buildings");
    if (!l) l = db->GetLayerByName("osm_buildings");
    if (!l) return 0;
    for (auto& f : *l) {
        const int hi = f->GetFieldIndex("height"), li = f->GetFieldIndex("levels"), gi = f->GetFieldIndex("ground_mean");
        double h = hi >= 0 && f->IsFieldSetAndNotNull(hi) ? f->GetFieldAsDouble(hi) : NAN;
        if (!(h > 0) && li >= 0 && f->IsFieldSetAndNotNull(li)) h = f->GetFieldAsDouble(li) * 3.0 + 1.0;
        if (!(h >= 10) || h > 400 || !f->GetGeometryRef()) continue;
        const OGRGeometry* g = f->GetGeometryRef();
        const OGRPolygon* poly = nullptr;
        if (wkbFlatten(g->getGeometryType()) == wkbPolygon) poly = g->toPolygon();
        else if (wkbFlatten(g->getGeometryType()) == wkbMultiPolygon)
            for (auto* p : *g->toMultiPolygon())
                if (!poly || p->get_Area() > poly->get_Area()) poly = p;
        if (!poly || !poly->getExteriorRing()) continue;
        const OGRLinearRing* ring = poly->getExteriorRing();
        OGRPoint c;
        double cx = 0, cy = 0;
        const int n = ring->getNumPoints() - 1;
        for (int i = 0; i < n; ++i) { cx += ring->getX(i) / n; cy += ring->getY(i) / n; }
        if (n < 3 || !obstacles.lit({cx, cy}, h)) continue;
        const double ground = gi >= 0 && f->IsFieldSetAndNotNull(gi) ? f->GetFieldAsDouble(gi) : dem.ell(cx, cy);
        if (!std::isfinite(ground)) continue;
        // the vertex farthest out in each of four directions
        std::vector<int> corners;
        for (int k = 0; k < 4; ++k) {
            const double a = kPi / 4 + k * kPi / 2;
            int best = 0;
            double bd = -1e300;
            for (int i = 0; i < n; ++i)
                if (const double d = ring->getX(i) * std::cos(a) + ring->getY(i) * std::sin(a); d > bd) { bd = d; best = i; }
            if (std::find(corners.begin(), corners.end(), best) == corners.end()) corners.push_back(best);
        }
        for (int i : corners) {
            const double dx = cx - ring->getX(i), dy = cy - ring->getY(i), d = std::max(std::hypot(dx, dy), 1e-6);
            const V3 at{ring->getX(i) + dx / d * 0.3, ring->getY(i) + dy / d * 0.3, ground + h + 0.35};
            out.push_back({at, 0.22, lights::warningTop("building", h)});
        }
        ++count;
    }
    (void)ws;
    return count;
}

}  // namespace

int runMasts(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const lights::Obstacles obstacles(ws);
    std::vector<Mast> masts;
    size_t onRoof = 0, lit = 0, buildings = 0;
    obj::LayerSpec spec;
    GDALDataset* db = GDALDataset::FromHandle(
        GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    if (OGRLayer* l = db->GetLayerByName("osm_masts")) {
        std::vector<OGRLayer*> footprints;
        for (const char* name : {"buildings", "osm_buildings"})
            if (OGRLayer* b = db->GetLayerByName(name)) footprints.push_back(b);
        for (auto& f : *l) {
            const OGRGeometry* g = f->GetGeometryRef();
            if (!g || wkbFlatten(g->getGeometryType()) != wkbPoint) continue;
            Mast m;
            m.osmId = text(f.get(), "osm_id");
            m.kind = text(f.get(), "kind");
            m.construction = text(f.get(), "construction");
            m.name = text(f.get(), "name");
            m.op = text(f.get(), "operator");
            m.p = {g->toPoint()->getX(), g->toPoint()->getY()};
            const int hi = f->GetFieldIndex("height");
            const double h = hi >= 0 && f->IsFieldSetAndNotNull(hi) ? f->GetFieldAsDouble(hi) : NAN;
            for (unsigned char ch : m.osmId) m.seed = (m.seed ^ ch) * 16777619u + 2166136261u;
            m.height = h >= 6 && h <= 400 ? h : defaultHeight(m.kind) * (0.85 + 0.3 * m.part(0));
            m.ground = dem.ell(m.p[0], m.p[1]);
            if (!std::isfinite(m.ground)) continue;
            bool roof = false;
            for (OGRLayer* b : footprints) {
                b->SetSpatialFilterRect(m.p[0] - 2, m.p[1] - 2, m.p[0] + 2, m.p[1] + 2);
                for (auto& bf : *b) roof |= bf->GetGeometryRef() != nullptr;  // (its box touches: near enough to collide)
                b->SetSpatialFilter(nullptr);
            }
            if (roof) { ++onRoof; continue; }
            m.lit = obstacles.lit(m.p, m.height);
            lit += m.lit;
            if (m.lit) lights::warningLamps(spec.lamps, m.kind, m.height, false, [&](double z) { return lampsAt(m, z); });
            masts.push_back(std::move(m));
        }
    }
    buildings = buildingLamps(ws, db, dem, obstacles, spec.lamps);
    GDALClose(db);

    spec.layer = "masts";
    spec.schemaId = "masts";
    spec.className = "mast";
    spec.label = "mast";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    const models::Library library = models::Library::load(o.assets / "models.json");
    spec.library = &library;
    spec.items = masts.size();
    spec.anchor = [&](size_t i) { return masts[i].p; };
    spec.featureOf = [](size_t i) { return int(i); };
    spec.emit = [&](size_t i, obj::Mesh& m) { emit(m, masts[i]); };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"kind", {{"type", "STRING"}, {"description", "OSM man_made=*: tower, mast, communications_tower, chimney or water_tower"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m"}}},
                       {"name", {{"type", "STRING"}}},
                       {"operator", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, names, ops;
        std::vector<float> heights;
        for (int r : rows) {
            const Mast& m = masts[r];
            ids.push_back(m.osmId); kinds.push_back(m.kind); names.push_back(m.name); ops.push_back(m.op);
            heights.push_back(float(m.height));
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"kind", g.stringColumn(kinds)}, {"height", g.floatColumn(heights)}};
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        if (obj::anyText(ops)) p["operator"] = g.stringColumn(ops);
        return p;
    };
    spec.extras = {{"masts", masts.size()}, {"on_buildings_skipped", onRoof}, {"lit", lit}, {"lit_buildings", buildings},
                   {"credits", json::array({"Masts and towers: OpenStreetMap contributors, ODbL"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    if (r.tiles == 0 && spec.lamps.empty()) {
        std::printf("masts: no masts, chimneys or tall buildings to light in the workspace, layer not written\n");
        return 0;
    }
    std::printf("masts: %zu masts, towers and chimneys (%zu on buildings left out), warning lights on %zu of them and on %zu "
                "buildings; %zu tiles, %.2f M triangles; %.1fs\n",
                masts.size(), onRoof, lit, buildings, r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
