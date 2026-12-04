#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace st {

struct TerrainOptions {
    std::filesystem::path ws, out;
    int leafLevel = 17;
    int geomLevel = 14;
    double meshError = 0.5;  // m: largest height error of the mesh at the geometry level (doubles per level above)
    int minLevel = -1;  // -1: auto
    int splitLevel = 12;
    int tex = 256;
    int classTex = 0;  // 0: same as tex
    // Imagery part of the geometric error, in texels. A tile is refined when its error covers more than the
    // client's screen-space error (16 px by default), so with 16 a texel is about one screen pixel at the switch.
    double texelError = 16.0;
    int jpegQuality = 85;
    unsigned threads = 0;
    bool unlit = false;
    bool metadata = true;
    bool implicit = false, ktx2 = false, meshopt = false;  // M7 opt-ins (not implemented)
    // Area masks (GeoJSON or workspace directories, see mask.hpp): keep only the inside of `clip`, cut out every
    // `exclude`. A low-resolution background excludes the high-resolution areas, which clip to the same polygons.
    std::filesystem::path clip;
    std::vector<std::filesystem::path> exclude;
};

struct BuildingsOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    int coarseLevel = 13;
    double coarseMinArea = 0.0;  // m^2; every building gets a box at the coarse level, so none vanish with distance
    double detailError = 100.0;  // coarse-tile error: footprints replace boxes within ~3 km (720 px, SSE 16)
    std::filesystem::path textures = "assets/textures";  // textures.json from tools/import_building_textures.py; "" = untextured
    unsigned threads = 0;
};

struct TreesOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    bool instancing = true;
    double densityScale = 1.0;
    unsigned threads = 0;
    unsigned seed = 1;
    // Distance LOD, coarse to fine, refine REPLACE. Each coarse level holds a nested random share of the trees as
    // billboards (crossed textured quads, 12 triangles) and is drawn while the camera is within about 44 x the
    // parent's error (1080 px, 75 deg fov, screen-space error 16; 29 x at 720 px). The content level holds every
    // tree as the low-poly models (~110 triangles). At 1080 px:
    //   root error 270:  nothing beyond ~12 km
    //   level 11, 1/16 of the trees, billboards, error 135: to ~6 km
    //   level 13, 1/4,                billboards, error 45:  to ~2 km
    //   level 14, all,                billboards, error 18:  to ~800 m
    //   content level 15, all trees, models (error 0, or assetError with --textured)
    std::vector<int> lodLevels{11, 13, 14};
    std::vector<float> lodShares{1.f / 16, 3.f / 16, 12.f / 16};  // per level; cumulative 1/16, 1/4, 1
    std::vector<double> lodErrors{135.0, 45.0, 18.0};
    bool billboards = true;  // false: the coarse levels use the low-poly models too (the old behaviour)
    std::filesystem::path assets = "assets/trees";       // trees.json from tools/import_tree_assets.py; "" = procedural
    bool textured = false;  // add the textured asset level close up (heavy in Godot until multimesh.md is done)
    int assetLevel = 17;
    double assetError = 12.0;                           // textured models within ~350 m
    double rootError = 270.0;                           // nothing beyond ~12 km at 1080 px (from the area)
    // Far level above each coarsest tile (billboards only): a sparser nested share of the trees, grown so the forest
    // keeps the same cover, drawn beyond ~44 x farError and replaced by the coarsest level within it. Without it the
    // coarsest level reaches the horizon: hundreds of thousands of sub-pixel billboards when inside a large area.
    float farShare = 1.f / 64;  // 0 = no far level
    double farError = 270.0;    // ~12 km at 1080 px
    // Billboard levels below this one (and the far level) do not cast shadows (material extras.cast_shadows = false):
    // at 2 km and beyond a tree's shadow is a few shadow-map texels, and they were ~1/3 of the shadow pass.
    int shadowMinLevel = 14;
};

struct WaterOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    std::vector<std::string> waterways{"river", "canal"};  // OSM waterway=* kinds drawn as flowing water
    double surfaceOffset = 0.3;  // m above the water level, so the surface never z-fights the flat terrain
    double maxEdge = 60.0;       // m, longest triangle edge on flat surfaces (follows the ellipsoid)
    double step = 10.0;          // m between river cross-sections
    int seaContentLevel = 11;    // the sea goes into fewer, larger tiles (~20 km): every water tile loads when in view
    double seaMaxEdge = 500.0;   // m, longest triangle edge on the sea (sags 5 mm below the ellipsoid at 500 m)
    std::filesystem::path clip;                // keep only the inside (default: the buffered AOI); see terrain
    std::vector<std::filesystem::path> exclude;
    unsigned threads = 0;
};

struct RoadsOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // road_surfaces in textures.json; "" = untextured
    int contentLevel = 16;
    double viewError = 40.0;     // error of each tile's contentless parent: roads load within ~1.2 km (720 px, SSE 16)
    double step = 4.0;           // m between cross-sections along a way
    double surfaceOffset = 0.25; // m above the DEM, so the ribbon stays above the terrain mesh
    double rankOffset = 0.04;    // m more per road rank (track 0 ... motorway 7): major roads draw on top at junctions
    double lineLift = 0.03;      // m painted lines sit above the road surface
    unsigned threads = 0;
};

struct WorldOptions {
    std::filesystem::path out;                    // directory of the world tileset.json
    std::vector<std::filesystem::path> tilesets;  // area tilesets (directories with tileset.json)
};

struct AssembleOptions {
    std::filesystem::path out;
    std::string validator;  // command; empty = auto (npx 3d-tiles-validator)
    bool validate = true;
};

int runTerrain(const TerrainOptions& o);
int runWorld(const WorldOptions& o);

struct RegroupOptions {
    std::vector<std::filesystem::path> tilesets;  // tileset.json files (or their directories)
};
// Rewrites flat tilesets (a root with many sibling tiles) as a quadtree (spatialTree in common.hpp), in place.
int runRegroup(const RegroupOptions& o);
int runBuildings(const BuildingsOptions& o);
int runTrees(const TreesOptions& o);
int runWater(const WaterOptions& o);
int runRoads(const RoadsOptions& o);

struct FurnitureOptions {
    std::filesystem::path ws, out;
    std::filesystem::path assets = "assets/furniture";  // furniture.json (tools/import_furniture.py)
    int contentLevel = 16;
    double viewError = 20.0;     // per-tile parents: objects load within ~29x this (m)
    double surfaceOffset = 0.25;  // objects standing on a road (gates, bridges) sit on the road surface
    unsigned threads = 0;
};
int runFurniture(const FurnitureOptions& o);

struct AirportOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // road_surfaces asphalt + concrete in textures.json
    double textureScale = 2.0;  // pavement textures drawn this many times their size (less visible repetition)
    double lightStrength = 1.0;  // multiplies the lights' KHR_materials_emissive_strength (4-8 by colour)
    unsigned threads = 0;
};
int runAirport(const AirportOptions& o);
int runAssemble(const AssembleOptions& o);

}  // namespace st
