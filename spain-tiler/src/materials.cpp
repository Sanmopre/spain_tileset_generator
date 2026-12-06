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
    {"snow", "snow and ice", 0.99, 0.80, 0.80, 0.10, 1.6, 0.15, 0.001},
    {"brick", "brick facades", 0.93, 0.30, 0.30, 0.28, 4.5, 0.70, 0.003},
    {"stone", "stone and granite facades", 0.92, 0.30, 0.32, 0.30, 6.0, 0.70, 0.003},
    {"plaster", "rendered / painted masonry facades", 0.91, 0.55, 0.50, 0.45, 4.0, 0.65, 0.002},
    {"roof_tile", "clay roof tiles", 0.91, 0.30, 0.32, 0.30, 5.0, 0.60, 0.01},
    {"metal_sheet", "painted or galvanised metal sheet (roofs, cladding)", 0.30, 0.45, 0.40, 0.35, -1, 0.40, 0.002},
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
    {"terrain", "terrain surface: the per-pixel land-cover class (landcover_classes.json) decides", 0.94, 0.20, 0.30,
     0.25, 6.0, 0.55, 0.02},
    {"generic", "unspecified", 0.90, 0.30, 0.30, 0.28, 5.0, 0.60, 0.005},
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
        return c;
    }();
    return cat;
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
                           {"cropland", "soil"},     {"built_up", "concrete"}, {"road", "asphalt"},
                           {"bare_rock", "rock"},    {"sand", "sand"},         {"snow_ice", "snow"}};
    return m.value(cls, std::string("terrain"));
}

void annotate(json& gltf) {
    if (!gltf.contains("materials")) return;
    for (json& m : gltf["materials"]) {
        json& ex = m["extras"];
        if (ex.is_null()) ex = json::object();
        if (!ex.contains("spain_material")) ex["spain_material"] = idForMaterialName(m.value("name", std::string()));
        const std::string id = ex["spain_material"];
        const json& p = catalogue().contains(id) ? catalogue()[id] : catalogue()["generic"];
        for (auto& [k, v] : p.items())
            if (k != "description" && !ex.contains(k)) ex[k] = v;
    }
}

}  // namespace st::materials
