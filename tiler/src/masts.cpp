// tiler masts: communication towers and masts, chimneys and water towers (OSM man_made=tower / mast /
// communications_tower / chimney / water_tower, layer osm_masts of the workspace), with their warning lights and those of
// tall buildings.
//
// Lattice towers (the default of a communication tower): four legs that lean in, braced, with a cabinet between them and
// antennas at the top. Guyed masts (tower:construction=guyed_lattice / guyed_tube): slim, held by three sets of
// guys. Poles (freestanding, or a low man_made=mast): a tapered tube. All carry panel antennas in three directions and
// some microwave dishes, whose places vary with the OSM id. Chimneys: a tapered shaft with a dark mouth. Water towers: a
// shaft and a tank. What the rules want lit (lights.hpp) is painted in red and white bands, as they also ask.
// Masts on a mapped building are left out: how they stand on the roof is not known.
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
using obj::Rgb;
using obj::V3;
constexpr double kPi = std::numbers::pi;

const Rgb kZinc = {0.52f, 0.54f, 0.55f}, kRedPaint = {0.62f, 0.07f, 0.04f}, kWhitePaint = {0.84f, 0.84f, 0.82f},
          kAntenna = {0.80f, 0.81f, 0.80f}, kCabinet = {0.58f, 0.60f, 0.58f}, kConcrete = {0.60f, 0.58f, 0.55f},
          kSoot = {0.07f, 0.06f, 0.06f}, kCable = {0.10f, 0.10f, 0.10f};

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
    // Paint at height z: seven bands, red at both ends, on what must be seen by day.
    Rgb paint(double z, const Rgb& plain) const {
        if (!lit) return plain;
        return std::clamp(int(z / height * 7), 0, 6) % 2 == 0 ? kRedPaint : kWhitePaint;
    }
};
enum class Shape { Lattice, Guyed, Pole, Chimney, WaterTower };

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}
Shape shapeOf(const Mast& m) {
    if (m.kind == "chimney") return Shape::Chimney;
    if (m.kind == "water_tower") return Shape::WaterTower;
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
        case Shape::Lattice: { const double base = std::max(1.6, 0.055 * m.height), top = std::max(0.45, 0.010 * m.height);
                               return t < 0.8 ? base + (top - base) * t / 0.8 : top; }
        case Shape::Guyed: return 0.32;
        case Shape::Pole: return std::max(0.28, 0.013 * m.height) * (1.0 - 0.55 * t);
        case Shape::Chimney: return std::max(1.0, 0.045 * m.height) * (1.0 - 0.35 * t);
        case Shape::WaterTower: return std::max(1.3, 0.07 * m.height);
    }
    return 0.5;
}

void lattice(obj::Mesh& out, const Mast& m, Shape s, double top) {
    const double cs[4] = {1, -1, -1, 1}, sn[4] = {1, 1, -1, -1};
    const double leg = s == Shape::Guyed ? 0.035 : std::clamp(0.0022 * m.height, 0.06, 0.16), brace = leg * 0.55;
    auto corner = [&](int k, double z) { const double w = halfWidth(m, s, z); return m.at(cs[k] * w, sn[k] * w, z); };
    double z = 0;
    for (int i = 0; z < top - 0.05; ++i) {
        const double z2 = std::min(top, z + std::max(s == Shape::Guyed ? 1.0 : 1.3, 1.8 * halfWidth(m, s, z)));
        const Rgb c = m.paint((z + z2) / 2, kZinc);
        for (int k = 0; k < 4; ++k) {
            const int k2 = (k + 1) % 4;
            out.beam("steel", corner(k, z), corner(k, z2), leg, leg, c);
            out.beam("steel", corner(k, z2), corner(k2, z2), brace, brace, c);
            out.beam("steel", corner(k, z), corner(k2, z2), brace, brace, c);
            if (s != Shape::Guyed) out.beam("steel", corner(k2, z), corner(k, z2), brace, brace, c);
        }
        z = z2;
    }
}

// Panel antennas in three directions on arms, and dishes below them.
void antennas(obj::Mesh& out, const Mast& m, Shape s, double top) {
    const double turn = m.part(1) * 2 * kPi / 3;
    const int rows = m.height > 32 ? 2 : 1;
    for (int r = 0; r < rows; ++r) {
        const double z = top - 1.6 - 3.4 * r, w = halfWidth(m, s, z) * (s == Shape::Pole ? 1.0 : 1.42);
        for (int k = 0; k < 3; ++k) {
            const double a = turn + k * 2 * kPi / 3;
            const Pt d{std::cos(a), std::sin(a)}, n{-d[1], d[0]};
            const double reach = w + 0.55;
            for (double e : {-0.7, 0.7}) {
                const double x = d[0] * reach + n[0] * e, y = d[1] * reach + n[1] * e;
                for (double zz : {-0.6, 0.6}) out.beam("steel", m.at(d[0] * w * 0.7, d[1] * w * 0.7, z + zz), m.at(x, y, z + zz), 0.03, 0.03, kZinc);
                out.box("plastic", m.at(x + d[0] * 0.12, y + d[1] * 0.12, z - 1.0), d, 0.07, 0.15, 2.0, kAntenna, true);
            }
        }
    }
    const int dishes = int(m.part(2) * 4);
    for (int i = 0; i < dishes; ++i) {
        const double z = top - 1.6 - 3.4 * rows - 1.9 * i, a = m.part(10 + i) * 2 * kPi;
        if (z < 0.4 * m.height) break;
        const double w = halfWidth(m, s, z) * (s == Shape::Pole ? 1.0 : 1.42), r = 0.35 + 0.3 * m.part(20 + i);
        const V3 at = m.at(std::cos(a) * w, std::sin(a) * w, z), dir{std::cos(a), std::sin(a), 0};
        out.column("aluminium", at, obj::add(at, obj::mul(dir, 0.45)), r * 0.35, r, kAntenna, 12);
    }
}

void emit(obj::Mesh& out, const Mast& m) {
    const Shape s = shapeOf(m);
    const double H = m.height;
    auto bands = [&](const char* mat, double z0, double z1, const Rgb& plain, int sides) {  // a tapered shaft, painted
        const int n = m.lit ? 7 : 1;
        for (int i = 0; i < n; ++i) {
            const double a = z0 + (z1 - z0) * i / n, b = z0 + (z1 - z0) * (i + 1) / n;
            out.column(mat, m.at(0, 0, a), m.at(0, 0, b), halfWidth(m, s, a), halfWidth(m, s, b), m.paint((a + b) / 2, plain), sides, i == n - 1);
        }
    };
    if (s == Shape::Chimney) {
        const bool brick = !m.lit && H < 45 && m.part(3) < 0.6;
        bands(brick ? "brick" : "concrete", -1.0, H, brick ? Rgb{0.42f, 0.20f, 0.13f} : kConcrete, 24);
        const double r = halfWidth(m, s, H);
        out.column("steel", m.at(0, 0, H - 0.7), m.at(0, 0, H + 0.05), r + 0.12, r + 0.12, m.paint(H, kConcrete), 24);
        out.column("concrete", m.at(0, 0, H + 0.05), m.at(0, 0, H + 0.08), r * 0.8, r * 0.8, kSoot, 24);
        return;
    }
    if (s == Shape::WaterTower) {
        const double r = halfWidth(m, s, 0), tank = std::max(3.6, H * 0.17), h = H * 0.2;
        out.column("concrete", m.at(0, 0, -1.0), m.at(0, 0, H - h * 1.7), r, r, kConcrete, 20, false);
        out.column("concrete", m.at(0, 0, H - h * 1.7), m.at(0, 0, H - h), r, tank, kConcrete, 28, false);
        out.column("concrete", m.at(0, 0, H - h), m.at(0, 0, H - 0.6), tank, tank, m.lit ? kWhitePaint : kConcrete, 28, false);
        out.column("concrete", m.at(0, 0, H - 0.6), m.at(0, 0, H), tank, tank * 0.12, kConcrete, 28);
        return;
    }
    const double top = H - std::min(3.0, H * 0.08);  // the rod on top goes on to H
    out.beam("steel", m.at(0, 0, top - 0.3), m.at(0, 0, H), 0.05, 0.025, kZinc);
    if (s == Shape::Pole) {
        bands("steel", -0.5, top, kZinc, 12);
        out.box("concrete", m.at(0, 0, -0.5), {1, 0}, 1.0, 1.0, 0.65, kConcrete);
    } else {
        lattice(out, m, s, top);
        const double w = halfWidth(m, s, 0);
        for (int k = 0; k < 4; ++k)
            out.box("concrete", m.at((k == 0 || k == 3 ? w : -w), (k < 2 ? w : -w), -0.6), {1, 0}, s == Shape::Guyed ? 0.2 : 0.45, s == Shape::Guyed ? 0.2 : 0.45, 0.85, kConcrete);
        if (s == Shape::Lattice)  // the equipment stands between the legs: nothing else can be there
            out.box("metal_sheet", m.at(0, 0, -0.1), {1, 0}, w * 0.5, w * 0.35, 2.0, kCabinet);
        if (s == Shape::Guyed)
            for (int k = 0; k < 3; ++k) {
                const double a = m.part(4) * 2 * kPi + k * 2 * kPi / 3, reach = H * 0.32;
                for (double f : {0.45, 0.9})
                    out.beam("steel", m.at(0, 0, top * f), m.at(std::cos(a) * reach, std::sin(a) * reach, 0.2), 0.012, 0.012, kCable);
                out.box("concrete", m.at(std::cos(a) * reach, std::sin(a) * reach, -0.4), {1, 0}, 0.4, 0.4, 0.7, kConcrete);
            }
    }
    antennas(out, m, s, top);
}

// Where the lamps of the level at z go: on the tip, or around the shaft or lattice.
std::vector<V3> lampsAt(const Mast& m, double z) {
    const Shape s = shapeOf(m);
    const bool wide = s == Shape::Chimney || s == Shape::WaterTower;
    if (z >= m.height && !wide) return {m.at(0, 0, m.height + 0.2)};
    double r = halfWidth(m, s, std::min(z, m.height)) * (s == Shape::Lattice || s == Shape::Guyed ? 1.42 : 1.0) + 0.15;
    if (z >= m.height && s == Shape::WaterTower) return {m.at(0, 0, m.height + 0.2)};
    std::vector<V3> out;
    const int n = wide ? 3 : 2;
    const double turn = kPi / 4;  // (a corner of the lattice)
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
                   {"credits", json::array({"Masts and towers: OpenStreetMap contributors, ODbL; models procedural"})}};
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
