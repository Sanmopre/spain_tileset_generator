// tiler terrain: textured terrain tiles with baked orthophoto imagery and land-cover class maps.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

#include "commands.hpp"
#include "common.hpp"
#include "district.hpp"
#include "gltf.hpp"
#include "ground_tile.hpp"
#include "ktx2.hpp"
#include "materials.hpp"
#include "mask.hpp"
#include "plots.hpp"
#include "rtin.hpp"
#include "tile_journal.hpp"
#include "tunnels.hpp"
#include "grounds.hpp"
#include "industry.hpp"
#include "waterside.hpp"
#include "waterworks.hpp"
#include "workspace.hpp"

namespace st {

namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

double meshError(int z, int geomLevel, double base) { return z >= geomLevel ? base : base * double(1 << (geomLevel - z)); }

int gridSize(int z, int geomLevel) {
    if (z <= geomLevel) return 257;
    return std::max(17, (256 >> (z - geomLevel)) + 1);
}

// Error of rendering this tile instead of its children: the larger of mesh error and imagery error.
// The imagery error is `texelError` texels: clients refine when the error exceeds their screen-space error
// (16 px by default), so 16 texels keeps about one texel per screen pixel. One texel (the old value) let tiles
// stay until their texels were 16 px wide, which looked blurry until the camera was very close.
double geometricError(int z, int geomLevel, double base, int tex, double lat, double texelError) {
    const double texel = std::max(tileHeightM(z), tileWidthM(z, lat)) / tex;
    return std::max(meshError(z, geomLevel, base), texel * texelError);
}

double skirtDepth(int z, int geomLevel, double base) { return std::clamp(2.0 * meshError(z, geomLevel, base) + 5.0, 5.0, 20.0); }

}  // namespace

// Fill NaN samples with a value far below the valid ones: RTIN then refines down to the data border
// (any triangle touching a hole has a huge error) and those triangles are dropped afterwards.
void markHoles(std::vector<float>& h, std::vector<uint8_t>& valid) {
    float lo = std::numeric_limits<float>::max();
    valid.resize(h.size());
    for (size_t i = 0; i < h.size(); ++i) {
        valid[i] = std::isfinite(h[i]);
        if (valid[i]) lo = std::min(lo, h[i]);
    }
    for (size_t i = 0; i < h.size(); ++i)
        if (!valid[i]) h[i] = lo - 10000.f;
}

namespace {

json classPropertyTable(GltfBuilder& g, const Workspace& ws) {
    std::vector<std::string> names, mats;
    std::vector<float> fr, ro, td;
    std::vector<bool> wat;
    std::vector<uint8_t> ids, col;
    for (auto& c : ws.classes) {
        names.push_back(c.name);
        mats.push_back(materials::idForLandcoverClass(c.name));
        fr.push_back(c.friction);
        ro.push_back(c.roughness);
        td.push_back(c.treeDensity);
        wat.push_back(c.isWater);
        ids.push_back(uint8_t(c.id));
        col.insert(col.end(), c.color.begin(), c.color.end());
    }
    json schema = {{"id", "landcover"},
                   {"classes",
                    {{"landcover",
                      {{"name", "Land cover class"},
                       {"properties",
                        {{"class_id", {{"type", "SCALAR"}, {"componentType", "UINT8"}}},
                         {"name", {{"type", "STRING"}}},
                         {"color", {{"type", "VEC3"}, {"componentType", "UINT8"}}},
                         {"friction", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                         {"roughness", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                         {"is_water", {{"type", "BOOLEAN"}}},
                         {"tree_density_per_ha", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}}},
                         {"material", {{"type", "STRING"}, {"description", "materials.json id (thermal, LiDAR, radar)"}}}}}}}}}};
    json table = {{"name", "landcover_classes"},
                  {"class", "landcover"},
                  {"count", ws.classes.size()},
                  {"properties",
                   {{"class_id", g.uint8Column(ids)},
                    {"name", g.stringColumn(names)},
                    {"color", g.uint8Column(col)},
                    {"friction", g.floatColumn(fr)},
                    {"roughness", g.floatColumn(ro)},
                    {"is_water", g.boolColumn(wat)},
                    {"tree_density_per_ha", g.floatColumn(td)},
                    {"material", g.stringColumn(mats)}}}};
    return {{"schema", schema}, {"propertyTables", json::array({table})}};
}

}  // namespace

// Tangent-space normal map of the DEM over the tile: tangent = east, bitangent = north (image up), normal = up.
// Each pixel takes the slope of the 2 x 2 height samples at its corners. Holes stay flat.
std::vector<uint8_t> normalMap(const GeoRect& r, int z, int px, const std::vector<float>& h) {
    std::vector<uint8_t> out(size_t(px) * px * 3);
    for (size_t i = 0; i < out.size(); i += 3) { out[i] = 128; out[i + 1] = 128; out[i + 2] = 255; }
    const int n = px + 1;
    if (h.size() != size_t(n) * n) return out;
    const double lat = (r.south + r.north) / 2;
    const double dx = tileWidthM(z, lat) / px, dy = tileHeightM(z) / px;
    auto H = [&](int x, int y) { return h[size_t(y) * n + x]; };
    for (int y = 0; y < px; ++y)
        for (int x = 0; x < px; ++x) {
            const float a = H(x, y), b = H(x + 1, y), c = H(x, y + 1), d = H(x + 1, y + 1);  // rows run north to south
            if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d)) continue;
            const double gx = ((b + d) - (a + c)) / (2 * dx), gy = ((a + b) - (c + d)) / (2 * dy);  // east, north
            const double l = std::sqrt(gx * gx + gy * gy + 1);
            uint8_t* p = &out[(size_t(y) * px + x) * 3];
            p[0] = uint8_t(std::lround((-gx / l * 0.5 + 0.5) * 255));
            p[1] = uint8_t(std::lround((-gy / l * 0.5 + 0.5) * 255));
            p[2] = uint8_t(std::lround((1 / l * 0.5 + 0.5) * 255));
        }
    return out;
}

namespace {

// Per grid sample: `scale` where a road pixel (1 m class map) lies within one grid cell of the sample, else 1. Empty
// when the tile has no road.
std::vector<float> classScale(Sampler& sampler, const GeoRect& r, int n, const std::vector<int>& classes, float scale) {
    constexpr int k = 4;  // class pixels per grid cell (~1.2 m at the 5 m grid)
    const int px = (n - 1) * k;
    std::vector<uint8_t> cls;
    if (!sampler.classes(r, px, false, cls)) return {};
    std::array<bool, 256> wanted{};
    for (int c : classes) wanted[uint8_t(c)] = true;
    if (std::none_of(cls.begin(), cls.end(), [&](uint8_t c) { return wanted[c]; })) return {};
    std::vector<float> up(size_t(n) * n, 1.f);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            // sample (i, j) sits on the pixel corner (i*k, j*k): look at the pixels within one cell of it
            const int x0 = std::max(0, (i - 1) * k), x1 = std::min(px, (i + 1) * k);
            const int y0 = std::max(0, (j - 1) * k), y1 = std::min(px, (j + 1) * k);
            bool on = false;
            for (int y = y0; y < y1 && !on; ++y)
                for (int x = x0; x < x1; ++x)
                    if (wanted[cls[size_t(y) * px + x]]) { on = true; break; }
            if (on) up[size_t(j) * n + i] = scale;
        }
    return up;
}

// Ground that must not show: under the water in front of a dam (waterworks::groundInDam). Rings in lon / lat.
struct Sunk {
    std::vector<waterworks::Ring> rings;
    double west = 1e300, south = 1e300, east = -1e300, north = -1e300;
    float level = 0;  // ellipsoidal

    void add(waterworks::Ring r) {
        for (auto& p : r) {
            west = std::min(west, p[0]); east = std::max(east, p[0]);
            south = std::min(south, p[1]); north = std::max(north, p[1]);
        }
        rings.push_back(std::move(r));
    }
    bool misses(const GeoRect& r) const { return west > r.east || east < r.west || south > r.north || north < r.south; }
};
std::vector<Sunk> sunkGround(const Workspace& ws) {
    std::vector<Sunk> out;
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    for (auto& d : waterworks::loadDams(ws, sampler, dem)) {
        Sunk s;
        s.level = float(d.water - 2.0);
        for (auto& r : waterworks::groundInDam(d)) {
            for (auto& p : r) proj.toGeo(p[0], p[1]);
            s.add(std::move(r));
        }
        if (!s.rings.empty()) out.push_back(std::move(s));
    }
    return out;
}

// Swimming pools: where the terrain is cut out (lon / lat).
struct Pit {
    MultiPolygon hole;
    GeoRect box;
    double reach = 1;  // cut out in coarser tiles too: times poolMaxError
};
std::vector<Pit> poolPits(const Workspace& ws) {
    std::vector<Pit> out;
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    for (const plots::Polygon& p : plots::Pools::load(ws, dem).holes) {
        Pit pit{{}, {1e300, 1e300, -1e300, -1e300}};
        std::vector<std::vector<std::array<double, 2>>> rings;
        for (const plots::Ring& r : p) {
            rings.emplace_back();
            for (plots::Pt q : r) {
                proj.toGeo(q[0], q[1]);
                rings.back().push_back(q);
                pit.box.west = std::min(pit.box.west, q[0]); pit.box.east = std::max(pit.box.east, q[0]);
                pit.box.south = std::min(pit.box.south, q[1]); pit.box.north = std::max(pit.box.north, q[1]);
            }
        }
        for (auto& r : rings) r.push_back(r.front());  // (closed, like the rings of a GeoJSON file)
        pit.hole.polys.push_back({rings});
        out.push_back(std::move(pit));
    }
    return out;
}

// Road tunnels: the ground is cut open over their ramps, a hand's width behind the faces of their walls. Over a whole tunnel the skirts
// of the tiles must not hang down into it.
struct Underground {
    std::vector<Sunk> places;
    std::vector<Pit> holes;  // all of them, also those under the ground
    bool under(double lon, double lat) const {
        for (const Sunk& s : places)
            if (lon > s.west && lon < s.east && lat > s.south && lat < s.north && inRings(s.rings, lon, lat)) return true;
        return false;
    }
    Underground near(const GeoRect& r) const {
        Underground out;
        for (const Sunk& s : places)
            if (!s.misses(r)) out.places.push_back(s);
        return out;
    }
    // Whether an edge of the ground runs over a tunnel somewhere.
    bool crossed(const MaskVertex& a, const MaskVertex& b) const {
        if (places.empty()) return false;
        const int k = 1 + int(std::hypot((a.lon - b.lon) * std::cos(a.lat * kDeg), a.lat - b.lat) * 111320.0 / 1.5);
        for (int i = 0; i <= k; ++i)
            if (under(a.lon + (b.lon - a.lon) * i / k, a.lat + (b.lat - a.lat) * i / k)) return true;
        return false;
    }
};
// A ring moved outwards (holes: inwards) by d metres.
Ring2 movedOut(const Ring2& r, double d, bool hole) {
    Ring2 out;
    const double turn = (ringArea(r) > 0) != hole ? 1 : -1;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt2 &a = r[(i + r.size() - 1) % r.size()], &b = r[i], &c = r[(i + 1) % r.size()];
        const double l1 = std::hypot(b[0] - a[0], b[1] - a[1]), l2 = std::hypot(c[0] - b[0], c[1] - b[1]);
        if (l1 < 1e-6 || l2 < 1e-6) continue;
        const Pt2 n1{(b[1] - a[1]) / l1, (a[0] - b[0]) / l1}, n2{(c[1] - b[1]) / l2, (b[0] - c[0]) / l2};
        Pt2 n{n1[0] + n2[0], n1[1] + n2[1]};
        const double q = std::max(0.5, n[0] * n[0] + n[1] * n[1]) / 2;
        out.push_back({b[0] + n[0] / q * d * turn, b[1] + n[1] / q * d * turn});
    }
    return out;
}
Underground undergroundOf(const Workspace& ws, std::vector<Pit>& pits) {
    Underground out;
    Projector proj(ws);
    const tunnels::Places all = tunnels::Places::load(ws);
    for (const auto* list : {&all.open, &all.covered})
        for (const auto& polygon : *list) {
            Sunk s;
            Pit pit{{}, {1e300, 1e300, -1e300, -1e300}, 4};
            std::vector<std::vector<std::array<double, 2>>> rings;
            for (size_t k = 0; k < polygon.size(); ++k) {
                Ring2 cut = movedOut(polygon[k], 0.15, k > 0), wide = movedOut(polygon[k], 0.6, k > 0);
                if (cut.size() < 3 || wide.size() < 3) continue;
                for (auto& q : cut) {
                    proj.toGeo(q[0], q[1]);
                    pit.box.west = std::min(pit.box.west, q[0]); pit.box.east = std::max(pit.box.east, q[0]);
                    pit.box.south = std::min(pit.box.south, q[1]); pit.box.north = std::max(pit.box.north, q[1]);
                }
                for (auto& q : wide) proj.toGeo(q[0], q[1]);
                cut.push_back(cut.front());
                rings.push_back(std::move(cut));
                s.add(std::move(wide));
            }
            if (rings.empty()) continue;
            out.places.push_back(std::move(s));
            pit.hole.polys.push_back({rings});
            if (list == &all.open) pits.push_back(pit);
            out.holes.push_back(std::move(pit));
        }
    return out;
}

// Paved yards (tiler industry), courts and building sites (tiler sports, sites): the paving lies on the DEM, the ground under it kYardDepth lower, or the simplified mesh would
// show through. `level` is not used.
constexpr float kYardDepth = 0.5f;
std::vector<Sunk> yardGround(const Workspace& ws) {
    std::vector<Sunk> out;
    Projector proj(ws);
    auto paved = industry::pavedYards(ws);
    for (auto& rings : grounds::pavedPlaces(ws)) paved.push_back(std::move(rings));
    for (auto& rings : paved) {
        Sunk s;
        for (auto& r : rings) {
            for (auto& p : r) proj.toGeo(p[0], p[1]);
            s.add(std::move(r));
        }
        if (!s.rings.empty()) out.push_back(std::move(s));
    }
    return out;
}
// Per grid sample: whether it lies in a yard. Empty when the tile has none.
std::vector<uint8_t> inYard(const std::vector<Sunk>& yards, const GeoRect& r, int n) {
    std::vector<uint8_t> in;
    for (const Sunk& s : yards) {
        if (s.misses(r)) continue;
        in.resize(size_t(n) * n, 0);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                if (uint8_t& v = in[size_t(j) * n + i]; !v) v = inRings(s.rings, {r.west + r.width() * i / (n - 1), r.north - r.height() * j / (n - 1)});
    }
    return in;
}

TileResult buildTile(const TileId& t, const TerrainOptions& o, const Workspace& ws, Sampler& sampler, const Projector& proj,
                     std::map<int, Rtin>& rtins, const AreaMask& mask, const MultiPolygon& districts, const std::vector<Sunk>& sunk, const std::vector<Sunk>& yards, const std::vector<Pit>& pits, const Underground& under,
                     const fs::path& outDir, int roadClass, const std::vector<int>& fieldClasses) {
    TileResult res;
    const GeoRect r = tileRect(t);
    // Area mask: a tile no mask edge comes near is either all kept or all dropped.
    std::vector<MaskSeg> segs;
    if (mask.active()) {
        segs = mask.edgesNear(r);
        if (segs.empty() && !mask.kept((r.west + r.east) / 2, (r.south + r.north) / 2)) return res;
    }
    const int n = gridSize(t.z, o.geomLevel);
    std::vector<float> h;
    if (!sampler.heights(r, n, h)) return res;
    for (auto& s : sunk) {
        if (s.misses(r)) continue;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const obj::Pt p = {r.west + r.width() * i / (n - 1), r.north - r.height() * j / (n - 1)};
                if (float& z = h[size_t(j) * n + i]; z > s.level && inRings(s.rings, p)) z = s.level;
            }
    }
    const std::vector<uint8_t> yard = inYard(yards, r, n);
    if (!yard.empty())
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {  // but for its rim, where the paving ends
                bool all = true;
                for (int y = std::max(0, j - 1); y <= std::min(n - 1, j + 1) && all; ++y)
                    for (int x = std::max(0, i - 1); x <= std::min(n - 1, i + 1); ++x) all = all && yard[size_t(y) * n + x];
                if (all) h[size_t(j) * n + i] -= kYardDepth;
            }
    std::vector<uint8_t> valid;
    markHoles(h, valid);
    auto it = rtins.find(n);
    if (it == rtins.end()) it = rtins.emplace(n, Rtin(n)).first;
    const double maxErr = meshError(t.z, o.geomLevel, o.meshError);
    std::vector<float> upScale;
    if (o.roadClearance > 0 && maxErr > o.roadClearance &&
        (t.z == o.leafLevel ||
         geometricError(t.z, o.geomLevel, o.meshError, o.tex, (r.south + r.north) / 2, o.texelError) <= o.roadMaxError)) {
        const float scale = float(maxErr / o.roadClearance);
        if (roadClass >= 0) upScale = classScale(sampler, r, n, {roadClass}, scale);
        if (!yard.empty()) {
            upScale.resize(yard.size(), 1.f);
            for (size_t i = 0; i < yard.size(); ++i) if (yard[i]) upScale[i] = scale;
        }
    }
    std::vector<float> fields;
    if (o.fieldClearance > 0 && maxErr > o.fieldClearance && !fieldClasses.empty() &&
        (t.z == o.leafLevel || geometricError(t.z, o.geomLevel, o.meshError, o.tex, (r.south + r.north) / 2, o.texelError) <= o.fieldMaxError))
        fields = classScale(sampler, r, n, fieldClasses, float(maxErr / o.fieldClearance));
    // Pools: only in the tiles that are shown near enough for the layer pools to be there. The ground beside one stays low.
    AreaMask pitMask;
    const double shownFor = t.z == o.leafLevel ? 0 : geometricError(t.z - 1, o.geomLevel, o.meshError, o.tex, (r.south + r.north) / 2, o.texelError);
    if (!pits.empty() && shownFor <= 4 * o.poolMaxError) {
        const double cellX = r.width() / (n - 1), cellY = r.height() / (n - 1);
        for (const Pit& p : pits) {
            if (shownFor > p.reach * o.poolMaxError) continue;
            if (p.box.west > r.east + cellX || p.box.east < r.west - cellX || p.box.south > r.north + cellY || p.box.north < r.south - cellY) continue;
            pitMask.drop.push_back(p.hole);
            if (upScale.empty()) upScale.assign(size_t(n) * n, 1.f);
            const double mx = cellX + 3e-5, my = cellY + 3e-5;  // (the terrace: some 3 m)
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const double lon = r.west + i * cellX, lat = r.north - j * cellY;
                    if (lon > p.box.west - mx && lon < p.box.east + mx && lat > p.box.south - my && lat < p.box.north + my)
                        upScale[size_t(j) * n + i] = std::max(upScale[size_t(j) * n + i], float(maxErr / 0.05));
                }
        }
    }
    const Rtin::Mesh mesh = it->second.build(h, float(maxErr), upScale.empty() ? nullptr : &upScale, fields.empty() ? nullptr : &fields);

    // Keep triangles whose three vertices are valid samples.
    const size_t nv = mesh.vertices.size() / 2;
    std::vector<uint32_t> tris;
    tris.reserve(mesh.triangles.size());
    auto vIdx = [&](uint32_t v) { return size_t(mesh.vertices[2 * v + 1]) * n + mesh.vertices[2 * v]; };
    for (size_t i = 0; i < mesh.triangles.size(); i += 3) {
        const uint32_t a = mesh.triangles[i], b = mesh.triangles[i + 1], c = mesh.triangles[i + 2];
        if (valid[vIdx(a)] && valid[vIdx(b)] && valid[vIdx(c)]) tris.insert(tris.end(), {a, b, c});
    }
    if (tris.empty()) return res;

    // Compact the vertex list to used vertices, as lon / lat / height.
    const double dLon = r.width() / (n - 1), dLat = r.height() / (n - 1);
    std::vector<int64_t> remap(nv, -1);
    std::vector<MaskVertex> vs;
    for (auto& v : tris) {
        if (remap[v] < 0) {
            remap[v] = int64_t(vs.size());
            const int gx = mesh.vertices[2 * v], gy = mesh.vertices[2 * v + 1];
            vs.push_back({r.west + gx * dLon, r.north - gy * dLat, double(h[size_t(gy) * n + gx])});
        }
        v = uint32_t(remap[v]);
    }
    if (!segs.empty()) {
        clipMesh(mask, segs, vs, tris);
        if (tris.empty()) return res;
    }
    if (!pitMask.drop.empty()) {
        const std::vector<MaskSeg> edge = pitMask.edgesNear(r);
        clipMesh(pitMask, edge, vs, tris);
        if (tris.empty()) return res;
        segs.insert(segs.end(), edge.begin(), edge.end());  // skirts, behind the walls of the basin
    }
    // Detailed districts bring their own ground. The terrain stays under it, deep enough to never show through, so
    // there is no hole while the district loads. Its edge gets skirts, like any other seam.
    if (!districts.polys.empty() && districts.intersects(r)) {
        AreaMask in, out;
        in.keep = districts;
        out.drop.push_back(districts);
        const std::vector<MaskSeg> seam = in.edgesNear(r);
        std::vector<MaskVertex> inner = vs;
        std::vector<uint32_t> innerTris = tris;
        clipMesh(out, seam, vs, tris);
        clipMesh(in, seam, inner, innerTris);
        if (AreaMask tubes; shownFor <= 4 * o.poolMaxError) {  // that deep it would lie in the tunnels
            for (const Pit& p : under.holes)
                if (p.box.west < r.east && p.box.east > r.west && p.box.south < r.north && p.box.north > r.south) tubes.drop.push_back(p.hole);
            if (!tubes.drop.empty()) clipMesh(tubes, tubes.edgesNear(r), inner, innerTris);
        }
        const uint32_t base = uint32_t(vs.size());
        for (MaskVertex v : inner) {
            v.h -= maxErr + 2.5;  // (the skirts reach 2 maxErr + 5)
            vs.push_back(v);
        }
        for (uint32_t i : innerTris) tris.push_back(base + i);
        segs.insert(segs.end(), seam.begin(), seam.end());
    }

    GroundTile g{t, std::move(vs), std::move(tris), std::move(segs), skirtDepth(t.z, o.geomLevel, o.meshError), {}, {}, {}, {}};
    const Underground beneath = under.near(r);
    if (!beneath.places.empty()) g.shallow = [&beneath](const MaskVertex& a, const MaskVertex& b) { return beneath.crossed(a, b); };
    g.tex = o.tex; g.classTex = o.classTex; g.jpegQuality = o.jpegQuality;
    g.unlit = o.unlit; g.metadata = o.metadata; g.ktx2 = o.ktx2;
    sampler.ortho(r, o.tex, g.rgb);
    if (o.wetBanks) waterside::wetBanks(sampler, proj, r, o.tex, g.rgb);
    const bool coarse = (tileHeightM(t.z) / o.classTex) > 2.0;  // texel much larger than the 1 m class raster
    sampler.classes(r, o.classTex, coarse, g.cls);
    if (o.normalPx > 0 && !o.unlit) {
        std::vector<float> fine;
        if (!sampler.heights(r, o.normalPx + 1, fine)) fine.clear();
        g.normalPx = o.normalPx;
        g.normals = normalMap(r, t.z, o.normalPx, fine);
    }
    return writeGroundTile(g, ws, outDir);
}

}  // namespace

TileResult writeGroundTile(GroundTile& o, const Workspace& ws, const fs::path& outDir) {
    TileResult res;
    const TileId& t = o.id;
    const GeoRect r = tileRect(t);
    const std::vector<MaskVertex>& vs = o.vs;
    std::vector<uint32_t>& tris = o.tris;
    const std::vector<MaskSeg>& segs = o.segs;
    const double cLon = (r.west + r.east) / 2, cLat = (r.south + r.north) / 2;
    double hMin = 1e9, hMax = -1e9;
    for (auto& v : vs) { hMin = std::min(hMin, v.h); hMax = std::max(hMax, v.h); }
    const Vec3 center = geodeticToEcef(cLon, cLat, (hMin + hMax) / 2);

    const bool normals = !o.normals.empty();
    std::vector<float> pos, nrm, uv, tan;
    auto pushVertex = [&](double lon, double lat, double hh) {
        const Vec3 p = toYUp(geodeticToEcef(lon, lat, hh) - center);
        const Vec3 nn = toYUp(ellipsoidNormal(lon, lat));
        pos.insert(pos.end(), {float(p[0]), float(p[1]), float(p[2])});
        nrm.insert(nrm.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
        if (normals) {
            const double l = lon * 3.14159265358979323846 / 180;
            const Vec3 east = toYUp(Vec3{-std::sin(l), std::cos(l), 0.0});
            tan.insert(tan.end(), {float(east[0]), float(east[1]), float(east[2]), 1.f});
        }
        uv.insert(uv.end(), {float((lon - r.west) / r.width()), float((r.north - lat) / r.height())});
    };
    for (auto& v : vs) pushVertex(v.lon, v.lat, v.h);

    // Wind every triangle counter-clockwise seen from above (normal along the ellipsoid up).
    const Vec3 up = toYUp(ellipsoidNormal(cLon, cLat));
    auto P = [&](uint32_t i) { return Vec3{pos[3 * i], pos[3 * i + 1], pos[3 * i + 2]}; };
    for (size_t i = 0; i < tris.size(); i += 3) {
        const Vec3 nn = cross(P(tris[i + 1]) - P(tris[i]), P(tris[i + 2]) - P(tris[i]));
        if (dot(nn, up) < 0) std::swap(tris[i + 1], tris[i + 2]);
    }

    // Skirts: walls lowered by `depth` under the open edges of the surface that lie on the tile border (they hide
    // cracks between neighbouring tiles of different levels) or on a mask edge (the seam with the tileset on the
    // other side). Open edges around data holes get none.
    const double depth = o.skirt;
    const uint32_t baseCount = uint32_t(vs.size());
    std::map<std::pair<uint32_t, uint32_t>, std::pair<int, std::pair<uint32_t, uint32_t>>> edges;
    for (size_t i = 0; i < tris.size(); i += 3)
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = tris[i + k], b = tris[i + (k + 1) % 3];
            auto& e = edges[{std::min(a, b), std::max(a, b)}];
            ++e.first;
            e.second = {a, b};  // direction inside a counter-clockwise triangle: the outside is on its right
        }
    auto side = [&](const MaskVertex& v) {
        constexpr double tol = 1e-12;
        return (std::abs(v.lat - r.north) < tol ? 1 : 0) | (std::abs(v.lat - r.south) < tol ? 2 : 0) |
               (std::abs(v.lon - r.west) < tol ? 4 : 0) | (std::abs(v.lon - r.east) < tol ? 8 : 0);
    };
    std::vector<int64_t> lowered(size_t(baseCount) * 2, -1);
    auto low = [&](uint32_t v, bool shallow) {  // shallow: over a tunnel
        int64_t& at = lowered[size_t(v) * 2 + (shallow ? 1 : 0)];
        if (at < 0) {
            at = int64_t(pos.size() / 3);
            pushVertex(vs[v].lon, vs[v].lat, vs[v].h - (shallow ? 0.3 : depth));
        }
        return uint32_t(at);
    };
    const size_t surfaceTris = tris.size();
    for (auto& [key, e] : edges) {
        if (e.first != 1) continue;
        const auto [a, b] = e.second;
        const bool border = (side(vs[a]) & side(vs[b])) != 0;
        const bool seam = !segs.empty() &&
                          onSegments(segs, (vs[a].lon + vs[b].lon) / 2, (vs[a].lat + vs[b].lat) / 2);
        if (!border && !seam) continue;
        const bool over = o.shallow && o.shallow(vs[a], vs[b]);
        const uint32_t al = low(a, over), bl = low(b, over);
        std::array<uint32_t, 6> q{a, b, bl, a, bl, al};
        const Vec3 outward = cross(P(b) - P(a), up);
        const Vec3 nn = cross(P(b) - P(a), P(bl) - P(a));
        if (dot(nn, outward) < 0) q = {a, bl, b, a, al, bl};  // face outwards (away from the surface)
        tris.insert(tris.end(), q.begin(), q.end());
    }
    if (tris.size() > surfaceTris) hMin -= depth;

    // Textures
    const std::vector<uint8_t>&rgb = o.rgb, &cls = o.cls, &nm = o.normals;
    GltfBuilder g;
    const int posAcc = g.addVec3(pos, true);
    const int nrmAcc = g.addVec3(nrm, false);
    const int uvAcc = g.addVec2(uv);
    const int idxAcc = g.addIndices(tris, uint32_t(pos.size() / 3));
    const bool ktx2 = o.ktx2 || Compression::ktx2;
    const int colorImg = ktx2 ? g.addImage(encodeKtx2(rgb, o.tex, o.tex, 3, true, false), "image/ktx2")
                              : g.addImage(encodeJpeg(rgb, o.tex, o.tex, o.jpegQuality), "image/jpeg");
    const int classImg = g.addImage(encodePng(cls, o.classTex, o.classTex), "image/png");
    const int linear = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR);
    const int nearest = g.addSampler(gl::NEAREST, gl::NEAREST);
    const int colorTex = ktx2 ? g.addTextureBasisu(colorImg, linear) : g.addTexture(colorImg, linear);
    const int classTex = g.addTexture(classImg, nearest);
    json mat = {{"name", "terrain"},
                {"pbrMetallicRoughness",
                 {{"baseColorTexture", {{"index", colorTex}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 1.0}}},
                {"extras", {{"landcover_class_texture", classTex}}}};
    if (normals) {
        const int img = ktx2 ? g.addImage(encodeKtx2(nm, o.normalPx, o.normalPx, 3, false, true), "image/ktx2")
                             : g.addImage(encodeJpeg(nm, o.normalPx, o.normalPx, 92), "image/jpeg");
        mat["normalTexture"] = {{"index", ktx2 ? g.addTextureBasisu(img, linear) : g.addTexture(img, linear)}};
    }
    if (o.unlit) {
        mat["extensions"] = {{"KHR_materials_unlit", json::object()}};
        g.useExtension("KHR_materials_unlit");
    }
    const int matIdx = g.addMaterial(mat);
    json attrs = {{"POSITION", posAcc}, {"NORMAL", nrmAcc}, {"TEXCOORD_0", uvAcc}};
    if (normals) attrs["TANGENT"] = g.addVec4(tan);
    json prim = {{"attributes", attrs},
                 {"indices", idxAcc},
                 {"material", matIdx},
                 {"mode", 4}};
    if (o.metadata) {
        prim["extensions"] = {{"EXT_mesh_features",
                               {{"featureIds", json::array({{{"featureCount", ws.classes.size()},
                                                             {"label", "landcover"},
                                                             {"propertyTable", 0},
                                                             {"texture", {{"index", classTex}, {"texCoord", 0}, {"channels", {0}}}}}})}}}};
        g.doc()["extensions"]["EXT_structural_metadata"] = classPropertyTable(g, ws);
        g.useExtension("EXT_mesh_features");
        g.useExtension("EXT_structural_metadata");
    }
    const int mesh_ = g.addMesh({{"name", "terrain " + t.path()}, {"primitives", json::array({prim})}});
    const Vec3 c = toYUp(center);
    g.addNode({{"name", t.path()}, {"mesh", mesh_}, {"translation", {c[0], c[1], c[2]}}});
    g.doc()["extras"] = {{"tile", {t.z, t.x, t.y}}, {"class_texture", classTex}};

    const auto glb = g.toGlb();
    writeFile(outDir / (t.path() + ".glb"), glb);

    res.ok = true;
    res.region.addRect(r);
    res.region.addHeight(hMin);
    res.region.addHeight(hMax);
    res.vertices = pos.size() / 3;
    res.triangles = tris.size() / 3;
    res.bytes = glb.size();
    return res;
}

namespace {

// What the tiles depend on: the options and the build of the workspace (its steps carry the time they ran).
std::string journalKey(const TerrainOptions& o, const Workspace& ws) {
    const json manifest = readJsonFile(o.ws / "manifest.json");
    json k = {o.leafLevel, o.geomLevel, o.meshError, o.minLevel, o.tex, o.classTex, o.jpegQuality, o.unlit, o.metadata,
              o.ktx2 || Compression::ktx2, o.meshopt || Compression::meshopt, o.normalPx, o.roadClearance, o.roadMaxError, o.fieldClearance, o.fieldMaxError, o.poolMaxError,
              fs::absolute(o.ws).generic_string(), o.clip.generic_string(), manifest.value("build", json::object()),
              manifest.value("chunks", json::array())};
    for (auto& e : o.exclude) k.push_back(e.generic_string());
    for (const District& d : loadDistricts(ws)) k.push_back({d.name, d.footprints});
    return std::to_string(std::hash<std::string>{}(k.dump()));
}

}  // namespace

int runTerrain(const TerrainOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out);
    const fs::path tdir = out / "terrain";
    if (!o.resume) fs::remove_all(tdir);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(tdir);
    if (o.meshopt) Compression::meshopt = true;

    const GeoRect aoiR = ws.aoiBuffered.bounds();
    const double lat = (aoiR.south + aoiR.north) / 2;

    AreaMask mask;
    if (!o.clip.empty()) {
        mask.keep = readMaskPolygons(o.clip);
        std::printf("terrain: keeping only the inside of %s\n", o.clip.string().c_str());
    }
    for (auto& e : o.exclude) {
        mask.drop.push_back(readMaskPolygons(e));
        std::printf("terrain: cutting out %s\n", e.string().c_str());
    }

    const MultiPolygon districts = districtAreas(ws);
    for (size_t i = 0; i < districts.polys.size(); ++i) std::printf("terrain: lowered under detailed district %zu\n", i + 1);

    const std::vector<Sunk> sunk = sunkGround(ws);
    if (!sunk.empty()) std::printf("terrain: lowered under the water in front of %zu dam%s\n", sunk.size(), sunk.size() == 1 ? "" : "s");

    std::vector<Pit> pits = poolPits(ws);
    if (!pits.empty()) std::printf("terrain: cut out over %zu swimming pools\n", pits.size());
    const size_t pools = pits.size();
    const Underground under = undergroundOf(ws, pits);
    if (pits.size() > pools) std::printf("terrain: cut open over %zu ramps of road tunnels\n", pits.size() - pools);
    const std::vector<Sunk> yards = yardGround(ws);

    // Root level: the deepest level at which the AOI is covered by at most 4 tiles.
    int rootLevel = o.minLevel;
    if (rootLevel < 0) {
        rootLevel = 0;
        for (int z = 1; z <= o.geomLevel; ++z) {
            size_t cnt = 0;
            for (auto& tt : tilesCovering(z, aoiR))
                if (ws.aoiBuffered.intersects(tileRect(tt))) ++cnt;
            if (cnt <= 4) rootLevel = z;
            else break;
        }
    }
    std::printf("terrain: AOI %.4f,%.4f .. %.4f,%.4f  root level %d, geometry to level %d, imagery to level %d\n",
                aoiR.west, aoiR.south, aoiR.east, aoiR.north, rootLevel, o.geomLevel, o.leafLevel);

    // Enumerate tiles level by level (children only below kept parents).
    std::vector<std::vector<TileId>> levels;
    std::vector<TileId> cur;
    for (auto& tt : tilesCovering(rootLevel, aoiR))
        if (ws.aoiBuffered.intersects(tileRect(tt))) cur.push_back(tt);
    for (int z = rootLevel; z <= o.leafLevel; ++z) {
        levels.push_back(cur);
        std::vector<TileId> next;
        if (z < o.leafLevel)
            for (auto& p : cur)
                for (auto& c : p.children())
                    if (ws.aoiBuffered.intersects(tileRect(c))) next.push_back(c);
        cur = std::move(next);
    }
    std::vector<TileId> all;
    for (auto& l : levels) all.insert(all.end(), l.begin(), l.end());
    std::printf("terrain: %zu candidate tiles\n", all.size());

    int roadClass = -1;
    for (const LandClass& c : ws.classes)
        if (c.name == "road") roadClass = c.id;
    std::vector<int> fieldClasses;
    for (const LandClass& c : ws.classes)
        if (c.name == "cropland" || c.name == "olive_grove" || c.name == "vineyard" || c.name == "orchard") fieldClasses.push_back(c.id);
    if (o.roadClearance > 0 && roadClass >= 0)
        std::printf("terrain: over roads the mesh stays within %.2f m above the DEM (tiles with error <= %.0f m)\n",
                    o.roadClearance, o.roadMaxError);

    // Generate in parallel. One Sampler (GDAL handles) per thread.
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projectors;
    std::vector<std::map<int, Rtin>> rtins(threads);
    for (unsigned i = 0; i < threads; ++i) samplers.push_back(std::make_unique<Sampler>(ws)), projectors.push_back(std::make_unique<Projector>(ws));
    TileJournal journal(tdir / "unfinished.txt", journalKey(o, ws), o.resume);
    if (o.resume) std::printf("terrain: continuing, %zu tiles are already there\n", journal.size());
    std::vector<TileResult> results(all.size());
    std::atomic<size_t> failed{0};
    Progress prog("terrain tiles", all.size());
    parallelFor(all.size(), threads, [&](size_t i, unsigned t) {
        try {
            const std::string path = all[i].path();
            if (const auto* e = journal.find(path, tdir / (path + ".glb"))) {
                results[i] = {e->bytes > 0, e->region, e->vertices, e->triangles, e->bytes};
            } else {
                const TileResult& r = results[i] = buildTile(all[i], o, ws, *samplers[t], *projectors[t], rtins[t], mask, districts, sunk, yards, pits, under, tdir, roadClass, fieldClasses);
                journal.add(path, {r.region, r.vertices, r.triangles, r.bytes});
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "tile %s failed: %s\n", all[i].path().c_str(), e.what());
            ++failed;
        }
        prog.tick();
    });
    samplers.clear();
    // A failed tile would be a hole in the ground. The list of finished tiles stays, so --resume makes only the missing ones.
    if (failed)
        throw std::runtime_error(std::to_string(failed.load()) + " of " + std::to_string(all.size()) +
                                 " terrain tiles failed (above); --resume tries only those again");

    std::map<TileId, TileResult> done;
    size_t verts = 0, tris = 0, bytes = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (results[i].ok) {
            done[all[i]] = results[i];
            verts += results[i].vertices;
            tris += results[i].triangles;
            bytes += results[i].bytes;
        }
    if (done.empty()) throw std::runtime_error("no terrain tile had elevation data");

    // Bottom-up union of bounding regions so every parent contains its children.
    for (int z = o.leafLevel; z > rootLevel; --z)
        for (auto& [id, r] : done)
            if (id.z == z) {
                auto p = done.find(id.parent());
                if (p != done.end()) p->second.region.add(r.region);
            }

    // Build the JSON tree, splitting into external tilesets at the split level.
    std::function<json(const TileId&)> node = [&](const TileId& id) -> json {
        const auto& r = done.at(id);
        const double ge = geometricError(id.z, o.geomLevel, o.meshError, o.tex, lat, o.texelError);
        json j = {{"boundingVolume", r.region.toJson()}, {"geometricError", id.z == o.leafLevel ? 0.0 : ge},
                  {"refine", "REPLACE"}, {"content", {{"uri", id.path() + ".glb"}}}};
        json kids = json::array();
        for (auto& c : id.children())
            if (done.count(c)) kids.push_back(node(c));
        if (kids.empty()) return j;
        if (id.z == o.splitLevel) {
            // external tileset holding this tile's subtree; paths stay relative to terrain/
            json sub = j;
            sub["children"] = kids;
            json subDoc = tilesetDoc(sub, ge);
            const std::string uri = "sub/" + id.key() + ".json";
            // content URIs inside the external tileset are relative to its own folder
            std::function<void(json&)> fix = [&](json& n) {
                if (n.contains("content")) n["content"]["uri"] = "../" + n["content"]["uri"].get<std::string>();
                if (n.contains("children"))
                    for (auto& c : n["children"]) fix(c);
            };
            fix(subDoc["root"]);
            writeJson(tdir / uri, subDoc);
            // In the parent file this tile references the external tileset instead of its glb.
            json ref = {{"boundingVolume", r.region.toJson()}, {"geometricError", ge}, {"refine", "REPLACE"},
                        {"content", {{"uri", uri}}}};
            return ref;
        }
        j["children"] = kids;
        return j;
    };
    Region total;
    json roots = json::array();
    for (auto& id : levels[0])
        if (done.count(id)) {
            roots.push_back(node(id));
            total.add(done.at(id).region);
        }
    // The root that groups the root-level tiles has no content. cesium-native (Godot, Unreal, Unity)
    // treats a contentless tile whose geometricError is below its parent's as "render nothing here at
    // this LOD", so with a small value the whole terrain vanished beyond about 1 km. Its error is the
    // error of drawing no terrain at all: the size of the area. assemble takes the largest layer error
    // for the top-level root, so the terrain root is never smaller than its parent.
    const double rootErr = std::max(geometricError(rootLevel, o.geomLevel, o.meshError, o.tex, lat, o.texelError) * 2, total.diagonalM());
    json root = roots.size() == 1 ? roots[0]
                                  : json{{"boundingVolume", total.toJson()}, {"geometricError", rootErr},
                                         {"refine", "REPLACE"}, {"children", roots}};
    json extras = {{"layer", "terrain"},
                   {"root_level", rootLevel},
                   {"geometry_level", o.geomLevel},
                   {"mesh_error_m", o.meshError},
                   {"leaf_level", o.leafLevel},
                   {"texture_px", o.tex},
                   {"class_texture_px", o.classTex},
                   {"normal_map_px", o.unlit ? 0 : o.normalPx},
                   {"imagery_format", (o.ktx2 || Compression::ktx2) ? "ktx2" : "jpeg"},
                   {"meshopt", Compression::meshopt},
                   {"clip", o.clip.empty() ? json() : json(fs::absolute(o.clip).generic_string())},
                   {"exclude", [&] { json a = json::array(); for (auto& e : o.exclude) a.push_back(fs::absolute(e).generic_string()); return a; }()},
                   {"landcover_classes", "../landcover_classes.json"}};
    writeJson(tdir / "tileset.json", tilesetDoc(root, rootErr, extras), 1);

    journal.finish();

    // Contract outputs shared by all layers.
    writeJson(out / "landcover_classes.json", ws.landcoverClassesJson(), 1);
    writeJson(out / "source_manifest.json", ws.manifestSummary(), 1);

    std::printf("terrain: %zu tiles written (%zu vertices, %zu triangles, %.1f MB) in %.1fs\n", done.size(), verts,
                tris, bytes / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
