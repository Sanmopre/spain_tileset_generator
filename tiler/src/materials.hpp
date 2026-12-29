// Physical materials: one catalogue for every layer, so engines and sensor simulations can look up what a surface is
// made of (thermal emissivity, solar albedo, LiDAR reflectivity at 905 and 1550 nm, radar permittivity, friction).
//
// Every glTF material the tiler writes carries extras.surface_material (the catalogue id) plus those values; the
// assembled tileset ships the whole catalogue as materials.json. Values are typical figures for the material class
// from the remote-sensing and building-physics literature, not measurements of these objects.
#pragma once
#include <string>

#include <nlohmann/json.hpp>

namespace st::materials {

using json = nlohmann::json;

// The catalogue: {"<id>": {"description", "thermal_emissivity", ...}}.
const json& catalogue();
// The whole materials.json document (description, units of the thermal properties, catalogue), as `assemble` and
// `world` write it next to a root tileset.json.
json catalogueDocument();
// The id for a glTF material name the tiler uses ("road_asphalt", "facade_brick_apartments", "power", ...).
std::string idForMaterialName(const std::string& name);
// The id of a land-cover class name (classes.yaml): forest -> vegetation, built_up -> concrete, ...
std::string idForLandcoverClass(const std::string& cls);
// Adds extras.surface_material and the catalogue values to every material of a glTF document that has none.
void annotate(json& gltf);
// Sets extras.surface_material from a table {"<glTF material>": "<id>"} (`materials` of a district.json); names that are not in
// it keep what they have.
void nameSurfaces(json& gltf, const json& table);

}  // namespace st::materials
