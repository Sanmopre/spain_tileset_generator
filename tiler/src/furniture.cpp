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
// Lamps: where the map has none, rows of them along the streets of towns (street_lighting.hpp). Every lamp, mapped or not, also
// gets a light point in coarse tiles, seen from about 20 km (lights.hpp).
//
// Tiles: the three levels of detail of the models by distance (models::writeTiles), instanced, with EXT_instance_features +
// EXT_structural_metadata for per-object OSM properties.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <unordered_map>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "lettering.hpp"
#include "models.hpp"
#include "plots.hpp"
#include "street_lighting.hpp"
#include "vectors.hpp"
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
    std::string osmId, highway;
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
    bool placed = false, listed = false;  // listed: by the city, which has measured where it stands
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
                         {"placement", {{"type", "STRING"}, {"description", "free, face_road, road_edge or across_road; listed: as the city has measured it; street: a lamp in a row along its street, not in OSM"}}},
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
    std::vector<lighting::Street> streets;
    lighting::Walls walls;
    std::vector<Pt> trees;
    std::vector<Pt> posts;                     // of motorway signs, and what stands in stations
    std::vector<Pt> otherLamps;
    std::vector<std::vector<Pt>> rails;
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "furniture");
    const plots::KeepOut taken = plots::KeepOut::load(ws, 0.3);
    {
        const VectorFile db(ws.db());
        if (!db) throw std::runtime_error("cannot open " + ws.db().string());
        OGRLayer* layer = db.table("osm_street_furniture");
        if (!layer) {
            std::printf("furniture: no osm_street_furniture layer (re-run the fetcher's build step osm), layer not written\n");
            return 0;
        }
        for (auto& f : *layer) {
            OGRGeometry* geom = f->GetGeometryRef();
            if (!geom || wkbFlatten(geom->getGeometryType()) != wkbPoint) continue;
            if (replaced.covers({geom->toPoint()->getX(), geom->toPoint()->getY()})) continue;
            if (taken.covers({geom->toPoint()->getX(), geom->toPoint()->getY()})) continue;  // a wall or a pool is there
            const std::string listed = text(f.get(), "listed");
            if (listed == "twice") continue;  // the city has listed it too, and knows better where it stands
            Item it;
            it.osmId = text(f.get(), "osm_id");
            it.kind = text(f.get(), "kind");
            it.name = text(f.get(), "name");
            it.tags = text(f.get(), "tags");
            it.listed = listed == "city";
            items.push_back(std::move(it));
            points.push_back({geom->toPoint()->getX(), geom->toPoint()->getY()});
        }
        OGRLayer* rl = db.table("road_segments", "osm_roads");  // the curated streets, as the roads layer draws them
        if (rl)
            for (auto& f : *rl) {
                OGRGeometry* geom = f->GetGeometryRef();
                if (!geom || wkbFlatten(geom->getGeometryType()) != wkbLineString) continue;
                if (!text(f.get(), "tunnel").empty()) continue;
                Way w;
                w.osmId = text(f.get(), "osm_id");
                w.highway = text(f.get(), "highway");
                w.width = std::clamp(number(f.get(), "width", 4), 1.5, 40.0);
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
                if (w.line.size() < 2) continue;
                lighting::Street street{w.osmId, text(f.get(), "name"), text(f.get(), "highway"), "", w.line, w.width, w.oneway, w.bridge};
                const json tags = json::parse(text(f.get(), "tags"), nullptr, false);
                if (tags.is_object()) street.service = tags.value("service", std::string());
                streets.push_back(std::move(street));
                ways.push_back(std::move(w));
            }
        if (o.streetLamps) {
            db.each("osm_buildings", [&](const OGRFeature*, const OGRGeometry* g) {
                eachPolygon(g, [&](const OGRPolygon* poly) {
                    std::vector<Ring2> rings;
                    for (const OGRLinearRing* r : *poly) {
                        rings.emplace_back();
                        for (int i = 0; i + 1 < r->getNumPoints(); ++i) rings.back().push_back({r->getX(i), r->getY(i)});
                    }
                    walls.add(rings);
                });
            });
            db.each("osm_trees", [&](const OGRFeature*, const OGRGeometry* g) {
                if (wkbFlatten(g->getGeometryType()) == wkbPoint) trees.push_back({g->toPoint()->getX(), g->toPoint()->getY()});
            });
            for (const char* table : {"motorway_objects", "station_objects"})
                db.each(table, [&](const OGRFeature* f, const OGRGeometry* g) {
                    if (wkbFlatten(g->getGeometryType()) != wkbPoint) return;
                    const Pt p{g->toPoint()->getX(), g->toPoint()->getY()};
                    const std::string kind = text(f, "kind");
                    if (kind == "motorway_lamp") otherLamps.push_back(p);
                    posts.push_back(p);
                    // The legs of a gantry, and the whole width of a sign: across the front
                    const double t = number(f, "heading", 0) * std::numbers::pi / 180;
                    double half = kind == "gantry" ? number(f, "long", 0) / 2 : 0;
                    if (kind == "sign")
                        for (const lettering::Board& b : lettering::boards(text(f, "signs"))) half = std::max(half, b.w / 2);
                    for (const double x : {-half, half})
                        if (half > 0) posts.push_back({p[0] - std::cos(t) * x, p[1] + std::sin(t) * x});
                });
            db.each("motorway_lines", [&](const OGRFeature*, const OGRGeometry* g) {
                eachLine(g, [&](const OGRLineString* l) {
                    rails.emplace_back();
                    for (int i = 0; i < l->getNumPoints(); ++i) rails.back().push_back({l->getX(i), l->getY(i)});
                });
            });
        }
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
    std::vector<lights::Lamp> lamps;
    lighting::Around around;
    // The light of the lamp `mount` at p, on ground of height h, for the street `name`
    auto light = [&](const Pt& p, const Pt& front, double h, lighting::Mount mount, const lights::Colour& colour) {
        const lighting::Mounted m = lighting::mounted(mount);
        lamps.push_back({{p[0] + front[0] * m.reach, p[1] + front[1] * m.reach, h + m.height}, 0.05, lighting::lamp(colour, m.height)});
    };
    // What the city has listed stays where it is, unless that is on the carriageway; it only has to be turned: a sign towards the
    // traffic on its side of the street, everything else towards the street.
    const int post = cat.lib.at("sign_post");
    auto placeListed = [&](uint32_t ii, const FRule& rule, const json& tags) {
        Item& it = items[ii];
        Pt p = points[ii];
        const Nearest nr = wayIndex.nearest(p);
        const double yaw = double(fnv1a(it.osmId) % 3600) / 3600.0 * 2 * std::numbers::pi;
        Pt front = {std::sin(yaw), std::cos(yaw)};
        const bool sign = it.kind == "traffic_sign" || it.kind == "highway=traffic_signals";
        if (nr.way) {
            const double side = nr.dist >= 0 ? 1.0 : -1.0, edge = nr.way->width / 2 + 0.45;
            const Pt left = {-nr.t[1], nr.t[0]};
            if (std::abs(nr.dist) < edge) p = {nr.q[0] + left[0] * side * edge, nr.q[1] + left[1] * side * edge};
            if (sign) {
                const bool right = ws.region.leftHandTraffic() ? nr.dist >= 0 : nr.dist < 0;  // of who drives along the way
                const double s = nr.way->oneway || right ? 1.0 : -1.0;
                front = {-s * nr.t[0], -s * nr.t[1]};
            } else {
                front = {-side * left[0], -side * left[1]};
            }
        }
        if (replaced.covers(p)) return;
        const double h = dem.ell(p[0], p[1]);
        double lon = p[0], lat = p[1];
        if (!std::isfinite(h) || !proj.toGeo(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) { ++outside; return; }
        auto put = [&](int model, double up, const Pt& f, float high = 1.f) { inst.push_back({lon, lat, h + up, models::yawTo(f[0], f[1]), {1.f, high, 1.f}, model, int(ii)}); };
        it.place = "listed";
        it.model = rule.model;
        if (it.kind == "traffic_sign") {
            double top = 0;
            for (const char* key : {"plates", "plates:back"}) {
                std::vector<std::string> names;
                std::string list = tags.value(key, std::string());
                for (size_t a = 0; a < list.size();) {
                    const size_t b = std::min(list.find(';', a), list.size());
                    names.push_back(list.substr(a, b - a));
                    a = b + 1;
                }
                const Pt f = std::string(key) == "plates" ? front : Pt{-front[0], -front[1]};
                double z = 2.2;  // (the height that the rules ask for over a pavement)
                for (size_t k = names.size(); k-- > 0;) {
                    const auto m = cat.lib.byName.find("plate_" + names[k]);
                    if (m == cat.lib.byName.end()) continue;
                    const double tall = cat.lib.models[size_t(m->second)].height * 2;  // (it is measured from its middle)
                    put(m->second, z + tall / 2, f);
                    ++perModel["plate_" + names[k]];
                    z += tall + 0.04;
                }
                top = std::max(top, z);
            }
            if (top < 2.3) return;
            it.model = "sign_post";
            put(post, 0, front, float(top));
        } else if (it.kind == "highway=street_lamp") {
            static const std::set<std::string> kWide = {"motorway", "trunk", "primary", "secondary", "motorway_link", "trunk_link"};
            lighting::Mount mount = tags.value("lamp_mount", std::string()) == "lantern" ? lighting::Mount::OldPost
                                    : nr.way && kWide.count(nr.way->highway) && std::abs(nr.dist) < nr.way->width / 2 + 6 ? lighting::Mount::Tall : lighting::Mount::Post;
            it.model = lighting::mounted(mount).model;
            put(cat.lib.at(it.model), 0, front);
            around.lamps.push_back(p);
            const lighting::Street* street = nr.way ? &streets[size_t(nr.way - ways.data())] : nullptr;
            lights::Colour colour = lighting::kSodium;
            if (tags.value("lamp_type", std::string()) == "led") {  // 3000 K or 4000 K, one for a whole street
                colour = lighting::colourOf(!street ? it.osmId : street->name.empty() ? street->id : street->name, street ? street->highway : "");
                if (colour == lighting::kSodium) colour = lighting::kWarm;
            }
            light(p, front, h, mount, colour);
        } else {
            put(rule.modelIndex, 0, front);
        }
        it.placed = true;
        ++perModel[it.model];
        around.things.push_back(p);
    };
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
        if (it.listed) { placeListed(ii, *rule, tags); continue; }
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
        around.things.push_back(p);
        if (it.kind == "highway=street_lamp") {
            around.lamps.push_back(p);
            const lighting::Street* street = nr.way ? &streets[size_t(nr.way - ways.data())] : nullptr;
            lights::Colour colour = lighting::colourOf(!street ? it.osmId : street->name.empty() ? street->id : street->name, street ? street->highway : "");
            const std::string bulb = tags.value("lamp_type", tags.value("light:method", std::string()));
            if (bulb.find("sodium") != std::string::npos) colour = lighting::kSodium;
            else if (bulb == "led" || bulb == "LED") colour = colour == lighting::kSodium ? lighting::kWarm : colour;
            light(p, front, h, rule->model == "street_lamp_old" ? lighting::Mount::OldPost : lighting::Mount::Post, colour);
        }
    }
    const size_t mappedLamps = lamps.size();
    if (o.streetLamps) {
        around.walls = &walls;
        around.things.insert(around.things.end(), trees.begin(), trees.end());
        around.things.insert(around.things.end(), posts.begin(), posts.end());
        around.lamps.insert(around.lamps.end(), otherLamps.begin(), otherLamps.end());
        around.fences = std::move(rails);
        around.taken = [&](const Pt& p) { return replaced.covers(p) || taken.covers(p); };
        for (const lighting::Post& post : lighting::place(streets, around)) {
            const lighting::Street& street = streets[post.street];
            const std::string model = lighting::mounted(post.mount).model;
            const Pt& p = post.foot;
            const Pt ground = {p[0] + post.front[0] * 0.5, p[1] + post.front[1] * 0.5};  // (beside a wall: not that of the building)
            double h = dem.ell(ground[0], ground[1]);
            const Way& way = ways[post.street];
            if (way.bridge) {
                const double h0 = dem.ell(way.line.front()[0], way.line.front()[1]), h1 = dem.ell(way.line.back()[0], way.line.back()[1]);
                const Nearest nr = wayIndex.nearest(ground);
                if (nr.way == &way && way.chain.back() > 0) h = h0 + (h1 - h0) * nr.along / way.chain.back() + o.surfaceOffset;
            }
            double lon = p[0], lat = p[1];
            if (!std::isfinite(h) || !proj.toGeo(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) continue;
            Item it;
            it.osmId = "along " + street.id;
            it.kind = "highway=street_lamp";
            it.name = street.name;
            it.model = model;
            it.place = "street";
            it.placed = true;
            items.push_back(std::move(it));
            inst.push_back({lon, lat, h, models::yawTo(post.front[0], post.front[1]), {1.f, 1.f, 1.f}, cat.lib.at(model), int(items.size() - 1)});
            ++perModel[model];
            light(p, post.front, h, post.mount, lighting::colourOf(street.name.empty() ? street.id : street.name, street.highway));
        }
    }
    if (inst.empty()) {
        std::printf("furniture: no placed objects (%zu mapped, %zu without a model, %zu outside the AOI), layer not written\n", items.size(), skipped.size(), outside);
        return 0;
    }

    const models::Features features{"furniture", [&](GltfBuilder& g, const std::vector<int>& rows) { addTable(g, items, rows); }};
    const models::Result made = models::writeTiles(out, cat.lib, inst, {"", o.viewError / 20.0, o.threads}, &features);
    Region total = made.region;
    json children(made.nodes);
    for (json& node : lights::writeLampTiles(ws, out, lamps, total)) children.push_back(std::move(node));
    const double rootErr = std::max(lamps.empty() ? 100.0 : 2 * lights::kLampError, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json counts = json::object();
    for (auto& [m, n] : perModel) counts[m] = n;
    json extras = {{"layer", "furniture"},
                   {"material", "furniture"},
                   {"objects", inst.size()},
                   {"models", counts},
                   {"triangles_per_level", made.triangles},
                   {"view_error", o.viewError},
                   {"street_lamps", {{"mapped", mappedLamps}, {"placed", lamps.size() - mappedLamps}}},
                   {"credits", json::array({"Street furniture models: " + cat.lib.source.value("name", std::string()) + ", " + cat.lib.source.value("license", std::string())})}};
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));

    std::printf("furniture: %zu objects in %zu tiles; %zu street lamps mapped, %zu more along streets;", inst.size(), made.tiles, mappedLamps, lamps.size() - mappedLamps);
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
