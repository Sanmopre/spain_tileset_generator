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
    double coarseMinArea = 500.0;
    unsigned threads = 0;
};

struct TreesOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    bool instancing = true;
    double densityScale = 1.0;
    unsigned threads = 0;
    unsigned seed = 1;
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
