// tiler furniture: OSM street furniture (street lamps, signs, bus stops, benches, bins, gates, ...) as 3D models.
//
// Input: the osm_street_furniture points of the workspace (build step osm) and osm_roads for placement.
// Models, materials and the tag -> model rules come from assets/furniture/furniture.json (tools/import_furniture.py).
//
// Placement (rule "place"):
//   free         at the node; facing OSM direction=* (degrees) or a stable pseudo-random yaw
//   face_road    front towards the nearest road (within 25 m); moved to the road side when the node is on the road
//   road_edge    traffic signs: on the side of the road the traffic drives on (workspace region.driving_side), facing the traffic
//                that drives towards the node (direction=forward/backward, oneway, else towards the nearer way end)
//   across_road  gates and lift gates: across the road at the node, stretched to the road width
// Heights come from the ellipsoidal DEM; on bridges, from the straight deck between the bridge ends (as in roads).
//
// Tiles: one level of content tiles (level 16), each under a contentless parent whose geometric error sets the view
// distance (as in roads). Models are stored once in furniture/assets/ and referenced by URI; instances use
// EXT_mesh_gpu_instancing, with EXT_instance_features + EXT_structural_metadata for per-object OSM properties.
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
#include "plots.hpp"
#include "workspace.hpp"

namespace st {

namespace {

using Pt = std::array<double, 2>;  // workspace CRS

// --- assets/furniture/furniture.json ------------------------------------------------------------------------------
struct FPrim {
    std::string material;
    size_t vertexCount = 0, indexCount = 0;
    int indexType = gl::UNSIGNED_SHORT;
    json min, max;
    std::map<std::string, size_t> offsets;
};
struct FModel {
    std::string name, file;
    size_t byteLength = 0;
    double height = 1, halfExtent = 0.5, width = 1;
    std::vector<FPrim> prims;
};
struct FRule {
    std::string kind, model, place;
    std::map<std::string, std::string> when;
    int modelIndex = -1;
};
struct Catalogue {
    fs::path dir;
    json materials, sources;
    std::vector<FModel> models;
    std::map<std::string, int> byName;
    std::vector<FRule> rules;
};

Catalogue loadCatalogue(const fs::path& dir) {
    const fs::path manifest = dir / "furniture.json";
    if (!fs::exists(manifest)) throw std::runtime_error("no " + manifest.string() + " (run tools/import_furniture.py)");
    const json j = readJsonFile(manifest);
    Catalogue c;
    c.dir = dir;
    c.materials = j.at("materials");
    c.sources = j.value("sources", json::array());
    for (auto& m : j.at("models")) {
        FModel fm;
        fm.name = m.at("name");
        fm.file = m.at("file");
        fm.byteLength = m.at("byte_length");
        fm.height = m.at("height_m");
        fm.halfExtent = m.at("half_extent_m");
        fm.width = m.at("width_m");
        for (auto& p : m.at("primitives")) {
            FPrim fp;
            fp.material = p.at("material");
            fp.vertexCount = p.at("vertex_count");
            fp.indexCount = p.at("index_count");
            fp.indexType = p.at("index_type");
            fp.min = p.at("min");
            fp.max = p.at("max");
            for (auto& [k, v] : p.at("offsets").items()) fp.offsets[k] = v.get<size_t>();
            if (!c.materials.contains(fp.material)) throw std::runtime_error("furniture.json: unknown material " + fp.material);
            fm.prims.push_back(fp);
        }
        if (!fs::exists(dir / fm.file)) throw std::runtime_error("furniture model missing: " + (dir / fm.file).string());
        c.byName[fm.name] = int(c.models.size());
        c.models.push_back(std::move(fm));
    }
    for (auto& r : j.at("rules")) {
        FRule fr;
        fr.kind = r.at("kind");
        fr.model = r.at("model").is_null() ? std::string() : r.at("model").get<std::string>();
        fr.place = r.at("place");
        if (r.contains("when"))
            for (auto& [k, v] : r.at("when").items()) fr.when[k] = v.get<std::string>();
        if (fr.model.empty()) {  // deliberately not drawn (e.g. rock shelters)
            c.rules.push_back(fr);
            continue;
        }
        auto it = c.byName.find(fr.model);
        if (it == c.byName.end()) throw std::runtime_error("furniture.json: rule uses unknown model " + fr.model);
        fr.modelIndex = it->second;
        c.rules.push_back(fr);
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
struct Instance {
    double lon, lat, h;
    float yaw, sx;  // yaw about the up axis; sx stretches the model across the road (gates)
    int model;
    uint32_t item;
};

// yaw that turns the model's front (+z) towards the horizontal direction f (east, north).
// Local frame: x east, y up, z south; R_y(yaw) * (0, 0, 1) = (sin yaw, 0, cos yaw).
float yawFacing(const Pt& f) { return float(std::atan2(f[0], -f[1])); }

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; }
    return h;
}

// Tile frame: local (x east, y up, z south) at the mean instance position (as in trees).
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
    const Vec3 c0 = toYUp(t.f.east), c1 = toYUp(t.f.up), c2 = toYUp(t.f.north * -1.0), c3 = toYUp(t.f.origin);
    t.matrix = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};
    return t;
}

json materialJson(GltfBuilder& g, const std::string& name, const json& m, const std::string& prefix, int sampler) {
    json pbr = {{"metallicFactor", m.at("metallic")}, {"roughnessFactor", m.at("roughness")}};
    const auto& c = m.at("color_linear");
    if (!m.at("texture").is_null())
        pbr["baseColorTexture"] = {{"index", g.addTexture(g.addImageUri(prefix + m.at("texture").get<std::string>()), sampler)}};
    if (c[0] != 1.0 || c[1] != 1.0 || c[2] != 1.0 || c[3] != 1.0) pbr["baseColorFactor"] = c;
    json out = {{"name", name}, {"pbrMetallicRoughness", pbr}};
    const std::string mode = m.at("alpha_mode");
    if (mode != "OPAQUE") out["alphaMode"] = mode;
    if (mode == "MASK") out["alphaCutoff"] = m.at("alpha_cutoff");
    if (m.at("double_sided").get<bool>()) out["doubleSided"] = true;
    return out;
}

std::vector<uint8_t> buildGlb(const std::vector<Instance>& inst, const std::vector<Item>& items, const Catalogue& cat,
                              const std::string& prefix) {
    const TileFrame tf = tileFrame(inst);
    GltfBuilder g;
    const int sampler = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);
    std::map<std::string, int> materials;
    auto materialFor = [&](const std::string& name) {
        auto it = materials.find(name);
        if (it != materials.end()) return it->second;
        return materials[name] = g.addMaterial(materialJson(g, name, cat.materials.at(name), prefix, sampler));
    };
    // property table rows: the items of this tile, in instance order
    std::map<uint32_t, uint32_t> row;
    std::vector<uint32_t> rows;
    for (auto& i : inst)
        if (!row.count(i.item)) { row[i.item] = uint32_t(rows.size()); rows.push_back(i.item); }

    for (size_t mi = 0; mi < cat.models.size(); ++mi) {
        std::vector<const Instance*> sel;
        for (auto& i : inst)
            if (i.model == int(mi)) sel.push_back(&i);
        if (sel.empty()) continue;
        const FModel& fm = cat.models[mi];
        const int buf = g.addExternalBuffer(prefix + fm.file, fm.byteLength);
        json prims = json::array();
        for (auto& p : fm.prims) {
            auto view = [&](const char* attr, size_t bytes, int target) {
                return g.addExternalBufferView(buf, p.offsets.at(attr), bytes, target);
            };
            const size_t n = p.vertexCount;
            const int pa = g.addAccessor(view("POSITION", n * 12, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC3", p.min, p.max);
            const int na = g.addAccessor(view("NORMAL", n * 12, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC3");
            const int ta = g.addAccessor(view("TEXCOORD_0", n * 8, gl::ARRAY_BUFFER), gl::FLOAT, n, "VEC2");
            const size_t isz = p.indexType == gl::UNSIGNED_SHORT ? 2 : 4;
            const int ia = g.addAccessor(view("indices", p.indexCount * isz, gl::ELEMENT_ARRAY_BUFFER), p.indexType,
                                         p.indexCount, "SCALAR");
            json attrs = {{"POSITION", pa}, {"NORMAL", na}};
            if (!cat.materials.at(p.material).at("texture").is_null()) attrs["TEXCOORD_0"] = ta;
            prims.push_back({{"attributes", attrs}, {"indices", ia}, {"material", materialFor(p.material)}});
        }
        const int mesh = g.addMesh({{"name", fm.name}, {"primitives", prims}});
        std::vector<float> tr, rot, sc, fid;
        for (auto* i : sel) {
            const auto p = tf.local(*i);
            tr.insert(tr.end(), p.begin(), p.end());
            rot.insert(rot.end(), {0.f, std::sin(i->yaw / 2), 0.f, std::cos(i->yaw / 2)});
            sc.insert(sc.end(), {i->sx, 1.f, 1.f});
            fid.push_back(float(row[i->item]));
        }
        const int tra = g.addAccessor(g.addBufferView(tr), gl::FLOAT, sel.size(), "VEC3");
        const int ra = g.addAccessor(g.addBufferView(rot), gl::FLOAT, sel.size(), "VEC4");
        const int sa = g.addAccessor(g.addBufferView(sc), gl::FLOAT, sel.size(), "VEC3");
        const int fa = g.addAccessor(g.addBufferView(fid), gl::FLOAT, sel.size(), "SCALAR");
        g.addNode({{"name", fm.name},
                   {"mesh", mesh},
                   {"matrix", tf.matrix},
                   {"extensions",
                    {{"EXT_mesh_gpu_instancing",
                      {{"attributes", {{"TRANSLATION", tra}, {"ROTATION", ra}, {"SCALE", sa}, {"_FEATURE_ID_0", fa}}}}},
                     {"EXT_instance_features",
                      {{"featureIds", json::array({{{"featureCount", rows.size()}, {"attribute", 0}, {"propertyTable", 0},
                                                    {"label", "furniture"}}})}}}}}});
    }
    g.useExtension("EXT_mesh_gpu_instancing", true);
    g.useExtension("EXT_instance_features");
    g.useExtension("EXT_structural_metadata");

    std::vector<std::string> ids, kinds, models, names, tags, places;
    for (uint32_t r : rows) {
        const Item& it = items[r];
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
                         {"model", {{"type", "STRING"}, {"description", "model drawn (furniture.json)"}}},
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
    return g.toGlb();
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
    std::vector<Instance> inst;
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
            const double minOff = hw + 0.8 + cat.models[rule->modelIndex].halfExtent * 0.5;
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
            const FModel& fm = cat.models[rule->modelIndex];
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
        inst.push_back({lon, lat, h, yawFacing(front), sx, rule->modelIndex, ii});
        ++perModel[rule->model];
    }
    if (inst.empty()) {
        std::printf("furniture: no placed objects, layer not written\n");
        return 0;
    }

    // Content tiles.
    std::map<TileId, std::vector<Instance>> tiles;
    for (auto& i : inst) tiles[tileAt(o.contentLevel, i.lon, i.lat)].push_back(i);
    fs::create_directories(out / "assets");
    fs::copy(cat.dir / "models", out / "assets" / "models", fs::copy_options::recursive);
    fs::copy(cat.dir / "textures", out / "assets" / "textures", fs::copy_options::recursive);
    if (fs::exists(cat.dir / "LICENSE.txt")) fs::copy_file(cat.dir / "LICENSE.txt", out / "assets" / "LICENSE.txt");

    std::vector<std::pair<TileId, std::vector<Instance>>> jobs(tiles.begin(), tiles.end());
    std::vector<Region> regions(jobs.size());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    parallelFor(jobs.size(), threads, [&](size_t i, unsigned) {
        const auto& [id, list] = jobs[i];
        writeFile(out / (id.path() + ".glb"), buildGlb(list, items, cat, "../../assets/"));
        Region r;
        double pad = 0;
        for (auto& x : list) {
            const FModel& fm = cat.models[x.model];
            r.addRect({x.lon, x.lat, x.lon, x.lat});
            r.addHeight(x.h - 0.5);
            r.addHeight(x.h + fm.height + 0.5);
            pad = std::max(pad, fm.halfExtent * std::max(1.0, double(x.sx)));
        }
        const double padLat = (pad + 1.0) / 111320.0 * kDeg, padLon = padLat / std::cos(r.s);
        r.w -= padLon; r.e += padLon; r.s -= padLat; r.n += padLat;
        regions[i] = r;
    });

    // Tree as in roads: placeholder root -> contentless per-tile parent (error viewError) -> content (error 0).
    Region total;
    json children = json::array();
    for (size_t i = 0; i < jobs.size(); ++i) {
        total.add(regions[i]);
        json leaf = {{"boundingVolume", regions[i].toJson()}, {"geometricError", 0.0},
                     {"content", {{"uri", jobs[i].first.path() + ".glb"}}}};
        children.push_back({{"boundingVolume", regions[i].toJson()}, {"geometricError", o.viewError},
                            {"refine", "REPLACE"}, {"children", json::array({leaf})}});
    }
    const double rootErr = std::max(100.0, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json counts = json::object();
    for (auto& [m, n] : perModel) counts[m] = n;
    json extras = {{"layer", "furniture"},
                   {"material", "furniture"},
                   {"objects", inst.size()},
                   {"models", counts},
                   {"content_level", o.contentLevel},
                   {"view_error", o.viewError},
                   {"credits", json::array({"Street furniture models: Poly Haven (polyhaven.com), CC0 1.0; others procedural"})}};
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));

    std::printf("furniture: %zu objects of %zu OSM nodes in %zu tiles;", inst.size(), items.size(), jobs.size());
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
