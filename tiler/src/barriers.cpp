// tiler barriers: OSM walls, fences, hedges and guard rails (barrier=*), standing on the DEM.
//
// Walls are solid strips (stone, brick, concrete or rendered by material=*), city walls 2 m thick, retaining walls
// 0.4 m; fences are posts every 2.5 m with a top rail and a see-through wire-mesh panel; hedges are 1 m wide green
// strips; guard rails a steel W-beam on posts; jersey barriers low concrete strips. Heights from height=* or the type
// (osm.py BARRIERS). Lines are sampled every 3 m and cut into pieces of about 80 m, one tile each.
#include <cmath>
#include <cstdio>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "landmarks.hpp"
#include "objmesh.hpp"

namespace st {

namespace {

using obj::Pt;
using obj::Rgb;
using obj::V3;

constexpr double kStep = 3.0;
constexpr int kPiece = 27;

struct Barrier {
    std::string osmId, kind, material, fenceType, name;
    double height = 1.5;
    std::vector<Pt> c;
    std::vector<double> s, ground;
};

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? f->GetFieldAsString(i) : "";
}

uint32_t hash(const std::string& s) {
    uint32_t h = 2166136261u;
    for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
    return h;
}

// Wall material and colour from material=* / wall=*.
// Material of walls without a material tag: the workspace's region.wall_material (set by runBarriers).
std::string gWallMaterial = "plaster";

std::pair<std::string, Rgb> wallLook(const Barrier& b) {
    const std::string& m = b.material;
    const float v = float(hash(b.osmId) % 100) / 100.0f * 0.08f;
    if (m == "brick") return {"brick", {0.55f + v, 0.30f, 0.22f}};
    if (m == "concrete" || m == "reinforced_concrete" || b.kind == "jersey_barrier") return {"concrete", {0.60f + v, 0.59f + v, 0.56f + v}};
    if (m == "stone" || m == "dry_stone" || b.kind == "city_wall" || m == "granite") return {"stone", {0.52f + v, 0.48f + v, 0.40f + v}};
    if (m == "metal") return {"metal_sheet", {0.40f, 0.42f, 0.42f}};
    if (m == "wood") return {"wood", {0.40f, 0.30f, 0.20f}};
    if (m.empty() && gWallMaterial != "plaster") {  // untagged: the region's usual wall
        Barrier c = b;
        c.material = gWallMaterial;
        return wallLook(c);
    }
    return {"plaster", {0.80f + v, 0.77f + v, 0.70f + v}};  // whitewashed or rendered
}

void emit(const Barrier& b, size_t i0, size_t i1, obj::Mesh& m) {
    std::vector<Pt> line(b.c.begin() + i0, b.c.begin() + i1 + 1);
    std::vector<double> z0, z1;
    for (size_t i = i0; i <= i1; ++i) {
        z0.push_back(b.ground[i] - 0.3);
        z1.push_back(b.ground[i] + b.height);
    }
    const std::string& k = b.kind;
    if (k == "wall" || k == "city_wall" || k == "retaining_wall" || k == "jersey_barrier") {
        const double t = k == "city_wall" ? 1.0 : k == "retaining_wall" ? 0.2 : k == "jersey_barrier" ? 0.3 : 0.12;
        const auto [mat, col] = wallLook(b);
        m.wall(mat, line, z0, z1, t, col);
        if (k == "city_wall") {  // a parapet with crenels on top
            for (size_t i = 0; i + 1 < line.size(); ++i) {
                const double d = std::hypot(line[i + 1][0] - line[i][0], line[i + 1][1] - line[i][1]);
                for (double s = 1.0; s + 1.0 < d; s += 2.0) {
                    const double f = s / d;
                    const Pt c{line[i][0] + (line[i + 1][0] - line[i][0]) * f, line[i][1] + (line[i + 1][1] - line[i][1]) * f};
                    const Pt ax{(line[i + 1][0] - line[i][0]) / d, (line[i + 1][1] - line[i][1]) / d};
                    const double z = z1[i] + (z1[i + 1] - z1[i]) * f;
                    m.box(mat, {c[0], c[1], z}, ax, 0.5, 1.0, 0.9, col);
                }
            }
        }
        return;
    }
    if (k == "hedge") {
        const float v = float(hash(b.osmId) % 100) / 100.0f * 0.05f;
        m.wall("vegetation", line, z0, z1, 0.5, {0.10f + v, 0.20f + v, 0.07f});
        return;
    }
    // fences and guard rails: posts and rails
    const bool guard = k == "guard_rail";
    const bool wood = b.material == "wood" || b.fenceType == "wood" || b.fenceType == "split_rail";
    const std::string mat = wood ? "wood" : "steel";
    const Rgb postCol = wood ? Rgb{0.38f, 0.28f, 0.19f} : guard ? Rgb{0.55f, 0.56f, 0.56f} : Rgb{0.32f, 0.34f, 0.33f};
    const double gap = guard ? 2.0 : 2.5, post = guard ? 0.05 : 0.035;
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        const double si = b.s[i0 + i], d = b.s[i0 + i + 1] - si;
        for (double s = std::ceil(si / gap) * gap; s < si + d; s += gap) {
            const double f = (s - si) / d;
            const Pt c{line[i][0] + (line[i + 1][0] - line[i][0]) * f, line[i][1] + (line[i + 1][1] - line[i][1]) * f};
            const double g = b.ground[i0 + i] + (b.ground[i0 + i + 1] - b.ground[i0 + i]) * f;
            m.beam(mat, {c[0], c[1], g - 0.3}, {c[0], c[1], g + b.height}, post, post, postCol);
        }
    }
    if (guard) {
        std::vector<double> lo(z1.size()), hi(z1.size());
        for (size_t i = 0; i < z1.size(); ++i) { lo[i] = z1[i] - 0.33; hi[i] = z1[i]; }
        m.wall("steel", line, lo, hi, 0.04, {0.62f, 0.63f, 0.63f});
        return;
    }
    std::vector<V3> top;
    for (size_t i = 0; i < line.size(); ++i) top.push_back({line[i][0], line[i][1], z1[i]});
    m.tube(mat, top, wood ? 0.05 : 0.025, postCol, 4);
    if (!wood) {  // wire mesh: a thin see-through panel
        std::vector<double> lo(z1.size());
        for (size_t i = 0; i < z1.size(); ++i) lo[i] = z0[i] + 0.35;
        obj::Mesh& mm = m;
        mm.wall("wire_mesh", line, lo, z1, 0.005, {0.30f, 0.32f, 0.31f});
    } else {
        std::vector<V3> mid;
        for (size_t i = 0; i < line.size(); ++i) mid.push_back({line[i][0], line[i][1], b.ground[i0 + i] + b.height * 0.5});
        m.tube(mat, mid, 0.04, postCol, 4);
    }
}

}  // namespace

int runBarriers(const ObjectLayerOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    gWallMaterial = ws.region.wallMaterial;
    std::vector<Barrier> bars;
    Sampler sampler(ws);
    DemCache dem(sampler);
    std::map<std::string, size_t> perKind;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* l = db->GetLayerByName("osm_barriers");
        if (!l) {
            GDALClose(db);
            fs::remove_all(fs::absolute(o.out) / "barriers");
            std::printf("barriers: no osm_barriers layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "barriers");
        for (auto& f : *l) {
            OGRGeometry* g = f->GetGeometryRef();
            if (!g) continue;
            std::vector<const OGRLineString*> parts;
            if (wkbFlatten(g->getGeometryType()) == wkbLineString) parts.push_back(g->toLineString());
            else if (wkbFlatten(g->getGeometryType()) == wkbMultiLineString)
                for (auto* p : *g->toMultiLineString()) parts.push_back(p);
            for (const OGRLineString* whole : parts) {
                std::vector<LandmarkFootprints::Pt> line;
                for (int i = 0; i < whole->getNumPoints(); ++i) line.push_back({whole->getX(i), whole->getY(i)});
                for (const auto& ls : replaced.outside(line)) {
                Barrier b;
                b.osmId = text(f.get(), "osm_id");
                b.kind = text(f.get(), "barrier");
                b.material = text(f.get(), "material");
                b.fenceType = text(f.get(), "fence_type");
                b.name = text(f.get(), "name");
                const int hi = f->GetFieldIndex("height");
                b.height = hi >= 0 && f->IsFieldSetAndNotNull(hi) ? f->GetFieldAsDouble(hi) : 1.5;
                // densify
                for (int i = 0; i < int(ls.size()); ++i) {
                    const Pt p = ls[i];
                    if (!b.c.empty()) {
                        const Pt q = b.c.back();
                        const double d = std::hypot(p[0] - q[0], p[1] - q[1]);
                        if (d < 0.05) continue;
                        const int k = int(std::ceil(d / kStep));
                        for (int j = 1; j < k; ++j) b.c.push_back({q[0] + (p[0] - q[0]) * j / k, q[1] + (p[1] - q[1]) * j / k});
                    }
                    b.c.push_back(p);
                }
                if (b.c.size() < 2) continue;
                bool ok = true;
                double s = 0;
                for (size_t i = 0; i < b.c.size(); ++i) {
                    if (i) s += std::hypot(b.c[i][0] - b.c[i - 1][0], b.c[i][1] - b.c[i - 1][1]);
                    b.s.push_back(s);
                    const double z = dem.ell(b.c[i][0], b.c[i][1]);
                    if (!std::isfinite(z)) { ok = false; break; }
                    b.ground.push_back(z);
                }
                if (!ok) continue;
                ++perKind[b.kind];
                bars.push_back(std::move(b));
                }
            }
        }
        GDALClose(db);
    }
    struct Item {
        int bar;
        size_t i0, i1;
    };
    std::vector<Item> items;
    for (int bi = 0; bi < int(bars.size()); ++bi)
        for (size_t i0 = 0; i0 + 1 < bars[bi].c.size(); i0 += kPiece)
            items.push_back({bi, i0, std::min(i0 + kPiece, bars[bi].c.size() - 1)});
    if (items.empty()) {
        fs::remove_all(fs::absolute(o.out) / "barriers");
        std::printf("barriers: none in the workspace, layer not written\n");
        return 0;
    }
    obj::LayerSpec spec;
    spec.layer = "barriers";
    spec.schemaId = "barriers";
    spec.className = "barrier";
    spec.label = "barrier";
    spec.contentLevel = o.contentLevel;
    spec.viewError = o.viewError;
    spec.threads = o.threads;
    spec.items = items.size();
    spec.anchor = [&](size_t i) { return bars[items[i].bar].c[(items[i].i0 + items[i].i1) / 2]; };
    spec.featureOf = [&](size_t i) { return items[i].bar; };
    spec.emit = [&](size_t i, obj::Mesh& m) { emit(bars[items[i].bar], items[i].i0, items[i].i1, m); };
    spec.classProps = {{"osm_id", {{"type", "STRING"}}},
                       {"barrier", {{"type", "STRING"}, {"description", "OSM barrier=*"}}},
                       {"height", {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"description", "m, tagged or the type's default"}}},
                       {"material", {{"type", "STRING"}}},
                       {"name", {{"type", "STRING"}}}};
    spec.columns = [&](GltfBuilder& g, const std::vector<int>& rows) {
        std::vector<std::string> ids, kinds, mats, names;
        std::vector<float> hs;
        for (int r : rows) {
            ids.push_back(bars[r].osmId); kinds.push_back(bars[r].kind); mats.push_back(bars[r].material);
            names.push_back(bars[r].name); hs.push_back(float(bars[r].height));
        }
        json p = {{"osm_id", g.stringColumn(ids)}, {"barrier", g.stringColumn(kinds)}, {"height", g.floatColumn(hs)}};
        if (obj::anyText(mats)) p["material"] = g.stringColumn(mats);
        if (obj::anyText(names)) p["name"] = g.stringColumn(names);
        return p;
    };
    json counts = json::object();
    for (auto& [k, n] : perKind) counts[k] = n;
    spec.extras = {{"barriers", bars.size()}, {"by_type", counts},
                   {"credits", json::array({"Barriers: OpenStreetMap contributors, ODbL; models procedural"})}};
    const auto r = obj::writeLayer(ws, o.out, spec);
    std::printf("barriers: %zu lines;", bars.size());
    for (auto& [k, n] : perKind) std::printf(" %s %zu;", k.c_str(), n);
    std::printf(" %zu tiles, %.2f M triangles; %.1fs\n", r.tiles, r.triangles / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
