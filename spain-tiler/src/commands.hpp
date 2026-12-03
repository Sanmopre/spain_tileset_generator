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
    // Distance LOD, coarse to fine, refine REPLACE. Each coarse level holds a nested random share of the trees
    // (cumulative: 1/16 at level 11, 1/4 at level 13) and is drawn while the camera is within about 29 x its
    // error (720 px, screen-space error 16). Content tiles (contentLevel) hold every tree as low-poly proxies;
    // with assets, assetLevel tiles hold every tree as the textured models, from about 29 x assetError.
    std::vector<int> lodLevels{11, 13};
    std::vector<float> lodShares{1.f / 16, 3.f / 16};  // per level; cumulative 1/16 beyond ~7 km, 1/4 to ~2.5 km
    std::vector<double> lodErrors{240.0, 85.0};
    std::filesystem::path assets = "assets/trees";       // trees.json from tools/import_tree_assets.py; "" = procedural
    bool textured = false;  // add the textured asset level close up (heavy in Godot until multimesh.md is done)
    int assetLevel = 17;
    double assetError = 12.0;                           // textured models within ~350 m
    double rootError = 700.0;                           // nothing beyond ~20 km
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
int runAssemble(const AssembleOptions& o);

}  // namespace st
