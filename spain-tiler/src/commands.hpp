#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace st {

struct TerrainOptions {
    std::filesystem::path ws, out;
    int leafLevel = 17;
    int geomLevel = 14;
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
    unsigned threads = 0;
};

struct AssembleOptions {
    std::filesystem::path out;
    std::string validator;  // command; empty = auto (npx 3d-tiles-validator)
    bool validate = true;
};

int runTerrain(const TerrainOptions& o);
int runBuildings(const BuildingsOptions& o);
int runTrees(const TreesOptions& o);
int runWater(const WaterOptions& o);
int runAssemble(const AssembleOptions& o);

}  // namespace st
