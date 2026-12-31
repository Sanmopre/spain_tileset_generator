#include "materials.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace st::materials {

namespace {

struct Row {
    const char* id;
    const char* description;
    double emissivity, albedo, lidar905, lidar1550, permittivity;  // permittivity < 0: an electrical conductor
    double friction, roughness;
};

// emissivity: broadband thermal infrared (8-14 um); albedo: broadband solar reflectance; lidar: diffuse reflectance at
// the two common automotive / airborne wavelengths; permittivity: real relative permittivity at a few GHz (dry
// unless noted); friction: dry tyre / foot friction coefficient; roughness: surface roughness scale, m.
const std::vector<Row> kRows = {
    {"asphalt", "asphalt concrete road or runway pavement", 0.93, 0.10, 0.10, 0.08, 4.5, 0.75, 0.001},
    {"concrete", "concrete: pavement, bridges, poles, roofs", 0.92, 0.35, 0.32, 0.30, 6.5, 0.70, 0.001},
    {"road_paint", "retroreflective road and runway paint", 0.90, 0.60, 0.65, 0.55, 4.0, 0.55, 0.0005},
    {"stone_paving", "setts and stone paving", 0.92, 0.25, 0.30, 0.28, 6.0, 0.65, 0.005},
    {"gravel", "gravel, compacted earth tracks, railway ballast", 0.92, 0.25, 0.30, 0.30, 5.0, 0.60, 0.02},
    {"soil", "bare soil and cropland", 0.93, 0.20, 0.28, 0.32, 5.0, 0.55, 0.02},
    {"sand", "sand, beaches, dunes, cleared ground", 0.90, 0.35, 0.40, 0.42, 3.0, 0.45, 0.005},
    {"rock", "bare rock", 0.92, 0.25, 0.30, 0.30, 7.0, 0.70, 0.05},
    {"vegetation", "trees, shrubs, hedges, forest canopy", 0.97, 0.15, 0.45, 0.20, 15.0, 0.50, 0.5},
    {"grass", "grass, meadows, pasture", 0.97, 0.20, 0.45, 0.22, 12.0, 0.45, 0.05},
    {"wetland", "wetland, marsh", 0.97, 0.12, 0.25, 0.10, 30.0, 0.30, 0.1},
    {"water", "open water", 0.98, 0.06, 0.02, 0.01, 80.0, 0.05, 0.0005},
    {"falling_water", "white water that falls: spillways", 0.97, 0.60, 0.58, 0.56, 80.0, 0.05, 0.05},
    {"snow", "snow and ice", 0.99, 0.80, 0.80, 0.10, 1.6, 0.15, 0.001},
    {"brick", "brick facades", 0.93, 0.30, 0.30, 0.28, 4.5, 0.70, 0.003},
    {"stone", "stone and granite facades", 0.92, 0.30, 0.32, 0.30, 6.0, 0.70, 0.003},
    {"plaster", "rendered / painted masonry facades", 0.91, 0.55, 0.50, 0.45, 4.0, 0.65, 0.002},
    {"roof_tile", "clay roof tiles", 0.91, 0.30, 0.32, 0.30, 5.0, 0.60, 0.01},
    {"metal_sheet", "painted or galvanised metal sheet (roofs, cladding)", 0.30, 0.45, 0.40, 0.35, -1, 0.40, 0.002},
    {"painted_metal", "painted, lacquered or powder-coated metal: cars, railings, window frames, signs, shutters", 0.90, 0.35, 0.40, 0.35,
     -1, 0.40, 0.0005},
    {"steel", "structural steel: towers, masts, gantries, rails", 0.40, 0.40, 0.35, 0.30, -1, 0.40, 0.001},
    {"wire_mesh", "chain-link or welded wire fence mesh (mostly open: low effective reflectance)", 0.40, 0.15, 0.10, 0.08,
     -1, 0.40, 0.05},
    {"aluminium", "aluminium frames and conductors", 0.10, 0.65, 0.55, 0.50, -1, 0.35, 0.0005},
    {"glass", "window and insulator glass", 0.92, 0.08, 0.05, 0.04, 6.0, 0.40, 0.0001},
    {"porcelain", "ceramic insulators", 0.92, 0.40, 0.40, 0.35, 6.0, 0.40, 0.0001},
    {"wood", "wood: poles, sleepers, fences", 0.90, 0.30, 0.40, 0.35, 2.5, 0.55, 0.003},
    {"plastic_film", "polyethylene greenhouse film (partly transparent in the thermal infrared)", 0.40, 0.55, 0.20, 0.15,
     2.3, 0.40, 0.001},
    {"plastic", "rigid plastic (signs, bins, fittings)", 0.92, 0.40, 0.40, 0.35, 2.8, 0.50, 0.0005},
    {"solar_panel", "photovoltaic module (glass over silicon cells, aluminium frame)", 0.88, 0.10, 0.06, 0.05, 6.0, 0.35,
     0.0005},
    {"rubber", "rubber and composites (wind turbine blades: glass fibre)", 0.90, 0.20, 0.10, 0.08, 4.0, 0.80, 0.001},
    {"light", "emissive lamp or beacon lens", 0.92, 0.10, 0.10, 0.08, 6.0, 0.40, 0.0001},
    {"flame", "burning gas: the flame of a flare (shines by itself)", 0.35, 0.05, 0.02, 0.02, 1.0, 0.0, 0.001},
    {"skin", "skin of people and animals", 0.98, 0.35, 0.50, 0.15, 40.0, 0.60, 0.001},
    {"clothing", "clothes and hair of people", 0.95, 0.35, 0.45, 0.35, 2.0, 0.60, 0.002},
    {"terrain", "terrain surface: the per-pixel land-cover class (landcover_classes.json) decides", 0.94, 0.20, 0.30,
     0.25, 6.0, 0.55, 0.02},
    {"generic", "unspecified", 0.90, 0.30, 0.30, 0.28, 5.0, 0.60, 0.005},
};

// Thermal properties, for transient heat-conduction models of the surface (thermal infrared simulation).
//   emissivity_mwir: 3-5 um band emissivity (thermal_emissivity above is the 8-14 um one);
//   conductivity W/(m K), density kg/m3, specific heat J/(kg K) of the outer layer;
//   thickness_m: the layer's thickness; 0 = a half-space (the ground, to a depth where the annual mean holds);
//   backing: what is behind the layer: "ground" (half-space), "indoor" (a heated or cooled room), "air" (the outside
//            air on both faces: sheets, poles, leaves, panels), "water" (a well-mixed water body), "body" (a body
//            at 37 C under clothes), "skin" (the same, bare: the blood keeps it warm), "fire" (burning gas, about 1300 K);
//   evaporation: the fraction of potential evaporation the surface sustains (0 dry .. 1 open water).
// Typical handbook values (ASHRAE, Incropera, remote-sensing literature), not measurements of these objects.
struct Thermal {
    const char* id;
    double emissivityMwir, conductivity, density, specificHeat, thickness;
    const char* backing;
    double evaporation;
};

const std::vector<Thermal> kThermal = {
    {"asphalt", 0.92, 0.75, 2300, 920, 0, "ground", 0.0},
    {"concrete", 0.90, 1.40, 2300, 880, 0, "ground", 0.02},
    {"road_paint", 0.88, 0.75, 2300, 920, 0, "ground", 0.0},
    {"stone_paving", 0.90, 2.00, 2500, 850, 0, "ground", 0.02},
    {"gravel", 0.90, 0.70, 1800, 850, 0, "ground", 0.05},
    {"soil", 0.90, 0.90, 1500, 1300, 0, "ground", 0.25},
    {"sand", 0.85, 0.30, 1600, 800, 0, "ground", 0.03},
    {"rock", 0.88, 2.50, 2600, 800, 0, "ground", 0.01},
    {"vegetation", 0.95, 0.50, 700, 3000, 0.003, "air", 0.80},
    {"grass", 0.95, 0.40, 1200, 1500, 0, "ground", 0.55},
    {"wetland", 0.96, 1.00, 1600, 2500, 0, "ground", 0.90},
    {"water", 0.97, 0.60, 1000, 4186, 0, "water", 1.0},
    {"falling_water", 0.97, 0.60, 1000, 4186, 0, "water", 1.0},
    {"snow", 0.98, 0.20, 300, 2090, 0, "ground", 0.30},
    {"brick", 0.90, 0.70, 1800, 840, 0.24, "indoor", 0.0},
    {"stone", 0.88, 2.30, 2600, 850, 0.40, "indoor", 0.0},
    {"plaster", 0.88, 0.80, 1700, 900, 0.25, "indoor", 0.0},
    {"roof_tile", 0.88, 1.00, 1900, 800, 0.02, "air", 0.0},
    {"metal_sheet", 0.25, 50.0, 7850, 470, 0.001, "air", 0.0},
    {"painted_metal", 0.85, 50.0, 7850, 470, 0.002, "air", 0.0},
    {"steel", 0.35, 50.0, 7850, 470, 0.010, "air", 0.0},
    {"wire_mesh", 0.35, 50.0, 7850, 470, 0.003, "air", 0.0},
    {"aluminium", 0.09, 200.0, 2700, 900, 0.002, "air", 0.0},
    {"glass", 0.85, 1.00, 2500, 840, 0.006, "indoor", 0.0},
    {"porcelain", 0.90, 1.50, 2400, 1000, 0.020, "air", 0.0},
    {"wood", 0.88, 0.15, 600, 1700, 0.10, "air", 0.0},
    {"plastic_film", 0.35, 0.33, 950, 1900, 0.0002, "indoor", 0.0},
    {"plastic", 0.90, 0.20, 1200, 1500, 0.003, "air", 0.0},
    {"solar_panel", 0.85, 1.00, 2400, 800, 0.040, "air", 0.0},
    {"rubber", 0.88, 0.20, 1200, 1500, 0.020, "air", 0.0},
    {"light", 0.90, 1.00, 2500, 840, 0.005, "air", 0.0},
    {"flame", 0.60, 0.10, 0.25, 1300, 0.002, "fire", 0.0},
    {"skin", 0.97, 0.37, 1100, 3400, 0.002, "skin", 0.0},
    {"clothing", 0.90, 0.05, 300, 1400, 0.004, "body", 0.0},
    {"terrain", 0.90, 1.00, 1600, 1100, 0, "ground", 0.15},
    {"generic", 0.88, 1.00, 1800, 900, 0, "ground", 0.05},
};

bool has(const std::string& s, const char* k) { return s.find(k) != std::string::npos; }

}  // namespace

const json& catalogue() {
    static const json cat = [] {
        json c = json::object();
        for (const Row& r : kRows) {
            json p = {{"description", r.description},
                      {"thermal_emissivity", r.emissivity},
                      {"solar_albedo", r.albedo},
                      {"lidar_reflectivity_905nm", r.lidar905},
                      {"lidar_reflectivity_1550nm", r.lidar1550},
                      {"friction", r.friction},
                      {"surface_roughness_m", r.roughness}};
            if (r.permittivity < 0) {
                p["radar_conductor"] = true;
            } else {
                p["radar_conductor"] = false;
                p["radar_relative_permittivity"] = r.permittivity;
            }
            c[r.id] = p;
        }
        for (const Thermal& t : kThermal) {
            if (!c.contains(t.id)) continue;
            json& p = c[t.id];
            p["thermal_emissivity_mwir"] = t.emissivityMwir;
            p["thermal_conductivity_w_mk"] = t.conductivity;
            p["density_kg_m3"] = t.density;
            p["specific_heat_j_kgk"] = t.specificHeat;
            p["thermal_thickness_m"] = t.thickness;
            p["thermal_backing"] = t.backing;
            p["evaporation_factor"] = t.evaporation;
            // Glass and greenhouse film let most of the sun through (what is transmitted is not absorbed)
            const std::string id = t.id;
            p["solar_transmittance"] = id == "glass" ? 0.75 : id == "plastic_film" ? 0.80 : 0.0;
        }
        return c;
    }();
    return cat;
}

json catalogueDocument() {
    return {{"description", "Physical surface materials for sensor simulation (thermal IR, LiDAR, radar, friction). "
                            "Each glTF material names its entry in extras.surface_material; terrain pixels through "
                            "landcover_classes.json (material)."},
            {"version", 2},
            {"units",
             {{"thermal_emissivity", "8-14 um band emissivity"},
              {"thermal_emissivity_mwir", "3-5 um band emissivity"},
              {"solar_albedo", "broadband solar reflectance"},
              {"thermal_conductivity_w_mk", "W/(m K), outer layer"},
              {"density_kg_m3", "kg/m3, outer layer"},
              {"specific_heat_j_kgk", "J/(kg K), outer layer"},
              {"thermal_thickness_m", "m; 0 = a half-space (ground)"},
              {"thermal_backing", "ground | indoor | air | water | body | skin | fire (1300 K): what is behind the layer"},
              {"evaporation_factor", "fraction of potential evaporation (0 dry .. 1 open water)"},
              {"solar_transmittance", "broadband solar transmittance (glass, film)"}}},
            {"materials", catalogue()}};
}

std::string idForMaterialName(const std::string& raw) {
    std::string n = raw;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    // explicit ids
    if (catalogue().contains(n)) return n;
    if (has(n, "marking") || has(n, "paint")) return "road_paint";
    if (has(n, "light") || has(n, "lamp") || has(n, "beacon")) return "light";
    if (has(n, "water")) return "water";
    if (has(n, "terrain")) return "terrain";
    if (has(n, "tree") || has(n, "hedge") || has(n, "leaf") || has(n, "foliage") || has(n, "bush")) return "vegetation";
    if (has(n, "grass")) return "grass";
    if (has(n, "solar")) return "solar_panel";
    if (has(n, "greenhouse") || has(n, "film")) return "plastic_film";
    if (has(n, "asphalt")) return "asphalt";
    if (has(n, "sidewalk") || has(n, "kerb")) return "concrete";
    if (has(n, "setts") || has(n, "cobble") || has(n, "paving")) return "stone_paving";
    if (has(n, "dirt") || has(n, "gravel") || has(n, "ballast") || has(n, "unpaved") || has(n, "compacted")) return "gravel";
    if (has(n, "brick")) return "brick";
    if (has(n, "granite") || has(n, "stone")) return "stone";
    if (has(n, "plaster")) return "plaster";
    if (has(n, "roof_gabled") || has(n, "roof_hipped") || has(n, "tile")) return "roof_tile";
    if (has(n, "roof_flat") || has(n, "concrete") || has(n, "pole")) return "concrete";
    if (has(n, "metal") || has(n, "sheet")) return "metal_sheet";
    if (has(n, "power") || has(n, "steel") || has(n, "rail") || has(n, "mast") || has(n, "iron") || has(n, "sign"))
        return "steel";
    if (has(n, "glass") || has(n, "window")) return "glass";
    if (has(n, "wood") || has(n, "timber") || has(n, "bench")) return "wood";
    if (has(n, "plastic") || has(n, "bin") || has(n, "container")) return "plastic";
    if (has(n, "building_detail_thin")) return "steel";
    if (has(n, "building")) return "plaster";
    if (has(n, "windsock") || has(n, "fabric")) return "plastic";
    return "generic";
}

std::string idForLandcoverClass(const std::string& cls) {
    static const json m = {{"unknown", "terrain"}, {"water", "water"},       {"wetland", "wetland"},
                           {"forest", "vegetation"}, {"shrub", "vegetation"}, {"grass", "grass"},
                           {"cropland", "soil"},     {"olive_grove", "soil"},  {"vineyard", "soil"}, {"orchard", "soil"}, {"built_up", "concrete"}, {"road", "asphalt"},
                           {"bare_rock", "rock"},    {"sand", "sand"},         {"snow_ice", "snow"}};
    return m.value(cls, std::string("terrain"));
}

void nameSurfaces(json& gltf, const json& table) {
    if (!gltf.contains("materials")) return;
    for (json& m : gltf["materials"])
        if (const auto it = table.find(m.value("name", std::string())); it != table.end() && it->is_string()) m["extras"]["surface_material"] = *it;
}

void annotate(json& gltf) {
    if (!gltf.contains("materials")) return;
    for (json& m : gltf["materials"]) {
        json& ex = m["extras"];
        if (ex.is_null()) ex = json::object();
        if (!ex.contains("surface_material")) ex["surface_material"] = idForMaterialName(m.value("name", std::string()));
        if (ex.value("shadow_only", false)) continue;  // no sensor sees it
        const std::string id = ex["surface_material"];
        const json& p = catalogue().contains(id) ? catalogue()[id] : catalogue()["generic"];
        for (auto& [k, v] : p.items())
            if (k != "description" && !ex.contains(k)) ex[k] = v;
    }
}

}  // namespace st::materials
