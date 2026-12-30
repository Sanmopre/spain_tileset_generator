// tiler landmarks: hand-made 3D models (glTF) placed from the workspace's `landmarks` layer (the build step
// landmarks, which reads a landmarks YAML, converts and measures the models and levels the ground).
//
// The models are copied unchanged: each sits in two tiles whose `transform`s take the model's frame (glTF, which
// clients turn z-up: x east, y north, z up) to its place on the globe:
//   ECEF = [ENU(anchor, base height) * Rz(-heading)] * [scale * (p - origin)]
// The scale is on the content tile only: clients scale a tile's geometric error by its transform's scale, so a
// scaled parent (a model in inches: 0.0254) would appear only from a fortieth of the distance.
// Under a contentless parent of error visible_from_m / 30 (the model appears within about visible_from_m, at a 720 px
// viewport, like the other layers' distances). Tile metadata (3D Tiles 1.1) carries id, name and licence.
//
// LandmarkFootprints is the other half: the generated layers leave out what lies in a footprint.
#include "landmarks.hpp"

#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "district.hpp"
#include "mask.hpp"
#include "workspace.hpp"

namespace st {

namespace {

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i < 0 || !f->IsFieldSetAndNotNull(i) ? std::string() : std::string(f->GetFieldAsString(i));
}
double num(OGRFeature* f, const char* name, double fallback = 0) {
    const int i = f->GetFieldIndex(name);
    return i < 0 || !f->IsFieldSetAndNotNull(i) ? fallback : f->GetFieldAsDouble(i);
}

template <class Fn>
void eachPolygon(const OGRGeometry* g, Fn fn) {
    if (!g) return;
    const auto t = wkbFlatten(g->getGeometryType());
    auto conv = [](const OGRLinearRing* lr) {
        std::vector<LandmarkFootprints::Pt> r;
        for (int i = 0; i < lr->getNumPoints(); ++i) r.push_back({lr->getX(i), lr->getY(i)});
        return r;
    };
    auto poly = [&](const OGRPolygon* p) {
        std::vector<std::vector<LandmarkFootprints::Pt>> rings{conv(p->getExteriorRing())};
        for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(conv(p->getInteriorRing(i)));
        fn(std::move(rings));
    };
    if (t == wkbPolygon) poly(g->toPolygon());
    else if (t == wkbMultiPolygon)
        for (const OGRPolygon* p : *g->toMultiPolygon()) poly(p);
}

GDALDataset* openDb(const Workspace& ws) {
    if (!fs::exists(ws.db())) return nullptr;
    return GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
}

}  // namespace

// --- footprints ------------------------------------------------------------------------------------------------------
LandmarkFootprints LandmarkFootprints::load(const Workspace& ws, const std::string& layer) {
    LandmarkFootprints out;
    const std::vector<District> districts = loadDistricts(ws);
    for (const District& d : districts)
        for (const auto& ring : d.footprints) out.add({ring});
    if (!districts.empty()) std::printf("%s: leaving out what lies in %zu detailed district(s)\n", layer.c_str(), districts.size());
    GDALDataset* db = openDb(ws);
    if (!db) return out;
    const size_t before = out.size();
    if (OGRLayer* l = db->GetLayerByName("landmarks"))
        for (auto& f : *l) {
            const std::string drop = "," + text(f.get(), "drop") + ",";
            if (drop.find("," + layer + ",") == std::string::npos) continue;
            eachPolygon(f->GetGeometryRef(), [&](auto rings) { out.add(std::move(rings)); });
        }
    if (out.size() > before) std::printf("%s: leaving out what lies in %zu landmark footprint(s)\n", layer.c_str(), out.size() - before);
    const size_t placed = out.size();
    if (OGRLayer* l = db->GetLayerByName("industry_areas"))  // tanks, silos, container stacks and yards (tiler industry)
        for (auto& f : *l)
            if (("," + text(f.get(), "drop") + ",").find("," + layer + ",") != std::string::npos)
                eachPolygon(f->GetGeometryRef(), [&](auto rings) { out.add(std::move(rings)); });
    GDALClose(db);
    if (out.size() > placed) std::printf("%s: leaving out what lies in %zu place(s) of ports and industry\n", layer.c_str(), out.size() - placed);
    return out;
}

void LandmarkFootprints::add(std::vector<std::vector<Pt>> rings) {
    if (rings.empty() || rings[0].size() < 3) return;
    Poly p{std::move(rings), 1e300, 1e300, -1e300, -1e300};
    for (const Pt& q : p.rings[0]) {
        p.x0 = std::min(p.x0, q[0]); p.y0 = std::min(p.y0, q[1]);
        p.x1 = std::max(p.x1, q[0]); p.y1 = std::max(p.y1, q[1]);
    }
    polys_.push_back(std::move(p));
}

bool LandmarkFootprints::covers(Pt p) const {
    for (const Poly& poly : polys_) {
        if (p[0] < poly.x0 || p[0] > poly.x1 || p[1] < poly.y0 || p[1] > poly.y1) continue;
        bool in = false;  // even-odd over all rings
        for (const auto& r : poly.rings)
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                if ((r[i][1] > p[1]) != (r[j][1] > p[1]) &&
                    p[0] < (r[j][0] - r[i][0]) * (p[1] - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                    in = !in;
        if (in) return true;
    }
    return false;
}

std::vector<std::vector<LandmarkFootprints::Pt>> LandmarkFootprints::outside(const std::vector<Pt>& line, double step) const {
    if (empty()) return {line};
    std::vector<std::vector<Pt>> out;
    std::vector<Pt> run;
    auto flush = [&] { if (run.size() >= 2) out.push_back(run); run.clear(); };
    for (size_t i = 0; i < line.size(); ++i) {
        if (i == 0) {
            if (covers(line[0])) continue;
            run.push_back(line[0]);
            continue;
        }
        const Pt a = line[i - 1], b = line[i];
        const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
        const int k = std::max(1, int(std::ceil(len / step)));
        bool prevIn = covers(a);
        Pt prev = a;
        for (int j = 1; j <= k; ++j) {
            const double t = double(j) / k;
            const Pt p{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
            const bool in = covers(p);
            if (in && !prevIn) {  // entering: end the piece at the last point outside
                if (run.empty() || run.back() != prev) run.push_back(prev);
                flush();
            } else if (!in && (prevIn || j == k)) {
                run.push_back(p);  // leaving, or an original vertex
            }
            prevIn = in;
            prev = p;
        }
    }
    flush();
    return out;
}

// --- the layer -------------------------------------------------------------------------------------------------------
int runLandmarks(const LandmarksOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "landmarks";
    fs::remove_all(out);

    AreaMask mask;
    mask.keep = o.clip.empty() ? ws.aoiBuffered : readMaskPolygons(o.clip);
    for (auto& e : o.exclude) mask.drop.push_back(readMaskPolygons(e));

    struct L {
        std::string id, name, model, license, attribution, source;
        double lon, lat, heading, scale, baseEll, visibleFrom;
        Vec3 origin, lo, hi;
    };
    std::vector<L> items;
    GDALDataset* db = openDb(ws);
    if (db) {
        if (OGRLayer* l = db->GetLayerByName("landmarks"))
            for (auto& f : *l) {
                L x{text(f.get(), "id"), text(f.get(), "name"), text(f.get(), "model"), text(f.get(), "license"),
                    text(f.get(), "attribution"), text(f.get(), "source"), num(f.get(), "lon"), num(f.get(), "lat"),
                    num(f.get(), "heading_deg"), num(f.get(), "scale", 1), num(f.get(), "base_ellipsoidal_m"),
                    num(f.get(), "visible_from_m", 3000),
                    {num(f.get(), "origin_x"), num(f.get(), "origin_y"), num(f.get(), "origin_z")},
                    {num(f.get(), "min_x"), num(f.get(), "min_y"), num(f.get(), "min_z")},
                    {num(f.get(), "max_x"), num(f.get(), "max_y"), num(f.get(), "max_z")}};
                if (!mask.kept(x.lon, x.lat)) {
                    std::printf("landmarks: %s is outside this area's mask, left to the area that holds it\n", x.id.c_str());
                    continue;
                }
                items.push_back(std::move(x));
            }
        GDALClose(db);
    }
    if (items.empty()) {
        std::printf("landmarks: none in this workspace (landmarks/landmarks.yaml, the build step landmarks), "
                    "layer not written\n");
        return 0;
    }

    fs::create_directories(out);
    Region total;
    json children = json::array();
    json credits = json::array();
    double maxErr = 0;
    for (const L& x : items) {
        const fs::path src = ws.root / x.model;
        if (!fs::exists(src)) throw std::runtime_error("landmark " + x.id + ": " + src.string() + " is missing");
        fs::copy_file(src, out / (x.id + ".glb"), fs::copy_options::overwrite_existing);

        // Two transforms, because clients scale a tile's geometric error by its transform's scale: the parent
        // (which sets the viewing distance) only turns and places, ENU at the anchor x heading (metres); the content
        // tile scales the model and moves its origin to (0, 0, 0): scale x (p - origin).
        const Enu f = enuFrame(x.lon, x.lat, x.baseEll);
        const double t = x.heading * kDeg, c = std::cos(t), s = std::sin(t);
        const Vec3 ex = f.east * c - f.north * s;  // image of the model's x axis
        const Vec3 ey = f.east * s + f.north * c;
        const Vec3 ez = f.up;
        const json place = {ex[0], ex[1], ex[2], 0, ey[0], ey[1], ey[2], 0, ez[0], ez[1], ez[2], 0,
                            f.origin[0], f.origin[1], f.origin[2], 1};
        const double k = x.scale;
        const json fit = {k, 0, 0, 0, 0, k, 0, 0, 0, 0, k, 0, -k * x.origin[0], -k * x.origin[1], -k * x.origin[2], 1};
        const Vec3 mid = (x.lo + x.hi) * 0.5, half = (x.hi - x.lo) * 0.5;
        const json box = {{"box", {mid[0], mid[1], mid[2], half[0], 0, 0, 0, half[1], 0, 0, 0, half[2]}}};  // model units
        const Vec3 pm = (mid - x.origin) * k, ph = half * k;
        const json placedBox = {{"box", {pm[0], pm[1], pm[2], ph[0], 0, 0, 0, ph[1], 0, 0, 0, ph[2]}}};  // metres
        const Vec3 cx = ex * k, cy = ey * k, cz = ez * k;  // the whole model -> ECEF, for the region
        const Vec3 tr = f.origin - (cx * x.origin[0] + cy * x.origin[1] + cz * x.origin[2]);
        Region r;
        for (int k = 0; k < 8; ++k) {
            const Vec3 p{k & 1 ? x.hi[0] : x.lo[0], k & 2 ? x.hi[1] : x.lo[1], k & 4 ? x.hi[2] : x.lo[2]};
            const Vec3 g = ecefToGeodetic(tr + cx * p[0] + cy * p[1] + cz * p[2]);
            r.w = std::min(r.w, g[0] * kDeg); r.e = std::max(r.e, g[0] * kDeg);
            r.s = std::min(r.s, g[1] * kDeg); r.n = std::max(r.n, g[1] * kDeg);
            r.addHeight(g[2]);
        }
        total.add(r);
        const double err = std::max(1.0, x.visibleFrom / 30.0);
        maxErr = std::max(maxErr, err);
        json props = {{"id", x.id}, {"name", x.name}};
        if (!x.license.empty()) props["license"] = x.license;
        if (!x.attribution.empty()) props["attribution"] = x.attribution;
        if (!x.source.empty()) props["source"] = x.source;
        json content = {{"boundingVolume", box}, {"geometricError", 0.0}, {"transform", fit},
                        {"content", {{"uri", x.id + ".glb"}}}, {"metadata", {{"class", "landmark"}, {"properties", props}}}};
        children.push_back({{"boundingVolume", placedBox}, {"geometricError", err}, {"refine", "REPLACE"},
                            {"transform", place}, {"children", json::array({content})}});
        std::string credit = x.name;
        if (!x.attribution.empty()) credit += ": " + x.attribution;
        if (!x.license.empty()) credit += " (" + x.license + ")";
        credits.push_back(credit);
        std::printf("landmarks: %s at %.6f, %.6f, %.2f m (ellipsoidal), heading %.1f, scale %g, %.0f x %.0f x %.0f m, "
                    "visible within ~%.0f m\n", x.id.c_str(), x.lat, x.lon, x.baseEll, x.heading, x.scale,
                    (x.hi[0] - x.lo[0]) * x.scale, (x.hi[1] - x.lo[1]) * x.scale, (x.hi[2] - x.lo[2]) * x.scale, x.visibleFrom);
    }
    const double rootErr = std::max(2.0 * maxErr, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"}, {"children", children}};
    json doc = tilesetDoc(root, rootErr, {{"digital_twin", {{"layer", "landmarks"}, {"attribution", credits}}}});
    json strProp = {{"type", "STRING"}};
    doc["schema"] = {{"id", "landmarks"},
                     {"classes", {{"landmark", {{"name", "Placed 3D model"},
                                                {"properties", {{"id", strProp}, {"name", strProp}, {"license", strProp},
                                                                {"attribution", strProp}, {"source", strProp}}}}}}}};
    writeJson(out / "tileset.json", doc, 1);
    std::printf("landmarks: %zu model(s), %.1fs\n", items.size(), timer.seconds());
    return 0;
}

}  // namespace st
