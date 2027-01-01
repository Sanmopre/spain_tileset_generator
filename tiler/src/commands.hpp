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
    bool rawPhoto = false; // the photo with its own shadows and cars, also where the workspace has a clean one
    bool wetBanks = true;  // dark, wet ground along rivers and lakes (waterside.hpp)
    int classTex = 0;  // 0: same as tex
    // Imagery part of the geometric error, in texels. A tile is refined when its error covers more than the
    // client's screen-space error (16 px by default), so with 16 a texel is about one screen pixel at the switch.
    double texelError = 16.0;
    int jpegQuality = 85;
    unsigned threads = 0;
    bool unlit = false;
    bool metadata = true;
    bool ktx2 = false;      // the imagery as KTX2 / Basis ETC1S (KHR_texture_basisu); the class map stays PNG
    bool meshopt = false;   // EXT_meshopt_compression (same as the global --meshopt)
    // Normal map baked from the DEM (glTF normalTexture, tangent = east): slopes shade with the sun even where the
    // mesh is coarse. 0 turns it off. Left out with --unlit.
    int normalPx = 128;
    // Roads (the land-cover "road" class, dilated by one grid cell) are draped 0.25 m above the DEM. The simplified
    // mesh may pass above the DEM by up to its error (0.5 m), which would cover them; in tiles whose geometric error is
    // at most roadMaxError (those drawn while the roads layer is loaded) it may rise at most roadClearance above the
    // DEM over road. 0 turns it off.
    double roadClearance = 0.15;
    double roadMaxError = 80.0;
    // Farmland (its land-cover classes): clods, furrows and grass a few centimetres high stand on the DEM, so the mesh keeps
    // this close to it, above and below, in tiles of at most fieldMaxError (seen from less than ~400 m). 0 turns it off.
    double fieldClearance = 0.05;
    double fieldMaxError = 9.0;
    double poolMaxError = 45.0;  // tiles drawn instead of a parent of at most this error are cut out over swimming pools (the layer pools
                                 // is loaded where they show: below its viewError)
    // Area masks (GeoJSON or workspace directories, see mask.hpp): keep only the inside of `clip`, cut out every
    // `exclude`. A low-resolution background excludes the high-resolution areas, which clip to the same polygons.
    std::filesystem::path clip;
    std::vector<std::filesystem::path> exclude;
    bool resume = false;  // keep the tiles of a run that was stopped (same options, same workspace build)
};

struct BuildingsOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    int coarseLevel = 13;
    double coarseMinArea = 0.0;  // m^2; every building gets a box at the coarse level, so none vanish with distance
    double coarseMinFill = 0.7;  // a piece gets a distant box only when its footprint fills this share of the box
    bool farFootprints = true;   // the other pieces: their footprint simplified by farSimplifyM (else left out)
    double farSimplifyM = 2.0;   // ~a pixel at 3 km on a 1080 px, 60 degree view, where the distant level starts
    double farMinHoleM2 = 50.0;  // courtyards smaller than this are filled in at the distant level
    double detailError = 100.0;  // coarse-tile error: footprints replace boxes within ~3 km (720 px, SSE 16)
    std::filesystem::path textures = "assets/textures";  // textures.json from tools/import_building_textures.py; "" = untextured
    // Area profiles (zones/profiles.json): floors for untagged buildings and architectural details, by area type.
    // Without a file every building is "town": 6 m when untagged, no details (the behaviour before profiles).
    std::filesystem::path profiles;
    std::vector<std::filesystem::path> zones;  // GeoJSON polygons with a "profile" property; later ones win
    std::string profile;                       // profile outside every zone (default: the file's default_profile)
    double detailsError = 10.0;  // content-tile error with details below: balconies etc. within ~290 m (720 px, SSE 16), ~440 m (1080 px)
    // Distant mass model above the boxes (hierarchical LOD): a banded height field of all buildings per massLevel
    // tile, drawn from ~29x massError (boxes) to ~29x the root's 1000 m. 0 = no mass level (boxes up to the root).
    int massLevel = 11;
    double massCell = 25.0;   // m: grid cell (about a pixel at 12 km on a 720 px, 60 degree view)
    double massStep = 4.0;    // m: height band; cells of one band merge
    double massError = 300.0; // mass-tile error: boxes replace the mass within ~9 km (720 px, SSE 16)
    // A box or building tile over this many triangles is replaced by its four children one level finer (boxes down to
    // contentLevel - 1, buildings to contentLevel + 1), so no single tile stalls loading. 0 = no limit.
    size_t tileMaxTris = 150000;
    unsigned threads = 0;
    // The towns around the area (horizon.cpp: horizon_towns): the same buildings without what is only seen close up, in this folder.
    std::string folder = "buildings";
    bool plain = false;
    std::vector<std::filesystem::path> exclude;  // no building there: other areas next to this one
};

struct TreesOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;           // trees are placed in tiles of this level
    double densityScale = 1.0;
    bool canopy = true;              // use norm/forest.tif (canopy height, species) when the workspace has it
    double canopyMaxDensity = 400;   // trees per ha under a closed canopy
    unsigned threads = 0;
    unsigned seed = 1;
    std::filesystem::path assets = "assets/trees";  // trees.json from tools/make_tree_assets.py
    // Distance LOD, coarse to fine, refine REPLACE. A tile gives way to its children while the camera is within about 44 x its
    // error (1080 px, 75 deg fov, screen-space error 16; 29 x at 720 px). The coarse levels hold a nested random share.
    std::vector<int> lodLevels{11, 13, 14, 15, 16};
    std::vector<float> lodShares{1.f / 16, 3.f / 16, 12.f / 16, 0.f, 0.f};  // per level; cumulative 1/16, 1/4, 1
    std::vector<double> lodErrors{135.0, 45.0, 18.0, 9.0, 5.0};   // to ~6 km, ~2 km, ~800 m, ~400 m, ~220 m; the last two only
                                                                  // cut the tiles smaller: fewer things to draw further out
    int cardLevel = 17;              // all trees as cards, in small tiles
    double cardError = 2.6;          // to ~115 m
    int modelLevel = 18;             // the models of level 1, and below them those of level 0
    double modelError = 0.75;        // level 0 within ~33 m
    double rootError = 270.0;                           // nothing beyond ~12 km at 1080 px (from the area)
    // Far level above each coarsest tile: a sparser nested share of the trees, grown so the forest keeps the same cover,
    // drawn beyond ~44 x farError and replaced by the coarsest level within it. Without it the coarsest level reaches the
    // horizon: hundreds of thousands of cards smaller than a pixel when inside a large area.
    float farShare = 1.f / 64;  // 0 = no far level
    double farError = 270.0;    // ~12 km at 1080 px
    // Levels below this one (and the far level) do not cast shadows (material extras.cast_shadows = false):
    // at 2 km and beyond a tree's shadow is a few shadow-map texels, and they were ~1/3 of the shadow pass.
    int shadowMinLevel = 14;
    // The single trees just outside of the area (horizon_trees): their own folder, as far as the ring "near" of aoi.geojson goes.
    std::string folder = "trees";
    bool nearOnly = false;
    std::vector<std::filesystem::path> exclude;  // no tree there: other areas next to this one
};

// Farmland from the build step crops: trees, vine rows, hedges, arable fields (crops.cpp has the levels).
struct CropsOptions {
    std::filesystem::path ws, out;
    std::filesystem::path assets = "assets/crops";  // crops.json (tools/make_crop_assets.py)
    bool fields = true;       // sow the arable fields too
    double farShare = 1.0 / 3;  // of the trees, beyond the level of cards
    double rootError = 110.0, cardError = 30.0, modelError = 4.0, closeError = 0.9;  // seen from ~44x this at 1080 px
    double fieldError = 9.0;
    unsigned threads = 0;
    unsigned seed = 1;
};
int runCrops(const CropsOptions& o);

struct WaterOptions {
    std::filesystem::path ws, out;
    int contentLevel = 15;
    std::vector<std::string> waterways{"river", "canal"};  // OSM waterway=* kinds drawn as flowing water
    double surfaceOffset = 0.3;  // m above the water level, so the surface never z-fights the flat terrain
    double maxEdge = 60.0;       // m, longest triangle edge on flat surfaces (follows the ellipsoid)
    double step = 10.0;          // m between river cross-sections
    bool seasonal = false;       // also draw water the build step hydro marks as mostly not there (draw = 0)
    double maxLevelRaise = 10.0; // m: a mapped water level at most this far above the DEM's replaces it (reservoirs)
    int seaContentLevel = 11;    // the sea goes into fewer, larger tiles (~20 km): every water tile loads when in view
    double seaMaxEdge = 500.0;   // m, longest triangle edge on the sea (sags 5 mm below the ellipsoid at 500 m)
    std::filesystem::path clip;                // keep only the inside (default: the buffered AOI); see terrain
    std::vector<std::filesystem::path> exclude;
    unsigned threads = 0;
};

// The land and the water around the area (horizon.cpp), from the build step horizon.
struct HorizonOptions {
    std::filesystem::path ws, out;
    int tex = 256, classTex = 64, normalPx = 128;
    int jpegQuality = 85;
    double texelError = 16.0;    // as TerrainOptions
    double meshTexels = 0.3;     // height tolerance of the mesh in texels of the tile's photo; half of it next to the area (1.4 m)
    int lakeLevel = 9;           // lakes and reservoirs are water from this level on; in coarser tiles they are photo
    int riverLevel = 12;         // and rivers from this one on, near the area
    double surfaceOffset = 0.3;  // as WaterOptions
    double townsM = 26000.0;     // the ground is exact enough for houses this far from the area
    std::filesystem::path clip;  // what terrain and water keep, and is cut out here (default: the buffered AOI)
    std::vector<std::filesystem::path> exclude;  // cut out too: other areas next to this one
    unsigned threads = 0;
};
int runHorizon(const HorizonOptions& o);
int runHorizonWater(const HorizonOptions& o);
// Towns and woods on that land (around.cpp), from the build step around: a small workspace of its own in norm/around.
struct AroundOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures", profiles;  // towns
    std::filesystem::path assets = "assets/trees";                 // trees and woods
    std::filesystem::path clip;                                    // (as for horizon; not used: the build step leaves the area out)
    std::vector<std::filesystem::path> exclude;                    // nothing there: other areas next to this one
    unsigned seed = 1;
    unsigned threads = 0;
};
int runHorizonTowns(const AroundOptions& o);
int runHorizonTrees(const AroundOptions& o);
int runHorizonWoods(const AroundOptions& o);

struct RoadsOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // road_surfaces in textures.json; "" = untextured
    int contentLevel = 16;
    double viewError = 40.0;     // error of each tile's contentless parent: roads load within ~1.2 km (720 px, SSE 16)
    double step = 4.0;           // m between cross-sections along a way
    double surfaceOffset = 0.25; // m above the DEM, so the ribbon stays above the terrain mesh
    double rankOffset = 0.04;    // m more per road rank (track 0 ... motorway 7): major roads draw on top at junctions
    double lineLift = 0.03;      // m painted lines sit above the road surface
    // Sidewalks (off by default): raised paving with a kerb along town streets, on each side that has buildings
    // within sidewalkReach of the road edge; narrower where a building is closer, left out at junctions.
    bool sidewalks = false;
    bool normalMaps = true;      // the texture set's normal maps (+ a TANGENT attribute: ~30% more vertex data)
    double sidewalkWidth = 2.0;  // m, at most
    double kerbHeight = 0.15;    // m above the road surface
    double sidewalkReach = 12.0; // m from the road edge to the nearest building for a side to get a sidewalk
    unsigned threads = 0;
};

struct MaterialsOptions {
    std::vector<std::filesystem::path> dirs;  // tileset directories whose materials.json is rewritten
};
// Rewrites materials.json (the physical material catalogue) in existing tileset folders, without rebuilding them.
int runMaterials(const MaterialsOptions& o);

struct WorldOptions {
    std::filesystem::path out;                    // directory of the world tileset.json
    std::vector<std::filesystem::path> tilesets;  // area tilesets (directories with tileset.json)
};

struct DistrictOptions {
    std::filesystem::path ws, out;
    double cell = 32.0;               // m, tiles of the closest level; 2 x and 4 x for the next two
    double distancePerError = 44.0;   // 1080 px, 75 degree view, screen-space error 16
    double viewDistance = 40000.0;    // buildings and ground: they stand in for the generated ones at every distance
    double skirt = 3.0;
    unsigned threads = 0;
};

// The query layer: heights and lines of sight without a view (query.hpp).
struct QueryOptions {
    std::filesystem::path out;  // query/ is written here
    std::filesystem::path in;   // the tileset whose layers are read (default: the same)
    unsigned threads = 0;
};
int runQuery(const QueryOptions& o);

struct AssembleOptions {
    std::filesystem::path style;  // web/ of talos-style, copied next to the viewer
    std::filesystem::path out;
    std::string validator;  // command; empty = auto (npx 3d-tiles-validator)
    bool validate = true;
    unsigned validateJobs = 3;  // layer validators run at once
    bool revalidate = false;    // validate every layer, even those unchanged since their last report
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
    std::filesystem::path assets = "assets/models";  // models.json (tools/make_model_assets.py), and furniture.json: what is drawn for which tags
    double viewError = 20.0;     // per-tile parents: multiplies how far away objects are seen (20: small ones to 450 m)
    double surfaceOffset = 0.25;  // objects standing on a road (gates, bridges) sit on the road surface
    bool streetLamps = true;      // rows of lamps along the streets of towns where the map has none (street_lighting.hpp)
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

// Placed 3D models from the workspace's landmarks layer (the build step landmarks).
struct PowerOptions {
    std::filesystem::path ws, out;
    std::filesystem::path assets = "assets/models";  // models.json (tools/make_model_assets.py)
    int contentLevel = 16;
    double viewError = 80.0;  // per-tile parents: towers and wires load within ~29x this (m)
    unsigned threads = 0;
};
int runPower(const PowerOptions& o);

// Procedural object layers from OSM (objmesh.hpp): rail, barriers, greenhouses, energy.
struct ObjectLayerOptions {
    std::filesystem::path ws, out;
    std::filesystem::path assets = "assets/models";  // models.json (tools/make_model_assets.py)
    std::filesystem::path textures = "assets/textures";  // plots/ and roads/; "" = plain colours
    int contentLevel = 15;
    double viewError = 80.0;  // per-tile parents: the layer loads within ~29x this (m)
    double detailError = 5.0;  // copings, wires, fastenings, hoops within ~29x this (layers that have such a level)
    unsigned threads = 0;
};
int runRail(const ObjectLayerOptions& o);
int runStations(const ObjectLayerOptions& o);
int runMotorway(const ObjectLayerOptions& o);
int runBarriers(const ObjectLayerOptions& o);
int runGreenhouses(const ObjectLayerOptions& o);
int runEnergy(const ObjectLayerOptions& o);
int runMasts(const ObjectLayerOptions& o);       // communication masts, chimneys, water towers; lights of tall buildings
int runCountryside(const ObjectLayerOptions& o); // farm machines, bales, irrigation booms, quarries, pasture fences; birds.json
int runPlaces(const ObjectLayerOptions& o);      // cemeteries, beaches, salt pans, landfills, windmills, lifts
int runStructures(const ObjectLayerOptions& o);  // road bridge piers and parapets, road tunnel portals
int runHelipads(const ObjectLayerOptions& o);    // helipads on roofs, on the ground and at sea (helipads.cpp)
int runTunnels(const ObjectLayerOptions& o);     // road tunnels, their ramps and fittings (tunnels.cpp)

// Reeds along rivers and lakes, rocks in river beds (waterside.cpp).
struct WatersideOptions {
    std::filesystem::path ws, out;
    std::filesystem::path assets = "assets/waterside";  // waterside.json (tools/make_waterside_assets.py)
    double reedSpacing = 0.75;  // m along the shore between two rows of clumps
    double viewScale = 1.0;     // multiplies the distances from which reeds and rocks are seen
    unsigned threads = 0;
};
int runWaterside(const WatersideOptions& o);

// Swimming pools and the borders of plots (plots.hpp).
struct PlotsOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // plots/ and roads/; "" = plain colours
    int contentLevel = 16;
    double viewError = 50.0;     // per-tile parents: the layer loads within ~29x this (m)
    double detailError = 5.0;    // bars, wires, leaves, ladders and sunloungers within ~29x this
    unsigned threads = 0;
};
int runPools(const PlotsOptions& o);
int runPlots(const PlotsOptions& o);

// Dams, weirs, piers, breakwaters, groynes and quays.
struct WaterworksOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // waterworks/ and roads/; "" = plain colours
    int contentLevel = 16;
    double viewError = 300.0;    // per-tile parents: the layer loads within ~29x this (m): dams are seen from far away
    double detailError = 18.0;   // stones, joints, railings and bollards within ~29x this
    double surfaceOffset = 0.3;  // how far above its level the water is drawn (WaterOptions)
    unsigned threads = 0;
};
int runWaterworks(const WaterworksOptions& o);

// Ports and industry: tanks, silos, cranes, container stacks, pipes.
struct IndustryOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // industry/, waterworks/ and roads/; "" = plain colours
    int contentLevel = 16;
    double viewError = 300.0;    // per-tile parents: the layer loads within ~29x this (m): cranes are seen from far away
    int farLevel = 14;           // beyond the detail distance the tiles in one of this level are drawn as one
    double detailError = 18.0;   // wheels, pipes, machinery, lettering within ~29x this
    double closeError = 6.0;     // railings, stairs, ladders, the frames of containers, fittings within ~29x this
    unsigned threads = 0;
};
int runIndustry(const IndustryOptions& o);
int runShips(const IndustryOptions& o);  // the ships at their quays, at anchor and in marinas

// Sports grounds and playgrounds, and building sites.
struct GroundsOptions {
    std::filesystem::path ws, out;
    std::filesystem::path textures = "assets/textures";  // sports/, plots/, industry/ ...; "" = plain colours
    int contentLevel = 16;
    double viewError = 160.0;    // per-tile parents: the layer loads within ~29x this (m); building sites at least 300
    int farLevel = 14;           // beyond the detail distance the tiles in one of this level are drawn as one
    double detailError = 8.0;    // nets, baskets, seats, ropes, machinery within ~29x this
    double closeError = 5.0;     // the finest parts within ~29x this
    unsigned threads = 0;
};
int runSports(const GroundsOptions& o);
int runSites(const GroundsOptions& o);

struct LandmarksOptions {
    std::filesystem::path ws, out;
    std::filesystem::path clip;                  // keep landmarks anchored inside (default: the buffered AOI)
    std::vector<std::filesystem::path> exclude;  // and not inside these (a low-res area leaves them to the full ones)
};
int runDistrict(const DistrictOptions& o);
int runLandmarks(const LandmarksOptions& o);
int runAssemble(const AssembleOptions& o);

}  // namespace st
