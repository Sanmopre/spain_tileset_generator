// spain-tiler buildings: extruded OSM footprints with per-building metadata (EXT_mesh_features).
#include <cmath>
#include <cstdio>
#include <map>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;
using Ring = std::vector<Pt>;

struct Building {
    std::string osmId, type, name;
    double height = 6, levels = std::numeric_limits<double>::quiet_NaN();
    double groundMin = 0, groundMax = 0, groundMean = 0, area = 0;
    std::vector<std::vector<Ring>> polys;  // EPSG:25830, ring 0 exterior
    double lon = 0, lat = 0;               // centroid
};

double signedArea(const Ring& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += (r[j][0] - r[i][0]) * (r[j][1] + r[i][1]);
    return a / 2;  // > 0 for counter-clockwise
}

std::array<float, 3> colorFor(const std::string& type) {
    static const std::map<std::string, std::array<float, 3>> c = {
        {"house", {0.87f, 0.80f, 0.68f}},      {"residential", {0.87f, 0.80f, 0.68f}},
        {"apartments", {0.85f, 0.76f, 0.64f}}, {"detached", {0.88f, 0.82f, 0.70f}},
        {"terrace", {0.86f, 0.78f, 0.66f}},    {"commercial", {0.70f, 0.78f, 0.86f}},
        {"retail", {0.72f, 0.80f, 0.88f}},     {"office", {0.68f, 0.76f, 0.86f}},
        {"industrial", {0.66f, 0.66f, 0.68f}}, {"warehouse", {0.62f, 0.62f, 0.64f}},
        {"church", {0.86f, 0.74f, 0.55f}},     {"chapel", {0.86f, 0.74f, 0.55f}},
        {"school", {0.88f, 0.70f, 0.60f}},     {"garage", {0.60f, 0.56f, 0.52f}},
        {"shed", {0.58f, 0.52f, 0.46f}},       {"farm_auxiliary", {0.70f, 0.62f, 0.50f}},
        {"barn", {0.66f, 0.52f, 0.40f}}};
    auto it = c.find(type);
    return it != c.end() ? it->second : std::array<float, 3>{0.80f, 0.79f, 0.77f};
}

// Minimum-area enclosing rectangle (rotating calipers over the convex hull) for coarse boxes.
Ring minAreaRect(const Ring& pts) {
    Ring p = pts;
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    if (p.size() < 3) return pts;
    auto crossz = [](const Pt& o, const Pt& a, const Pt& b) {
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    };
    Ring hull(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && crossz(hull[k - 2], hull[k - 1], p[i]) <= 0) --k;
        hull[k++] = p[i];
    }
    hull.resize(k - 1);
    double best = 1e300;
    Ring rect;
    for (size_t i = 0; i < hull.size(); ++i) {
        const Pt& a = hull[i];
        const Pt& b = hull[(i + 1) % hull.size()];
        double ex = b[0] - a[0], ey = b[1] - a[1], len = std::hypot(ex, ey);
        if (len == 0) continue;
        ex /= len; ey /= len;
        double lo1 = 1e300, hi1 = -1e300, lo2 = 1e300, hi2 = -1e300;
        for (auto& q : hull) {
            const double u = q[0] * ex + q[1] * ey, v = -q[0] * ey + q[1] * ex;
            lo1 = std::min(lo1, u); hi1 = std::max(hi1, u);
            lo2 = std::min(lo2, v); hi2 = std::max(hi2, v);
        }
        const double area = (hi1 - lo1) * (hi2 - lo2);
        if (area < best) {
            best = area;
            auto P = [&](double u, double v) { return Pt{u * ex - v * ey, u * ey + v * ex}; };
            rect = {P(lo1, lo2), P(hi1, lo2), P(hi1, hi2), P(lo1, hi2)};
        }
    }
    return rect;
}

struct MeshOut {
    std::vector<float> pos, nrm, col, fid;
    std::vector<uint32_t> idx;
};

// Extrude one polygon (rings in EPSG:25830) between base and roof ellipsoidal heights.
void extrude(const std::vector<Ring>& rings, double base, double roof, float featureId, std::array<float, 3> color,
             const Projector& proj, const Vec3& center, MeshOut& m) {
    if (rings.empty() || rings[0].size() < 3) return;
    auto ecef = [&](const Pt& p, double h) {
        double x = p[0], y = p[1];
        proj.toGeo(x, y);
        return toYUp(geodeticToEcef(x, y, h) - center);
    };
    auto upAt = [&](const Pt& p) {
        double x = p[0], y = p[1];
        proj.toGeo(x, y);
        return toYUp(ellipsoidNormal(x, y));
    };
    auto add = [&](const Vec3& p, const Vec3& n, const std::array<float, 3>& c) {
        m.pos.insert(m.pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        m.col.insert(m.col.end(), c.begin(), c.end());
        m.fid.push_back(featureId);
        return uint32_t(m.pos.size() / 3 - 1);
    };
    // Normalise orientation: exterior CCW, holes CW; drop the closing duplicate.
    std::vector<Ring> rs;
    for (size_t i = 0; i < rings.size(); ++i) {
        Ring r = rings[i];
        if (r.size() > 1 && r.front() == r.back()) r.pop_back();
        if (r.size() < 3) continue;
        const bool ccw = signedArea(r) > 0;
        if ((i == 0) != ccw) std::reverse(r.begin(), r.end());
        rs.push_back(r);
    }
    if (rs.empty()) return;
    const Vec3 up = upAt(rs[0][0]);
    // Walls: for CCW rings the outside is on the right of each edge.
    const std::array<float, 3> wallC = color;
    for (auto& r : rs)
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt& a = r[i];
            const Pt& b = r[(i + 1) % r.size()];
            const Vec3 b0 = ecef(a, base), b1 = ecef(b, base), t0 = ecef(a, roof), t1 = ecef(b, roof);
            Vec3 n = normalize(cross(b1 - b0, t1 - b0));
            const uint32_t i0 = add(b0, n, wallC), i1 = add(b1, n, wallC), i2 = add(t1, n, wallC), i3 = add(t0, n, wallC);
            m.idx.insert(m.idx.end(), {i0, i1, i2, i0, i2, i3});
        }
    // Flat roof with earcut (in local coordinates to keep precision).
    const Pt o = rs[0][0];
    std::vector<std::vector<Pt>> poly;
    std::vector<Pt> flat;
    for (auto& r : rs) {
        std::vector<Pt> lr;
        for (auto& p : r) { lr.push_back({p[0] - o[0], p[1] - o[1]}); flat.push_back(p); }
        poly.push_back(lr);
    }
    const std::vector<uint32_t> tri = mapbox::earcut<uint32_t>(poly);
    const std::array<float, 3> roofC{color[0] * 0.85f, color[1] * 0.85f, color[2] * 0.85f};
    std::vector<uint32_t> vi;
    for (auto& p : flat) vi.push_back(add(ecef(p, roof), up, roofC));
    for (size_t i = 0; i + 2 < tri.size(); i += 3) {
        uint32_t a = tri[i], b = tri[i + 1], c = tri[i + 2];
        const double s = (flat[b][0] - flat[a][0]) * (flat[c][1] - flat[a][1]) -
                         (flat[b][1] - flat[a][1]) * (flat[c][0] - flat[a][0]);
        if (s < 0) std::swap(b, c);
        m.idx.insert(m.idx.end(), {vi[a], vi[b], vi[c]});
    }
}

std::vector<uint8_t> buildGlb(const std::vector<const Building*>& bs, bool coarse, const Projector& proj) {
    double lonS = 0, latS = 0, hS = 0;
    for (auto* b : bs) { lonS += b->lon; latS += b->lat; hS += b->groundMean; }
    const double n = double(bs.size());
    const Vec3 center = geodeticToEcef(lonS / n, latS / n, hS / n);
    MeshOut m;
    for (size_t i = 0; i < bs.size(); ++i) {
        const Building& b = *bs[i];
        const double base = b.groundMin - 1.0;  // sink slightly: the terrain mesh has up to 0.5 m error
        const double roof = std::max(b.groundMean + b.height, b.groundMax + 1.0);
        const auto col = colorFor(b.type);
        if (coarse) {
            Ring all;
            for (auto& p : b.polys) all.insert(all.end(), p[0].begin(), p[0].end());
            extrude({minAreaRect(all)}, base, roof, float(i), col, proj, center, m);
        } else {
            for (auto& p : b.polys) extrude(p, base, roof, float(i), col, proj, center, m);
        }
    }
    GltfBuilder g;
    const int pa = g.addVec3(m.pos, true);
    const int na = g.addVec3(m.nrm, false);
    const int ca = g.addVec3(m.col, false);
    const int fa = g.addScalarF(m.fid);
    const int ia = g.addIndices(m.idx, uint32_t(m.pos.size() / 3));
    const int mat = g.addMaterial({{"name", "building"},
                                   {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0},
                                                             {"roughnessFactor", 0.9}}}});
    std::vector<std::string> ids, types, names;
    std::vector<float> heights, levels, ground;
    for (auto* b : bs) {
        ids.push_back(b->osmId);
        types.push_back(b->type);
        names.push_back(b->name);
        heights.push_back(float(b->height));
        levels.push_back(std::isnan(b->levels) ? -1.f : float(b->levels));
        ground.push_back(float(b->groundMin));
    }
    json schema = {{"id", "spain_buildings"},
                   {"classes",
                    {{"building",
                      {{"properties",
                        {{"osm_id", {{"type", "STRING"}}},
                         {"building", {{"type", "STRING"}}},
                         {"name", {{"type", "STRING"}}},
                         {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                         {"levels", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}},
                         {"ground_height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}}}}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},
                  {"height", g.floatColumn(heights)},
                  {"levels", g.floatColumn(levels)},
                  {"ground_height", g.floatColumn(ground)}};
    // A string column whose values are all empty would need a zero-length buffer view, which glTF
    // forbids; optional properties can simply be left out of the table instead.
    auto anyText = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
    };
    if (anyText(types)) props["building"] = g.stringColumn(types);
    if (anyText(names)) props["name"] = g.stringColumn(names);
    json table = {{"class", "building"}, {"count", bs.size()}, {"properties", props}};
    g.doc()["extensions"]["EXT_structural_metadata"] = {{"schema", schema}, {"propertyTables", json::array({table})}};
    json prim = {{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"COLOR_0", ca}, {"_FEATURE_ID_0", fa}}},
                 {"indices", ia},
                 {"material", mat},
                 {"mode", 4},
                 {"extensions",
                  {{"EXT_mesh_features",
                    {{"featureIds", json::array({{{"featureCount", bs.size()}, {"attribute", 0}, {"propertyTable", 0},
                                                  {"label", "building"}}})}}}}}};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const int mesh = g.addMesh({{"name", coarse ? "building boxes" : "buildings"}, {"primitives", json::array({prim})}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

double field(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return fallback;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : fallback;
}

}  // namespace

int runBuildings(const BuildingsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "buildings";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    GDALDataset* db = GDALDataset::FromHandle(
        GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!db) throw std::runtime_error("cannot open " + ws.db().string());
    OGRLayer* layer = db->GetLayerByName("osm_buildings");
    if (!layer) throw std::runtime_error("no osm_buildings layer in the workspace database");
    Projector proj;

    std::vector<Building> bs;
    size_t skipped = 0;
    for (auto& f : *layer) {
        OGRGeometry* geom = f->GetGeometryRef();
        if (!geom) continue;
        Building b;
        b.osmId = f->GetFieldAsString("osm_id");
        b.type = f->GetFieldAsString("building");
        b.name = f->GetFieldAsString("name");
        b.groundMin = field(f.get(), "ground_min", NAN);
        b.groundMax = field(f.get(), "ground_max", b.groundMin);
        b.groundMean = field(f.get(), "ground_mean", b.groundMin);
        if (std::isnan(b.groundMin)) { ++skipped; continue; }
        b.levels = field(f.get(), "levels", NAN);
        b.height = field(f.get(), "height", NAN);
        if (std::isnan(b.height) || b.height <= 0) b.height = std::isnan(b.levels) ? 6.0 : b.levels * 3.0 + 1.0;
        b.height = std::clamp(b.height, 2.0, 300.0);
        b.area = field(f.get(), "area_m2", 0);
        auto addPoly = [&](const OGRPolygon* p) {
            std::vector<Ring> rings;
            auto conv = [](const OGRLinearRing* lr) {
                Ring r;
                for (int i = 0; i < lr->getNumPoints(); ++i) r.push_back({lr->getX(i), lr->getY(i)});
                return r;
            };
            rings.push_back(conv(p->getExteriorRing()));
            for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(conv(p->getInteriorRing(i)));
            b.polys.push_back(rings);
        };
        const auto gt = wkbFlatten(geom->getGeometryType());
        if (gt == wkbPolygon) addPoly(geom->toPolygon());
        else if (gt == wkbMultiPolygon)
            for (auto* p : *geom->toMultiPolygon()) addPoly(p);
        if (b.polys.empty()) continue;
        // area-weighted centroid of the exterior rings (OGR's Centroid() needs GEOS, not built in)
        double cx = 0, cy = 0, aw = 0;
        for (auto& p : b.polys) {
            const Ring& r = p[0];
            for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
                const double c = r[j][0] * r[i][1] - r[i][0] * r[j][1];
                cx += (r[j][0] + r[i][0]) * c;
                cy += (r[j][1] + r[i][1]) * c;
                aw += c;
            }
        }
        if (std::abs(aw) < 1e-9) { cx = b.polys[0][0][0][0]; cy = b.polys[0][0][0][1]; }
        else { cx /= 3 * aw; cy /= 3 * aw; }
        b.lon = cx;
        b.lat = cy;
        proj.toGeo(b.lon, b.lat);
        bs.push_back(std::move(b));
    }
    GDALClose(db);
    std::printf("buildings: %zu footprints (%zu without ground height skipped)\n", bs.size(), skipped);

    std::map<TileId, std::vector<const Building*>> fine, coarse;
    for (auto& b : bs) {
        const TileId t = tileAt(o.contentLevel, b.lon, b.lat);
        fine[t].push_back(&b);
        if (b.area >= o.coarseMinArea) coarse[t.ancestor(o.coarseLevel)].push_back(&b);
    }

    struct Job { TileId id; bool coarse; };
    std::vector<Job> jobs;
    for (auto& [t, v] : fine) jobs.push_back({t, false});
    for (auto& [t, v] : coarse) jobs.push_back({t, true});
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) projs.push_back(std::make_unique<Projector>());
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned t) {
        const auto& j = jobs[i];
        const auto& list = j.coarse ? coarse[j.id] : fine[j.id];
        writeFile(out / (j.id.path() + ".glb"), buildGlb(list, j.coarse, *projs[t]));
        Region r;
        for (auto* b : list) {
            for (auto& p : b->polys)
                for (auto& pt : p[0]) {
                    double x = pt[0], y = pt[1];
                    projs[t]->toGeo(x, y);
                    r.addRect({x, y, x, y});
                }
            r.addHeight(b->groundMin - 1.0);
            r.addHeight(std::max(b->groundMean + b->height, b->groundMax + 1.0));
        }
        regions[i] = r;
    });

    // Tree: root -> coarse-level tiles (boxes of large buildings) -> content-level tiles (all buildings).
    std::map<TileId, Region> fineR, coarseR;
    std::map<TileId, std::vector<TileId>> kids;
    for (size_t i = 0; i < jobs.size(); ++i) (jobs[i].coarse ? coarseR : fineR)[jobs[i].id] = regions[i];
    for (auto& [t, r] : fineR) kids[t.ancestor(o.coarseLevel)].push_back(t);
    Region total;
    json children = json::array();
    for (auto& [ct, list] : kids) {
        Region cr;
        json kj = json::array();
        for (auto& t : list) {
            cr.add(fineR[t]);
            kj.push_back({{"boundingVolume", fineR[t].toJson()}, {"geometricError", 0.0},
                          {"content", {{"uri", t.path() + ".glb"}}}});
        }
        json node = {{"geometricError", o.detailError}, {"refine", "REPLACE"}, {"children", kj}};
        if (coarseR.count(ct)) {
            cr.add(coarseR[ct]);
            node["content"] = {{"uri", ct.path() + ".glb"}};
        }
        node["boundingVolume"] = cr.toJson();
        total.add(cr);
        children.push_back(node);
    }
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", 1000.0}, {"refine", "REPLACE"},
                 {"children", children}};
    writeJson(out / "tileset.json",
              tilesetDoc(root, 2000.0, {{"layer", "buildings"}, {"buildings", bs.size()},
                                        {"content_level", o.contentLevel}, {"coarse_level", o.coarseLevel}}),
              1);
    std::printf("buildings: %zu content tiles + %zu coarse tiles in %.1fs\n", fine.size(), coarse.size(),
                timer.seconds());
    return 0;
}

}  // namespace st
