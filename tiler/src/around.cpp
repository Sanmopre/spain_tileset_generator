// tiler horizon_towns, horizon_trees, horizon_woods: towns and woods on the land around the area, as far as the build step around goes.
//
// That step leaves a small workspace of its own (norm/around): the buildings are drawn by the code of the layer buildings, without
// what is only seen close up, and the trees of the first kilometre or so by that of the layer trees. Beyond, a wood is made of pieces:
// one instance per 24 m of wood, a card that shows a dozen trees from the side from which it is seen (assets/trees, models grove_...:
// tools/make_tree_assets.py). Farther away one piece stands for 4 and for 16.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>

#include "building_profiles.hpp"  // hash64
#include "commands.hpp"
#include "common.hpp"
#include "mask.hpp"
#include "models.hpp"
#include "vectors.hpp"
#include "workspace.hpp"

namespace st {

namespace {

fs::path aroundOf(const fs::path& ws) { return fs::absolute(ws) / "norm" / "around"; }

bool there(const fs::path& ws, const char* layer) {
    if (fs::exists(aroundOf(ws) / "manifest.json")) return true;
    std::printf("%s: the workspace has nothing around the area, layer not written\n", layer);
    return false;
}

constexpr double kCell = 24.0;      // m, one piece of wood (PATCH of tools/make_tree_assets.py)
constexpr double kStand = 260.0;    // m, woods of one kind
constexpr float kTree = 3.0f;       // m, what counts as one
constexpr double kBuilt = 0.10;     // of a cell: no woods between houses
constexpr double kStray = 0.6;      // of a cell: how far a piece stands off its middle, all in all. Less shows as rows from the air
constexpr double kRise = 0.30;      // of the trees' height is in the measured ground already: the satellite saw their tops
struct LevelOf { int zoom; int cells; double seen; };            // tile level, cells along a piece, drawn within (m)
constexpr LevelOf kLevels[] = {{11, 4, 90000}, {12, 2, 13000}, {13, 1, 5500}};
constexpr double kSse = 44;         // m per m of error at 1080 px

struct Piece {
    int64_t i = 0, j = 0;  // cell
    double x = 0, y = 0;
    float height = 0, cover = 0;
    int model = 0;
};

// The pieces of wood of one tile of cells (kBlock x kBlock).
class Woods {
public:
    Woods(const Workspace& w, const models::Library& l, const AroundOptions& options) : ws(w), lib(l), o(options) {
        for (const auto& e : o.exclude) others.drop.push_back(readMaskPolygons(e));
        for (size_t i = 0; i < lib.models.size(); ++i)
            if (lib.models[i].group == "grove") (lib.models[i].name.ends_with("_thin") ? thin : dense).push_back(int(i));
        if (dense.empty() || thin.empty()) throw std::runtime_error((o.assets / "trees.json").string() + " has no pieces of wood");
        const GeoRect all = ws.aoiBuffered.bounds(), near = ws.aoiNear.bounds();
        outer = all;
        fade = std::clamp(0.25 * (near.west - all.west) * metresPerDegree(), 1.0, 6000.0);
        kinds.resize(ws.species.size());
        for (size_t c = 0; c < ws.species.size(); ++c)
            for (const auto& [name, share] : ws.species[c].species) {
                Kind k{share, matching(dense, name), matching(thin, name)};
                if (!k.dense.empty()) kinds[c].push_back(std::move(k));
            }
        VectorFile(ws.db()).each("osm_buildings", [&](const OGRFeature*, const OGRGeometry* g) {
            OGREnvelope e;
            g->getEnvelope(&e);
            double area = 0;
            eachPolygon(g, [&](const OGRPolygon* p) { area += std::abs(p->get_Area()); });
            const int64_t i0 = cell(e.MinX), i1 = cell(e.MaxX), j0 = cell(e.MinY), j1 = cell(e.MaxY);
            const double part = area / double((i1 - i0 + 1) * (j1 - j0 + 1)) / (kCell * kCell);
            for (int64_t j = j0; j <= j1; ++j)
                for (int64_t i = i0; i <= i1; ++i) built[{i, j}] += float(part);
        });
    }
    static int64_t cell(double v) { return int64_t(std::floor(v / kCell)); }

    std::vector<Piece> block(int64_t bi, int64_t bj, int n, Sampler& smp, const Projector& proj) const {
        std::vector<Piece> out;
        Sampler::Window chm, spc;
        const double x0 = double(bi * n) * kCell, y0 = double(bj * n) * kCell, x1 = x0 + n * kCell, y1 = y0 + n * kCell;
        if (!smp.readForest(1, x0, y0, x1, y1, chm) || !smp.readForest(2, x0, y0, x1, y1, spc)) return out;
        for (int b = 0; b < n; ++b)
            for (int a = 0; a < n; ++a) {
                Piece p{bi * n + a, bj * n + b};
                const double cx = x0 + (a + 0.5) * kCell, cy = y0 + (b + 0.5) * kCell;
                int trees = 0, known = 0;
                double sum = 0;
                constexpr int kSteps = 4;
                for (int v = 0; v < kSteps; ++v)
                    for (int u = 0; u < kSteps; ++u) {
                        const float h = chm.at(x0 + (a + (u + 0.5) / kSteps) * kCell, y0 + (b + (v + 0.5) / kSteps) * kCell, 255);
                        if (h >= 255) continue;
                        ++known;
                        if (h >= kTree) { ++trees; sum += h; }
                    }
                if (!known || trees * 7 < known) continue;  // (less than a seventh: single trees, which the photo shows)
                p.cover = float(trees) / float(known);
                p.height = float(sum / trees);
                if (const auto it = built.find({p.i, p.j}); it != built.end() && it->second > kBuilt) continue;
                const uint64_t h = hash64(p.i, p.j, 8100);
                p.x = cx + (double(h & 0xff) / 255 - 0.5) * kStray * kCell;
                p.y = cy + (double(h >> 8 & 0xff) / 255 - 0.5) * kStray * kCell;
                double lon = p.x, lat = p.y;
                proj.toGeo(lon, lat);
                if (!ws.aoiBuffered.contains(lon, lat) || ws.aoiNear.contains(lon, lat) || (others.active() && !others.kept(lon, lat))) continue;
                if (double(h >> 16 & 0xffff) / 65536 > fromEdge(lon, lat) / fade) continue;
                p.model = choose(size_t(std::max(0.f, spc.at(cx, cy, 0))), p);
                out.push_back(p);
            }
        return out;
    }

    // The piece as a copy: as high as the trees there, leaning with the slope.
    models::Copy copy(const Piece& p, double wide, Sampler&, DemCache& dem, const Projector& proj) const {
        const models::Model& m = lib.models[size_t(p.model)];
        models::Copy c;
        c.lon = p.x; c.lat = p.y;
        proj.toGeo(c.lon, c.lat);
        const double d = kCell * std::max(1.0, wide), h = dem.ell(p.x, p.y);
        const double e = dem.ell(p.x + d, p.y) - dem.ell(p.x - d, p.y), n = dem.ell(p.x, p.y + d) - dem.ell(p.x, p.y - d);
        c.h = h - kRise * p.height;
        c.model = p.model;
        Vec3 up{0, 1, 0};
        if (std::isfinite(e) && std::isfinite(n)) up = normalize({-0.8 * e / (2 * d), 1.0, 0.8 * n / (2 * d)});  // (east, up, south)
        const double yaw = double(hash64(p.i, p.j, 8200) & 0xffff) / 65536 * 2 * std::numbers::pi;
        const Vec3 z = normalize(cross(Vec3{std::cos(yaw), 0, -std::sin(yaw)}, up)), x = cross(up, z);
        c.q = models::basis(x, up, z);
        const double tall = std::clamp(p.height / m.height, 0.4, 2.2);
        const float s = float(wide * 1.12 * std::clamp(std::sqrt(tall), 0.8, 1.25));
        c.s = {s, float(tall), s};
        return c;
    }

private:
    // Woods get thinner towards the outer edge, so that they don't end in a line.
    double metresPerDegree() const { return 111320 * std::cos((outer.south + outer.north) / 2 * std::numbers::pi / 180); }
    double fromEdge(double lon, double lat) const {
        return std::min(std::min(lon - outer.west, outer.east - lon) * metresPerDegree(), std::min(lat - outer.south, outer.north - lat) * 111320);
    }

    struct Kind { double share; std::vector<int> dense, thin; };
    std::vector<int> matching(const std::vector<int>& list, const std::string& name) const {  // by the species, else by the genus
        std::vector<int> exact, genus;
        const std::string first = name.substr(0, name.find(' '));
        for (int i : list)
            for (const std::string& s : lib.models[size_t(i)].species) {
                if (s == name) { exact.push_back(i); break; }
                if (s == first) { genus.push_back(i); break; }
            }
        return exact.empty() ? genus : exact;
    }
    int choose(size_t code, const Piece& p) const {
        const uint64_t own = hash64(p.i, p.j, 8300);
        const int64_t si = int64_t(std::floor((p.x + (double(own & 0xff) / 255 - 0.5) * 60) / kStand)), sj = int64_t(std::floor((p.y + (double(own >> 8 & 0xff) / 255 - 0.5) * 60) / kStand));
        const auto of = [&](size_t n, uint64_t salt) { return size_t(hash64(si, sj, salt) % std::max<size_t>(n, 1)); };
        const bool open = p.cover < 0.5f;
        const std::vector<int>* list = open ? &thin : &dense;
        if (code < kinds.size() && !kinds[code].empty()) {
            double sum = 0;
            for (const Kind& k : kinds[code]) sum += k.share;
            double at = double(hash64(si, sj, 8400) >> 11) * 0x1p-53 * sum;
            size_t k = 0;
            while (k + 1 < kinds[code].size() && (at -= kinds[code][k].share) > 0) ++k;
            const Kind& kind = kinds[code][k];
            list = open && !kind.thin.empty() ? &kind.thin : &kind.dense;
            return (*list)[size_t(own >> 16) % list->size()];
        }
        return (*list)[of(list->size(), 8401)];
    }

    const Workspace& ws;
    const models::Library& lib;
    const AroundOptions& o;
    AreaMask others;
    GeoRect outer;
    double fade = 1;  // m
    std::vector<int> dense, thin;
    std::vector<std::vector<Kind>> kinds;  // by the number in the forest raster
    std::map<std::pair<int64_t, int64_t>, float> built;
};

// n x n pieces as one that is n times as wide; where little stands, a smaller one.
std::vector<Piece> merged(const std::vector<Piece>& fine, int n, std::vector<float>& wide) {
    std::map<std::pair<int64_t, int64_t>, std::vector<const Piece*>> groups;
    const auto down = [n](int64_t v) { return v >= 0 ? v / n : -((-v + n - 1) / n); };
    for (const Piece& p : fine) groups[{down(p.j), down(p.i)}].push_back(&p);
    std::vector<Piece> out;
    for (const auto& [key, list] : groups) {
        std::map<int, int> votes;
        Piece q{key.second, key.first};
        for (const Piece* p : list) { q.x += p->x; q.y += p->y; q.height += p->height; q.cover += p->cover; ++votes[p->model]; }
        const float k = float(list.size());
        const uint64_t h = hash64(q.i, q.j, 8600 + uint64_t(n));
        q.x = q.x / k + (double(h & 0xff) / 255 - 0.5) * kStray * n * kCell;
        q.y = q.y / k + (double(h >> 8 & 0xff) / 255 - 0.5) * kStray * n * kCell;
        q.height /= k; q.cover /= k;
        q.model = std::max_element(votes.begin(), votes.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
        out.push_back(q);
        wide.push_back(float(n) * std::sqrt(k / float(n * n)));
    }
    return out;
}

// Far away a tile keeps its commonest kinds: each is a thing to draw.
void fewer(std::vector<Piece>& list, size_t most) {
    std::map<int, int> votes;
    for (const Piece& p : list) ++votes[p.model];
    if (votes.size() <= most) return;
    std::vector<std::pair<int, int>> order;
    for (const auto& [m, n] : votes) order.push_back({-n, m});
    std::sort(order.begin(), order.end());
    for (Piece& p : list) {
        size_t k = 0;
        while (k < most && order[k].second != p.model) ++k;
        if (k == most) p.model = order[hash64(p.i, p.j, 8500) % most].second;
    }
}

}  // namespace

int runHorizonTowns(const AroundOptions& o) {
    if (!there(o.ws, "horizon_towns")) return 0;
    BuildingsOptions b;
    b.ws = aroundOf(o.ws);
    b.out = o.out;
    b.folder = "horizon_towns";
    b.plain = true;
    b.textures = o.textures;
    b.profiles = o.profiles;
    b.exclude = o.exclude;
    b.threads = o.threads;
    const VectorFile db(aroundOf(o.ws) / "db" / "ws_around.gpkg");
    if (OGRLayer* l = db.table("osm_buildings"); !l || l->GetFeatureCount() == 0) return 0;
    return runBuildings(b);
}

int runHorizonTrees(const AroundOptions& o) {
    if (!there(o.ws, "horizon_trees")) return 0;
    TreesOptions t;
    t.ws = aroundOf(o.ws);
    t.out = o.out;
    t.folder = "horizon_trees";
    t.nearOnly = true;
    t.assets = o.assets;
    t.exclude = o.exclude;
    t.seed = o.seed + 1;
    t.threads = o.threads;
    return runTrees(t);
}

int runHorizonWoods(const AroundOptions& o) {
    Timer timer;
    if (!there(o.ws, "horizon_woods")) return 0;
    const Workspace ws = Workspace::load(aroundOf(o.ws));
    const fs::path out = fs::absolute(o.out) / "horizon_woods";
    fs::remove_all(out);
    fs::create_directories(out);
    const models::Library lib = models::Library::load(o.assets / "trees.json");
    const Woods woods(ws, lib, o);
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        projs.push_back(std::make_unique<Projector>(ws));
    }
    // all cells, in blocks; joined in their order, so that the threads do not matter
    constexpr int kBlock = 128;
    const GeoRect g = ws.aoiBuffered.bounds();
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (int i = 0; i <= 16; ++i)
        for (int s = 0; s < 4; ++s) {
            const double t = i / 16.0;
            double x = s < 2 ? g.west + t * (g.east - g.west) : s == 2 ? g.west : g.east, y = s == 0 ? g.south : s == 1 ? g.north : g.south + t * (g.north - g.south);
            projs[0]->toUtm(x, y);
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
    std::vector<std::pair<int64_t, int64_t>> blocks;
    const auto blockOf = [](double v) { return int64_t(std::floor(v / (kCell * kBlock))); };
    for (int64_t j = blockOf(y0); j <= blockOf(y1); ++j)
        for (int64_t i = blockOf(x0); i <= blockOf(x1); ++i) blocks.push_back({i, j});
    std::vector<std::vector<Piece>> found(blocks.size());
    parallelFor(blocks.size(), threads, [&](size_t k, unsigned th) { found[k] = woods.block(blocks[k].first, blocks[k].second, kBlock, *samplers[th], *projs[th]); });
    std::vector<Piece> all;
    for (auto& f : found) { all.insert(all.end(), f.begin(), f.end()); f = {}; }
    if (all.empty()) {
        std::printf("horizon_woods: no woods around the area, layer not written\n");
        return 0;
    }

    struct Node { Region region; bool content = false; };
    std::array<std::map<TileId, Node>, 3> nodes;
    std::set<int> used;
    std::array<size_t, 3> pieces{};
    std::mutex mtx;
    for (size_t l = 0; l < 3; ++l) {
        const LevelOf& level = kLevels[l];
        std::vector<float> wide;
        const std::vector<Piece> list = level.cells > 1 ? merged(all, level.cells, wide) : all;
        pieces[l] = list.size();
        struct Tile { std::vector<Piece> pieces; std::vector<float> wide; };
        std::map<TileId, Tile> tiles;
        for (size_t k = 0; k < list.size(); ++k) {
            double lon = list[k].x, lat = list[k].y;
            projs[0]->toGeo(lon, lat);
            Tile& t = tiles[tileAt(level.zoom, lon, lat)];
            t.pieces.push_back(list[k]);
            t.wide.push_back(wide.empty() ? 1.f : wide[k]);
        }
        std::vector<std::pair<TileId, Tile*>> jobs;
        for (auto& [id, t] : tiles) jobs.push_back({id, &t});
        parallelFor(jobs.size(), threads, [&](size_t k, unsigned th) {
            auto& [id, t] = jobs[k];
            if (level.cells > 1) fewer(t->pieces, 5);
            DemCache dem(*samplers[th]);
            std::vector<models::Copy> copies;
            for (size_t i = 0; i < t->pieces.size(); ++i)
                if (auto c = woods.copy(t->pieces[i], t->wide[i], *samplers[th], dem, *projs[th]); std::isfinite(c.h)) copies.push_back(c);
            if (copies.empty()) return;
            writeFile(out / (id.path() + ".glb"), models::glb(lib, copies, 2, "../../assets/", models::Shadows::None, nullptr, true));
            const Region r = models::region(lib, copies);
            std::lock_guard lk(mtx);
            nodes[l][id] = {r, true};
            for (const models::Copy& c : copies) used.insert(c.model);
        });
    }
    lib.copyTo(out / "assets", used);

    // refine REPLACE: 11 -> 12 -> 13. Parents exist wherever a child has content
    for (size_t l = 2; l > 0; --l)
        for (const auto& [id, n] : nodes[l]) nodes[l - 1][id.parent()].region.add(n.region);
    std::function<json(const TileId&, size_t)> node = [&](const TileId& id, size_t l) {
        const Node& n = nodes[l].at(id);
        json kids = json::array();
        if (l < 2) for (const TileId& c : id.children()) if (nodes[l + 1].count(c)) kids.push_back(node(c, l + 1));
        json j = {{"boundingVolume", n.region.toJson()}, {"geometricError", kids.empty() ? 0.0 : kLevels[l + 1].seen / kSse}, {"refine", "REPLACE"}};
        if (n.content) j["content"] = {{"uri", id.path() + ".glb"}};
        if (!kids.empty()) j["children"] = kids;
        return j;
    };
    Region total;
    json children = json::array();
    for (const auto& [id, n] : nodes[0]) { total.add(n.region); children.push_back(node(id, 0)); }
    const double rootError = kLevels[0].seen / kSse;
    const json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootError}, {"refine", "REPLACE"}, {"children", children}};
    json extras = {{"layer", "horizon_woods"}, {"instances", pieces[2]}, {"instancing", true}, {"cell_m", kCell}, {"credits", ws.manifest["build"]["forest"].value("credits", json::array())}};
    extras["credits"].push_back("Tree models: " + lib.source.value("name", std::string()) + ", " + lib.source.value("license", std::string()));
    const size_t files = writeLayerTileset(out, tilesetDoc(root, rootError * 2, extras));
    std::printf("horizon_woods: %zu pieces of wood (%zu and %zu farther away), %zu + %zu + %zu tiles, %zu external subtrees; %.1fs\n", pieces[2], pieces[1], pieces[0],
                nodes[2].size(), nodes[1].size(), nodes[0].size(), files, timer.seconds());
    return 0;
}

}  // namespace st
