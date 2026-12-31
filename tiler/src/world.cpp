// tiler world: one root tileset.json that loads several area tilesets (high- and low-resolution) as one.
//
// Each area stays its own folder with its own tileset.json (built and rebuilt on its own); the world file only
// references them as external tilesets, with relative URIs, so the folders must keep their relative positions.
// Areas must not overlap: a low-resolution background has the high-resolution areas cut out of its terrain
// (`terrain --exclude`), and those areas keep only the inside of the same polygons (`terrain --clip`).
#include <algorithm>
#include <cstdio>

#include "commands.hpp"
#include "common.hpp"
#include "materials.hpp"
#include "query.hpp"

namespace st {

int runWorld(const WorldOptions& o) {
    const fs::path out = fs::absolute(o.out);
    fs::create_directories(out);
    Region total;
    double maxErr = 0;
    json children = json::array(), areas = json::array(), buildings = json::array(), animals = json::array();
    for (const auto& dir : o.tilesets) {
        const fs::path p = fs::absolute(fs::is_directory(dir) ? dir / "tileset.json" : dir);
        if (!fs::exists(p)) throw std::runtime_error("no tileset.json at " + p.string());
        const json t = readJsonFile(p);
        const Region r = Region::fromJson(t["root"]["boundingVolume"]);
        const double ge = t["geometricError"].get<double>();
        const std::string uri = fs::relative(p, out).generic_string();
        total.add(r);
        maxErr = std::max(maxErr, ge);
        children.push_back({{"boundingVolume", r.toJson()}, {"geometricError", ge}, {"content", {{"uri", uri}}}});
        const json about = t["asset"].value("extras", json::object()).value("digital_twin", json::object());
        const json layers = about.value("layers", json::array());
        for (const json& b : about.value("buildings", json::array()))
            buildings.push_back(fs::relative(p.parent_path() / b.get<std::string>(), out).generic_string());
        for (const json& b : about.value("animals", json::array()))
            animals.push_back(fs::relative(p.parent_path() / b.get<std::string>(), out).generic_string());
        areas.push_back({{"name", p.parent_path().filename().string()}, {"uri", uri}, {"layers", layers}});
        std::printf("world: %-40s %s, geometric error %.0f m\n", uri.c_str(), layers.dump().c_str(), ge);
    }
    // each horizon goes over the other areas: only one may have one
    const auto rings = std::count_if(areas.begin(), areas.end(), [](const json& a) {
        return std::any_of(a["layers"].begin(), a["layers"].end(), [](const json& l) { return l == "horizon"; }); });
    if (rings > 1 || (rings == 1 && areas.size() > 1))
        std::printf("world: %d of %zu areas have land around them (layer horizon). It must leave out the other areas "
                    "(tiler horizon and horizon_water --exclude), and only one area should have it\n", static_cast<int>(rings), areas.size());
    if (children.empty()) throw std::runtime_error("no area tilesets given");
    // The root has no content: its error must not be below anything under it (cesium-native would treat it as a
    // "nothing here" placeholder), so it takes the largest area error, doubled at the top level.
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", maxErr}, {"refine", "ADD"}, {"children", children}};
    json extras = {{"digital_twin", {{"world", true}, {"areas", areas}}}};
    if (!buildings.empty()) extras["digital_twin"]["buildings"] = buildings;
    if (!animals.empty()) extras["digital_twin"]["animals"] = animals;
    // The physical material catalogue and the land-cover classes, as an area's assemble writes them: clients that
    // load the world file (sensor simulations) find them next to it. The classes are the workspace contract
    // (classes.yaml), the same for every area: the first area's copy is taken.
    writeJson(out / "materials.json", materials::catalogueDocument(), 1);
    extras["digital_twin"]["materials"] = "materials.json";
    for (const auto& dir : o.tilesets) {
        const fs::path classes = fs::absolute(fs::is_directory(dir) ? dir : fs::path(dir).parent_path()) / "landcover_classes.json";
        if (fs::exists(classes)) {
            writeJson(out / "landcover_classes.json", readJsonFile(classes), 1);
            extras["digital_twin"]["landcover_classes"] = "landcover_classes.json";
            break;
        }
    }
    // the query layers of the areas (query.hpp), as one
    json queries = json::array();
    for (const auto& dir : o.tilesets) {
        const fs::path q = fs::absolute(fs::is_directory(dir) ? dir : fs::path(dir).parent_path()) / "query" / "index.json";
        if (fs::exists(q)) queries.push_back(fs::relative(q, out / "query").generic_string());
    }
    if (!queries.empty()) writeJson(out / "query" / "index.json", {{"format", "terrain-query"}, {"version", query::kQueryVersion}, {"areas", queries}}, 1);
    writeJson(out / "tileset.json", tilesetDoc(root, maxErr * 2, extras), 1);
    std::printf("world: wrote %s (%zu areas)\n", (out / "tileset.json").string().c_str(), children.size());
    return 0;
}

int runMaterials(const MaterialsOptions& o) {
    for (const auto& dir : o.dirs) {
        const fs::path out = fs::absolute(dir);
        if (!fs::is_directory(out)) throw std::runtime_error("not a directory: " + out.string());
        writeJson(out / "materials.json", materials::catalogueDocument(), 1);
        std::printf("materials: wrote %s\n", (out / "materials.json").string().c_str());
    }
    return 0;
}

}  // namespace st

namespace st {

int runRegroup(const RegroupOptions& o) {
    for (const auto& arg : o.tilesets) {
        const fs::path p = fs::is_directory(arg) ? arg / "tileset.json" : arg;
        json t = readJsonFile(p);
        json& root = t.at("root");
        // undo an earlier grouping first, so the tree always follows the current rules
        std::vector<json> flat = flattenSpatialGroups(root.value("children", json::array()));
        const size_t before = flat.size();
        root["children"] = spatialTree(std::move(flat), root.at("geometricError").get<double>());
        writeJson(p, t, 1);
        std::printf("%s: %zu tiles -> quadtree\n", p.string().c_str(), before);
    }
    return 0;
}

}  // namespace st
