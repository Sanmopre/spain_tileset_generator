// tiler trees: OSM natural=tree points + Poisson-disc scattering on forest/shrub classes.
//
// Models: low-poly proxies (~110 triangles) with the size and colours of the textured tree models in assets/trees
// (tools/import_tree_assets.py, CC0), the textured models themselves very close up with --textured, and billboards
// further out. Without assets, three procedural models are used.
//
// Distance LOD, refine REPLACE (each tile holds every tree it shows; children replace it). At 1080 px, SSE 16:
//   level 11: 1/16 of the trees, billboards      (to ~12 km)
//   level 13: 1/4 of the trees, billboards        (from ~6 km)
//   level 14: all trees, billboards               (from ~2 km)
//   level 15: all trees, low-poly models          (from ~800 m)
//   level 17: all trees, textured asset models    (from ~500 m; only with --textured)
// The subsets are nested (a tree in level 11 is also in 13, 14 and 15), so trees never jump when tiles switch.
// A billboard is two crossed vertical quads and a horizontal one (each with both windings, 12 triangles) textured
// from trees/billboards.png, an atlas drawn here with each model's crown shape, size and colours: from 800 m out a
// tree is a few pixels tall, and the models' ~110 triangles were 95% of the frame's triangles.
// Asset tiles reference the model geometry and textures in trees/assets/ by relative URI, so every model
// is stored once per tileset instead of once per tile.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "crops.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "plots.hpp"
#include "workspace.hpp"

namespace st {

namespace {

enum Group { Conifer = 0, Broadleaf = 1, Shrub = 2, NumGroups = 3 };
const char* kGroupNames[NumGroups] = {"conifer", "broadleaf", "shrub"};

// Land-cover classes where canopy pixels never become trees (water, roads, snow), and the shrub class that keeps
// its own density for bushes under no canopy; ids looked up by name in the workspace's classes.json.
struct ClassRoles {
    std::array<bool, 256> noCanopy{};
    std::array<bool, 256> crop{};
    int shrub = -1;
    explicit ClassRoles(const Workspace& ws) {
        for (const char* n : {"water", "road", "snow_ice"})
            if (const int id = ws.classId(n); id >= 0 && id < 256) noCanopy[id] = true;
        for (const auto& c : ws.classes)
            if (c.isWater && c.id >= 0 && c.id < 256) noCanopy[c.id] = true;
        for (const char* n : {"olive_grove", "vineyard", "orchard"})
            if (const int id = ws.classId(n); id >= 0 && id < 256) crop[id] = true;
        shrub = ws.classId("shrub");
    }
    bool farmed(int cls) const { return cls >= 0 && cls <= 255 && crop[cls]; }
    bool canopyAllowed(int cls) const { return cls < 0 || cls > 255 || !noCanopy[cls]; }
};

// Species groups of norm/forest.tif band 2 as the workspace defines them (manifest build.forest.species_groups):
// model group and the height range used where the canopy raster has no height. Index = band-2 code.
struct Species { bool known = false; int group = 1; float h0 = 6, h1 = 12; };

struct Instance {
    double lon, lat, h;
    float yaw, scale;
    int model;   // index into the model catalogue (proxies and asset models share it)
    float rank;  // uniform [0, 1): picks the coarse LOD levels this tree appears in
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

// --- textured asset models (assets/trees/trees.json) -------------------------------------------------
struct AssetPrim {
    std::string texture;
    std::string alphaMode;
    double alphaCutoff = 0.5;
    bool doubleSided = false;
    size_t vertexCount = 0, indexCount = 0;
    int indexType = gl::UNSIGNED_SHORT;
    json min, max;
    std::map<std::string, size_t> offsets;
};
struct AssetModel {
    std::string name, file;
    int group = 0;
    size_t byteLength = 0;
    double height = 1, baseY = 0;
    json proxy;
    std::vector<AssetPrim> prims;
};
struct TreeAssets {
    fs::path dir;
    json source;
    std::array<std::array<double, 2>, NumGroups> heightRange{};
    std::array<std::vector<int>, NumGroups> byGroup;
    std::vector<AssetModel> models;
};

std::optional<TreeAssets> loadAssets(const fs::path& dir) {
    const fs::path manifest = dir / "trees.json";
    if (!fs::exists(manifest)) return std::nullopt;
    const json j = readJsonFile(manifest);
    TreeAssets a;
    a.dir = dir;
    a.source = j.at("source");
    for (int g = 0; g < NumGroups; ++g) {
        const auto& r = j.at("groups").at(kGroupNames[g]).at("height_range_m");
        a.heightRange[g] = {r[0].get<double>(), r[1].get<double>()};
    }
    for (auto& m : j.at("models")) {
        AssetModel am;
        am.name = m.at("name");
        am.file = m.at("file");
        const std::string g = m.at("group");
        am.group = g == "conifer" ? Conifer : g == "broadleaf" ? Broadleaf : Shrub;
        am.byteLength = m.at("byte_length");
        am.height = m.at("height_m");
        am.baseY = m.at("base_y");
        am.proxy = m.at("proxy");
        for (auto& p : m.at("primitives")) {
            AssetPrim ap;
            ap.texture = p.at("texture");
            ap.alphaMode = p.at("alpha_mode");
            ap.alphaCutoff = p.at("alpha_cutoff");
            ap.doubleSided = p.at("double_sided");
            ap.vertexCount = p.at("vertex_count");
            ap.indexCount = p.at("index_count");
            ap.indexType = p.at("index_type");
            ap.min = p.at("min");
            ap.max = p.at("max");
            for (auto& [k, v] : p.at("offsets").items()) ap.offsets[k] = v.get<size_t>();
            am.prims.push_back(ap);
        }
        if (!fs::exists(dir / am.file)) throw std::runtime_error("tree asset missing: " + (dir / am.file).string());
        a.byGroup[am.group].push_back(int(a.models.size()));
        a.models.push_back(std::move(am));
    }
    for (int g = 0; g < NumGroups; ++g)
        if (a.byGroup[g].empty()) throw std::runtime_error(std::string("trees.json has no ") + kGroupNames[g] + " model");
    return a;
}

std::array<float, 3> color3(const json& c) { return {c[0].get<float>(), c[1].get<float>(), c[2].get<float>()}; }

// Low-poly proxy with the asset's size and colours: trunk cylinder + cone (conifers) or ellipsoid crown.
ModelMesh proxyFor(const AssetModel& m) {
    ModelMesh mm;
    const json& p = m.proxy;
    const float base = float(m.baseY), cb = p.at("crown_base_m"), ct = p.at("crown_top_m");
    const float cr = p.at("crown_radius_m");
    const float tr = std::min(float(p.at("trunk_radius_m")), 0.035f * float(m.height));
    const auto leaf = color3(p.at("leaf_color_linear")), bark = color3(p.at("bark_color_linear"));
    if (m.group != Shrub) addCylinder(mm, base, cb + 0.3f * (ct - cb), std::max(tr, 0.08f), 5, bark);
    if (p.at("shape") == "cone") addCone(mm, cb, ct, cr, 8, leaf);
    else addCrown(mm, 0.5f * (cb + ct), cr, 0.5f * (ct - cb), leaf);
    return mm;
}

// The three original procedural models (no assets), indexed by group.
std::vector<ModelMesh> proceduralModels() {
    std::vector<ModelMesh> ms(NumGroups);
    const std::array<float, 3> bark{0.36f, 0.27f, 0.18f};
    addCylinder(ms[Conifer], 0, 3, 0.25f, 6, bark);
    addCone(ms[Conifer], 2, 12, 2.6f, 10, {0.13f, 0.30f, 0.15f});
    addCylinder(ms[Broadleaf], 0, 3.5f, 0.3f, 6, bark);
    addCrown(ms[Broadleaf], 6.0f, 3.2f, 3.0f, {0.24f, 0.40f, 0.17f});
    addCrown(ms[Shrub], 0.7f, 1.0f, 0.8f, {0.33f, 0.40f, 0.20f});
    return ms;
}

// Billboard outline of a model (model units: y up from the model origin).
struct BillboardSpec {
    float base, crownBase, crownTop, crownR, trunkR;
    bool cone;
    std::array<float, 3> leaf, bark;  // linear
};

BillboardSpec billboardFor(const AssetModel& m) {
    const json& p = m.proxy;
    return {float(m.baseY), p.at("crown_base_m"), p.at("crown_top_m"), p.at("crown_radius_m"),
            std::min(float(p.at("trunk_radius_m")), 0.035f * float(m.height)), p.at("shape") == "cone",
            color3(p.at("leaf_color_linear")), color3(p.at("bark_color_linear"))};
}

std::vector<BillboardSpec> proceduralBillboards() {
    const std::array<float, 3> bark{0.36f, 0.27f, 0.18f};
    return {{0, 2, 12, 2.6f, 0.25f, true, {0.13f, 0.30f, 0.15f}, bark},
            {0, 3, 9, 3.2f, 0.3f, false, {0.24f, 0.40f, 0.17f}, bark},
            {-0.1f, -0.1f, 1.5f, 1.0f, 0, false, {0.33f, 0.40f, 0.20f}, bark}};
}

// Model catalogue: what the instances index. Heights and crown radii are in model units (scale 1).
struct Catalogue {
    std::vector<ModelMesh> proxies;
    std::vector<float> height, radius;
    std::vector<int> group;
    std::vector<BillboardSpec> billboards;
};

// --- billboards -----------------------------------------------------------------------------------
// Atlas: one column per model, kCell wide: the side view (kCell x 2 kCell) on top, the view from above (kCell square)
// below it.
constexpr int kCell = 64;

float hashNoise(int x, int y, uint32_t seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffff) / 65535.f;
}
// Smooth value noise in [0, 1], two octaves.
float valueNoise(float x, float y, uint32_t seed) {
    float sum = 0, amp = 0.65f, f = 1;
    for (int o = 0; o < 2; ++o, amp *= 0.35f / 0.65f, f *= 2.3f) {
        const float fx = x * f, fy = y * f;
        const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
        const float tx = fx - ix, ty = fy - iy, sx = tx * tx * (3 - 2 * tx), sy = ty * ty * (3 - 2 * ty);
        const float a = hashNoise(ix, iy, seed + o), b = hashNoise(ix + 1, iy, seed + o);
        const float c = hashNoise(ix, iy + 1, seed + o), d = hashNoise(ix + 1, iy + 1, seed + o);
        sum += amp * ((a + (b - a) * sx) * (1 - sy) + (c + (d - c) * sx) * sy);
    }
    return sum;  // amplitudes 0.65 + 0.35
}
uint8_t toSrgb8(float linear) {
    linear = std::clamp(linear, 0.f, 1.f);
    const float s = linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1 / 2.4f) - 0.055f;
    return uint8_t(std::lround(s * 255));
}

// RGBA atlas (rows top to bottom).
std::vector<uint8_t> billboardAtlas(const std::vector<BillboardSpec>& specs, int& w, int& h) {
    w = kCell * int(specs.size());
    h = 3 * kCell;
    std::vector<uint8_t> img(size_t(w) * h * 4, 0);
    auto put = [&](int x, int y, std::array<float, 3> c, float shade) {
        uint8_t* px = &img[(size_t(y) * w + x) * 4];
        for (int k = 0; k < 3; ++k) px[k] = toSrgb8(c[k] * shade);
        px[3] = 255;
    };
    for (size_t m = 0; m < specs.size(); ++m) {
        const BillboardSpec& b = specs[m];
        const uint32_t seed = uint32_t(m) * 7919u + 17u;
        const float span = b.crownTop - b.base;
        const int x0 = int(m) * kCell;
        // Transparent pixels carry the leaf colour, so the mipmaps do not darken the edges with black.
        for (int py = 0; py < h; ++py)
            for (int px = 0; px < kCell; ++px) {
                uint8_t* q = &img[(size_t(py) * w + x0 + px) * 4];
                for (int k = 0; k < 3; ++k) q[k] = toSrgb8(b.leaf[k] * 0.95f);
            }
        // Side view: u in [-1, 1] across (crown radius), y in model units, top row = crown top.
        for (int py = 0; py < 2 * kCell; ++py)
            for (int px = 1; px < kCell - 1; ++px) {
                const float u = (px + 0.5f) / kCell * 2 - 1;
                const float y = b.crownTop - (py + 0.5f) / (2 * kCell) * span;
                const float t = (y - b.crownBase) / std::max(0.01f, b.crownTop - b.crownBase);  // 0 crown base, 1 top
                const float n = valueNoise(px * 0.18f, py * 0.18f, seed);
                bool leaf = false;
                if (t >= 0 && t <= 1) {
                    float half;
                    if (b.cone) {
                        const float tiers = 5, f = t * tiers - std::floor(t * tiers);  // branch tiers
                        half = (1 - t) * (0.72f + 0.28f * (1 - f));
                    } else {
                        const float e = 2 * t - 1;
                        half = std::sqrt(std::max(0.f, 1 - e * e));
                    }
                    leaf = std::abs(u) < half * (0.82f + 0.3f * n);
                }
                const float trunkHalf = std::max(b.trunkR / b.crownR, 1.5f / kCell);
                if (leaf) {
                    // lighter towards the top and the sun side, mottled
                    const float shade = 0.75f + 0.45f * std::clamp(t, 0.f, 1.f) - 0.18f * u + 0.5f * (n - 0.5f);
                    put(x0 + px, py, b.leaf, std::max(0.35f, shade));
                } else if (b.trunkR > 0 && std::abs(u) < trunkHalf && y >= b.base && y < b.crownBase + 0.3f * (b.crownTop - b.crownBase)) {
                    put(x0 + px, py, b.bark, 0.9f - 0.3f * u / trunkHalf);
                }
            }
        // View from above: a mottled disc, lighter in the middle.
        for (int py = 1; py < kCell - 1; ++py)
            for (int px = 1; px < kCell - 1; ++px) {
                const float u = (px + 0.5f) / kCell * 2 - 1, v = (py + 0.5f) / kCell * 2 - 1;
                const float r = std::hypot(u, v), n = valueNoise(px * 0.2f, py * 0.2f, seed + 101);
                if (r < 0.8f + 0.25f * n) put(x0 + px, 2 * kCell + py, b.leaf, std::max(0.35f, 1.15f - 0.5f * r + 0.5f * (n - 0.5f)));
            }
    }
    return img;
}

// Billboard mesh of model m: quads in the x-y and z-y planes and a horizontal one, each with both windings so it
// shows from either side with an upward normal (lit like the canopy, whatever the face culling convention).
ModelMesh billboardMesh(const BillboardSpec& b, size_t m, size_t models, std::vector<float>& uv) {
    ModelMesh mm;
    const float W = float(kCell * models), H = float(3 * kCell);
    const float u0 = (m * kCell + 0.5f) / W, u1 = ((m + 1) * kCell - 0.5f) / W;
    const float r = b.crownR, y0 = b.base, y1 = b.crownTop;
    auto quad = [&](std::array<std::array<float, 3>, 4> p, std::array<std::array<float, 2>, 4> t) {
        for (int side = 0; side < 2; ++side) {
            const uint32_t base = uint32_t(mm.pos.size() / 3);
            for (int k = 0; k < 4; ++k) {
                mm.pos.insert(mm.pos.end(), p[k].begin(), p[k].end());
                mm.nrm.insert(mm.nrm.end(), {0.f, 1.f, 0.f});
                uv.insert(uv.end(), t[k].begin(), t[k].end());
            }
            if (side == 0) mm.idx.insert(mm.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            else mm.idx.insert(mm.idx.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    };
    const float vTop = 0.5f / H, vBot = (2 * kCell - 0.5f) / H;
    quad({{{-r, y0, 0}, {r, y0, 0}, {r, y1, 0}, {-r, y1, 0}}}, {{{u0, vBot}, {u1, vBot}, {u1, vTop}, {u0, vTop}}});
    quad({{{0, y0, -r}, {0, y0, r}, {0, y1, r}, {0, y1, -r}}}, {{{u0, vBot}, {u1, vBot}, {u1, vTop}, {u0, vTop}}});
    const float yc = b.crownBase + 0.6f * (b.crownTop - b.crownBase);
    const float t0 = (2 * kCell + 0.5f) / H, t1 = (3 * kCell - 0.5f) / H;
    quad({{{-r, yc, -r}, {r, yc, -r}, {r, yc, r}, {-r, yc, r}}}, {{{u0, t0}, {u1, t0}, {u1, t1}, {u0, t1}}});
    return mm;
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

// Tile frame: local (x east, y up, z south) at the mean instance position.
struct TileFrame {
    Enu f;
    json matrix;
    std::array<float, 3> local(const Instance& i) const {
        const Vec3 d = geodeticToEcef(i.lon, i.lat, i.h) - f.origin;
        return {float(dot(d, f.east)), float(dot(d, f.up)), float(-dot(d, f.north))};
    }
};
TileFrame tileFrame(const std::vector<Instance>& inst) {
    double lon = 0, lat = 0, h = 0;
    for (auto& i : inst) { lon += i.lon; lat += i.lat; h += i.h; }
    const double n = double(inst.size());
    TileFrame t{enuFrame(lon / n, lat / n, h / n), {}};
    // node matrix: local (x east, y up, z south) -> glTF y-up ECEF
    const Vec3 c0 = toYUp(t.f.east), c1 = toYUp(t.f.up), c2 = toYUp(t.f.north * -1.0), c3 = toYUp(t.f.origin);
    t.matrix = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};
    return t;
}

// EXT_mesh_gpu_instancing node for the instances of one model.
// Without rotation (billboards) every instance keeps the model's orientation, which saves 16 bytes per instance.
void addInstancedNode(GltfBuilder& g, int mesh, const std::vector<const Instance*>& sel, const TileFrame& tf,
                      bool rotate = true) {
    std::vector<float> tr, rot, sc;
    for (auto* i : sel) {
        const auto p = tf.local(*i);
        tr.insert(tr.end(), p.begin(), p.end());
        if (rotate) rot.insert(rot.end(), {0.f, std::sin(i->yaw / 2), 0.f, std::cos(i->yaw / 2)});
        sc.insert(sc.end(), {i->scale, i->scale, i->scale});
    }
    json attrs = {{"TRANSLATION", g.addAccessor(g.addBufferView(tr), gl::FLOAT, sel.size(), "VEC3")},
                  {"SCALE", g.addAccessor(g.addBufferView(sc), gl::FLOAT, sel.size(), "VEC3")}};
    if (rotate) attrs["ROTATION"] = g.addAccessor(g.addBufferView(rot), gl::FLOAT, sel.size(), "VEC4");
    g.addNode({{"mesh", mesh},
               {"matrix", tf.matrix},
               {"extensions", {{"EXT_mesh_gpu_instancing", {{"attributes", attrs}}}}}});
    g.useExtension("EXT_mesh_gpu_instancing", true);
}

// Proxy tile: vertex-coloured low-poly models, instanced (or merged with --no-instancing).
std::vector<uint8_t> buildProxyGlb(const std::vector<Instance>& inst, bool instancing, const Catalogue& cat) {
    const TileFrame tf = tileFrame(inst);
    GltfBuilder g;
    const int mat = g.addMaterial({{"name", "tree"},
                                   {"pbrMetallicRoughness", {{"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}}});
    for (size_t mi = 0; mi < cat.proxies.size(); ++mi) {
        std::vector<const Instance*> sel;
        for (auto& i : inst)
            if (i.model == int(mi)) sel.push_back(&i);
        if (sel.empty()) continue;
        const ModelMesh& mm = cat.proxies[mi];
        if (instancing) {
            const int pa = g.addVec3(mm.pos, true), na = g.addVec3(mm.nrm, false), ca = g.addVec3(mm.col, false);
            const int ia = g.addIndices(mm.idx, uint32_t(mm.pos.size() / 3));
            const int mesh = g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"COLOR_0", ca}}},
                                                                     {"indices", ia}, {"material", mat}}})}});
            addInstancedNode(g, mesh, sel, tf);
        } else {
            ModelMesh merged;
            for (auto* i : sel) {
                const auto p = tf.local(*i);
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
            g.addNode({{"mesh", mesh}, {"matrix", tf.matrix}});
        }
    }
    return g.toGlb();
}

// Billboard tile: instanced billboards sharing the atlas at `atlasUri` (relative to the tile).
// `grow` scales every billboard (the thinned levels draw fewer, larger trees so the forest keeps its cover).
std::vector<uint8_t> buildBillboardGlb(std::vector<Instance> inst, const Catalogue& cat, const std::string& atlasUri,
                                       float grow, bool castShadows = true) {
    for (auto& i : inst) i.scale *= grow;
    const TileFrame tf = tileFrame(inst);
    GltfBuilder g;
    const int tex = g.addTexture(g.addImageUri(atlasUri), g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR));
    json material = {{"name", "tree_billboard"},
                     {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", tex}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.95}}},
                     {"alphaMode", "MASK"},
                     {"alphaCutoff", 0.35}};
    if (!castShadows) material["extras"] = {{"cast_shadows", false}};
    const int mat = g.addMaterial(material);
    for (size_t mi = 0; mi < cat.billboards.size(); ++mi) {
        std::vector<const Instance*> sel;
        for (auto& i : inst)
            if (i.model == int(mi)) sel.push_back(&i);
        if (sel.empty()) continue;
        std::vector<float> uv;
        const ModelMesh mm = billboardMesh(cat.billboards[mi], mi, cat.billboards.size(), uv);
        const int pa = g.addVec3(mm.pos, true), na = g.addVec3(mm.nrm, false), ta = g.addVec2(uv);
        const int ia = g.addIndices(mm.idx, uint32_t(mm.pos.size() / 3));
        const int mesh = g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"TEXCOORD_0", ta}}},
                                                                 {"indices", ia}, {"material", mat}}})}});
        addInstancedNode(g, mesh, sel, tf, false);
    }
    return g.toGlb();
}

// Asset tile: textured models, geometry and textures referenced from `prefix` (relative to the tile).
std::vector<uint8_t> buildAssetGlb(const std::vector<Instance>& inst, const TreeAssets& assets, const std::string& prefix) {
    const TileFrame tf = tileFrame(inst);
    GltfBuilder g;
    const int sampler = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);  // REPEAT: bark UVs tile
    std::map<std::string, int> materials;  // texture -> material
    auto materialFor = [&](const AssetPrim& p) {
        auto it = materials.find(p.texture);
        if (it != materials.end()) return it->second;
        const int tex = g.addTexture(g.addImageUri(prefix + "textures/" + p.texture), sampler);
        json m = {{"name", p.texture.substr(0, p.texture.find('.'))},
                  {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", tex}}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}}},
                  {"doubleSided", p.doubleSided}};
        if (p.alphaMode == "MASK") { m["alphaMode"] = "MASK"; m["alphaCutoff"] = p.alphaCutoff; }
        return materials[p.texture] = g.addMaterial(m);
    };
    for (size_t mi = 0; mi < assets.models.size(); ++mi) {
        std::vector<const Instance*> sel;
        for (auto& i : inst)
            if (i.model == int(mi)) sel.push_back(&i);
        if (sel.empty()) continue;
        const AssetModel& am = assets.models[mi];
        const int buf = g.addExternalBuffer(prefix + am.file, am.byteLength);
        json prims = json::array();
        for (auto& p : am.prims) {
            auto view = [&](const char* attr, size_t bytes, int target) {
                return g.addExternalBufferView(buf, p.offsets.at(attr), bytes, target);
            };
            const size_t n = p.vertexCount;
            const int pa = g.addAccessor(view("POSITION", n * 12, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC3", p.min, p.max);
            const int na = g.addAccessor(view("NORMAL", n * 12, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC3");
            const int ta = g.addAccessor(view("TEXCOORD_0", n * 8, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC2");
            const int ca = g.addAccessor(view("COLOR_0", n * 4, gl::ARRAY_BUFFER), gl::UNSIGNED_BYTE, n, "VEC4", nullptr,
                                         nullptr, true);
            const size_t isz = p.indexType == gl::UNSIGNED_SHORT ? 2 : 4;
            const int ia = g.addAccessor(view("indices", p.indexCount * isz, gl::ELEMENT_ARRAY_BUFFER), p.indexType,
                                         p.indexCount, "SCALAR");
            prims.push_back({{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"TEXCOORD_0", ta}, {"COLOR_0", ca}}},
                             {"indices", ia},
                             {"material", materialFor(p)}});
        }
        const int mesh = g.addMesh({{"name", am.name}, {"primitives", prims}});
        addInstancedNode(g, mesh, sel, tf);
    }
    return g.toGlb();
}

Region instanceRegion(const std::vector<Instance>& inst, const Catalogue& cat) {
    Region reg;
    double pad = 0;
    for (auto& i : inst) {
        reg.addRect({i.lon, i.lat, i.lon, i.lat});
        reg.addHeight(i.h - 0.5);
        reg.addHeight(i.h + cat.height[i.model] * i.scale);
        pad = std::max(pad, double(cat.radius[i.model] * i.scale));
    }
    if (!reg.valid()) return reg;
    // crowns reach past the trunk positions
    const double padLat = (pad + 1.0) / 111320.0 * kDeg, padLon = padLat / std::cos(reg.s);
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

    // Models: textured assets when available, otherwise the procedural ones.
    std::optional<TreeAssets> assets;
    if (!o.assets.empty()) {
        assets = loadAssets(o.assets);
        if (!assets) std::printf("trees: no %s, using procedural models\n", (o.assets / "trees.json").string().c_str());
        else if (!o.instancing) {
            std::printf("trees: asset models need EXT_mesh_gpu_instancing; --no-instancing uses procedural models\n");
            assets.reset();
        }
    }
    // Textured models close up only on request: the Godot loader flattens instanced meshes (see multimesh.md),
    // so thousands of textured trees cost frame time there. Without it the asset proxies are used at every level.
    const bool textured = assets && o.textured;
    Catalogue cat;
    if (assets) {
        for (auto& m : assets->models) {
            cat.proxies.push_back(proxyFor(m));
            cat.height.push_back(float(m.height));
            cat.radius.push_back(float(m.proxy.at("crown_radius_m").get<double>()));
            cat.group.push_back(m.group);
            cat.billboards.push_back(billboardFor(m));
        }
        // Copy the models and textures once; asset tiles reference them (only with --textured).
        if (textured) {
            fs::create_directories(out / "assets");
            fs::copy(assets->dir / "models", out / "assets" / "models", fs::copy_options::recursive);
            fs::copy(assets->dir / "textures", out / "assets" / "textures", fs::copy_options::recursive);
            if (fs::exists(assets->dir / "LICENSE.txt")) fs::copy_file(assets->dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");
        }
        std::printf("trees: %zu asset models from %s, %s\n", assets->models.size(), assets->dir.string().c_str(),
                    textured ? "textured close up" : "low-poly proxies only (--textured adds the textured models)");
    } else {
        cat.proxies = proceduralModels();
        cat.height = {12.f, 9.2f, 1.5f};
        cat.radius = {2.6f, 3.2f, 1.0f};
        cat.group = {Conifer, Broadleaf, Shrub};
        cat.billboards = proceduralBillboards();
    }
    // Billboards need instancing (one mesh per model); with --no-instancing the coarse levels use the models.
    const bool billboards = o.billboards && o.instancing;
    if (billboards) {
        int aw = 0, ah = 0;
        const auto atlas = billboardAtlas(cat.billboards, aw, ah);
        writeFile(out / "billboards.png", encodePngRgba(atlas, aw, ah));
    }
    // Picks a model of a group and the instance scale for a target height (NaN: random within the group range).
    auto choose = [&](int group, double height, std::mt19937& rng) -> std::pair<int, float> {
        std::uniform_real_distribution<float> U(0, 1);
        if (!assets) {
            const float s = std::isfinite(height) ? float(height / cat.height[group]) : 0.7f + 0.6f * U(rng);
            return {group, s};
        }
        const auto& list = assets->byGroup[group];
        const int m = list[size_t(U(rng) * list.size()) % list.size()];
        const auto& r = assets->heightRange[group];
        const double h = std::isfinite(height) ? height : r[0] + (r[1] - r[0]) * U(rng);
        return {m, float(h / cat.height[m])};
    };

    // A surveyed tree (lidar) has a height and a crown: the model of its group whose proportions come closest.
    auto chooseMeasured = [&](int group, double height, double crown, std::mt19937& rng) -> std::pair<int, float> {
        if (!assets || !(crown > 0) || !(height > 0)) return choose(group, height, rng);
        int best = -1;
        double off = 1e9;
        std::uniform_real_distribution<float> U(0, 1);
        for (int m : assets->byGroup[group]) {
            // a little chance, so that a row of equal trees is not one model
            const double d = std::abs(std::log(2.0 * cat.radius[m] / cat.height[m] * height / crown)) + 0.25 * U(rng);
            if (d < off) { off = d; best = m; }
        }
        return best < 0 ? choose(group, height, rng) : std::pair<int, float>{best, float(height / cat.height[best])};
    };

    // Density per class (trees per hectare) from classes.yaml.
    std::array<float, 256> density{};
    float maxD = 0;
    for (auto& c : ws.classes) {
        density[c.id] = c.treeDensity * float(o.densityScale);
        maxD = std::max(maxD, density[c.id]);
    }

    // Forest raster (canopy height, species, cover): trees where the canopy is, at its height.
    const bool haveForest = fs::exists(ws.forest()) && o.canopy;
    const ClassRoles roles(ws);
    std::vector<Species> species(ws.species.size());
    for (size_t c = 1; c < ws.species.size(); ++c) {
        const SpeciesGroup& g = ws.species[c];
        if (g.name.empty()) continue;
        const int grp = g.modelGroup == "conifer" ? Conifer : g.modelGroup == "shrub" ? Shrub : Broadleaf;
        if (g.modelGroup != "conifer" && g.modelGroup != "broadleaf" && g.modelGroup != "shrub")
            throw std::runtime_error("forest species " + g.name + ": model_group must be conifer, broadleaf or shrub");
        species[c] = {true, grp, g.h0, g.h1};
    }
    if (haveForest) {
        maxD = std::max(maxD, float(o.canopyMaxDensity));
        std::printf("trees: canopy height and species from %s (up to %.0f trees/ha under the canopy)\n",
                    ws.forest().string().c_str(), o.canopyMaxDensity);
    }
    std::atomic<size_t> canopyTrees{0}, speciesTrees{0};

    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "trees");
    const plots::KeepOut taken = plots::KeepOut::load(ws, 0.6);  // swimming pools, and walls and fences between plots
    // landmark models and detailed districts have their own trees
    const CropGround crops = CropGround::load(ws);  // the trees of olive groves and orchards stand in the layer crops
    // OSM single trees, grouped by content tile.
    std::map<TileId, std::vector<Instance>> osmTrees;
    {
        Projector proj(ws);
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
                    if (replaced.covers({x, y}) || taken.covers({x, y}) || crops.covers(x, y)) continue;
                    proj.toGeo(x, y);
                    if (!ws.aoiBuffered.contains(x, y)) continue;  // (measured trees fill the chunks, the terrain ends before)
                    const std::string leaf = f->GetFieldAsString("leaf_type");
                    const double ht = f->GetFieldAsDouble("height");
                    const int cd = f->GetFieldIndex("crown_diameter");
                    const double crown = cd >= 0 && f->IsFieldSetAndNotNull(cd) ? f->GetFieldAsDouble(cd) : NAN;
                    const auto [m, s] = chooseMeasured(leaf == "needleleaved" ? Conifer : Broadleaf,
                                                       (std::isfinite(ht) && ht > 0) ? ht : NAN, crown, rng);
                    osmTrees[tileAt(o.contentLevel, x, y)].push_back({x, y, 0, U(rng) * 6.2832f, s, m, U(rng)});
                }
            }
            GDALClose(db);
        }
    }

    // Content tiles covering the AOI.
    std::vector<TileId> tiles;
    for (auto& t : tilesCovering(o.contentLevel, ws.aoiBuffered.bounds()))
        if (ws.aoiBuffered.intersects(tileRect(t))) tiles.push_back(t);

    // Levels of the tile tree, coarse to fine; the content level and (with assets) the asset level last.
    std::vector<int> levels = o.lodLevels;
    std::vector<double> errors = o.lodErrors;
    levels.push_back(o.contentLevel);
    errors.push_back(textured ? o.assetError : 0.0);
    if (textured) { levels.push_back(o.assetLevel); errors.push_back(0.0); }
    // Cumulative share of the trees in each coarse level (nested subsets).
    std::vector<float> cumShare;
    {
        float acc = 0;
        for (float s : o.lodShares) cumShare.push_back(acc += s);
    }
    const bool useFar = billboards && o.farShare > 0 && !cumShare.empty() && o.farShare < cumShare[0];

    struct TileOut {
        Region region;
        size_t count = 0;
    };
    std::map<TileId, TileOut> written;  // every tile with content, all levels
    std::map<TileId, std::vector<Instance>> coarse;
    std::map<TileId, std::vector<Instance>> far;  // far level, keyed by the coarsest level's tile
    std::mutex mtx;
    auto record = [&](const TileId& id, const Region& r, size_t n) {
        std::lock_guard lk(mtx);
        written[id] = {r, n};
    };

    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        projs.push_back(std::make_unique<Projector>(ws));
    }
    Progress prog("tree tiles", tiles.size());
    // generation radius: Bridson gives roughly 1 / (1.7 r^2) points per m^2; aim above the max density
    const double r = maxD > 0 ? std::sqrt(10000.0 / (maxD * 1.25) / 1.7) : 0;
    parallelFor(tiles.size(), threads, [&](size_t ti, unsigned th) {
        const TileId t = tiles[ti];
        const GeoRect gr = tileRect(t);
        Projector& proj = *projs[th];
        Sampler& smp = *samplers[th];
        // tile bounds in the workspace CRS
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
        Sampler::Window chm, spw, cvw;
        const bool forest = haveForest && smp.readForest(1, x0, y0, x1, y1, chm) &&
                            smp.readForest(2, x0, y0, x1, y1, spw) && smp.readForest(3, x0, y0, x1, y1, cvw);
        if (haveLc && r > 0) {
            auto pts = poissonDisc(x1 - x0, y1 - y0, r, rng);
            const double genD = pts.size() / ((x1 - x0) * (y1 - y0)) * 10000.0;  // per ha
            for (auto& p : pts) {
                const double x = x0 + p[0], y = y0 + p[1];
                const int cls = int(lc.at(x, y, 0));
                float d = density[cls & 255];
                double height = NAN;
                int sp = 0;
                bool fromCanopy = false;
                if (forest) {
                    sp = int(spw.at(x, y, 0));
                    if (sp < 0 || sp >= int(species.size()) || !species[sp].known) sp = 0;
                    const float ch = chm.at(x, y, 255), cv = cvw.at(x, y, 255);
                    if (ch < 255) {
                        // canopy known: trees only under crowns of 3 m or more, spaced by their crown size
                        // (on a farmed plot the crop is in the layer crops: only what is taller is a tree of its own)
                        if (ch >= (!crops.empty() && roles.farmed(cls) ? 6 : 3) && roles.canopyAllowed(cls)) {
                            const double cr = std::clamp(0.3 * ch, 1.5, 6.0);
                            d = float(std::min(o.canopyMaxDensity, 10000.0 / (3.14159 * cr * cr)));
                            height = ch * (0.85 + 0.15 * U(rng));
                            fromCanopy = true;
                        } else if (cls != roles.shrub) {
                            d = 0;  // shrubland keeps its class density for the bushes
                        }
                    } else if (cv < 255 && d > 0) {
                        d *= std::clamp(cv / 50.f, 0.3f, 1.6f);  // stand cover where the canopy map has a gap
                    }
                }
                if (d <= 0 || U(rng) > d / genD || (replaced.covers({x, y}) || taken.covers({x, y}) || crops.covers(x, y))) continue;
                double lon = x, lat = y;
                proj.toGeo(lon, lat);
                if (!gr.contains(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) continue;
                int group;
                if (sp > 0 && (fromCanopy || cls != roles.shrub)) {
                    group = species[sp].group;
                    if (!std::isfinite(height)) height = species[sp].h0 + (species[sp].h1 - species[sp].h0) * U(rng);
                    ++speciesTrees;
                } else if (fromCanopy) {
                    group = height < 6 && cls == roles.shrub ? Shrub : (U(rng) < 0.5f ? Conifer : Broadleaf);
                } else {
                    group = cls == roles.shrub ? (U(rng) < 0.85f ? Shrub : Broadleaf) : (U(rng) < 0.5f ? Conifer : Broadleaf);
                }
                if (group == Shrub) height = NAN;
                if (fromCanopy) ++canopyTrees;
                const auto [m, s] = choose(group, height, rng);
                inst.push_back({lon, lat, 0, U(rng) * 6.2832f, s, m, U(rng)});
            }
        }
        if (auto it = osmTrees.find(t); it != osmTrees.end()) inst.insert(inst.end(), it->second.begin(), it->second.end());
        for (auto& i : inst) {
            double x = i.lon, y = i.lat;
            proj.toUtm(x, y);
            i.h = dem.bilinear(x, y, -9999.f) - 0.3;  // sink the trunk base slightly
        }
        std::erase_if(inst, [](const Instance& i) { return i.h < -9000; });
        if (inst.empty()) { prog.tick(); return; }

        // Content level: every tree, as proxies.
        writeFile(out / (t.path() + ".glb"), buildProxyGlb(inst, o.instancing, cat));
        record(t, instanceRegion(inst, cat), inst.size());
        // Asset level: every tree, textured, split into the finer tiles.
        if (textured) {
            std::map<TileId, std::vector<Instance>> fine;
            for (auto& i : inst) fine[tileAt(o.assetLevel, i.lon, i.lat)].push_back(i);
            // tiles are at trees/{z}/{x}/{y}.glb: the shared assets are two folders up
            for (auto& [id, list] : fine) {
                writeFile(out / (id.path() + ".glb"), buildAssetGlb(list, *assets, "../../assets/"));
                record(id, instanceRegion(list, cat), list.size());
            }
        }
        // Coarse levels: nested random subsets.
        {
            std::lock_guard lk(mtx);
            for (auto& i : inst)
                for (size_t l = 0; l < o.lodLevels.size(); ++l)
                    if (i.rank < cumShare[l]) coarse[t.ancestor(o.lodLevels[l])].push_back(i);
            if (useFar)
                for (auto& i : inst)
                    if (i.rank < o.farShare) far[t.ancestor(o.lodLevels[0])].push_back(i);
        }
        prog.tick();
    });
    samplers.clear();

    std::vector<std::pair<TileId, std::vector<Instance>*>> coarseJobs;
    for (auto& [id, v] : coarse) coarseJobs.push_back({id, &v});
    parallelFor(coarseJobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, list] = coarseJobs[i];
        // tiles are at trees/{z}/{x}/{y}.glb: the atlas is two folders up
        float share = 1;
        for (size_t l = 0; l < o.lodLevels.size(); ++l)
            if (o.lodLevels[l] == id.z) share = cumShare[l];
        const float grow = std::pow(1.f / share, 0.2f);  // 1/16 -> 1.74, 1/4 -> 1.32, all -> 1
        writeFile(out / (id.path() + ".glb"), billboards ? buildBillboardGlb(*list, cat, "../../billboards.png", grow,
                                                                             int(id.z) >= o.shadowMinLevel)
                                                         : buildProxyGlb(*list, o.instancing, cat));
        std::vector<Instance> grown;
        if (billboards && grow != 1) {
            grown = *list;
            for (auto& g : grown) g.scale *= grow;
        }
        record(id, instanceRegion(grown.empty() ? *list : grown, cat), list->size());
    });
    if (written.empty()) throw std::runtime_error("no trees generated");

    // Far tiles at trees/far/{z}/{x}/{y}.glb (the atlas is three folders up). Grown so the cover (count x size^2)
    // matches the coarsest level's: at 12 km and beyond a tree is a pixel or two, so the cover is what shows.
    std::map<TileId, Region> farWritten;
    if (useFar) {
        std::vector<std::pair<TileId, std::vector<Instance>*>> farJobs;
        for (auto& [id, v] : far) farJobs.push_back({id, &v});
        const float coarseGrow = std::pow(1.f / cumShare[0], 0.2f);
        const float farGrow = coarseGrow * std::sqrt(cumShare[0] / o.farShare);
        parallelFor(farJobs.size(), threads, [&](size_t i, unsigned) {
            const auto& [id, list] = farJobs[i];
            writeFile(out / "far" / (id.path() + ".glb"), buildBillboardGlb(*list, cat, "../../../billboards.png", farGrow, false));
            std::vector<Instance> grown = *list;
            for (auto& g : grown) g.scale *= farGrow;
            std::lock_guard lk(mtx);
            farWritten[id] = instanceRegion(grown, cat);
        });
    }

    // Tile tree over the written tiles; parents exist wherever a descendant has content.
    struct Node {
        Region region;
        bool content = false;
        std::map<TileId, Node> kids;
    };
    std::map<TileId, Node> top;
    for (auto& [id, w] : written) {
        std::map<TileId, Node>* level = &top;
        for (size_t d = 0; d < levels.size(); ++d) {
            Node& n = (*level)[id.ancestor(levels[d])];
            if (id.z == levels[d]) { n.content = true; n.region.add(w.region); break; }
            level = &n.kids;
        }
    }
    std::function<json(const TileId&, Node&, size_t)> toJson = [&](const TileId& id, Node& n, size_t depth) -> json {
        json j = {{"geometricError", errors[depth]}};
        if (!n.kids.empty()) {
            json kids = json::array();
            for (auto& [kid, k] : n.kids) {
                kids.push_back(toJson(kid, k, depth + 1));
                n.region.add(k.region);
            }
            j["refine"] = "REPLACE";
            j["children"] = kids;
        }
        j["boundingVolume"] = n.region.toJson();
        if (n.content) j["content"] = {{"uri", id.path() + ".glb"}};
        return j;
    };
    Region all;
    json children = json::array();
    for (auto& [id, n] : top) {
        json j = toJson(id, n, 0);
        all.add(n.region);
        if (auto f = farWritten.find(id); f != farWritten.end()) {
            Region r = n.region;
            r.add(f->second);
            all.add(r);
            j = {{"boundingVolume", r.toJson()}, {"geometricError", o.farError}, {"refine", "REPLACE"},
                 {"content", {{"uri", "far/" + id.path() + ".glb"}}}, {"children", json::array({j})}};
        }
        children.push_back(j);
    }
    json root = {{"boundingVolume", all.toJson()}, {"geometricError", o.rootError}, {"refine", "REPLACE"}, {"children", children}};

    size_t total = 0;
    std::map<int, size_t> tilesPerLevel;
    for (auto& [id, w] : written) {
        ++tilesPerLevel[id.z];
        if (id.z == o.contentLevel) total += w.count;
    }
    json lod = json::array();
    for (size_t d = 0; d < levels.size(); ++d) {
        json l = {{"level", levels[d]}, {"geometric_error", errors[d]}, {"tiles", tilesPerLevel[levels[d]]}};
        if (d < cumShare.size()) l["share"] = cumShare[d];
        else l["share"] = 1.0;
        l["models"] = (textured && levels[d] == o.assetLevel) ? "textured assets"
                      : (billboards && d < o.lodLevels.size()) ? "billboards" : "low-poly proxies";
        lod.push_back(l);
    }
    json extras = {{"layer", "trees"}, {"instances", total}, {"instancing", o.instancing}, {"refine", "REPLACE"}, {"lod", lod}};
    if (!farWritten.empty()) extras["far"] = {{"share", o.farShare}, {"geometric_error", o.farError}, {"tiles", farWritten.size()}};
    if (assets) {
        extras["models"] = {{"source", assets->source}, {"textured", textured}};
        if (textured) extras["models"]["files"] = "assets/";
        extras["credits"] = json::array({"Tree models: " + assets->source.value("name", std::string()) + ", " +
                                         assets->source.value("license", std::string())});
    }
    if (haveForest) {
        extras["forest"] = {{"canopy_trees", canopyTrees.load()}, {"species_trees", speciesTrees.load()},
                            {"canopy_max_density_per_ha", o.canopyMaxDensity}};
        if (!extras.contains("credits")) extras["credits"] = json::array();
        // the forest raster's sources, as the fetcher's forest step lists them
        const json fb = ws.manifest.value("build", json::object()).value("forest", json::object());
        for (const json& c : fb.value("credits", json::array())) extras["credits"].push_back(c);
        std::printf("trees: %zu placed from the canopy map, %zu with a species group\n", canopyTrees.load(), speciesTrees.load());
    }
    writeJson(out / "tileset.json", tilesetDoc(root, o.rootError * 2, extras), 1);
    std::printf("trees: %zu trees;", total);
    for (auto& [z, n] : tilesPerLevel) std::printf(" level %d: %zu tiles;", z, n);
    std::printf(" %.1fs\n", timer.seconds());
    return 0;
}

}  // namespace st
