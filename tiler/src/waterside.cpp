// tiler waterside: common reed, cattail and rush along the shores of rivers, lakes and ponds, and rocks in river beds.
//
// Input: water_bodies and the levels, beds and flow of norm/water.tif (build step hydro), the elevation model, land cover, streets
// and tracks. Without that step there is no layer.
//
// Reeds stand where they do in nature: in patches, on flat shores, from a hand's breadth above the water to about 80 cm deep. Slow
// rivers and ponds have many, reservoirs hardly any (their shore moves up and down over the year). None in towns with walls
// for banks, on streets, or at weirs, where the water runs fast.
// Rocks lie in rivers: many where the water falls (the white water of norm/water.tif), a few along the banks. Each reaches
// above the water, and the property `in_water` says where, for the wake that a client draws behind it.
//
// Everything follows from the place (hashes of coordinates): the same in every run and with any number of threads.
// Models: assets/waterside (tools/make_waterside_assets.py), instanced.
#include "waterside.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <set>

#include "commands.hpp"
#include "models.hpp"
#include "structures.hpp"
#include "vectors.hpp"

namespace st {

namespace {

double hash(int64_t x, int64_t y, unsigned seed) {
    uint64_t h = uint64_t(x) * 0x9E3779B97F4A7C15ull ^ uint64_t(y) * 0xC2B2AE3D27D4EB4Full ^ (uint64_t(seed) + 1) * 0x165667B19E3779F9ull;
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29; h *= 0x94D049BB133111EBull; h ^= h >> 32;
    return double(h >> 11) / double(1ull << 53);
}
double noise(double x, double y, unsigned seed) {
    const double fx = std::floor(x), fy = std::floor(y);
    double tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
    const int64_t i = int64_t(fx), j = int64_t(fy);
    const double a = hash(i, j, seed), b = hash(i + 1, j, seed), c = hash(i, j + 1, seed), d = hash(i + 1, j + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

}  // namespace

namespace waterside {

void wetBanks(Sampler& sampler, const Projector& proj, const GeoRect& r, int px, std::vector<uint8_t>& rgb) {
    constexpr double kMargin = 6, kWidest = 1.6, kReach = 3;  // m: around the tile, a texel, the wet strip beside the mapped water
    if (!sampler.hasWater() || rgb.size() != size_t(px) * px * 3) return;
    double cx[4] = {r.west, r.east, r.west, r.east}, cy[4] = {r.south, r.south, r.north, r.north};
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (int i = 0; i < 4; ++i) {
        if (!proj.toUtm(cx[i], cy[i])) return;
        x0 = std::min(x0, cx[i]); x1 = std::max(x1, cx[i]);
        y0 = std::min(y0, cy[i]); y1 = std::max(y1, cy[i]);
    }
    if ((y1 - y0) / px > kWidest) return;
    Sampler::Window level, ground, drop;
    if (!sampler.readWater(1, x0 - kMargin, y0 - kMargin, x1 + kMargin, y1 + kMargin, level) || level.w == 0) return;
    if (std::none_of(level.data.begin(), level.data.end(), [](float v) { return v > -9000.f; })) return;
    if (!sampler.readDemOrthometric(x0 - kMargin, y0 - kMargin, x1 + kMargin, y1 + kMargin, ground) || ground.w == 0) return;
    sampler.readWater(2, x0 - kMargin, y0 - kMargin, x1 + kMargin, y1 + kMargin, drop);
    // the nearest water's level, carried over the banks cell by cell
    std::vector<float> near = level.data;
    const int w = level.w, h = level.h;
    for (int step = 0; step < int(std::ceil(kReach / level.res)); ++step) {
        const std::vector<float> was = near;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (was[size_t(y) * w + x] > -9000.f) continue;
                float best = -9999.f;  // (the higher one, above a weir)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (y + dy >= 0 && y + dy < h && x + dx >= 0 && x + dx < w) best = std::max(best, was[size_t(y + dy) * w + x + dx]);
                near[size_t(y) * w + x] = best;
            }
    }
    level.data = std::move(near);
    for (int j = 0; j < px; ++j)
        for (int i = 0; i < px; ++i) {
            // (the corners' plane: a tile this small is flat enough)
            const double u = (i + 0.5) / px, v = (j + 0.5) / px;  // from the west, from the north
            const double x = (1 - v) * ((1 - u) * cx[2] + u * cx[3]) + v * ((1 - u) * cx[0] + u * cx[1]);
            const double y = (1 - v) * ((1 - u) * cy[2] + u * cy[3]) + v * ((1 - u) * cy[0] + u * cy[1]);
            const float water = level.at(x, y, -9999.f), g = ground.bilinear(x, y, -9999.f);
            if (!(water > -9000.f) || !(g > -9000.f)) continue;
            const float d = drop.w ? drop.bilinear(x, y, 0.f) : 0.f;
            const double above = g - (d > -9000.f ? d : 0.f) - water;
            const double damp = 0.22 + 0.3 * noise(x / 2.3, y / 2.3, 75) + 0.15 * noise(x / 0.7, y / 0.7, 76);  // how high the wet creeps
            const double wet = std::clamp((damp - above) / 0.16, 0.0, 1.0) * (1 - 0.6 * std::clamp((-above - 0.1) / 0.8, 0.0, 1.0));
            if (wet <= 0) continue;
            uint8_t* p = &rgb[(size_t(j) * px + i) * 3];
            const double grey = 0.3 * p[0] + 0.59 * p[1] + 0.11 * p[2];
            for (int c = 0; c < 3; ++c) {  // wet ground: half as bright, its colour a little stronger, brown rather than blue
                const double full = (grey + (p[c] - grey) * 1.2) * (c == 0 ? 0.62 : c == 1 ? 0.58 : 0.52);
                p[c] = uint8_t(std::lround(std::clamp(p[c] + (full - p[c]) * wet, 0.0, 255.0)));
            }
        }
}

const char* const kInWaterMeaning =
    "piers and rocks in a river, for the wake behind them: longitude latitude height radius (degrees; m, the height of the water there above the ellipsoid), with ; between them";

std::string inWater(const std::vector<Standing>& things, DemCache& dem, const Projector& proj) {
    std::string out;
    for (const Standing& s : things) {
        const double level = dem.waterLevel(s.x, s.y), N = dem.undulation(s.x, s.y);
        if (!std::isfinite(level) || !std::isfinite(N)) continue;
        double lon = s.x, lat = s.y;
        if (!proj.toGeo(lon, lat)) continue;
        char t[96];
        std::snprintf(t, sizeof t, "%s%.7f %.7f %.2f %.2f", out.empty() ? "" : ";", lon, lat, level + N, s.r);
        out += t;
    }
    return out;
}

}  // namespace waterside

namespace {

constexpr double kTau = 2 * std::numbers::pi;

struct Body {
    std::string id, name;
    bool river = false;
    double share = 0;  // of its shore that has reeds
    std::vector<std::vector<Ring2>> polys;
};

struct Item { int body; std::string what, inWater; };

// Where somebody has built: streets, houses, quays.
class Built {
public:
    Built(const Workspace& ws, Sampler& s) : s_(s) {
        for (const char* n : {"built_up", "road"}) if (const int c = ws.classId(n); c >= 0) codes_.push_back(c);
    }
    bool at(double x, double y) {
        const auto key = std::pair{(long long)std::floor(x / 1000), (long long)std::floor(y / 1000)};
        auto it = blocks_.find(key);
        if (it == blocks_.end()) {
            Sampler::Window w;
            if (!s_.readClasses(key.first * 1000.0, key.second * 1000.0, key.first * 1000.0 + 1000, key.second * 1000.0 + 1000, w)) w.w = 0;
            it = blocks_.emplace(key, std::move(w)).first;
        }
        const int c = it->second.w ? int(it->second.at(x, y, -1.f)) : -1;
        return std::find(codes_.begin(), codes_.end(), c) != codes_.end();
    }
private:
    Sampler& s_;
    std::vector<int> codes_;
    std::map<std::pair<long long, long long>, Sampler::Window> blocks_;
};

double distanceTo(const std::vector<Ring2>& lines, double x, double y) {
    double best = 1e9;
    for (const Ring2& l : lines)
        for (size_t i = 1; i < l.size(); ++i) {
            const double dx = l[i][0] - l[i - 1][0], dy = l[i][1] - l[i - 1][1], n = dx * dx + dy * dy;
            const double t = n > 1e-12 ? std::clamp(((x - l[i - 1][0]) * dx + (y - l[i - 1][1]) * dy) / n, 0.0, 1.0) : 0.0;
            best = std::min(best, std::hypot(l[i - 1][0] + dx * t - x, l[i - 1][1] + dy * t - y));
        }
    return best;
}

void addTable(GltfBuilder& g, const std::vector<Item>& items, const std::vector<Body>& bodies, const std::vector<int>& rows) {
    std::vector<std::string> what, water, name;
    for (const int r : rows) {
        what.push_back(items[size_t(r)].what);
        water.push_back(items[size_t(r)].inWater);
        name.push_back(bodies[size_t(items[size_t(r)].body)].id);
    }
    const auto any = [](const std::vector<std::string>& v) { return std::any_of(v.begin(), v.end(), [](auto& s) { return !s.empty(); }); };
    json props = {{"kind", g.stringColumn(what)}, {"water_id", g.stringColumn(name)}};
    if (any(water)) props["in_water"] = g.stringColumn(water);
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", {{"id", "waterside"},
                    {"classes", {{"waterside", {{"name", "What stands in and along rivers and lakes"},
                                                {"properties", {{"kind", {{"type", "STRING"}, {"description", "reeds or rock"}}},
                                                                {"water_id", {{"type", "STRING"}, {"description", "the river or lake it belongs to (osm_id of the layer water)"}}},
                                                                {"in_water", {{"type", "STRING"}, {"description", waterside::kInWaterMeaning}}}}}}}}}}},
        {"propertyTables", json::array({{{"class", "waterside"}, {"count", rows.size()}, {"properties", props}}})}};
}

}  // namespace

int runWaterside(const WatersideOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "waterside";
    fs::remove_all(out);
    Sampler sampler(ws);
    std::vector<Body> bodies;
    std::vector<Ring2> works;
    {
        const VectorFile db(ws.db());
        db.each("water_bodies", [&](const OGRFeature* f, const OGRGeometry* g) {
            if (number(f, "draw", 1) == 0) return;
            Body b;
            b.id = text(f, "id");
            b.name = text(f, "name");
            b.river = number(f, "river", 0) == 1;
            const std::string kind = text(f, "kind");
            const double area = number(f, "area_m2", 0);
            if (!b.river && area < 400) return;  // garden ponds, fountains
            b.share = b.river ? 0.45 : kind == "reservoir" || std::isfinite(number(f, "dam_crest")) ? 0.06 : area < 60000 ? 0.6 : 0.4;
            eachPolygon(g, [&](const OGRPolygon* p) { if (auto r = ringsOf(p); !r.empty()) b.polys.push_back(std::move(r)); });
            if (!b.polys.empty()) bodies.push_back(std::move(b));
        });
        for (const char* t : {"osm_waterworks", "osm_waterworks_areas"})
            db.each(t, [&](const OGRFeature*, const OGRGeometry* g) {
                eachLine(g, [&](const OGRLineString* l) { works.push_back(pointsOf(l)); });
                eachPolygon(g, [&](const OGRPolygon* p) { for (Ring2 r : ringsOf(p)) { r.push_back(r[0]); works.push_back(std::move(r)); } });
            });
    }
    if (bodies.empty() || !sampler.hasWater()) {
        std::printf("waterside: no rivers or lakes with a known level in the workspace, layer not written\n");
        return 0;
    }
    DemCache dem(sampler);
    const Projector proj(ws);
    const models::Library lib = models::Library::load(o.assets / "waterside.json");
    const structures::Under under = structures::Under::load(ws);
    Built built(ws, sampler);
    const std::vector<int> reeds{lib.at("reed_1"), lib.at("reed_2"), lib.at("reed_3")}, cattails{lib.at("cattail_1"), lib.at("cattail_2")},
        rushes{lib.at("rush_1"), lib.at("rush_2")}, rocks{lib.at("rock_1"), lib.at("rock_2"), lib.at("rock_3"), lib.at("rock_4")};

    std::vector<Item> items;
    std::vector<models::Copy> copies;
    size_t nReeds = 0, nRocks = 0;
    std::set<std::pair<int64_t, int64_t>> grown;  // squares of 1 m with reeds: no rocks there
    auto place = [&](double x, double y, double h, double yaw, std::array<float, 3> scale, int model, int row) {
        double lon = x, lat = y;
        if (!proj.toGeo(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) return false;
        copies.push_back({lon, lat, h, models::yawTo(std::sin(yaw), std::cos(yaw)), scale, model, row});
        return true;
    };
    for (size_t bi = 0; bi < bodies.size(); ++bi) {
        const Body& b = bodies[bi];
        const int reedRow = int(items.size());
        items.push_back({int(bi), "reeds", ""});
        size_t here = 0;
        for (const auto& rings : b.polys)
            for (const Ring2& ring : rings) {
                const double turn = (ringArea(ring) > 0) == (&ring == &rings[0]) ? 1 : -1;  // the water is on the left of the ring
                double left = 0;
                for (size_t i = 0; i < ring.size(); ++i) {
                    const Pt2 a = ring[i], c = ring[(i + 1) % ring.size()];
                    const double len = std::hypot(c[0] - a[0], c[1] - a[1]);
                    if (len < 1e-6) continue;
                    const Pt2 t{(c[0] - a[0]) / len, (c[1] - a[1]) / len}, in{-t[1] * turn, t[0] * turn};
                    for (; left < len; left += o.reedSpacing) {
                        const double px = a[0] + t[0] * left, py = a[1] + t[1] * left;
                        // patches of 20 to 60 m, each of one kind, with thin places in them
                        const double patch = noise(px / 38, py / 38, 71) * 0.7 + noise(px / 11, py / 11, 72) * 0.3;
                        if (patch > 0.18 + b.share * 0.64) continue;
                        const double level = dem.waterLevel(px + in[0] * 2.5, py + in[1] * 2.5), N = dem.undulation(px, py);
                        if (!std::isfinite(level) || !std::isfinite(N)) continue;
                        const double water = level + N, kind = noise(px / 70, py / 70, 73);
                        for (int k = 0; k < 7; ++k) {  // a belt up to 4 m wide
                            const int64_t kx = int64_t(std::floor(px * 20)), ky = int64_t(std::floor(py * 20));
                            const double into = -1.4 + 0.75 * k + 0.6 * (hash(kx, ky, 80 + unsigned(k)) - 0.5), aside = o.reedSpacing * (hash(kx, ky, 90 + unsigned(k)) - 0.5);
                            const double x = px + in[0] * into + t[0] * aside, y = py + in[1] * into + t[1] * aside;
                            const double floor = dem.bed(x, y), depth = water - floor;
                            const bool wide = kind < 0.62;  // reeds and cattails go deeper than rushes
                            if (!(depth > -0.30 && depth < (wide ? 0.85 : 0.25)) || hash(kx, ky, 100 + unsigned(k)) > 0.8) continue;
                            const double gx = dem.bed(x + 1.5, y) - dem.bed(x - 1.5, y), gy = dem.bed(x, y + 1.5) - dem.bed(x, y - 1.5);
                            if (!(std::hypot(gx, gy) / 3 < 0.45)) continue;  // walls and steep banks
                            const auto f = dem.flow(x, y);
                            if (std::hypot(f[0], f[1]) > 1.12 || built.at(x, y) || !under.clear({x, y}, 1.0) || distanceTo(works, x, y) < 5) continue;
                            const double q = hash(kx, ky, 110 + unsigned(k)), size = 0.75 + 0.4 * noise(px / 9, py / 9, 74) + 0.15 * q;
                            const auto& set = kind < 0.42 ? reeds : wide ? cattails : rushes;
                            if (place(x, y, floor - 0.05, kTau * q, {float(size), float(size * (0.9 + 0.2 * hash(kx, ky, 120 + unsigned(k)))), float(size)},
                                      set[size_t(q * 7919) % set.size()], reedRow)) ++nReeds, ++here, grown.insert({int64_t(std::floor(x)), int64_t(std::floor(y))});
                        }
                    }
                    left -= len;
                }
            }
        if (!here) items.pop_back();
        if (!b.river) continue;
        for (const auto& rings : b.polys) {
            double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
            for (const Pt2& p : rings[0]) { x0 = std::min(x0, p[0]); y0 = std::min(y0, p[1]); x1 = std::max(x1, p[0]); y1 = std::max(y1, p[1]); }
            constexpr double kCell = 3.2;  // no two rocks touch: one in a cell, at most as wide as the room it has
            for (int64_t cy = int64_t(std::floor(y0 / kCell)); cy <= int64_t(std::floor(y1 / kCell)); ++cy)
                for (int64_t cx = int64_t(std::floor(x0 / kCell)); cx <= int64_t(std::floor(x1 / kCell)); ++cx) {
                    const double dice = hash(cx, cy, 11);
                    if (dice > 0.4) continue;
                    const double big = hash(cx, cy, 12), r = 0.28 + 0.95 * big * big, room = kCell / 2 - r;
                    const double x = (double(cx) + 0.5) * kCell + (hash(cx, cy, 13) * 2 - 1) * std::max(0.0, room), y = (double(cy) + 0.5) * kCell + (hash(cx, cy, 14) * 2 - 1) * std::max(0.0, room);
                    const double level = dem.waterLevel(x, y);
                    if (!std::isfinite(level) || !inRings(rings, x, y)) continue;
                    const auto f = dem.flow(x, y);
                    const double white = std::clamp(std::hypot(f[0], f[1]) - 1, 0.0, 1.0), N = dem.undulation(x, y), floor = dem.bed(x, y), depth = level + N - floor;
                    const double clumps = noise(x / 23, y / 23, 15);
                    const double chance = 0.4 * std::min(1.0, white * 2.5) * (0.35 + clumps) + (depth < 0.7 ? 0.05 : depth < 1.3 ? 0.012 : 0.0) * std::max(0.0, clumps * 2 - 0.6);
                    if (!(dice < chance) || !(depth > 0.05)) continue;
                    bool taken = false;
                    for (int64_t gy = int64_t(std::floor(y - r - 0.7)); gy <= int64_t(std::floor(y + r + 0.7)) && !taken; ++gy)
                        for (int64_t gx = int64_t(std::floor(x - r - 0.7)); gx <= int64_t(std::floor(x + r + 0.7)) && !taken; ++gx) taken = grown.contains({gx, gy});
                    if (taken) continue;
                    // as high as it takes to show: 5 to 45 cm above the water, but no tower
                    const int model = rocks[size_t(hash(cx, cy, 16) * 3.999)];
                    const double tall = lib.models[size_t(model)].height, show = 0.05 + 0.4 * hash(cx, cy, 17) * r;
                    const double sy = (depth * 0.6 + show) / tall;  // from its middle, a little above the floor, to its top
                    if (sy > 1.7 * r || distanceTo(works, x, y) < 2.5 || !under.clear({x, y}, 0.5)) continue;
                    const double grow = std::max(sy, 0.6 * r);
                    const std::string at = waterside::inWater({{x, y, r * 0.95}}, dem, proj);
                    items.push_back({int(bi), "rock", at});
                    if (place(x, y, level + N + show - tall * grow, kTau * hash(cx, cy, 18),
                              {float(r), float(grow), float(r * (0.8 + 0.4 * hash(cx, cy, 19)))}, model, int(items.size()) - 1)) ++nRocks;
                    else items.pop_back();
                }
        }
    }
    if (copies.empty()) {
        std::printf("waterside: no shore for reeds and no river bed for rocks, layer not written\n");
        return 0;
    }
    const models::Features features{"waterside", [&](GltfBuilder& g, const std::vector<int>& rows) { addTable(g, items, bodies, rows); }};
    const models::Result made = models::writeTiles(out, lib, copies, {"", o.viewScale, o.threads}, &features);
    const double rootErr = std::max(100.0, made.region.diagonalM());
    const json root = {{"boundingVolume", made.region.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"}, {"children", spatialTree(json(made.nodes), rootErr)}};
    const json extras = {{"layer", "waterside"}, {"material", "tree"}, {"reeds", nReeds}, {"rocks", nRocks}, {"triangles_per_level", made.triangles},
                         {"credits", json::array({"Reeds and river rocks: " + lib.source.value("name", std::string()) + ", " + lib.source.value("license", std::string())})}};
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));
    std::printf("waterside: %zu clumps of reeds and rushes, %zu rocks in rivers, %zu tiles, %.1fs\n", nReeds, nRocks, made.tiles, timer.seconds());
    return 0;
}

}  // namespace st
