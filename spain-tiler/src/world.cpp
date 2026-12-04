// spain-tiler world: one root tileset.json that loads several area tilesets (high- and low-resolution) as one.
//
// Each area stays its own folder with its own tileset.json (built and rebuilt on its own); the world file only
// references them as external tilesets, with relative URIs, so the folders must keep their relative positions.
// Areas must not overlap: a low-resolution background has the high-resolution areas cut out of its terrain
// (`terrain --exclude`), and those areas keep only the inside of the same polygons (`terrain --clip`).
#include <cstdio>

#include "commands.hpp"
#include "common.hpp"

namespace st {

int runWorld(const WorldOptions& o) {
    const fs::path out = fs::absolute(o.out);
    fs::create_directories(out);
    Region total;
    double maxErr = 0;
    json children = json::array(), areas = json::array();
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
        const json layers = t["asset"].value("extras", json::object()).value("spain_digital_twin", json::object())
                                .value("layers", json::array());
        areas.push_back({{"name", p.parent_path().filename().string()}, {"uri", uri}, {"layers", layers}});
        std::printf("world: %-40s %s, geometric error %.0f m\n", uri.c_str(), layers.dump().c_str(), ge);
    }
    if (children.empty()) throw std::runtime_error("no area tilesets given");
    // The root has no content: its error must not be below anything under it (cesium-native would treat it as a
    // "nothing here" placeholder), so it takes the largest area error, doubled at the top level.
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", maxErr}, {"refine", "ADD"}, {"children", children}};
    json extras = {{"spain_digital_twin", {{"world", true}, {"areas", areas}}}};
    writeJson(out / "tileset.json", tilesetDoc(root, maxErr * 2, extras), 1);
    std::printf("world: wrote %s (%zu areas)\n", (out / "tileset.json").string().c_str(), children.size());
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
