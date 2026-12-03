// spain-tiler trees: OSM natural=tree points + Poisson-disc scattering on forest/shrub classes,
// written as glTF with EXT_mesh_gpu_instancing (or merged meshes with --no-instancing).
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <random>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "workspace.hpp"

namespace st {

namespace {

enum Model { Conifer = 0, Broadleaf = 1, Shrub = 2, NumModels = 3 };

struct Instance {
    double lon, lat, h;
    float yaw, scale;
    Model model;
};

struct ModelMesh {
    std::vector<float> pos, nrm, col;
    std::vector<uint32_t> idx;
};

// --- procedural low-poly models (local frame: x east, y up, z south; metres) ----------------------
void addCone(ModelMesh& m, float y0, float y1, float r, int seg, std::array<float, 3> c) {
    const uint32_t base = uint32_t(m.pos.size() / 3);
    for (int i = 0; i < seg; ++i) {
        const float a = 2.f * float(std::numbers::pi) * i / seg;
        const float x = r * std::cos(a), z = r * std::sin(a);
        const float slope = r / (y1 - y0);
        Vec3 n = normalize({std::cos(a), slope, std::sin(a)});
        m.pos.insert(m.pos.end(), {x, y0, z});
        m.nrm.insert(m.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
        m.col.insert(m.col.end(), c.begin(), c.end());
    }
    const uint32_t apex = uint32_t(m.pos.size() / 3);
    m.pos.insert(m.pos.end(), {0, y1, 0});
    m.nrm.insert(m.nrm.end(), {0, 1, 0});
    m.col.insert(m.col.end(), c.begin(), c.end());
    for (int i = 0; i < seg; ++i) m.idx.insert(m.idx.end(), {base + uint32_t((i + 1) % seg), base + uint32_t(i), apex});
}

void addCylinder(ModelMesh& m, float y0, float y1, float r, int seg, std::array<float, 3> c) {
    const uint32_t base = uint32_t(m.pos.size() / 3);
    for (int i = 0; i < seg; ++i) {
        const float a = 2.f * float(std::numbers::pi) * i / seg;
        for (float y : {y0, y1}) {
            m.pos.insert(m.pos.end(), {r * std::cos(a), y, r * std::sin(a)});
            m.nrm.insert(m.nrm.end(), {std::cos(a), 0, std::sin(a)});
            m.col.insert(m.col.end(), c.begin(), c.end());
        }
    }
    for (int i = 0; i < seg; ++i) {
        const uint32_t a = base + 2 * i, b = base + 2 * ((i + 1) % seg);
        m.idx.insert(m.idx.end(), {b, a, a + 1, b, a + 1, b + 1});
    }
}

// Icosphere (one subdivision) scaled to an ellipsoid crown.
void addCrown(ModelMesh& m, float cy, float rx, float ry, std::array<float, 3> c) {
    const float t = (1.f + std::sqrt(5.f)) / 2.f;
    std::vector<Vec3> v = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                           {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    std::vector<std::array<uint32_t, 3>> f = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
                                              {1, 5, 9},  {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                              {3, 9, 4},  {3, 4, 2},  {3, 2, 6},  {3, 6, 8},  {3, 8, 9},
                                              {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7},  {9, 8, 1}};
    for (auto& p : v) p = normalize(p);
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> mid;
    auto midpoint = [&](uint32_t a, uint32_t b) {
        auto k = std::minmax(a, b);
        auto it = mid.find(k);
        if (it != mid.end()) return it->second;
        v.push_back(normalize((v[a] + v[b]) * 0.5));
        return mid[k] = uint32_t(v.size() - 1);
    };
    std::vector<std::array<uint32_t, 3>> f2;
    for (auto& tri : f) {
        const uint32_t a = midpoint(tri[0], tri[1]), b = midpoint(tri[1], tri[2]), cc = midpoint(tri[2], tri[0]);
        f2.insert(f2.end(), {{tri[0], a, cc}, {tri[1], b, a}, {tri[2], cc, b}, {a, b, cc}});
    }
    const uint32_t base = uint32_t(m.pos.size() / 3);
    for (auto& p : v) {
        m.pos.insert(m.pos.end(), {float(p[0]) * rx, cy + float(p[1]) * ry, float(p[2]) * rx});
        m.nrm.insert(m.nrm.end(), {float(p[0]), float(p[1]), float(p[2])});
        m.col.insert(m.col.end(), c.begin(), c.end());
    }
    for (auto& tri : f2) m.idx.insert(m.idx.end(), {base + tri[0], base + tri[1], base + tri[2]});
}

std::array<ModelMesh, NumModels> makeModels() {
    std::array<ModelMesh, NumModels> ms;
    const std::array<float, 3> bark{0.36f, 0.27f, 0.18f};
    addCylinder(ms[Conifer], 0, 3, 0.25f, 6, bark);
    addCone(ms[Conifer], 2, 12, 2.6f, 10, {0.13f, 0.30f, 0.15f});
    addCylinder(ms[Broadleaf], 0, 3.5f, 0.3f, 6, bark);
    addCrown(ms[Broadleaf], 6.0f, 3.2f, 3.0f, {0.24f, 0.40f, 0.17f});
    addCrown(ms[Shrub], 0.7f, 1.0f, 0.8f, {0.33f, 0.40f, 0.20f});
    return ms;
}

// Bridson's Poisson-disc sampling in a w x h rectangle.
std::vector<std::array<double, 2>> poissonDisc(double w, double h, double r, std::mt19937& rng) {
    const double cell = r / std::sqrt(2.0);
    const int gw = int(std::ceil(w / cell)), gh = int(std::ceil(h / cell));
    std::vector<int> grid(size_t(gw) * gh, -1);
    std::vector<std::array<double, 2>> pts, active;
    std::uniform_real_distribution<double> U(0, 1);
    auto put = [&](std::array<double, 2> p) {
        grid[size_t(int(p[1] / cell)) * gw + int(p[0] / cell)] = int(pts.size());
        pts.push_back(p);
        active.push_back(p);
    };
    put({U(rng) * w, U(rng) * h});
    while (!active.empty()) {
        const size_t ai = size_t(U(rng) * active.size()) % active.size();
        const auto a = active[ai];
        bool found = false;
        for (int k = 0; k < 20 && !found; ++k) {
            const double ang = U(rng) * 2 * std::numbers::pi, rad = r * (1 + U(rng));
            const std::array<double, 2> p{a[0] + rad * std::cos(ang), a[1] + rad * std::sin(ang)};
            if (p[0] < 0 || p[1] < 0 || p[0] >= w || p[1] >= h) continue;
            const int cx = int(p[0] / cell), cy = int(p[1] / cell);
            bool ok = true;
            for (int y = std::max(0, cy - 2); y <= std::min(gh - 1, cy + 2) && ok; ++y)
                for (int x = std::max(0, cx - 2); x <= std::min(gw - 1, cx + 2) && ok; ++x) {
                    const int q = grid[size_t(y) * gw + x];
                    if (q >= 0 && std::hypot(pts[q][0] - p[0], pts[q][1] - p[1]) < r) ok = false;
                }
            if (ok) { put(p); found = true; }
        }
        if (!found) { active[ai] = active.back(); active.pop_back(); }
    }
    return pts;
}

std::vector<uint8_t> buildGlb(const std::vector<Instance>& inst, bool instancing,
                              const std::array<ModelMesh, NumModels>& models) {
    double lon = 0, lat = 0, h = 0;
    for (auto& i : inst) { lon += i.lon; lat += i.lat; h += i.h; }
    const double n = double(inst.size());
    const Enu f = enuFrame(lon / n, lat / n, h / n);
    // node matrix: local (x east, y up, z south) -> glTF y-up ECEF
    const Vec3 c0 = toYUp(f.east), c1 = toYUp(f.up), c2 = toYUp(f.north * -1.0), c3 = toYUp(f.origin);
    const json matrix = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};
    auto local = [&](const Instance& i) {
        const Vec3 d = geodeticToEcef(i.lon, i.lat, i.h) - f.origin;
        return std::array<float, 3>{float(dot(d, f.east)), float(dot(d, f.up)), float(-dot(d, f.north))};
    };

    GltfBuilder g;
    const int mat = g.addMaterial({{"name", "tree"},
                                   {"pbrMetallicRoughness", {{"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}}});
    for (int mi = 0; mi < NumModels; ++mi) {
        std::vector<const Instance*> sel;
        for (auto& i : inst)
            if (i.model == mi) sel.push_back(&i);
        if (sel.empty()) continue;
        const ModelMesh& mm = models[mi];
        if (instancing) {
            const int pa = g.addVec3(mm.pos, true), na = g.addVec3(mm.nrm, false), ca = g.addVec3(mm.col, false);
            const int ia = g.addIndices(mm.idx, uint32_t(mm.pos.size() / 3));
            const int mesh = g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"COLOR_0", ca}}},
                                                                     {"indices", ia}, {"material", mat}}})}});
            std::vector<float> tr, rot, sc;
            for (auto* i : sel) {
                const auto p = local(*i);
                tr.insert(tr.end(), p.begin(), p.end());
                rot.insert(rot.end(), {0.f, std::sin(i->yaw / 2), 0.f, std::cos(i->yaw / 2)});
                sc.insert(sc.end(), {i->scale, i->scale, i->scale});
            }
            const int ta = g.addAccessor(g.addBufferView(tr), gl::FLOAT, sel.size(), "VEC3");
            const int ra = g.addAccessor(g.addBufferView(rot), gl::FLOAT, sel.size(), "VEC4");
            const int sa = g.addAccessor(g.addBufferView(sc), gl::FLOAT, sel.size(), "VEC3");
            g.addNode({{"mesh", mesh},
                       {"matrix", matrix},
                       {"extensions", {{"EXT_mesh_gpu_instancing", {{"attributes", {{"TRANSLATION", ta}, {"ROTATION", ra}, {"SCALE", sa}}}}}}}});
            g.useExtension("EXT_mesh_gpu_instancing", true);
        } else {
            ModelMesh merged;
            for (auto* i : sel) {
                const auto p = local(*i);
                const float cs = std::cos(i->yaw), sn = std::sin(i->yaw);
                const uint32_t base = uint32_t(merged.pos.size() / 3);
                for (size_t v = 0; v < mm.pos.size() / 3; ++v) {
                    const float x = mm.pos[3 * v], y = mm.pos[3 * v + 1], z = mm.pos[3 * v + 2];
                    const float nx = mm.nrm[3 * v], ny = mm.nrm[3 * v + 1], nz = mm.nrm[3 * v + 2];
                    // rotation about +y by yaw (matches the quaternion used with instancing)
                    merged.pos.insert(merged.pos.end(), {p[0] + i->scale * (cs * x + sn * z), p[1] + i->scale * y,
                                                         p[2] + i->scale * (-sn * x + cs * z)});
                    merged.nrm.insert(merged.nrm.end(), {cs * nx + sn * nz, ny, -sn * nx + cs * nz});
                    merged.col.insert(merged.col.end(), mm.col.begin() + 3 * v, mm.col.begin() + 3 * v + 3);
                }
                for (auto ix : mm.idx) merged.idx.push_back(base + ix);
            }
            const int pa = g.addVec3(merged.pos, true), na = g.addVec3(merged.nrm, false), ca = g.addVec3(merged.col, false);
            const int ia = g.addIndices(merged.idx, uint32_t(merged.pos.size() / 3));
            const int mesh = g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"COLOR_0", ca}}},
                                                                     {"indices", ia}, {"material", mat}}})}});
            g.addNode({{"mesh", mesh}, {"matrix", matrix}});
        }
    }
    return g.toGlb();
}

Region instanceRegion(const std::vector<Instance>& inst) {
    Region reg;
    for (auto& i : inst) {
        reg.addRect({i.lon, i.lat, i.lon, i.lat});
        reg.addHeight(i.h);
        reg.addHeight(i.h + 14.0 * i.scale);
    }
    if (!reg.valid()) return reg;
    // crowns reach a few metres past the trunk positions
    const double padLat = 6.0 / 111320.0 * kDeg, padLon = padLat / std::cos(reg.s);
    reg.w -= padLon; reg.e += padLon; reg.s -= padLat; reg.n += padLat;
    return reg;
}

}  // namespace

int runTrees(const TreesOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "trees";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    const auto models = makeModels();

    // Density per class (trees per hectare) from classes.yaml.
    std::array<float, 256> density{};
    float maxD = 0;
    for (auto& c : ws.classes) {
        density[c.id] = c.treeDensity * float(o.densityScale);
        maxD = std::max(maxD, density[c.id]);
    }

    // OSM single trees, grouped by content tile.
    std::map<TileId, std::vector<Instance>> osmTrees;
    {
        Projector proj;
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (db) {
            if (OGRLayer* l = db->GetLayerByName("osm_trees")) {
                std::mt19937 rng(o.seed);
                std::uniform_real_distribution<float> U(0, 1);
                for (auto& f : *l) {
                    auto* p = f->GetGeometryRef();
                    if (!p || wkbFlatten(p->getGeometryType()) != wkbPoint) continue;
                    double x = p->toPoint()->getX(), y = p->toPoint()->getY();
                    proj.toGeo(x, y);
                    const std::string leaf = f->GetFieldAsString("leaf_type");
                    const double ht = f->GetFieldAsDouble("height");
                    Instance in{x, y, 0, U(rng) * 6.2832f,
                                (std::isfinite(ht) && ht > 0) ? float(ht / 9.0) : 0.9f + 0.3f * U(rng),
                                leaf == "needleleaved" ? Conifer : Broadleaf};
                    osmTrees[tileAt(o.contentLevel, x, y)].push_back(in);
                }
            }
            GDALClose(db);
        }
    }

    // Content tiles covering the AOI.
    std::vector<TileId> tiles;
    for (auto& t : tilesCovering(o.contentLevel, ws.aoiBuffered.bounds()))
        if (ws.aoiBuffered.intersects(tileRect(t))) tiles.push_back(t);

    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        projs.push_back(std::make_unique<Projector>());
    }
    std::vector<Region> regions(tiles.size());
    std::vector<size_t> counts(tiles.size(), 0);
    std::map<TileId, std::vector<Instance>> coarse;  // coarse LOD tiles -> their share of the trees
    std::mutex coarseMutex;
    Progress prog("tree tiles", tiles.size());
    // generation radius: Bridson gives roughly 1 / (1.7 r^2) points per m^2; aim above the max density
    const double r = maxD > 0 ? std::sqrt(10000.0 / (maxD * 1.25) / 1.7) : 0;
    parallelFor(tiles.size(), threads, [&](size_t ti, unsigned th) {
        const TileId t = tiles[ti];
        const GeoRect gr = tileRect(t);
        Projector& proj = *projs[th];
        Sampler& smp = *samplers[th];
        // tile bounds in EPSG:25830
        double xs[4] = {gr.west, gr.east, gr.west, gr.east}, ys[4] = {gr.south, gr.south, gr.north, gr.north};
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (int i = 0; i < 4; ++i) {
            proj.toUtm(xs[i], ys[i]);
            x0 = std::min(x0, xs[i]); x1 = std::max(x1, xs[i]);
            y0 = std::min(y0, ys[i]); y1 = std::max(y1, ys[i]);
        }
        Sampler::Window lc, dem;
        const bool haveLc = smp.readClasses(x0, y0, x1, y1, lc);
        smp.readDem(x0 - 20, y0 - 20, x1 + 20, y1 + 20, dem);
        std::vector<Instance> inst;
        std::mt19937 rng(o.seed * 2654435761u ^ uint32_t(t.x) * 40503u ^ uint32_t(t.y) * 9973u);
        std::uniform_real_distribution<float> U(0, 1);
        if (haveLc && r > 0) {
            auto pts = poissonDisc(x1 - x0, y1 - y0, r, rng);
            const double genD = pts.size() / ((x1 - x0) * (y1 - y0)) * 10000.0;  // per ha
            for (auto& p : pts) {
                const double x = x0 + p[0], y = y0 + p[1];
                const int cls = int(lc.at(x, y, 0));
                const float d = density[cls & 255];
                if (d <= 0 || U(rng) > d / genD) continue;
                double lon = x, lat = y;
                proj.toGeo(lon, lat);
                if (!gr.contains(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) continue;
                Model m = cls == 4 ? (U(rng) < 0.85f ? Shrub : Broadleaf) : (U(rng) < 0.5f ? Conifer : Broadleaf);
                inst.push_back({lon, lat, 0, U(rng) * 6.2832f, 0.7f + 0.6f * U(rng), m});
            }
        }
        if (auto it = osmTrees.find(t); it != osmTrees.end()) inst.insert(inst.end(), it->second.begin(), it->second.end());
        for (auto& i : inst) {
            double x = i.lon, y = i.lat;
            proj.toUtm(x, y);
            i.h = dem.bilinear(x, y, -9999.f) - 0.3;  // sink the trunk base slightly
        }
        std::erase_if(inst, [](const Instance& i) { return i.h < -9000; });
        // Distance LOD (refine ADD, so levels add up): a random share of the trees moves up to the coarse
        // tiles, which are drawn from further away. Close up all levels are drawn, so density is unchanged.
        {
            std::vector<Instance> keep;
            std::lock_guard lk(coarseMutex);
            for (auto& i : inst) {
                const float u = U(rng);
                float acc = 0;
                bool moved = false;
                for (size_t l = 0; l < o.lodLevels.size() && !moved; ++l) {
                    acc += o.lodShares[l];
                    if (u < acc) { coarse[t.ancestor(o.lodLevels[l])].push_back(i); moved = true; }
                }
                if (!moved) keep.push_back(i);
            }
            inst.swap(keep);
        }
        const Region reg = instanceRegion(inst);
        if (!inst.empty()) {
            writeFile(out / (t.path() + ".glb"), buildGlb(inst, o.instancing, models));
            regions[ti] = reg;
            counts[ti] = inst.size();
        }
        prog.tick();
    });
    samplers.clear();

    // Coarse LOD tiles.
    std::vector<std::pair<TileId, std::vector<Instance>*>> coarseJobs;
    for (auto& [id, v] : coarse) coarseJobs.push_back({id, &v});
    std::vector<Region> coarseRegions(coarseJobs.size());
    parallelFor(coarseJobs.size(), threads, [&](size_t i, unsigned) {
        writeFile(out / (coarseJobs[i].first.path() + ".glb"), buildGlb(*coarseJobs[i].second, o.instancing, models));
        coarseRegions[i] = instanceRegion(*coarseJobs[i].second);
    });

    // Tree of tiles: root -> one tile per LOD level (content: that level's share, if any) -> content tiles.
    // A coarse tile's geometric error sets how close the camera must be before the next level is added:
    // about 29 x error at 720 px and a screen-space error of 16, about 44 x at 1080 px.
    struct Node {
        Region region;
        std::string uri;
        size_t count = 0;
        std::map<TileId, Node> kids;
    };
    std::map<TileId, Node> top;
    auto nodeFor = [&](const TileId& t) -> Node& {
        std::map<TileId, Node>* level = &top;
        Node* n = nullptr;
        for (size_t l = 0; l < o.lodLevels.size(); ++l) {
            n = &(*level)[t.ancestor(o.lodLevels[l])];
            if (t.z == o.lodLevels[l]) return *n;
            level = &n->kids;
        }
        return (*level)[t];
    };
    size_t total = 0, leafTiles = 0;
    for (size_t i = 0; i < tiles.size(); ++i)
        if (counts[i]) {
            Node& n = nodeFor(tiles[i]);
            n.region = regions[i];
            n.uri = tiles[i].path() + ".glb";
            n.count = counts[i];
            total += counts[i];
            ++leafTiles;
        }
    for (size_t i = 0; i < coarseJobs.size(); ++i) {
        Node& n = nodeFor(coarseJobs[i].first);
        n.region.add(coarseRegions[i]);
        n.uri = coarseJobs[i].first.path() + ".glb";
        n.count = coarseJobs[i].second->size();
        total += n.count;
    }
    std::function<json(Node&, size_t)> toJson = [&](Node& n, size_t depth) -> json {
        json j;
        if (depth < o.lodLevels.size()) {
            json kids = json::array();
            for (auto& [id, k] : n.kids) {
                kids.push_back(toJson(k, depth + 1));
                n.region.add(k.region);
            }
            j = {{"geometricError", o.lodErrors[depth]}, {"refine", "ADD"}, {"children", kids}};
        } else {
            j = {{"geometricError", 0.0}};
        }
        j["boundingVolume"] = n.region.toJson();
        if (!n.uri.empty()) j["content"] = {{"uri", n.uri}};
        return j;
    };
    Region all;
    json children = json::array();
    for (auto& [id, n] : top) {
        children.push_back(toJson(n, 0));
        all.add(n.region);
    }
    if (!all.valid()) throw std::runtime_error("no trees generated");
    json root = {{"boundingVolume", all.toJson()}, {"geometricError", o.rootError}, {"refine", "ADD"}, {"children", children}};
    json lod = json::array();
    for (size_t l = 0; l < o.lodLevels.size(); ++l)
        lod.push_back({{"level", o.lodLevels[l]}, {"share", o.lodShares[l]}, {"geometric_error", o.lodErrors[l]}});
    writeJson(out / "tileset.json",
              tilesetDoc(root, o.rootError * 2,
                         {{"layer", "trees"}, {"instances", total}, {"instancing", o.instancing}, {"lod", lod}}),
              1);
    std::printf("trees: %zu instances in %zu content tiles + %zu coarse tiles in %.1fs\n", total, leafTiles,
                coarseJobs.size(), timer.seconds());
    return 0;
}

}  // namespace st
