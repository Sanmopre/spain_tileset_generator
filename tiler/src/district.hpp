// Detailed districts: parts of a town made with Blender (tools/district.py writes them into <workspace>/detail/<name>/),
// which take the place of the generated layers inside their footprint. They are only used when --detail asks for them.
#pragma once
#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

namespace st {

struct Workspace;

// Process-wide, set once from the command line: the districts in use (--detail <names>, or "all"). Empty: none, every
// layer is generated as if there were no districts.
struct Detail {
    static inline std::vector<std::string> names;
};

struct District {
    std::string name;
    std::filesystem::path dir;
    std::vector<std::vector<std::array<double, 2>>> footprints;  // the ground it covers, workspace CRS (open rings)
    std::vector<std::string> replaces;             // buildings of the workspace it contains (osm_id, else cadastre_ref)
    nlohmann::json doc;                            // district.json
};

// The districts of the workspace that are in use, by name. Throws if one that was asked for is missing or does not fit.
std::vector<District> loadDistricts(const Workspace& ws);
// What their buildings reach inside an outline (workspace CRS): the height of most of the roof and of the highest thing on it, as the
// district has them (metres above sea level, like its origin), and the share of the outline that is built.
struct Built {
    double roof = 0, top = -1e300, share = 0;
    std::array<double, 2> origin{};  // of the district
};
Built builtUnder(const std::vector<District>& districts, const std::vector<std::array<double, 2>>& outline);
// Their footprints in lon/lat.
MultiPolygon districtAreas(const Workspace& ws);

// glTF: a GLB read back into memory (the packages of the districts).
struct GlbFile {
    nlohmann::json doc;
    std::vector<uint8_t> bin;
    static GlbFile read(const std::filesystem::path& p);
    std::vector<float> floats(int accessor, int components) const;
    std::vector<uint32_t> indices(int accessor) const;
};

// What is left of a glTF material for a piece that only casts a shadow: the picture that cuts it out, if it has one. Fully
// transparent, for viewers that do not know the mark (extras.shadow_only).
nlohmann::json shadowMaterial(const nlohmann::json& m);

// Translation, rotation (quaternion x y z w) and scale of a matrix without shear (column-major). False if it mirrors
// or shears.
bool decomposeTrs(const std::array<double, 16>& m, std::array<float, 3>& t, std::array<float, 4>& r, std::array<float, 3>& s);

}  // namespace st
