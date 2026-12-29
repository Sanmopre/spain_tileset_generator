// tiler water: separate layer of water surfaces for engines that render water with their own material.
//
// Input: the build step hydro's water_bodies and water_courses (OSM water fused with national hydrography and
// satellite water, with `draw` = 0 for water that is mostly not there), or in workspaces without that step the OSM water
// polygons (osm_land) and waterways (osm_waterways); and the sea (norm/sea.gpkg).
//
// Standing water (reservoirs, lakes, ponds) becomes a flat surface at the body's level.
// The level is the median orthometric DEM height inside the polygon: a LiDAR DEM is hydro-flattened over water, so
// this is the water level at LiDAR time. When the national hydrography gives the body a level above that (its
// mapped level: a reservoir that was low when the LiDAR flew), at most --max-level-raise above and not above a dam
// crest touching it, the mapped level is used: the water then reaches the mapped shore instead of the drought-time one.
// The surface is level in orthometric heights (a true water level), and is converted per vertex to ellipsoidal
// heights with N = DEM_ellipsoidal - DEM_orthometric.
// Banks inside the polygon that rise above the level keep hiding the surface, so the shoreline comes from the
// terrain, not from the polygon edge.
//
// Flowing water (waterways buffered to their width) becomes a ribbon that follows the channel downhill.
// Each cross-section takes the lowest DEM height across the width, never higher than the one upstream.
//
// Rivers mapped as areas (water_bodies.river = 1) follow the levels along the course that the build step hydro found
// (norm/water.tif): the surface slopes down with the river and falls at its weirs. They carry the direction of the flow.
//
// Depth: where norm/water.tif has a bed (rivers, lakes, reservoirs), each vertex carries how much of the bed the water over it
// hides (COLOR_0 alpha), and the terrain layer has the bed.
//
// Surfaces are tessellated to short edges (so they follow the ellipsoid) and cut into content tiles by
// triangle centroid: no polygon clipping is needed and tiles join without gaps.
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>

#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "mask.hpp"
#include "water_level.hpp"
#include "waterworks.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // workspace CRS easting, northing
using Ring = std::vector<Pt>;

struct Body {
    std::string osmId, name, waterway;  // waterway empty for standing water
    std::string source = "osm";         // osm, <hydrography id>, osm+<hydrography id>, gsw (satellite), coastline
    std::string persistence;            // permanent, seasonal, sporadic, intermittent or "" (unknown)
    std::string levelSource;            // dem, <hydrography id> (mapped level), sea, channel
    double mappedLevel = NAN, damCrest = NAN, occurrence = NAN;
    bool flowing = false;  // a river: a ribbon along `line`, or an area (`polys`) whose level comes from norm/water.tif
    double depthMax = NAN;
    std::string depthSource;  // survey, dam, width, shore (estimates), "" unknown
    bool ribbon() const { return !line.empty(); }
    bool sea = false;  // the sea from the OSM coastline (norm/sea.gpkg): level 0 m, large triangles
    double width = 0, area = 0;
    double level = NAN;  // orthometric water level (standing); mean channel level (flowing)
    std::vector<std::vector<Ring>> polys;  // standing: rings, ring 0 exterior
    Ring line;                             // flowing: centre line, downstream order
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;  // bbox
    void extend(const Pt& p) {
        x0 = std::min(x0, p[0]); y0 = std::min(y0, p[1]);
        x1 = std::max(x1, p[0]); y1 = std::max(y1, p[1]);
    }
};

struct Vtx {
    double e, n;       // workspace CRS
    double lon, lat;   // degrees
    double h;          // ellipsoidal height of the surface
    float fe, fn;      // flow direction (east, north), length 1 to 2: 1 + share of white water; 0 for standing water
    int body;
    float cover = 1;   // 0..1: share of the bed the water hides there, seen from above; 1 where the depth is unknown
};
struct Tri {
    uint32_t a, b, c;
};

double field(OGRFeature* f, const char* name, double fallback) {
    const int i = f->GetFieldIndex(name);
    if (i < 0 || !f->IsFieldSetAndNotNull(i)) return fallback;
    const double v = f->GetFieldAsDouble(i);
    return std::isfinite(v) ? v : fallback;
}

bool pointInRings(const std::vector<Ring>& rings, double x, double y) {
    bool in = false;
    for (auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if ((r[i][1] > y) != (r[j][1] > y) &&
                x < (r[j][0] - r[i][0]) * (y - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0])
                in = !in;
    return in;
}

// Geoid undulation from the workspace's geoid grid (norm/geoid.tif, lon/lat degrees), bilinear. Over the open sea
// there is no DEM pair to take N from, so the grid is read directly.
class GeoidGrid {
public:
    explicit GeoidGrid(const fs::path& p) {
        if (!fs::exists(p)) return;
        GDALDataset* ds = GDALDataset::FromHandle(GDALOpen(p.string().c_str(), GA_ReadOnly));
        if (!ds) return;
        w_ = ds->GetRasterXSize();
        h_ = ds->GetRasterYSize();
        ds->GetGeoTransform(gt_);
        int ok = 0;
        const double nd = ds->GetRasterBand(1)->GetNoDataValue(&ok);
        data_.resize(size_t(w_) * h_);
        if (ds->GetRasterBand(1)->RasterIO(GF_Read, 0, 0, w_, h_, data_.data(), w_, h_, GDT_Float32, 0, 0) != CE_None)
            data_.clear();
        if (ok)
            for (auto& v : data_)
                if (v == float(nd)) v = NAN;
        GDALClose(ds);
    }
    bool valid() const { return !data_.empty(); }
    double at(double lon, double lat) const {
        if (data_.empty()) return NAN;
        const double fx = (lon - gt_[0]) / gt_[1] - 0.5, fy = (lat - gt_[3]) / gt_[5] - 0.5;
        const int x = int(std::floor(fx)), y = int(std::floor(fy));
        if (x < 0 || y < 0 || x + 1 >= w_ || y + 1 >= h_) return NAN;
        const double tx = fx - x, ty = fy - y;
        auto g = [&](int c, int r) { return double(data_[size_t(r) * w_ + c]); };
        return (g(x, y) * (1 - tx) + g(x + 1, y) * tx) * (1 - ty) + (g(x, y + 1) * (1 - tx) + g(x + 1, y + 1) * tx) * ty;
    }

private:
    int w_ = 0, h_ = 0;
    double gt_[6]{};
    std::vector<float> data_;
};

class MeshBuilder {
public:
    MeshBuilder(const Projector& proj, DemCache& dem, const GeoidGrid& geoid, double offset, double maxEdge)
        : proj_(proj), dem_(dem), geoid_(geoid), offset_(offset), maxEdge_(maxEdge) {}
    void setMaxEdge(double m) { maxEdge_ = m; }
    std::vector<Vtx> v;
    std::vector<Tri> t;

    // Surface vertex: orthometric level H at (e, n) -> ellipsoidal height via the local geoid undulation.
    uint32_t add(double e, double n, double level, float fe, float fn, int body, double fallbackN) {
        double lon = e, lat = n;
        proj_.toGeo(lon, lat);
        double N = geoid_.at(lon, lat);  // the grid the DEM build used, so water and terrain agree
        if (!std::isfinite(N)) N = dem_.undulation(e, n);
        if (!std::isfinite(N)) N = fallbackN;
        v.push_back({e, n, lon, lat, level + N + offset_, fe, fn, body});
        return uint32_t(v.size() - 1);
    }

    // Counter-clockwise seen from above (front face up).
    void tri(uint32_t a, uint32_t b, uint32_t c) {
        const double s = (v[b].e - v[a].e) * (v[c].n - v[a].n) - (v[b].n - v[a].n) * (v[c].e - v[a].e);
        if (std::abs(s) < 1e-9) return;
        if (s < 0) std::swap(b, c);
        t.push_back({a, b, c});
    }

    // The level (orthometric) at a point of a body: one level, or a river's along its course.
    double levelAt(double e, double n, const Body& b) {
        if (!b.flowing) return b.level;
        const double z = dem_.waterLevel(e, n);
        return std::isfinite(z) ? z : b.level;
    }

    // Triangle on a surface, split on its longest edge until every edge is at most maxEdge, and at most kFall where the
    // surface falls along it.
    void flatTri(uint32_t a, uint32_t b, uint32_t c, const Body& on, int body, double fallbackN, int depth = 0) {
        auto len2 = [&](uint32_t p, uint32_t q) {  // 0: short enough (only the edge itself decides, so neighbours agree)
            const double de = v[p].e - v[q].e, dn = v[p].n - v[q].n, d = de * de + dn * dn;
            if (d > maxEdge_ * maxEdge_) return d;
            return on.flowing && d > kFall * kFall && std::abs(v[p].h - v[q].h) > 0.12 ? d : 0.0;
        };
        const double ab = len2(a, b), bc = len2(b, c), ca = len2(c, a);
        const double longest = std::max({ab, bc, ca});
        if (longest <= 0 || depth > 32) { tri(a, b, c); return; }
        // rotate so that (a, b) is the longest edge
        if (bc == longest) { std::tie(a, b, c) = std::tuple{b, c, a}; }
        else if (ca == longest) { std::tie(a, b, c) = std::tuple{c, a, b}; }
        const uint32_t m = midpoint(a, b, on, body, fallbackN);
        flatTri(a, m, c, on, body, fallbackN, depth + 1);
        flatTri(m, b, c, on, body, fallbackN, depth + 1);
    }

private:
    static constexpr double kFall = 5.0;  // m
    const Projector& proj_;
    DemCache& dem_;
    const GeoidGrid& geoid_;
    double offset_, maxEdge_;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> mids_;  // shared midpoints: no T-junctions inside a body
    uint32_t midpoint(uint32_t a, uint32_t b, const Body& on, int body, double fallbackN) {
        const auto key = std::minmax(a, b);
        auto it = mids_.find(key);
        if (it != mids_.end()) return it->second;
        const double e = 0.5 * (v[a].e + v[b].e), n = 0.5 * (v[a].n + v[b].n);
        const uint32_t m = add(e, n, levelAt(e, n, on), 0.f, 0.f, body, fallbackN);
        mids_[key] = m;
        return m;
    }
};

void buildStanding(MeshBuilder& mb, const Body& b, int bodyIdx, double fallbackN) {
    for (auto& poly : b.polys) {
        if (poly.empty() || poly[0].size() < 3) continue;
        const Pt o = poly[0][0];
        std::vector<std::vector<Pt>> local;
        std::vector<uint32_t> ids;
        for (auto& r : poly) {
            std::vector<Pt> lr;
            for (auto& p : r) {
                lr.push_back({p[0] - o[0], p[1] - o[1]});
                ids.push_back(mb.add(p[0], p[1], mb.levelAt(p[0], p[1], b), 0.f, 0.f, bodyIdx, fallbackN));
            }
            local.push_back(lr);
        }
        const std::vector<uint32_t> tri = mapbox::earcut<uint32_t>(local);
        for (size_t i = 0; i + 2 < tri.size(); i += 3)
            mb.flatTri(ids[tri[i]], ids[tri[i + 1]], ids[tri[i + 2]], b, bodyIdx, fallbackN);
    }
}

// Ribbon along the centre line. Cross-sections every `step` metres; quads whose centre lies in standing water
// are dropped (the lake surface already covers them).
void buildFlowing(MeshBuilder& mb, Body& b, int bodyIdx, DemCache& dem, double step,
                  const std::vector<Body>& bodies, const std::vector<int>& standing, double fallbackN) {
    Ring pts;
    for (size_t i = 0; i + 1 < b.line.size(); ++i) {
        const Pt& p = b.line[i];
        const Pt& q = b.line[i + 1];
        const double len = std::hypot(q[0] - p[0], q[1] - p[1]);
        const int n = std::max(1, int(std::ceil(len / step)));
        for (int k = 0; k < n; ++k) pts.push_back({p[0] + (q[0] - p[0]) * k / n, p[1] + (q[1] - p[1]) * k / n});
    }
    if (!b.line.empty()) pts.push_back(b.line.back());
    if (pts.size() < 2) return;
    const double half = 0.5 * b.width;
    std::vector<Pt> dir(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        const Pt& a = pts[i ? i - 1 : 0];
        const Pt& c = pts[std::min(i + 1, pts.size() - 1)];
        const double dx = c[0] - a[0], dy = c[1] - a[1], l = std::hypot(dx, dy);
        dir[i] = l > 0 ? Pt{dx / l, dy / l} : Pt{1, 0};
    }
    // Lowest point of each cross-section, never above the one upstream.
    std::vector<double> lvl(pts.size(), NAN);
    std::vector<bool> valid(pts.size(), false);
    double prev = NAN, sum = 0;
    int count = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const double px = -dir[i][1], py = dir[i][0];
        double lo = NAN;
        for (double s : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            const double h = dem.ortho(pts[i][0] + px * half * s, pts[i][1] + py * half * s);
            if (std::isfinite(h) && !(h >= lo)) lo = h;
        }
        valid[i] = std::isfinite(lo);  // no DEM: outside the workspace, no surface there
        if (!std::isfinite(lo)) lo = prev;
        if (std::isfinite(prev) && lo > prev) lo = prev;
        lvl[i] = lo;
        prev = lo;
        if (std::isfinite(lo)) { sum += lo; ++count; }
    }
    // Sections before the first valid sample take the first valid level.
    double first = NAN;
    for (double h : lvl) if (std::isfinite(h)) { first = h; break; }
    if (!std::isfinite(first)) return;
    for (auto& h : lvl) if (!std::isfinite(h)) h = first; else break;
    b.level = sum / count;

    auto inStanding = [&](double x, double y) {
        for (int si : standing) {
            const Body& s = bodies[si];
            if (x < s.x0 || x > s.x1 || y < s.y0 || y > s.y1) continue;
            for (auto& poly : s.polys)
                if (pointInRings(poly, x, y)) return true;
        }
        return false;
    };
    std::vector<std::array<uint32_t, 2>> sec(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        const double px = -dir[i][1], py = dir[i][0];
        const float fe = float(dir[i][0]), fn = float(dir[i][1]);
        sec[i] = {mb.add(pts[i][0] + px * half, pts[i][1] + py * half, lvl[i], fe, fn, bodyIdx, fallbackN),
                  mb.add(pts[i][0] - px * half, pts[i][1] - py * half, lvl[i], fe, fn, bodyIdx, fallbackN)};
    }
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const double cx = 0.5 * (pts[i][0] + pts[i + 1][0]), cy = 0.5 * (pts[i][1] + pts[i + 1][1]);
        if (!valid[i] || !valid[i + 1] || inStanding(cx, cy)) continue;
        mb.tri(sec[i][0], sec[i][1], sec[i + 1][1]);
        mb.tri(sec[i][0], sec[i + 1][1], sec[i + 1][0]);
    }
}

json waterMaterial(bool flowing, double offset, const std::string& crs) {
    // Linear base colour, semi-transparent: a usable fallback for clients without a water shader.
    const json color = flowing ? json{0.035, 0.10, 0.11, 0.8} : json{0.02, 0.075, 0.11, 0.75};
    return {{"name", flowing ? "water_flowing" : "water_standing"},
            {"alphaMode", "BLEND"},
            {"pbrMetallicRoughness",
             {{"baseColorFactor", color}, {"metallicFactor", 0.0}, {"roughnessFactor", flowing ? 0.2 : 0.06}}},
            {"extras",
             {{"water", true},
              {"water_type", flowing ? "flowing" : "standing"},
              {"surface_offset_m", offset},
              {"texcoord_0", "metres east, north of the layer's uv_origin (" + crs + ")"},
              {"texcoord_1", "flow direction (east, north), length 1 + share of white water; 0 for standing water"},
              {"color_0", "alpha: share of the bed the water hides, seen from above; 1: depth unknown (no bed in the terrain)"}}}};
}

std::vector<uint8_t> buildGlb(const std::vector<Vtx>& verts, const std::vector<Tri>& tris,
                              const std::vector<uint32_t>& triIds, const std::vector<Body>& bodies,
                              const Pt& uvOrigin, double offset, const Workspace& ws) {
    const RegionInfo& rg = ws.region;
    const std::string hydId = rg.hydrographyId.empty() ? "national" : rg.hydrographyId;
    const std::string hydName = rg.hydrographyName.empty() ? "national hydrography" : rg.hydrographyName;
    // Local vertices and per-tile feature table.
    std::map<uint32_t, uint32_t> remap;
    std::map<int, uint32_t> featureOf;
    std::vector<int> features;
    for (uint32_t ti : triIds)
        for (uint32_t vi : {tris[ti].a, tris[ti].b, tris[ti].c})
            if (!remap.count(vi)) {
                remap[vi] = 0;
                if (!featureOf.count(verts[vi].body)) {
                    featureOf[verts[vi].body] = uint32_t(features.size());
                    features.push_back(verts[vi].body);
                }
            }
    Vec3 center{0, 0, 0};
    for (auto& [vi, _] : remap) center = center + geodeticToEcef(verts[vi].lon, verts[vi].lat, verts[vi].h);
    center = center * (1.0 / double(remap.size()));

    GltfBuilder g;
    json prims = json::array();
    for (bool flowing : {false, true}) {
        std::vector<float> pos, nrm, uv0, uv1, fid, col;
        bool bed = false;
        std::vector<uint32_t> idx;
        std::map<uint32_t, uint32_t> local;
        for (uint32_t ti : triIds) {
            if (bodies[verts[tris[ti].a].body].flowing != flowing) continue;
            for (uint32_t vi : {tris[ti].a, tris[ti].b, tris[ti].c}) {
                auto it = local.find(vi);
                if (it == local.end()) {
                    const Vtx& x = verts[vi];
                    const Vec3 p = toYUp(geodeticToEcef(x.lon, x.lat, x.h) - center);
                    const Vec3 nn = toYUp(ellipsoidNormal(x.lon, x.lat));
                    pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
                    nrm.insert(nrm.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
                    uv0.insert(uv0.end(), {float(x.e - uvOrigin[0]), float(x.n - uvOrigin[1])});
                    uv1.insert(uv1.end(), {x.fe, x.fn});
                    col.insert(col.end(), {1.f, 1.f, 1.f, x.cover});
                    bed = bed || x.cover < 1.f;
                    fid.push_back(float(featureOf[x.body]));
                    it = local.emplace(vi, uint32_t(pos.size() / 3 - 1)).first;
                }
                idx.push_back(it->second);
            }
        }
        if (idx.empty()) continue;
        const int pa = g.addVec3(pos, true);
        const int na = g.addVec3(nrm, false);
        const int t0 = g.addVec2(uv0);
        const int t1 = g.addVec2(uv1);
        const int fa = g.addScalarF(fid);
        const int ia = g.addIndices(idx, uint32_t(pos.size() / 3));
        const int mat = g.addMaterial(waterMaterial(flowing, offset, ws.crs));  // only materials that are used
        json attributes = {{"POSITION", pa}, {"NORMAL", na}, {"TEXCOORD_0", t0}, {"TEXCOORD_1", t1}, {"_FEATURE_ID_0", fa}};
        if (bed) attributes["COLOR_0"] = g.addVec4(col);
        prims.push_back({{"attributes", attributes},
                         {"indices", ia},
                         {"material", mat},
                         {"mode", 4},
                         {"extensions",
                          {{"EXT_mesh_features",
                            {{"featureIds", json::array({{{"featureCount", features.size()}, {"attribute", 0},
                                                          {"propertyTable", 0}, {"label", "water"}}})}}}}}});
    }

    std::vector<std::string> ids, names, types, waterways, sources, persistences, levelSources;
    std::vector<float> levels, widths, areas, occurrences, depths;
    std::vector<std::string> depthSources;
    for (int bi : features) {
        const Body& b = bodies[bi];
        sources.push_back(b.source);
        persistences.push_back(b.persistence);
        levelSources.push_back(b.levelSource);
        occurrences.push_back(std::isfinite(b.occurrence) ? float(b.occurrence) : -1.f);
        ids.push_back(b.osmId);
        names.push_back(b.name);
        types.push_back(b.flowing ? "flowing" : "standing");
        waterways.push_back(b.waterway);
        levels.push_back(float(b.level));
        widths.push_back(b.ribbon() ? float(b.width) : -1.f);
        areas.push_back(b.ribbon() ? -1.f : float(b.area));
        depths.push_back(std::isfinite(b.depthMax) ? float(b.depthMax) : -1.f);
        depthSources.push_back(b.depthSource);
    }
    json schema = {{"id", "water"},
                   {"classes",
                    {{"water",
                      {{"name", "Water body"},
                       {"properties",
                        {{"osm_id", {{"type", "STRING"},
                                     {"description", "OSM id (n/w/r prefix), " + hydId + ":<" + hydName + " local id>, gsw:<n> or coastline"}}},
                         {"source", {{"type", "STRING"},
                                     {"description", "osm, " + hydId + ", osm+" + hydId + " (OSM geometry, " + hydName + " name / level / permanence), "
                                                     "gsw (JRC Global Surface Water + ESA WorldCover), coastline"}}},
                         {"persistence", {{"type", "STRING"},
                                          {"description", "permanent, seasonal, sporadic, intermittent; empty if unknown"}}},
                         {"level_source", {{"type", "STRING"},
                                           {"description", "dem (median DEM in the body), " + hydId + " (" + hydName + " mapped level), "
                                                           "sea (0 m), course (levels along the river, falling at its weirs), channel (lowest DEM across the channel)"}}},
                         {"occurrence_pct", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0},
                                             {"description", "share of 1984-2021 satellite observations that saw "
                                                             "water (JRC GSW); -1: not measured (small or no data)"}}},
                         {"name", {{"type", "STRING"}}},
                         {"water_type", {{"type", "STRING"}, {"description", "standing or flowing"}}},
                         {"waterway", {{"type", "STRING"}, {"description", "OSM waterway=* (flowing water)"}}},
                         {"level_orthometric",
                          {{"type", "SCALAR"}, {"componentType", "FLOAT32"},
                           {"description", "water level, m above " + rg.verticalDatum + " (mean along the channel for flowing water)"}}},
                         {"depth_max", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0},
                                        {"description", "greatest depth of the bed in the terrain layer, m; -1: no bed"}}},
                         {"depth_source", {{"type", "STRING"},
                                           {"description", "survey, or an estimate from: dam (its height), width (of the river), "
                                                           "shore (size and slopes around); empty: no bed"}}},
                         {"width", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0},
                                    {"description", "rivers mapped as a line, m; -1 for areas"}}},
                         {"area_m2", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}}}}}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},
                  {"source", g.stringColumn(sources)},
                  {"level_source", g.stringColumn(levelSources)},
                  {"occurrence_pct", g.floatColumn(occurrences)},
                  {"water_type", g.stringColumn(types)},
                  {"level_orthometric", g.floatColumn(levels)},
                  {"depth_max", g.floatColumn(depths)},
                  {"depth_source", g.stringColumn(depthSources)},
                  {"width", g.floatColumn(widths)},
                  {"area_m2", g.floatColumn(areas)}};
    auto anyText = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
    };
    if (anyText(names)) props["name"] = g.stringColumn(names);
    if (anyText(waterways)) props["waterway"] = g.stringColumn(waterways);
    if (anyText(persistences)) props["persistence"] = g.stringColumn(persistences);
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", schema},
        {"propertyTables", json::array({{{"class", "water"}, {"count", features.size()}, {"properties", props}}})}};
    g.useExtension("EXT_mesh_features");
    g.useExtension("EXT_structural_metadata");
    const int mesh = g.addMesh({{"name", "water"}, {"primitives", prims}});
    const Vec3 c = toYUp(center);
    g.addNode({{"mesh", mesh}, {"translation", {c[0], c[1], c[2]}}});
    return g.toGlb();
}

// COLOR_0 alpha of water with a bed: 1 - exp(-kCover * depth), below 1 however deep, so a client can tell it from
// water of unknown depth.
constexpr double kCover = 0.45, kCoverMost = 0.98;

double defaultWidth(const std::string& waterway) {
    if (waterway == "river") return 15.0;
    if (waterway == "canal") return 8.0;
    if (waterway == "stream") return 3.0;
    return 2.0;
}

}  // namespace

int runWater(const WaterOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "water";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    // The OSM database is missing in low-resolution workspaces (no OSM extract): only the sea then.
    GDALDataset* db = fs::exists(ws.db()) ? GDALDataset::FromHandle(GDALOpenEx(
        ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr)) : nullptr;

    std::vector<int> waterClasses;
    for (auto& c : ws.classes)
        if (c.isWater) waterClasses.push_back(c.id);

    std::vector<Body> bodies;
    auto conv = [](const OGRLinearRing* lr) {
        Ring r;
        for (int i = 0; i < lr->getNumPoints(); ++i) r.push_back({lr->getX(i), lr->getY(i)});
        if (r.size() > 1 && r.front() == r.back()) r.pop_back();
        return r;
    };
    // Standing water: the fused water_bodies of the build step hydro, else OSM land polygons in the water group.
    OGRLayer* fusedBodies = db ? db->GetLayerByName("water_bodies") : nullptr;
    OGRLayer* fusedCourses = db ? db->GetLayerByName("water_courses") : nullptr;
    const bool fused = fusedBodies != nullptr;
    const bool riverLevels = fs::exists(ws.water());
    size_t hidden = 0;  // draw = 0 (mostly not there) and left out
    auto text = [](OGRFeature* f, const char* name) {
        const int i = f->GetFieldIndex(name);
        return i >= 0 && f->IsFieldSetAndNotNull(i) ? std::string(f->GetFieldAsString(i)) : std::string();
    };
    if (OGRLayer* land = fusedBodies ? fusedBodies : db ? db->GetLayerByName("osm_land") : nullptr) {
        for (auto& f : *land) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom) continue;
            Body b;
            if (fusedBodies) {
                if (field(f.get(), "draw", 1) == 0 && !o.seasonal) { ++hidden; continue; }
                b.osmId = text(f.get(), "id");
                b.source = text(f.get(), "source");
                b.persistence = text(f.get(), "persistence");
                b.mappedLevel = field(f.get(), "mapped_level", NAN);
                b.damCrest = field(f.get(), "dam_crest", NAN);
                b.occurrence = field(f.get(), "occurrence_pct", NAN);
                b.flowing = field(f.get(), "river", 0) == 1 && riverLevels;
                b.depthMax = field(f.get(), "depth_max", NAN);
                b.depthSource = text(f.get(), "depth_source");
            } else {
                if (std::string(f->GetFieldAsString("grp")) != "water") continue;
                const int cls = int(field(f.get(), "class_id", -1));
                if (std::find(waterClasses.begin(), waterClasses.end(), cls) == waterClasses.end()) continue;
                b.osmId = f->GetFieldAsString("osm_id");
            }
            b.name = text(f.get(), "name");
            b.area = field(f.get(), "area_m2", 0);
            auto addPoly = [&](const OGRPolygon* p) {
                std::vector<Ring> rings{conv(p->getExteriorRing())};
                for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(conv(p->getInteriorRing(i)));
                for (auto& pt : rings[0]) b.extend(pt);
                b.polys.push_back(rings);
            };
            const auto gt = wkbFlatten(geom->getGeometryType());
            if (gt == wkbPolygon) addPoly(geom->toPolygon());
            else if (gt == wkbMultiPolygon)
                for (auto* p : *geom->toMultiPolygon()) addPoly(p);
            if (!b.polys.empty()) bodies.push_back(std::move(b));
        }
    }
    // The sea: polygons closed from the OSM coastline by the build step sea (norm/sea.gpkg), at 0 m.
    const fs::path seaPath = ws.root / "norm" / "sea.gpkg";
    if (GDALDataset* sdb = fs::exists(seaPath) ? GDALDataset::FromHandle(GDALOpenEx(
            seaPath.string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr)) : nullptr) {
        if (OGRLayer* sl = sdb->GetLayerByName("sea"))
            for (auto& f : *sl) {
                OGRGeometry* geom = f->GetGeometryRef();
                if (!geom) continue;
                Body b;
                b.sea = true;
                b.osmId = "coastline";
                b.source = "coastline";
                b.persistence = "permanent";
                b.levelSource = "sea";
                b.name = "sea";
                b.level = 0.0;
                b.area = field(f.get(), "area_m2", 0);
                auto addPoly = [&](const OGRPolygon* p) {
                    std::vector<Ring> rings{conv(p->getExteriorRing())};
                    for (int i = 0; i < p->getNumInteriorRings(); ++i) rings.push_back(conv(p->getInteriorRing(i)));
                    for (auto& pt : rings[0]) b.extend(pt);
                    b.polys.push_back(rings);
                };
                const auto gt = wkbFlatten(geom->getGeometryType());
                if (gt == wkbPolygon) addPoly(geom->toPolygon());
                else if (gt == wkbMultiPolygon)
                    for (auto* p : *geom->toMultiPolygon()) addPoly(p);
                if (!b.polys.empty()) bodies.push_back(std::move(b));
            }
        GDALClose(sdb);
    }
    std::vector<int> standing;
    for (size_t i = 0; i < bodies.size(); ++i) standing.push_back(int(i));
    // Flowing water: the fused water_courses (OSM waterways and national permanent watercourses), else OSM waterways;
    // only the selected kinds.
    if (OGRLayer* ways = fusedCourses ? fusedCourses : db ? db->GetLayerByName("osm_waterways") : nullptr) {
        for (auto& f : *ways) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom || wkbFlatten(geom->getGeometryType()) != wkbLineString) continue;
            const std::string kind = f->GetFieldAsString("waterway");
            if (std::find(o.waterways.begin(), o.waterways.end(), kind) == o.waterways.end()) continue;
            Body b;
            if (fusedCourses) {
                if (field(f.get(), "draw", 1) == 0 && !o.seasonal) { ++hidden; continue; }
                b.osmId = text(f.get(), "id");
                b.source = text(f.get(), "source");
                b.persistence = text(f.get(), "persistence");
            } else {
                b.osmId = f->GetFieldAsString("osm_id");
            }
            b.flowing = true;
            b.levelSource = "channel";
            b.name = text(f.get(), "name");
            b.waterway = kind;
            b.width = field(f.get(), "width", defaultWidth(kind));
            if (!(b.width > 0)) b.width = defaultWidth(kind);
            const OGRLineString* ls = geom->toLineString();
            for (int i = 0; i < ls->getNumPoints(); ++i) {
                b.line.push_back({ls->getX(i), ls->getY(i)});
                b.extend(b.line.back());
            }
            if (b.line.size() >= 2) bodies.push_back(std::move(b));
        }
    }
    if (db) GDALClose(db);
    if (bodies.empty()) {
        std::printf("water: no water features in the workspace, layer not written\n");
        fs::remove_all(out);
        return 0;
    }

    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    const std::string mappedId = ws.region.hydrographyId.empty() ? std::string("mapped") : ws.region.hydrographyId;
    // Geoid grid; fallback undulation: the grid at the AOI centre, else the mean over the AOI from the DEM pair.
    const GeoidGrid geoid(ws.geoid());
    if (!geoid.valid())
        std::printf("water: WARNING no geoid grid (%s): the sea level falls back to the DEM pair's undulation\n",
                    ws.geoid().string().c_str());
    double fallbackN = 0;
    if (const GeoRect ar = ws.aoiBuffered.bounds(); std::isfinite(geoid.at((ar.west + ar.east) / 2, (ar.south + ar.north) / 2))) {
        fallbackN = geoid.at((ar.west + ar.east) / 2, (ar.south + ar.north) / 2);
    } else {
        int n = 0;
        for (auto& b : bodies) {
            const double u = dem.undulation(0.5 * (b.x0 + b.x1), 0.5 * (b.y0 + b.y1));
            if (std::isfinite(u)) { fallbackN += u; ++n; }
        }
        if (n == 0) throw std::runtime_error("water: no orthometric DEM (norm/dem_orthometric.tif) under the water features");
        fallbackN /= n;
    }

    MeshBuilder mb(proj, dem, geoid, o.surfaceOffset, o.maxEdge);
    size_t skipped = 0;
    const std::vector<waterworks::Dam> dams = waterworks::loadDams(ws, sampler, dem);
    for (size_t i = 0; i < bodies.size(); ++i) {
        Body& b = bodies[i];
        const size_t before = mb.t.size();
        mb.setMaxEdge(b.sea ? o.seaMaxEdge : o.maxEdge);
        if (b.sea) {
            buildStanding(mb, b, int(i), fallbackN);
        } else if (b.flowing && !b.ribbon()) {
            b.levelSource = "course";
            b.waterway = "river";
            b.level = medianLevel(sampler, b.polys, b.x0, b.y0, b.x1, b.y1);
            if (!std::isfinite(b.level)) { ++skipped; continue; }
            mb.setMaxEdge(std::min(o.maxEdge, 25.0));  // (it bends with the river's levels)
            buildStanding(mb, b, int(i), fallbackN);
        } else if (!b.flowing) {
            b.level = medianLevel(sampler, b.polys, b.x0, b.y0, b.x1, b.y1);
            if (!std::isfinite(b.level)) {
                // too small to cover a DEM cell centre: lowest vertex
                for (auto& r : b.polys)
                    for (auto& p : r[0]) {
                        const double h = dem.ortho(p[0], p[1]);
                        if (std::isfinite(h) && !(h >= b.level)) b.level = h;
                    }
            }
            if (!std::isfinite(b.level)) { ++skipped; continue; }
            b.levelSource = "dem";
            // The mapped level, when it is above the LiDAR-time level by a plausible amount and below the dam.
            if (useMappedLevel(b.level, b.mappedLevel, b.damCrest, o.maxLevelRaise)) {
                b.level = b.mappedLevel;
                b.levelSource = mappedId;
            }
            std::vector<Ring> fill;  // up to the face of its dam
            for (auto& d : dams) {
                const Pt& m = d.c[d.c.size() / 2];
                const double N = dem.undulation(m[0], m[1]);
                if (!(std::abs(d.water - N - b.level) < 0.1) || m[0] < b.x0 - 60 || m[0] > b.x1 + 60 || m[1] < b.y0 - 60 || m[1] > b.y1 + 60) continue;
                for (auto& r : waterworks::waterAtDam(d)) fill.push_back(r);
            }
            for (auto& r : fill) b.polys.push_back({r});
            buildStanding(mb, b, int(i), fallbackN);
        } else {
            buildFlowing(mb, b, int(i), dem, o.step, bodies, standing, fallbackN);
        }
        if (mb.t.size() == before) ++skipped;
    }

    // Area: the buffered AOI (or --clip) minus --exclude, the same polygons as the terrain. Standing water and the
    // sea are cut exactly along them (so a neighbouring area's sea continues without overlap); rivers keep the
    // triangles whose centre is inside.
    AreaMask mask;
    mask.keep = o.clip.empty() ? ws.aoiBuffered : readMaskPolygons(o.clip);
    for (auto& e : o.exclude) mask.drop.push_back(readMaskPolygons(e));
    {
        std::vector<Vtx> nv;
        std::vector<Tri> nt;
        std::map<uint32_t, uint32_t> copied;
        auto copy = [&](uint32_t vi) {
            auto [it, fresh] = copied.try_emplace(vi, uint32_t(nv.size()));
            if (fresh) nv.push_back(mb.v[vi]);
            return it->second;
        };
        std::map<int, std::vector<uint32_t>> byBody;
        for (uint32_t i = 0; i < mb.t.size(); ++i) byBody[mb.v[mb.t[i].a].body].push_back(i);
        for (auto& [bi, tis] : byBody) {
            if (bodies[bi].ribbon()) {
                for (uint32_t ti : tis) {
                    const Tri& t = mb.t[ti];
                    const double lon = (mb.v[t.a].lon + mb.v[t.b].lon + mb.v[t.c].lon) / 3;
                    const double lat = (mb.v[t.a].lat + mb.v[t.b].lat + mb.v[t.c].lat) / 3;
                    if (mask.kept(lon, lat)) nt.push_back({copy(t.a), copy(t.b), copy(t.c)});
                }
                continue;
            }
            std::vector<MaskVertex> mv;
            std::vector<uint32_t> mt;
            std::map<uint32_t, uint32_t> local;
            GeoRect r{1e9, 1e9, -1e9, -1e9};
            for (uint32_t ti : tis)
                for (uint32_t vi : {mb.t[ti].a, mb.t[ti].b, mb.t[ti].c}) {
                    auto [it, fresh] = local.try_emplace(vi, uint32_t(mv.size()));
                    if (fresh) {
                        const Vtx& x = mb.v[vi];
                        mv.push_back({x.lon, x.lat, x.h});
                        r = {std::min(r.west, x.lon), std::min(r.south, x.lat), std::max(r.east, x.lon), std::max(r.north, x.lat)};
                    }
                    mt.push_back(it->second);
                }
            const auto segs = mask.edgesNear(r);
            if (segs.empty()) {  // the whole body is inside or outside
                if (!mask.kept(mv[0].lon, mv[0].lat) && !mask.kept((r.west + r.east) / 2, (r.south + r.north) / 2)) continue;
                bool any = false;
                for (size_t k = 0; k < mt.size(); k += 3) {
                    const double lon = (mv[mt[k]].lon + mv[mt[k + 1]].lon + mv[mt[k + 2]].lon) / 3;
                    const double lat = (mv[mt[k]].lat + mv[mt[k + 1]].lat + mv[mt[k + 2]].lat) / 3;
                    if (mask.kept(lon, lat)) { any = true; break; }
                }
                if (!any) continue;
                for (uint32_t ti : tis) nt.push_back({copy(mb.t[ti].a), copy(mb.t[ti].b), copy(mb.t[ti].c)});
                continue;
            }
            clipMesh(mask, segs, mv, mt);
            const uint32_t base = uint32_t(nv.size());
            for (auto& m : mv) {
                double e = m.lon, n = m.lat;
                proj.toUtm(e, n);
                nv.push_back({e, n, m.lon, m.lat, m.h, 0.f, 0.f, bi});
            }
            for (size_t k = 0; k + 2 < mt.size(); k += 3) {
                Tri t{base + mt[k], base + mt[k + 1], base + mt[k + 2]};
                // keep counter-clockwise from above (front face up)
                const Vtx &A = nv[t.a], &B = nv[t.b], &C = nv[t.c];
                if ((B.e - A.e) * (C.n - A.n) - (B.n - A.n) * (C.e - A.e) < 0) std::swap(t.b, t.c);
                nt.push_back(t);
            }
        }
        mb.v = std::move(nv);
        mb.t = std::move(nt);
    }
    // The flow of rivers mapped as areas, and how much of the bed shows.
    if (sampler.hasWater())
        for (Vtx& x : mb.v) {
            const Body& b = bodies[size_t(x.body)];
            if (b.sea || b.ribbon()) continue;
            if (b.flowing) {
                const auto f = dem.flow(x.e, x.n);
                const double l = std::hypot(f[0], f[1]);
                if (l > 1e-6) x.fe = float(f[0] * std::max(1.0, 1 / l)), x.fn = float(f[1] * std::max(1.0, 1 / l));
            }
            if (b.depthSource.empty()) continue;
            const double floor = dem.bed(x.e, x.n), N = dem.undulation(x.e, x.n);
            if (!std::isfinite(floor) || !std::isfinite(N)) continue;
            const double depth = std::max(0.0, mb.levelAt(x.e, x.n, b) + N - floor);
            x.cover = float(std::min(kCoverMost, 1.0 - std::exp(-kCover * depth)));
        }
    // Count what is left inside the area (bodies in the chunk margin outside it are gone), by source.
    std::map<std::string, size_t> bySource;
    size_t nStanding = 0, nFlowing = 0, raised = 0;
    {
        std::vector<bool> kept(bodies.size(), false);
        for (const Tri& t : mb.t) kept[size_t(mb.v[t.a].body)] = true;
        for (size_t i = 0; i < bodies.size(); ++i) {
            if (!kept[i]) continue;
            (bodies[i].flowing ? nFlowing : nStanding)++;
            if (bodies[i].levelSource == mappedId) ++raised;
            ++bySource[bodies[i].source + (bodies[i].flowing ? " flowing" : " standing")];
        }
    }

    // Cut into content tiles by triangle centroid.
    std::map<TileId, std::vector<uint32_t>> tiles;
    double minE = 1e300, minN = 1e300;
    size_t kept = 0;
    for (uint32_t i = 0; i < mb.t.size(); ++i) {
        const Tri& t = mb.t[i];
        const double lon = (mb.v[t.a].lon + mb.v[t.b].lon + mb.v[t.c].lon) / 3;
        const double lat = (mb.v[t.a].lat + mb.v[t.b].lat + mb.v[t.c].lat) / 3;
        tiles[tileAt(bodies[mb.v[t.a].body].sea ? o.seaContentLevel : o.contentLevel, lon, lat)].push_back(i);
        ++kept;
        for (uint32_t vi : {t.a, t.b, t.c}) { minE = std::min(minE, mb.v[vi].e); minN = std::min(minN, mb.v[vi].n); }
    }
    if (tiles.empty()) {
        std::printf("water: no water surface inside the AOI, layer not written\n");
        fs::remove_all(out);
        return 0;
    }
    // Texture coordinates in metres from a shared origin, so wave textures line up across tiles.
    const Pt uvOrigin{std::floor(minE / 1000.0) * 1000.0, std::floor(minN / 1000.0) * 1000.0};

    std::vector<std::pair<TileId, std::vector<uint32_t>>> jobs(tiles.begin(), tiles.end());
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, tris] = jobs[i];
        writeFile(out / (id.path() + ".glb"), buildGlb(mb.v, mb.t, tris, bodies, uvOrigin, o.surfaceOffset, ws));
        Region r;
        for (uint32_t ti : tris)
            for (uint32_t vi : {mb.t[ti].a, mb.t[ti].b, mb.t[ti].c}) {
                const Vtx& x = mb.v[vi];
                r.addRect({x.lon, x.lat, x.lon, x.lat});
                r.addHeight(x.h);
            }
        // flat surfaces: give the region some thickness
        r.lo -= 1.0;
        r.hi += 1.0;
        regions[i] = r;
    });

    Region total;
    json children = json::array();
    for (size_t i = 0; i < jobs.size(); ++i) {
        total.add(regions[i]);
        children.push_back({{"boundingVolume", regions[i].toJson()}, {"geometricError", 0.0},
                            {"content", {{"uri", jobs[i].first.path() + ".glb"}}}});
    }
    // Contentless root: its error must not be below the assembled root's or cesium-native treats it as
    // "nothing to draw" from afar (see journal R14). The size of the area is the error of drawing no water.
    const double rootErr = std::max(100.0, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json extras = {{"layer", "water"},
                   {"material", "water"},
                   {"standing_bodies", nStanding},
                   {"flowing_bodies", nFlowing},
                   {"waterways", o.waterways},
                   {"mapped_levels_used", raised},
                   {"bodies_by_source", bySource},
                   {"not_always_water_left_out", hidden},
                   {"water_sources", fused ? "build step hydro: OSM, " + (ws.region.hydrographyName.empty() ? std::string("national") : ws.region.hydrographyName) + " hydrography, JRC GSW + ESA WorldCover" : std::string("OSM")},
                   {"content_level", o.contentLevel},
                   {"surface_offset_m", o.surfaceOffset},
                   {"sea", std::any_of(bodies.begin(), bodies.end(), [](const Body& b) { return b.sea; })},
                   {"uv_crs", ws.crs},
                   {"uv_origin", {uvOrigin[0], uvOrigin[1]}},
                   {"uv_units", "m"}};
    json doc = tilesetDoc(root, rootErr, extras);
    // 3D Tiles 1.1 tileset metadata: what this layer is and how to shade it.
    doc["schema"] = {{"id", "water_layer"},
                     {"classes",
                      {{"water_layer",
                        {{"name", "Water layer"},
                         {"properties",
                          {{"material", {{"type", "STRING"}, {"description", "material clients should use: water"}}},
                           {"surface_offset_m",
                            {{"type", "SCALAR"}, {"componentType", "FLOAT32"},
                             {"description", "surfaces are this far above the real water level, against z-fighting"}}},
                           {"uv_origin",
                            {{"type", "VEC2"}, {"componentType", "FLOAT64"},
                             {"description", ws.crs + " easting, northing where TEXCOORD_0 is (0, 0)"}}},
                           {"standing_bodies", {{"type", "SCALAR"}, {"componentType", "UINT32"}}},
                           {"flowing_bodies", {{"type", "SCALAR"}, {"componentType", "UINT32"}}}}}}}}}};
    doc["metadata"] = {{"class", "water_layer"},
                       {"properties",
                        {{"material", "water"},
                         {"surface_offset_m", o.surfaceOffset},
                         {"uv_origin", {uvOrigin[0], uvOrigin[1]}},
                         {"standing_bodies", nStanding},
                         {"flowing_bodies", nFlowing}}}};
    writeJson(out / "tileset.json", doc, 1);
    std::printf("water: %zu standing + %zu flowing bodies (%zu skipped, %zu not always water left out, %zu at the mapped "
                "level), %zu triangles in %zu tiles, %.1fs\n",
                nStanding, nFlowing, skipped, hidden, raised, kept, jobs.size(), timer.seconds());
    std::string src;
    for (auto& [k, n] : bySource) src += (src.empty() ? "" : ", ") + k + " " + std::to_string(n);
    std::printf("water: inside the area by source: %s\n", src.c_str());
    return 0;
}

}  // namespace st
