// tiler furniture: OSM street furniture (street lamps, signs, bus stops, benches, bins, gates, ...) as 3D models.
//
// Input: the osm_street_furniture points of the workspace (build step osm) and osm_roads for placement.
// Models: assets/models (tools/make_model_assets.py); the rules tag -> model are in assets/models/furniture.json.
//
// Placement (rule "place"):
//   free         at the node; facing OSM direction=* (degrees) or a stable pseudo-random yaw
//   face_road    front towards the nearest road (within 25 m); moved to the road side when the node is on the road
//   road_edge    traffic signs: on the side of the road the traffic drives on (workspace region.driving_side), facing the traffic
//                that drives towards the node (direction=forward/backward, oneway, else towards the nearer way end)
//   across_road  gates and lift gates: across the road at the node, stretched to the road width
// Heights come from the ellipsoidal DEM; on bridges, from the straight deck between the bridge ends (as in roads).
//
// Tiles: the three levels of detail of the models by distance (models::writeTiles), instanced, with EXT_instance_features +
// EXT_structural_metadata for per-object OSM properties.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <unordered_map>

#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "models.hpp"
#include "plots.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // workspace CRS

// --- rules ---------------------------------------------------------------------------------------------------------
struct FRule {
    std::string kind, model, place;
    std::map<std::string, std::string> when;
    int modelIndex = -1;
};
struct Catalogue {
    models::Library lib;
    std::vector<FRule> rules;
};

Catalogue loadCatalogue(const fs::path& dir) {
    Catalogue c{models::Library::load(dir / "models.json"), {}};
    const json rules = readJsonFile(dir / "furniture.json");
    for (const json& r : rules.at("rules")) {
        FRule fr;
        fr.kind = r.at("kind");
        fr.place = r.at("place");
        if (r.contains("when")) fr.when = r["when"].get<std::map<std::string, std::string>>();
        if (!r.at("model").is_null()) {  // null: deliberately not drawn (e.g. rock shelters)
            fr.model = r["model"];
            fr.modelIndex = c.lib.at(fr.model);
        }
        c.rules.push_back(std::move(fr));
    }
    return c;
}

const FRule* matchRule(const Catalogue& c, const std::string& kind, const json& tags) {
    for (auto& r : c.rules) {
        if (r.kind != kind) continue;
        bool ok = true;
        for (auto& [k, v] : r.when)
            if (!tags.contains(k) || tags[k] != v) { ok = false; break; }
        if (ok) return &r;
    }
    return nullptr;
}

// --- roads for placement -------------------------------------------------------------------------------------------
struct Way {
    std::vector<Pt> line;
    std::vector<double> chain;  // distance along the line at each vertex
    double width = 4;
    bool bridge = false, oneway = false;
    std::string osmId;
};
struct Nearest {
    const Way* way = nullptr;
    double dist = 1e18, along = 0;  // signed distance (left > 0) and position along the way
    Pt q{}, t{};                     // closest point and unit direction of the way there
};

// Nearest way segment to a point, looked up in a grid of segments. Only ways within kReach matter: every placement
// rule needs the way within 25 m (the bridge-deck test within half the width + 1.5 m, at most 21.5 m), so a point with
// no way that close gets none, as a far way gave "free" before. A brute-force scan of every segment per object took
// hours in dense areas (~140k objects x 1.3M segments). Ties go to the lowest (way, segment) index, the one
// the scan in way order found first.
class WayIndex {
public:
    static constexpr double kReach = 30.0;  // m; also the cell size

    explicit WayIndex(const std::vector<Way>& ways) : ways_(ways) {
        for (uint32_t w = 0; w < ways.size(); ++w)
            for (uint32_t i = 0; i + 1 < ways[w].line.size(); ++i) {
                const Pt a = ways[w].line[i], b = ways[w].line[i + 1];
                const int64_t x0 = cell(std::min(a[0], b[0])), x1 = cell(std::max(a[0], b[0]));
                const int64_t y0 = cell(std::min(a[1], b[1])), y1 = cell(std::max(a[1], b[1]));
                for (int64_t x = x0; x <= x1; ++x)
                    for (int64_t y = y0; y <= y1; ++y) cells_[key(x, y)].push_back({w, i});
            }
    }

    Nearest nearest(const Pt& p) const {
        Nearest best;
        double bestAbs = 1e18;
        uint64_t bestRank = UINT64_MAX;
        for (int64_t x = cell(p[0] - kReach); x <= cell(p[0] + kReach); ++x)
            for (int64_t y = cell(p[1] - kReach); y <= cell(p[1] + kReach); ++y) {
                const auto it = cells_.find(key(x, y));
                if (it == cells_.end()) continue;
                for (const auto& [wi, i] : it->second) {
                    const Way& w = ways_[wi];
                    const Pt a = w.line[i], b = w.line[i + 1];
                    const double dx = b[0] - a[0], dy = b[1] - a[1], len2 = dx * dx + dy * dy;
                    if (len2 < 1e-9) continue;
                    const double s = std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / len2, 0.0, 1.0);
                    const Pt q{a[0] + s * dx, a[1] + s * dy};
                    const double d = std::hypot(p[0] - q[0], p[1] - q[1]);
                    const uint64_t rank = (uint64_t(wi) << 32) | i;
                    if (d > kReach || d > bestAbs || (d == bestAbs && rank >= bestRank)) continue;
                    bestAbs = d;
                    bestRank = rank;
                    const double len = std::sqrt(len2);
                    const Pt t{dx / len, dy / len};
                    const double side = t[0] * (p[1] - q[1]) - t[1] * (p[0] - q[0]);  // > 0: left of the way
                    best = {&w, side >= 0 ? d : -d, w.chain[i] + s * len, q, t};
                }
            }
        return best;
    }

private:
    struct Seg { uint32_t way, i; };
    static int64_t cell(double v) { return int64_t(std::floor(v / kReach)); }
    static uint64_t key(int64_t x, int64_t y) { return (uint64_t(uint32_t(int32_t(x))) << 32) | uint32_t(int32_t(y)); }
    const std::vector<Way>& ways_;
    std::unordered_map<uint64_t, std::vector<Seg>> cells_;
};

// --- instances --------------------------------------------------------------------------------------------------
struct Item {  // one OSM object
    std::string osmId, kind, name, tags, model, place;
    bool placed = false;
};
uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; }
    return h;
}

// Property table of a tile: one row per OSM object.
void addTable(GltfBuilder& g, const std::vector<Item>& items, const std::vector<int>& rows) {
    std::vector<std::string> ids, kinds, models, names, tags, places;
    for (int r : rows) {
        const Item& it = items[size_t(r)];
        ids.push_back(it.osmId);
        kinds.push_back(it.kind);
        models.push_back(it.model);
        names.push_back(it.name);
        tags.push_back(it.tags);
        places.push_back(it.place);
    }
    json schema = {{"id", "furniture"},
                   {"classes",
                    {{"furniture",
                      {{"name", "Street furniture"},
                       {"properties",
                        {{"osm_id", {{"type", "STRING"}}},
                         {"kind", {{"type", "STRING"}, {"description", "first matching OSM key=value, e.g. highway=street_lamp"}}},
                         {"model", {{"type", "STRING"}, {"description", "model drawn (assets/models)"}}},
                         {"placement", {{"type", "STRING"}, {"description", "free, face_road, road_edge or across_road"}}},
                         {"name", {{"type", "STRING"}}},
                         {"tags", {{"type", "STRING"}, {"description", "all OSM tags of the node, as JSON"}}}}}}}}}};
    json props = {{"osm_id", g.stringColumn(ids)},   {"kind", g.stringColumn(kinds)},
                  {"model", g.stringColumn(models)}, {"placement", g.stringColumn(places)},
                  {"tags", g.stringColumn(tags)}};
    if (std::any_of(names.begin(), names.end(), [](const std::string& s) { return !s.empty(); }))
        props["name"] = g.stringColumn(names);
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", schema},
        {"propertyTables", json::array({{{"class", "furniture"}, {"count", rows.size()}, {"properties", props}}})}};
}

std::string text(OGRFeature* f, const char* name) {
    const int i = f->GetFieldIndex(name);
    return i >= 0 && f->IsFieldSetAndNotNull(i) ? std::string(f->GetFieldAsString(i)) : std::string();
}

}  // namespace

int runFurniture(const FurnitureOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "furniture";
    fs::remove_all(out);
    const Catalogue cat = loadCatalogue(o.assets);

    // Read the furniture nodes and the roads.
    std::vector<Item> items;
    std::vector<Pt> points;
    std::vector<Way> ways;
    {
        GDALDataset* db = GDALDataset::FromHandle(
            GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* layer = db->GetLayerByName("osm_street_furniture");
        if (!layer) {
            GDALClose(db);
            std::printf("furniture: no osm_street_furniture layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "furniture");
        const plots::KeepOut taken = plots::KeepOut::load(ws, 0.3);
        for (auto& f : *layer) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom || wkbFlatten(geom->getGeometryType()) != wkbPoint) continue;
            if (replaced.covers({geom->toPoint()->getX(), geom->toPoint()->getY()})) continue;
            if (taken.covers({geom->toPoint()->getX(), geom->toPoint()->getY()})) continue;  // a wall or a pool is there
            Item it;
            it.osmId = text(f.get(), "osm_id");
            it.kind = text(f.get(), "kind");
            it.name = text(f.get(), "name");
            it.tags = text(f.get(), "tags");
            items.push_back(std::move(it));
            points.push_back({geom->toPoint()->getX(), geom->toPoint()->getY()});
        }
        OGRLayer* rl = db->GetLayerByName("road_segments");  // the curated streets, as the roads layer draws them
        if (!rl) rl = db->GetLayerByName("osm_roads");
        if (rl)
            for (auto& f : *rl) {
                OGRGeometry* geom = f->GetGeometryRef();
                if (!geom || wkbFlatten(geom->getGeometryType()) != wkbLineString) continue;
                if (!text(f.get(), "tunnel").empty()) continue;
                Way w;
                w.osmId = text(f.get(), "osm_id");
                const int wi = f->GetFieldIndex("width");
                w.width = wi >= 0 && f->IsFieldSetAndNotNull(wi) ? std::clamp(f->GetFieldAsDouble(wi), 1.5, 40.0) : 4.0;
                w.bridge = !text(f.get(), "bridge").empty();
                const std::string ow = text(f.get(), "oneway");
                w.oneway = ow == "yes" || ow == "1" || ow == "true";
                const OGRLineString* ls = geom->toLineString();
                double c = 0;
                for (int i = 0; i < ls->getNumPoints(); ++i) {
                    const Pt p{ls->getX(i), ls->getY(i)};
                    if (!w.line.empty()) c += std::hypot(p[0] - w.line.back()[0], p[1] - w.line.back()[1]);
                    w.line.push_back(p);
                    w.chain.push_back(c);
                }
                if (w.line.size() >= 2) ways.push_back(std::move(w));
            }
        GDALClose(db);
    }

    // Place every node that has a model.
    Sampler sampler(ws);
    DemCache dem(sampler);
    Projector proj(ws);
    const WayIndex wayIndex(ways);
    std::vector<models::Copy> inst;
    std::map<std::string, size_t> perModel;
    std::map<std::string, size_t> skipped;  // kinds without a model
    size_t outside = 0, notDrawn = 0;
    for (uint32_t ii = 0; ii < items.size(); ++ii) {
        Item& it = items[ii];
        json tags = json::parse(it.tags.empty() ? "{}" : it.tags, nullptr, false);
        if (tags.is_discarded()) tags = json::object();
        const FRule* rule = matchRule(cat, it.kind, tags);
        if (!rule) {
            if (it.kind != "highway=crossing") ++skipped[it.kind];  // crossings: zebra paint in the roads layer
            continue;
        }
        if (rule->modelIndex < 0) { ++notDrawn; continue; }
        const Pt p0 = points[ii];
        const Nearest nr = wayIndex.nearest(p0);
        const double hw = nr.way ? nr.way->width / 2 : 0;
        const Pt left = {-nr.t[1], nr.t[0]};
        const std::string dirTag = tags.value("direction", std::string());
        char* endp = nullptr;
        const double dirDeg = dirTag.empty() ? NAN : std::strtod(dirTag.c_str(), &endp);
        const bool dirNumeric = !dirTag.empty() && endp && *endp == '\0';
        const double hashYaw = double(fnv1a(it.osmId) % 3600) / 3600.0 * 2 * std::numbers::pi;

        Pt p = p0, front = {std::sin(hashYaw), std::cos(hashYaw)};
        float sx = 1.f;
        bool onRoad = false;
        std::string place = rule->place;
        const double absd = std::abs(nr.dist);
        if (place == "across_road" && !(nr.way && absd < 8.0)) place = "free";
        if (place == "road_edge" && !(nr.way && absd < 20.0)) place = "free";
        if (place == "face_road" && !(nr.way && absd < 25.0)) place = "free";

        if (place == "free") {
            if (dirNumeric) front = {std::sin(dirDeg * kDeg), std::cos(dirDeg * kDeg)};
        } else if (place == "face_road") {
            const double side = nr.dist >= 0 ? 1.0 : -1.0;
            const double minOff = hw + 0.8 + cat.lib.models[size_t(rule->modelIndex)].extent * 0.5;
            if (absd < minOff) p = {nr.q[0] + side * left[0] * minOff, nr.q[1] + side * left[1] * minOff};
            front = {-side * left[0], -side * left[1]};
        } else if (place == "road_edge") {
            // direction of the traffic the sign is for
            double s = 1.0;
            if (dirTag == "forward" || nr.way->oneway) s = 1.0;
            else if (dirTag == "backward") s = -1.0;
            else if (dirNumeric) {  // bearing of the traffic: pick the way direction closest to it
                s = (std::sin(dirDeg * kDeg) * nr.t[0] + std::cos(dirDeg * kDeg) * nr.t[1]) >= 0 ? 1.0 : -1.0;
            } else {
                const double len = nr.way->chain.back();
                s = nr.along > len / 2 ? 1.0 : -1.0;  // towards the nearer end (the junction)
            }
            const Pt travel = {s * nr.t[0], s * nr.t[1]};
            // the traffic's side of the road: its right, or its left where traffic drives on the left
            const Pt side = ws.region.leftHandTraffic() ? Pt{-travel[1], travel[0]} : Pt{travel[1], -travel[0]};
            const double off = hw + 0.6;
            p = {nr.q[0] + side[0] * off, nr.q[1] + side[1] * off};
            front = {-travel[0], -travel[1]};
        } else if (place == "across_road") {
            const models::Model& fm = cat.lib.models[size_t(rule->modelIndex)];
            const double span = 2 * hw + 0.6;
            onRoad = true;
            if (rule->model == "lift_gate") {
                // post on the right of the way direction, arm (model +x) across to the left
                p = {nr.q[0] - left[0] * (hw + 0.4), nr.q[1] - left[1] * (hw + 0.4)};
                sx = float(std::clamp(span / 5.0, 0.4, 3.0));
            } else {
                p = nr.q;
                sx = float(std::clamp(span / std::max(1.0, fm.width), 0.5, 3.0));
            }
            front = nr.t;  // model +x = left of front = across the road
        }

        double h = dem.ell(p[0], p[1]);
        // on a bridge deck: straight line between the heights at the bridge ends (as roads.cpp)
        if (nr.way && nr.way->bridge && absd < hw + 1.5) {
            const auto& L = nr.way->line;
            const double h0 = dem.ell(L.front()[0], L.front()[1]), h1 = dem.ell(L.back()[0], L.back()[1]);
            const double len = nr.way->chain.back();
            if (std::isfinite(h0) && std::isfinite(h1) && len > 0) {
                h = h0 + (h1 - h0) * nr.along / len;
                onRoad = true;
            }
        }
        if (!std::isfinite(h)) { ++outside; continue; }
        if (onRoad) h += o.surfaceOffset;
        double lon = p[0], lat = p[1];
        if (!proj.toGeo(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) { ++outside; continue; }
        it.model = rule->model;
        it.place = place;
        it.placed = true;
        inst.push_back({lon, lat, h, models::yawTo(front[0], front[1]), {sx, 1.f, 1.f}, rule->modelIndex, int(ii)});
        ++perModel[rule->model];
    }
    if (inst.empty()) {
        std::printf("furniture: no placed objects (%zu mapped, %zu without a model, %zu outside the AOI), layer not written\n", items.size(), skipped.size(), outside);
        return 0;
    }

    const models::Features features{"furniture", [&](GltfBuilder& g, const std::vector<int>& rows) { addTable(g, items, rows); }};
    const models::Result made = models::writeTiles(out, cat.lib, inst, {"", o.viewError / 20.0, o.threads}, &features);
    const double rootErr = std::max(100.0, made.region.diagonalM());
    json root = {{"boundingVolume", made.region.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(json(made.nodes), rootErr)}};
    json counts = json::object();
    for (auto& [m, n] : perModel) counts[m] = n;
    json extras = {{"layer", "furniture"},
                   {"material", "furniture"},
                   {"objects", inst.size()},
                   {"models", counts},
                   {"triangles_per_level", made.triangles},
                   {"view_error", o.viewError},
                   {"credits", json::array({"Street furniture models: " + cat.lib.source.value("name", std::string()) + ", " + cat.lib.source.value("license", std::string())})}};
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));

    std::printf("furniture: %zu objects of %zu OSM nodes in %zu tiles;", inst.size(), items.size(), made.tiles);
    for (auto& [m, n] : perModel) std::printf(" %s %zu;", m.c_str(), n);
    if (!skipped.empty()) {
        std::printf(" no model:");
        for (auto& [k, n] : skipped) std::printf(" %s %zu;", k.c_str(), n);
    }
    if (notDrawn) std::printf(" %zu not drawn by rule;", notDrawn);
    if (outside) std::printf(" %zu outside the AOI;", outside);
    std::printf(" %.1fs\n", timer.seconds());
    return 0;
}

}  // namespace st
