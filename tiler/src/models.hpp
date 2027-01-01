// The shared set of models (assets/models from tools/make_model_assets.py, assets/trees from tools/make_tree_assets.py): each has
// three levels of detail, 0 close, 1, and 2 far. They are stored once per layer (<layer>/assets/) and instanced
// (EXT_mesh_gpu_instancing). writeTiles draws a list of copies with all three levels, refine REPLACE.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "common.hpp"
#include "gltf.hpp"

namespace st::models {

struct Prim {
    std::string material;
    size_t vertices = 0, indices = 0;
    int indexType = gl::UNSIGNED_SHORT;
    json min, max;
    std::map<std::string, size_t> at;  // attribute (and "indices") -> byte offset
};
struct Level {
    std::string file;
    size_t bytes = 0;
    std::vector<Prim> prims;
    size_t triangles() const;
};
struct Model {
    std::string name, group;
    std::vector<std::string> species;  // trees: the scientific names it stands for ("quercus", "quercus ilex")
    double share = 1, height = 1, extent = 0.5, width = 1;  // m; extent: how far it reaches from its origin
    std::array<Level, 3> levels;
    json motion;   // how all of it moves (docs/guide/moving.md): [kind, numbers...], or null
    json foliage;  // for `tiler query`: [x, z, base, bottom, top, radius, trunk, shape], or null
    double size() const { return std::max(height, 2 * extent); }
};
struct Library {
    fs::path dir;
    json materials, source;
    std::vector<Model> models;
    std::map<std::string, int> byName;
    static Library load(const fs::path& manifest);
    int at(const std::string& name) const;  // throws when there is no such model
    bool has(const std::string& name) const { return byName.contains(name); }
    // geometry and pictures of these models -> <layer>/assets
    void copyTo(const fs::path& assets, const std::set<int>& used) const;
};

// A copy: front +z turned by q (x east, y up, z south), scaled along its own axes.
struct Copy {
    double lon = 0, lat = 0, h = 0;
    std::array<float, 4> q{0, 0, 0, 1};
    std::array<float, 3> s{1, 1, 1};
    int model = 0;
    int row = 0;  // of the property table: whatever the caller counts
};
std::array<float, 4> yawTo(double east, double north);           // front towards a horizontal direction
std::array<float, 4> basis(const Vec3& x, const Vec3& y, const Vec3& z);  // unit axes of the model in (east, up, south)

enum class Shadows { None, Own, NextLevel };  // NextLevel: the lighter level casts them (extras.shadow_stand_in, shadow_only)
// Writes the property table of a tile: rows of the caller, in the order of the feature ids.
struct Features {
    std::string label;
    std::function<void(GltfBuilder&, const std::vector<int>& rows)> table;
};
// One tile. prefix: from the tile to <layer>/assets/.
// extras.motion and extras.motion_values of a glTF material (docs/guide/moving.md). motion: [kind, numbers...]
void setMotion(json& material, const json& motion);
// distant: a tile that is only seen from some 400 m on; the trees' materials are then called <name>_distant.
std::vector<uint8_t> glb(const Library& lib, const std::vector<Copy>& list, int level, const std::string& prefix, Shadows shadows,
                         const Features* features = nullptr, bool distant = false);
Region region(const Library& lib, const std::vector<Copy>& list);

struct Options {
    std::string folder;      // under the layer's folder, for the tiles ("" or "models/")
    double viewScale = 1;    // multiplies the distance from which things are seen at all
    unsigned threads = 0;
};
struct Result {
    std::vector<json> nodes;  // of the tileset
    Region region;
    size_t tiles = 0;
    std::array<size_t, 3> triangles{};  // of all copies at each level
};
// All copies, at levels that change with the size of the model: close up to ~10 times its size, the middle one to ~35 times, and
// nothing beyond ~100 times (writeTiles has the table).
// Also copies the assets that are used.
Result writeTiles(const fs::path& layer, const Library& lib, const std::vector<Copy>& copies, const Options& o, const Features* features = nullptr);

}  // namespace st::models
