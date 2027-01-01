// tiler trees: OSM natural=tree points + Poisson-disc scattering on forest/shrub classes.
//
// Models: the trees and shrubs of assets/trees (tools/make_tree_assets.py), each at three levels: branches and sprays of leaves,
// the same with fewer and larger sprays, and pictures of the tree on three crossed cards.
//
// Distance LOD, refine REPLACE (each tile holds every tree it shows; children replace it). At 1080 px, SSE 16:
//   far/       : 1/64 of the trees, cards        (beyond ~12 km)
//   level 11   : 1/16 of the trees, cards        (to ~12 km)
//   level 13   : 1/4 of the trees, cards         (from ~6 km)
//   level 14   : all trees, cards                (from ~2 km)
//   level 17   : all trees, cards                (from ~800 m: smaller tiles, so that only the near ones hold models)
//   level 18   : all trees, models of level 1    (from ~115 m)
//   level 18, _0: all trees, models of level 0   (from ~33 m); level 1 stands in for them in the shadows
// The subsets are nested (a tree in level 11 is also in 13, 14 ...), so trees never jump when tiles switch.
// Tiles reference the geometry and pictures in trees/assets/ by relative URI: every model is stored once per tileset.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>

#include "structures.hpp"
#include "building_profiles.hpp"  // hash64
#include "commands.hpp"
#include "common.hpp"
#include "crops.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "mask.hpp"
#include "models.hpp"
#include "plots.hpp"
#include "vectors.hpp"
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
struct Species {
    struct Kind { double share; std::vector<int> models; };
    bool known = false;
    int group = 1;
    float h0 = 6, h1 = 12;
    std::vector<Kind> kinds;  // the species that grow there, where the workspace says so
};

struct Instance {
    double lon, lat, h;
    float yaw, scale;
    int model;   // of the library
    float rank;  // uniform [0, 1): picks the coarse LOD levels this tree appears in
};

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

// Copies for the library, grown (the thinned levels draw fewer, larger trees so the forest keeps its cover).
std::vector<models::Copy> copies(const std::vector<Instance>& list, float grow = 1) {
    std::vector<models::Copy> out;
    out.reserve(list.size());
    for (const Instance& i : list) {
        const float s = i.scale * grow;
        out.push_back({i.lon, i.lat, i.h, {0.f, std::sin(i.yaw / 2), 0.f, std::cos(i.yaw / 2)}, {s, s, s}, i.model, 0});
    }
    return out;
}

// Far away: one of the two shapes of a species, and only the commonest kinds of the tile; a card more or less like another is
// not seen there, and each kind is a thing to draw. The others become the kept kind of their group with the likest proportions,
// at the height they had.
std::vector<Instance> fewerKinds(const models::Library& lib, const std::vector<Instance>& list, size_t perGroup) {
    std::vector<int> base(lib.models.size());
    for (size_t i = 0; i < base.size(); ++i) {
        std::string n = lib.models[i].name;
        base[i] = int(i);
        if (n.ends_with("_b") || n.ends_with("_c")) if (const auto a = lib.byName.find(n.replace(n.size() - 1, 1, "a")); a != lib.byName.end()) base[i] = a->second;
    }
    std::map<std::string, std::map<int, size_t>> count;
    for (const Instance& i : list) ++count[lib.models[size_t(i.model)].group][base[size_t(i.model)]];
    std::map<int, int> to;
    for (const auto& [group, kinds] : count) {
        std::vector<std::pair<size_t, int>> order;
        for (const auto& [m, n] : kinds) order.push_back({n, m});
        std::sort(order.rbegin(), order.rend());
        const auto shape = [&](int m) { return std::log(lib.models[size_t(m)].extent / lib.models[size_t(m)].height); };
        for (size_t k = 0; k < order.size(); ++k) {
            int best = order[k].second;
            if (k >= perGroup) {
                best = order[0].second;
                for (size_t q = 1; q < perGroup; ++q)
                    if (std::abs(shape(order[q].second) - shape(order[k].second)) < std::abs(shape(best) - shape(order[k].second))) best = order[q].second;
            }
            to[order[k].second] = best;
        }
    }
    std::vector<Instance> out = list;
    for (Instance& i : out) {
        const int m = to.at(base[size_t(i.model)]);
        i.scale *= float(lib.models[size_t(i.model)].height / lib.models[size_t(m)].height);
        i.model = m;
    }
    return out;
}

// The layer: which trees stand where, and their tiles.
class Trees {
public:
    Trees(const Workspace& w, const TreesOptions& options, const fs::path& folder);
    void readMapped();   // the trees of osm_trees
    void plant();        // the others, by land cover and canopy height; writes the close tiles
    void copyModels() const { lib.copyTo(out / "assets", used); }
    void writeCoarse();  // the thinned levels, from all tiles
    void writeFar();
    template <class List> void noteUsed(const List& list) {  // (the coarse levels stand in models that no fine tile may have)
        std::lock_guard lk(mtx);
        for (auto& i : list) used.insert(i.model);
    }
    void writeTree(const Timer& timer);

private:
    std::array<int64_t, 2> stand(double x, double y, std::mt19937& rng) const;
    std::pair<int, float> choose(int group, double height, double crown, double x, double y, std::mt19937& rng) const;
    std::vector<int> modelsOf(std::string name) const;
    std::vector<int> oneOf(const Species& s, int group, double height, double crown, double x, double y, std::mt19937& rng) const;
    std::pair<int, float> like(const std::vector<int>& list, double height, double crown, std::mt19937& rng) const;
    double fit(int model, double height, double crown) const;
    // no landmark model or detailed district (they have their own trees), wall, pool, crop, street or track there
    bool free(double x, double y) const { return !replaced.covers({x, y}) && !taken.covers({x, y}) && !crops.covers(x, y) && ways.clear({x, y}, 0.4); }
    std::vector<Instance> grow(TileId t, Projector& proj, Sampler& smp);
    void writeClose(const std::vector<Instance>& inst);
    void record(const TileId& id, const Region& r, size_t n) {
        std::lock_guard lk(mtx);
        written[id] = {r, n};
    }

    static constexpr models::Shadows kNone = models::Shadows::None, kOwn = models::Shadows::Own;
    const Workspace& ws;
    const TreesOptions& o;
    const fs::path& out;
    const unsigned threads;
    const models::Library lib;
    std::array<std::vector<int>, NumGroups> byGroup;

    std::array<float, 256> density{};  // trees per hectare of each land-cover class
    const ClassRoles roles;
    std::vector<Species> species;
    bool haveForest = false;  // canopy heights
    double spacing = 0;       // m, of the places that are tried
    const LandmarkFootprints replaced;
    const plots::KeepOut taken;     // swimming pools, and walls and fences between plots
    const CropGround crops;         // the trees of olive groves and orchards stand in the layer crops
    AreaMask others;                // other areas next to this one
    const structures::Under ways;   // no trunk on a street or a track

    std::vector<int> levels;  // of the tile tree, coarse to fine
    std::vector<double> errors;
    std::vector<float> cumShare;  // of the trees in each coarse level (nested subsets)
    bool useFar = false;

    std::map<TileId, std::vector<Instance>> osmTrees;  // by content tile
    struct TileOut {
        Region region;
        size_t count = 0;
    };
    std::map<TileId, TileOut> written;  // every tile with content, all levels
    std::map<TileId, Region> farWritten;
    std::map<TileId, std::vector<Instance>> coarse;
    std::map<TileId, std::vector<Instance>> far;  // far level, keyed by the coarsest level's tile
    std::set<int> used;
    std::atomic<size_t> canopyTrees{0}, speciesTrees{0};
    std::mutex mtx;
};

Trees::Trees(const Workspace& w, const TreesOptions& options, const fs::path& folder)
    : ws(w), o(options), out(folder), threads(options.threads ? options.threads : defaultThreads()), lib(models::Library::load(options.assets / "trees.json")),
      roles(w), replaced(LandmarkFootprints::load(w, "trees")), taken(plots::KeepOut::load(w, 0.6)), crops(CropGround::load(w)), ways(structures::Under::load(w)) {
    for (const auto& e : o.exclude) others.drop.push_back(readMaskPolygons(e));
    for (size_t i = 0; i < lib.models.size(); ++i)
        for (int g = 0; g < NumGroups; ++g)
            if (lib.models[i].group == kGroupNames[g]) byGroup[g].push_back(int(i));
    for (int g = 0; g < NumGroups; ++g)
        if (byGroup[g].empty()) throw std::runtime_error((o.assets / "trees.json").string() + " has no " + kGroupNames[g]);

    // Density per class (trees per hectare) from classes.yaml.
    float maxD = 0;
    for (auto& c : ws.classes) {
        density[c.id] = c.treeDensity * float(o.densityScale);
        maxD = std::max(maxD, density[c.id]);
    }

    // Forest raster (canopy height, species, cover): trees where the canopy is, at its height.
    haveForest = fs::exists(ws.forest()) && o.canopy;
    species.resize(ws.species.size());
    for (size_t c = 1; c < ws.species.size(); ++c) {
        const SpeciesGroup& g = ws.species[c];
        if (g.name.empty()) continue;
        const int grp = g.modelGroup == "conifer" ? Conifer : g.modelGroup == "shrub" ? Shrub : Broadleaf;
        if (g.modelGroup != "conifer" && g.modelGroup != "broadleaf" && g.modelGroup != "shrub")
            throw std::runtime_error("forest species " + g.name + ": model_group must be conifer, broadleaf or shrub");
        species[c] = {true, grp, g.h0, g.h1, {}};
        for (const auto& [name, share] : g.species)
            if (auto m = modelsOf(name); !m.empty()) species[c].kinds.push_back({share, std::move(m)});
    }
    if (haveForest) {
        maxD = std::max(maxD, float(o.canopyMaxDensity));
        std::printf("trees: canopy height and species from %s (up to %.0f trees/ha under the canopy)\n",
                    ws.forest().string().c_str(), o.canopyMaxDensity);
    }
    // generation radius: Bridson gives roughly 1 / (1.7 r^2) points per m^2; aim above the max density
    spacing = maxD > 0 ? std::sqrt(10000.0 / (maxD * 1.25) / 1.7) : 0;

    // Levels of the tile tree, coarse to fine: the thinned ones, the cards of the small tiles, the models.
    levels = o.lodLevels;
    errors = o.lodErrors;
    levels.push_back(o.cardLevel);
    errors.push_back(o.cardError);
    levels.push_back(o.modelLevel);
    errors.push_back(o.modelError);
    float acc = 0;
    for (float s : o.lodShares) cumShare.push_back(acc += s);
    useFar = o.farShare > 0 && !cumShare.empty() && o.farShare < cumShare[0];
}

// Picks a model of a group and its scale. height, crown (m): NaN when unknown. The common ones come more often, and those
// whose own size and proportions are close to what was measured: a scaled tree has leaves of the wrong size. Neighbours are
// mostly of the same few kinds, as in a wood or along a street, which also makes the tiles lighter to draw.
std::pair<int, float> Trees::choose(int group, double height, double crown, double x, double y, std::mt19937& rng) const {
    std::uniform_real_distribution<double> U(0, 1);
    const auto cell = stand(x, y, rng);
    const auto& list = byGroup[group];
    std::vector<double> w;
    double sum = 0;
    std::vector<std::pair<double, int>> order;  // the kinds of this stand: two of the group, the common ones more often
    for (int m : list) order.push_back({-std::log(double(hash64(cell[0], cell[1], 7000 + uint64_t(m)) >> 11) * 0x1p-53 + 1e-12) / lib.models[size_t(m)].share, m});
    std::sort(order.begin(), order.end());
    for (int m : list) {
        const models::Model& t = lib.models[size_t(m)];
        double v = t.share * (m == order[0].second || (order.size() > 1 && m == order[1].second) ? 1 : 0.0005);
        if (height > 0) v *= fit(m, height, crown);
        w.push_back(v);
        sum += v;
    }
    double at = U(rng) * sum;
    size_t k = 0;
    while (k + 1 < list.size() && (at -= w[k]) > 0) ++k;
    return {list[k], float(height > 0 ? height / lib.models[size_t(list[k])].height : 0.7 + 0.45 * U(rng))};
}
// How well a model stands for a tree of this size (0..1), without stretching it.
double Trees::fit(int model, double height, double crown) const {
    const models::Model& t = lib.models[size_t(model)];
    double v = std::exp(-3.0 * std::pow(std::log(height / t.height), 2)) + 1e-9;
    if (crown > 0) v *= std::exp(-8.0 * std::pow(std::log(2.0 * t.extent / t.height * height / crown), 2)) + 1e-9;
    return v;
}

// The models of a species: those that name it, else those that name its genus.
std::vector<int> Trees::modelsOf(std::string name) const {
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    std::vector<int> exact, genus;
    const std::string first = name.substr(0, name.find(' '));
    if (first.empty()) return {};
    for (size_t i = 0; i < lib.models.size(); ++i)
        if (lib.models[i].group != "grove") for (const std::string& s : lib.models[i].species) {
            if (s == name || (s.find(' ') != std::string::npos && name.starts_with(s + " "))) { exact.push_back(int(i)); break; }  // (a variety)
            if (s == first) { genus.push_back(int(i)); break; }
        }
    return exact.empty() ? genus : exact;
}

// One model out of these, by size, and its scale.
std::pair<int, float> Trees::like(const std::vector<int>& list, double height, double crown, std::mt19937& rng) const {
    std::uniform_real_distribution<double> U(0, 1);
    std::vector<double> w;
    double sum = 0;
    for (int m : list) { w.push_back(height > 0 ? fit(m, height, crown) : 1.0); sum += w.back(); }
    double at = U(rng) * sum;
    size_t k = 0;
    while (k + 1 < list.size() && (at -= w[k]) > 0) ++k;
    return {list[k], float(height > 0 ? height / lib.models[size_t(list[k])].height : 0.7 + 0.45 * U(rng))};
}

// The species of a tree in a stand of several: mostly the one that is commonest just there, and one that grows to this size.
// group >= 0: only conifers or only broad-leaved trees. Empty: none fits.
std::vector<int> Trees::oneOf(const Species& s, int group, double height, double crown, double x, double y, std::mt19937& rng) const {
    const auto cell = stand(x, y, rng);
    std::vector<double> w;
    double sum = 0;
    for (size_t k = 0; k < s.kinds.size(); ++k) {
        const auto& kind = s.kinds[k];
        const double here = double(hash64(cell[0], cell[1], 7100 + k) >> 11) * 0x1p-53;
        double v = kind.share * (0.05 + 6.0 * std::pow(here, 6));
        if (height > 0) {
            double best = 0;
            for (int m : kind.models) best = std::max(best, fit(m, height, crown));
            v *= std::sqrt(best);
        }
        if (group >= 0 && lib.models[size_t(kind.models[0])].group != kGroupNames[group]) v = 0;
        w.push_back(v);
        sum += v;
    }
    if (sum <= 0) return {};
    double at = std::uniform_real_distribution<double>(0, sum)(rng);
    size_t k = 0;
    while (k + 1 < w.size() && (at -= w[k]) > 0) ++k;
    return s.kinds[k].models;
}

std::array<int64_t, 2> Trees::stand(double x, double y, std::mt19937& rng) const {  // of about 120 m, with ragged borders
    std::normal_distribution<double> N(0, 12);
    return {int64_t(std::floor((x + N(rng)) / 120)), int64_t(std::floor((y + N(rng)) / 120))};
}

void Trees::readMapped() {
    Projector proj(ws);
    std::mt19937 rng(o.seed);
    std::uniform_real_distribution<float> U(0, 1);
    Sampler smp(ws);
    Sampler::Window here;
    const VectorFile db(ws.db());
    for (const char* table : {"osm_trees", "place_trees"}) db.each(table, [&](const OGRFeature* f, const OGRGeometry* g) {
        if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
        const double east = g->toPoint()->getX(), north = g->toPoint()->getY();
        if (!free(east, north)) return;
        double lon = east, lat = north;
        proj.toGeo(lon, lat);
        if (!ws.aoiBuffered.contains(lon, lat)) return;  // (measured trees fill the chunks, the terrain ends before)
        const double height = number(f, "height");
        const double tall = height > 0 ? height : NAN, crown = number(f, "crown_diameter");
        const std::string leaf = text(f, "leaf_type");
        std::vector<int> kinds = modelsOf(text(f, "species"));  // what the map or the city says; else what grows there
        if (kinds.empty() && haveForest && smp.readForest(2, east - 2, north - 2, east + 2, north + 2, here))
            if (const int c = int(here.at(east, north, 0)); c > 0 && c < int(species.size()) && species[size_t(c)].known)
                kinds = oneOf(species[size_t(c)], leaf == "needleleaved" ? int(Conifer) : leaf == "broadleaved" ? int(Broadleaf) : -1, tall, crown, east, north, rng);
        const auto [m, s] = kinds.empty() ? choose(leaf == "needleleaved" ? Conifer : Broadleaf, tall, crown, east, north, rng) : like(kinds, tall, crown, rng);
        osmTrees[tileAt(o.contentLevel, lon, lat)].push_back({lon, lat, 0, U(rng) * 6.2832f, s, m, U(rng)});
    });
}

// The trees of a content tile.
std::vector<Instance> Trees::grow(TileId t, Projector& proj, Sampler& smp) {
    const GeoRect gr = tileRect(t);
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
    if (haveLc && spacing > 0) {
        auto pts = poissonDisc(x1 - x0, y1 - y0, spacing, rng);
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
            if (d <= 0 || U(rng) > d / genD || !free(x, y)) continue;
            double lon = x, lat = y;
            proj.toGeo(lon, lat);
            if (!gr.contains(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) continue;
            int group;
            const auto cell = stand(x, y, rng);
            const float conifers = (hash64(cell[0], cell[1], 6999) & 0xffff) / 65536.f < 0.5f ? 0.12f : 0.88f;
            if (sp > 0 && (fromCanopy || cls != roles.shrub)) {
                group = species[sp].group;
                if (!std::isfinite(height)) height = species[sp].h0 + (species[sp].h1 - species[sp].h0) * U(rng);
                ++speciesTrees;
            } else if (fromCanopy) {
                group = height < 6 && cls == roles.shrub ? Shrub : (U(rng) < conifers ? Conifer : Broadleaf);
            } else {
                group = cls == roles.shrub ? (U(rng) < 0.85f ? Shrub : Broadleaf) : (U(rng) < conifers ? Conifer : Broadleaf);
            }
            if (group == Shrub) height = NAN;
            if (fromCanopy) ++canopyTrees;
            std::vector<int> kinds;
            if (sp > 0 && group != Shrub) kinds = oneOf(species[size_t(sp)], -1, height, NAN, x, y, rng);
            const auto [m, s] = kinds.empty() ? choose(group, height, NAN, x, y, rng) : like(kinds, height, NAN, rng);
            inst.push_back({lon, lat, 0, U(rng) * 6.2832f, s, m, U(rng)});
        }
    }
    if (auto it = osmTrees.find(t); it != osmTrees.end()) inst.insert(inst.end(), it->second.begin(), it->second.end());
    if (others.active()) std::erase_if(inst, [&](const Instance& i) { return !others.kept(i.lon, i.lat); });
    for (auto& i : inst) {
        double x = i.lon, y = i.lat;
        proj.toUtm(x, y);
        i.h = dem.bilinear(x, y, -9999.f) - (lib.models[size_t(i.model)].group == "shrub" ? 0.1 : 0.3);  // sink the foot slightly
    }
    std::erase_if(inst, [](const Instance& i) { return i.h < -9000; });
    return inst;
}

// Every tree: cards in small tiles, and the models close up.
void Trees::writeClose(const std::vector<Instance>& inst) {
    std::map<TileId, std::vector<Instance>> cards, close;
    for (auto& i : inst) {
        cards[tileAt(o.cardLevel, i.lon, i.lat)].push_back(i);
        close[tileAt(o.modelLevel, i.lon, i.lat)].push_back(i);
    }
    // tiles are at trees/{z}/{x}/{y}.glb: the shared assets are two folders up
    for (auto& [id, list] : cards) {
        const auto c = copies(list);
        writeFile(out / (id.path() + ".glb"), models::glb(lib, c, 2, "../../assets/", kOwn));
        record(id, models::region(lib, c), list.size());
    }
    for (auto& [id, list] : close) {
        const auto c = copies(list);
        writeFile(out / (id.path() + ".glb"), models::glb(lib, c, 1, "../../assets/", kOwn));
        writeFile(out / (id.path() + "_0.glb"), models::glb(lib, c, 0, "../../assets/", models::Shadows::NextLevel));
        record(id, models::region(lib, c), list.size());
    }
}

void Trees::plant() {
    // Content tiles covering the AOI.
    std::vector<TileId> tiles;
    for (auto& t : tilesCovering(o.contentLevel, ws.aoiBuffered.bounds()))
        if (ws.aoiBuffered.intersects(tileRect(t))) tiles.push_back(t);

    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        projs.push_back(std::make_unique<Projector>(ws));
    }
    // The trees that the coarse levels show too: kept per tile and joined in the order of the tiles, so that the result does
    // not depend on which thread was first.
    const float kept = std::max(cumShare.empty() ? 0.f : cumShare.back(), useFar ? float(o.farShare) : 0.f);
    std::vector<std::vector<Instance>> thinned(tiles.size());
    Progress prog("tree tiles", tiles.size());
    parallelFor(tiles.size(), threads, [&](size_t ti, unsigned th) {
        std::vector<Instance> inst = grow(tiles[ti], *projs[th], *samplers[th]);
        if (!inst.empty()) {
            writeClose(inst);
            noteUsed(inst);
            std::erase_if(inst, [&](const Instance& i) { return i.rank >= kept; });
            thinned[ti] = std::move(inst);
        }
        prog.tick();
    });
    // Coarse levels: nested random subsets.
    for (size_t ti = 0; ti < tiles.size(); ++ti) {
        const TileId t = tiles[ti];
        for (auto& i : thinned[ti]) {
            for (size_t l = 0; l < o.lodLevels.size(); ++l)
                if (i.rank < cumShare[l]) coarse[o.lodLevels[l] <= t.z ? t.ancestor(o.lodLevels[l]) : tileAt(o.lodLevels[l], i.lon, i.lat)].push_back(i);
            if (useFar && i.rank < o.farShare) far[t.ancestor(o.lodLevels[0])].push_back(i);
        }
        thinned[ti] = {};
    }
    if (written.empty()) throw std::runtime_error("no trees generated");
}

void Trees::writeCoarse() {
    std::vector<std::pair<TileId, std::vector<Instance>*>> coarseJobs;
    for (auto& [id, v] : coarse) coarseJobs.push_back({id, &v});
    parallelFor(coarseJobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, list] = coarseJobs[i];
        float share = 1;
        for (size_t l = 0; l < o.lodLevels.size(); ++l)
            if (o.lodLevels[l] == id.z) share = cumShare[l];
        const auto c = copies(fewerKinds(lib, *list, id.z >= 16 ? 4 : 3), std::pow(1.f / share, 0.2f));  // 1/16 -> 1.74, 1/4 -> 1.32, all -> 1
        noteUsed(c);
        writeFile(out / (id.path() + ".glb"), models::glb(lib, c, 2, "../../assets/", int(id.z) >= o.shadowMinLevel ? kOwn : kNone, nullptr, id.z <= 15));
        record(id, models::region(lib, c), list->size());
    });
}

// Far tiles at trees/far/{z}/{x}/{y}.glb (the assets are three folders up). Grown so the cover (count x size^2)
// matches the coarsest level's: at 12 km and beyond a tree is a pixel or two, so the cover is what shows.
void Trees::writeFar() {
    if (!useFar) return;
    std::vector<std::pair<TileId, std::vector<Instance>*>> farJobs;
    for (auto& [id, v] : far) farJobs.push_back({id, &v});
    const float coarseGrow = std::pow(1.f / cumShare[0], 0.2f);
    const float farGrow = coarseGrow * std::sqrt(cumShare[0] / o.farShare);
    parallelFor(farJobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, list] = farJobs[i];
        const auto c = copies(fewerKinds(lib, *list, 2), farGrow);
        noteUsed(c);
        writeFile(out / "far" / (id.path() + ".glb"), models::glb(lib, c, 2, "../../../assets/", kNone, nullptr, true));
        std::lock_guard lk(mtx);
        farWritten[id] = models::region(lib, c);
    });
}

// Tile tree over the written tiles; parents exist wherever a descendant has content.
void Trees::writeTree(const Timer& timer) {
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
        if (id.z == o.modelLevel) {
            j["refine"] = "REPLACE";
            j["children"] = json::array({{{"boundingVolume", j["boundingVolume"]}, {"geometricError", 0.0}, {"content", {{"uri", id.path() + "_0.glb"}}}}});
        }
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
        if (id.z == o.modelLevel) total += w.count;
    }
    json lod = json::array();
    for (size_t d = 0; d < levels.size(); ++d) {
        json l = {{"level", levels[d]}, {"geometric_error", errors[d]}, {"tiles", tilesPerLevel[levels[d]]}};
        if (d < cumShare.size()) l["share"] = cumShare[d];
        else l["share"] = 1.0;
        l["models"] = levels[d] == o.modelLevel ? "models" : "cards";
        if (levels[d] == o.cardLevel) l["query"] = true;  // tiler query reads the crowns there
        lod.push_back(l);
    }
    json extras = {{"layer", o.folder}, {"instances", total}, {"instancing", true}, {"refine", "REPLACE"}, {"lod", lod}};
    if (!farWritten.empty()) extras["far"] = {{"share", o.farShare}, {"geometric_error", o.farError}, {"tiles", farWritten.size()}};
    extras["models"] = {{"source", lib.source}, {"files", "assets/"}};
    extras["credits"] = json::array({"Tree models: " + lib.source.value("name", std::string()) + ", " + lib.source.value("license", std::string())});
    if (haveForest) {
        extras["forest"] = {{"canopy_trees", canopyTrees.load()}, {"species_trees", speciesTrees.load()},
                            {"canopy_max_density_per_ha", o.canopyMaxDensity}};
        // the forest raster's sources, as the fetcher's forest step lists them
        const json fb = ws.manifest.value("build", json::object()).value("forest", json::object());
        for (const json& c : fb.value("credits", json::array())) extras["credits"].push_back(c);
        std::printf("trees: %zu placed from the canopy map, %zu with a species group\n", canopyTrees.load(), speciesTrees.load());
    }
    writeJson(out / "tileset.json", tilesetDoc(root, o.rootError * 2, extras), 1);
    std::printf("trees: %zu trees;", total);
    for (auto& [z, n] : tilesPerLevel) std::printf(" level %d: %zu tiles;", z, n);
    std::printf(" %.1fs\n", timer.seconds());
}

}  // namespace

int runTrees(const TreesOptions& o) {
    Timer timer;
    Workspace ws = Workspace::load(o.ws);
    if (o.nearOnly) ws.aoiBuffered = ws.aoiNear;
    const fs::path out = fs::absolute(o.out) / o.folder;
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    fs::create_directories(out);
    Trees trees(ws, o, out);
    trees.readMapped();
    trees.plant();
    trees.writeCoarse();
    trees.writeFar();
    trees.copyModels();
    trees.writeTree(timer);
    return 0;
}

}  // namespace st
