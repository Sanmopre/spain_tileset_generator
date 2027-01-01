// tiler: workspace (written by a fetcher) -> self-contained 3D Tiles 1.1 folder.
#include <cstdio>
#include <exception>

#include <CLI/CLI.hpp>

#include "commands.hpp"
#include "gltf.hpp"
#include "common.hpp"
#include "district.hpp"
#include "stage.hpp"
#include "workspace.hpp"

int main(int argc, char** argv) {
    using namespace st;
    CLI::App app{"tiler: turn a workspace (contract/manifest.schema.json) into a 3D Tiles 1.1 folder"};
    app.require_subcommand(1);

    TerrainOptions to;
    auto* terrain = app.add_subcommand("terrain", "textured terrain with baked imagery and land-cover class maps");
    terrain->add_option("--ws", to.ws, "workspace directory")->required();
    terrain->add_option("--out", to.out, "output tileset directory")->required();
    terrain->add_option("--leaf-level", to.leafLevel, "deepest (imagery) level")->capture_default_str();
    terrain->add_option("--geom-level", to.geomLevel, "level where geometry stops gaining detail")->capture_default_str();
    terrain->add_option("--mesh-error", to.meshError, "mesh height tolerance at the geometry level, m (0.5 for a 5 m DEM; 2 for a 25 m DEM)")->capture_default_str();
    terrain->add_option("--min-level", to.minLevel, "root level (default: auto from the AOI)");
    terrain->add_option("--split-level", to.splitLevel, "external sub-tileset level")->capture_default_str();
    terrain->add_option("--tex", to.tex, "colour texture size (px)")->capture_default_str();
    terrain->add_option("--class-tex", to.classTex, "class map size (px, default = --tex)");
    terrain->add_flag("!--no-wet-banks", to.wetBanks, "leave the photo as it is along rivers and lakes");
    terrain->add_flag("--raw-photo", to.rawPhoto, "the photo as it was taken, with its shadows and cars (default: norm/ortho_clean.tif, if it is there)");
    terrain->add_option("--jpeg-quality", to.jpegQuality)->capture_default_str();
    terrain->add_option("--texel-error", to.texelError,
                        "imagery geometric error in texels (16 = ~1 texel per pixel at the default SSE of 16)")
        ->capture_default_str();
    terrain->add_option("--threads", to.threads, "worker threads (default: all cores)");
    terrain->add_option("--clip", to.clip, "keep only the inside of this polygon (GeoJSON, or a workspace: its buffered AOI)");
    terrain->add_option("--exclude", to.exclude, "cut out these polygons (GeoJSON or workspaces; repeatable)");
    terrain->add_flag("--unlit", to.unlit, "add KHR_materials_unlit (orthos already contain shadows)");
    terrain->add_flag("!--no-metadata", to.metadata, "omit EXT_mesh_features / EXT_structural_metadata");
    terrain->add_flag("--ktx2", to.ktx2, "imagery as KTX2 / Basis Universal (KHR_texture_basisu, required extension)");
    terrain->add_flag("--meshopt", to.meshopt, "EXT_meshopt_compression on vertex and index data (required extension)");
    terrain->add_option("--normal-px", to.normalPx, "DEM normal map size (px; 0 = none)")->capture_default_str();
    terrain->add_option("--road-clearance", to.roadClearance,
                        "over roads the mesh rises at most this above the DEM, m (0 = off; roads sit 0.25 m above it)")
        ->capture_default_str();
    terrain->add_option("--road-max-error", to.roadMaxError,
                        "apply --road-clearance to tiles with at most this geometric error, m (those drawn with roads)")
        ->capture_default_str();
    terrain->add_option("--field-clearance", to.fieldClearance,
                        "on farmland the mesh stays this close to the DEM in near tiles, m (0 = off; clods and stubble stand on the DEM)")
        ->capture_default_str();

    terrain->add_flag("--resume", to.resume, "continue a run that was stopped: keep the tiles it already wrote");

    BuildingsOptions bo;
    auto* buildings = app.add_subcommand("buildings", "extruded OSM building footprints with metadata");
    buildings->add_option("--ws", bo.ws, "workspace directory")->required();
    buildings->add_option("--out", bo.out, "output tileset directory")->required();
    buildings->add_option("--threads", bo.threads);
    buildings->add_option("--textures", bo.textures, "facade/roof texture folder with textures.json (\"\" for untextured)")
        ->capture_default_str();
    buildings->add_option("--box-min-area", bo.coarseMinArea, "smallest footprint (m^2) that gets a distant box")
        ->capture_default_str();
    buildings->add_option("--box-min-fill", bo.coarseMinFill,
                          "a footprint piece gets a distant box only if it fills this share of the box (0: all); "
                          "courtyard blocks and L shapes get a simplified footprint instead of a slab")
        ->capture_default_str();
    buildings->add_flag("!--no-far-footprints", bo.farFootprints,
                        "leave the pieces that do not fit a box out of the distant level instead of simplifying them");
    buildings->add_option("--far-simplify", bo.farSimplifyM, "simplification of the distant footprints, m")
        ->capture_default_str();
    buildings->add_option("--far-min-hole", bo.farMinHoleM2, "smallest courtyard kept at the distant level, m^2")
        ->capture_default_str();
    buildings->add_option("--detail-error", bo.detailError, "geometric error of the box level (sets the detail distance)")
        ->capture_default_str();
    buildings->add_option("--mass-level", bo.massLevel, "tile level of the distant mass model (0 = none)")->capture_default_str();
    buildings->add_option("--mass-cell", bo.massCell, "grid cell of the mass model, m")->capture_default_str();
    buildings->add_option("--mass-step", bo.massStep, "height band of the mass model, m")->capture_default_str();
    buildings->add_option("--mass-error", bo.massError, "geometric error of the mass tiles (boxes within ~29x this)")->capture_default_str();
    buildings->add_option("--tile-max-tris", bo.tileMaxTris, "split box and building tiles over this many triangles (0 = no limit)")->capture_default_str();
    buildings->add_option("--profiles", bo.profiles, "building profiles (zones/profiles.json): floors for untagged buildings, details");
    buildings->add_option("--zones", bo.zones, "GeoJSON polygons with a \"profile\" property (repeatable; later ones win)");
    buildings->add_option("--profile", bo.profile, "profile outside every zone (default: the profiles file's default_profile)");
    buildings->add_option("--details-error", bo.detailsError, "error of the content tiles that have details: details within ~29x this (m)")
        ->capture_default_str();

    TreesOptions tro;
    auto* trees = app.add_subcommand("trees", "trees from OSM points and forest/shrub land cover");
    trees->add_option("--ws", tro.ws, "workspace directory")->required();
    trees->add_option("--out", tro.out, "output tileset directory")->required();
    trees->add_option("--density-scale", tro.densityScale, "multiply classes.yaml densities")->capture_default_str();
    trees->add_flag("!--no-canopy", tro.canopy, "ignore norm/forest.tif (the build step forest)");
    trees->add_option("--canopy-max-density", tro.canopyMaxDensity, "trees per ha under a closed canopy")->capture_default_str();
    trees->add_option("--seed", tro.seed)->capture_default_str();
    trees->add_option("--assets", tro.assets, "tree asset folder with trees.json")->capture_default_str();
    trees->add_option("--card-error", tro.cardError, "geometric error of the cards: models within ~44x this at 1080 px")->capture_default_str();
    trees->add_option("--model-error", tro.modelError, "geometric error of the lighter models: the full ones within ~44x this")->capture_default_str();
    trees->add_option("--lod-errors", tro.lodErrors, "geometric errors of the coarse levels 11, 13, 14, 15, 16 (distance ~44x at 1080 px)")
        ->expected(5)->capture_default_str();
    trees->add_option("--far-share", tro.farShare, "share of the trees in the far level beyond the coarsest one (0 = none)")->capture_default_str();
    trees->add_option("--far-error", tro.farError, "geometric error of the far level (coarsest level within ~44x at 1080 px)")->capture_default_str();
    trees->add_option("--shadow-min-level", tro.shadowMinLevel, "levels below this one (and the far level) cast no shadows")->capture_default_str();
    trees->add_option("--root-error", tro.rootError, "no trees beyond ~44x this at 1080 px")->capture_default_str();
    trees->add_option("--threads", tro.threads);

    CropsOptions cro;
    auto* crops = app.add_subcommand("crops", "farmland from the build step crops: olive groves, vineyards, orchards, arable fields");
    crops->add_option("--ws", cro.ws, "workspace directory")->required();
    crops->add_option("--out", cro.out, "output tileset directory")->required();
    crops->add_option("--assets", cro.assets, "crop models (crops.json)")->capture_default_str();
    crops->add_flag("!--no-fields", cro.fields, "trees, vines and hedges only, arable land stays as the photo shows it");
    crops->add_option("--field-error", cro.fieldError, "standing crops load within ~44x this (m) at 1080 px")->capture_default_str();
    crops->add_option("--model-error", cro.modelError, "models instead of cards within ~44x this (m)")->capture_default_str();
    crops->add_option("--close-error", cro.closeError, "the most detailed models within ~44x this (m)")->capture_default_str();
    crops->add_option("--root-error", cro.rootError, "no crops beyond ~44x this (m)")->capture_default_str();
    crops->add_option("--seed", cro.seed)->capture_default_str();
    crops->add_option("--threads", cro.threads);

    WaterOptions wo;
    auto* water = app.add_subcommand("water", "water surfaces (the sea, and the fused OSM / national / satellite water of the build step hydro) for engine water materials");
    water->add_option("--ws", wo.ws, "workspace directory")->required();
    water->add_option("--out", wo.out, "output tileset directory")->required();
    water->add_option("--waterways", wo.waterways, "OSM waterway kinds drawn as flowing water (e.g. river canal stream)")
        ->capture_default_str();
    water->add_option("--surface-offset", wo.surfaceOffset, "metres above the water level")->capture_default_str();
    water->add_flag("--seasonal", wo.seasonal,
                    "also draw intermittent, seasonal and sporadic water (the build step hydro's draw = 0)");
    water->add_option("--max-level-raise", wo.maxLevelRaise,
                      "metres a mapped (national hydrography) water level may lie above the DEM's and replace it (0: never)")->capture_default_str();
    water->add_option("--max-edge", wo.maxEdge, "longest triangle edge on lakes (m)")->capture_default_str();
    water->add_option("--sea-max-edge", wo.seaMaxEdge, "longest triangle edge on the sea (m)")->capture_default_str();
    water->add_option("--clip", wo.clip, "keep only the inside of this polygon (default: the buffered AOI)");
    water->add_option("--exclude", wo.exclude, "cut out these polygons (GeoJSON or workspaces; repeatable)");
    water->add_option("--threads", wo.threads);

    HorizonOptions hoo[2];
    CLI::App* ring[2] = {app.add_subcommand("horizon", "the land around the area, out to 200 km, from the build step horizon"),
                         app.add_subcommand("horizon_water", "the sea and the lakes around the area")};
    for (int i = 0; i < 2; ++i) {
        ring[i]->add_option("--ws", hoo[i].ws, "workspace directory")->required();
        ring[i]->add_option("--out", hoo[i].out, "output tileset directory")->required();
        ring[i]->add_option("--texel-error", hoo[i].texelError, "geometric error in texels of the photo")->capture_default_str();
        ring[i]->add_option("--clip", hoo[i].clip, "the polygon that terrain and water were clipped to (default: the buffered AOI)");
        ring[i]->add_option("--exclude", hoo[i].exclude, "cut out these polygons too (GeoJSON or workspaces; repeatable)");
        ring[i]->add_option("--threads", hoo[i].threads);
    }
    AroundOptions aro[3];
    CLI::App* around[3] = {app.add_subcommand("horizon_towns", "the buildings around the area, from the build step around"),
                           app.add_subcommand("horizon_trees", "single trees just outside of the area"),
                           app.add_subcommand("horizon_woods", "pieces of wood beyond them")};
    for (int i = 0; i < 3; ++i) {
        around[i]->add_option("--ws", aro[i].ws, "workspace directory")->required();
        around[i]->add_option("--out", aro[i].out, "output tileset directory")->required();
        if (i == 0) {
            around[i]->add_option("--textures", aro[i].textures, "facade/roof texture folder with textures.json (\"\" for untextured)")->capture_default_str();
            around[i]->add_option("--profiles", aro[i].profiles, "building profiles (zones/profiles.json): floors of buildings that nobody knows them of");
        } else {
            around[i]->add_option("--assets", aro[i].assets, "tree asset folder with trees.json")->capture_default_str();
            around[i]->add_option("--seed", aro[i].seed)->capture_default_str();
        }
        around[i]->add_option("--clip", aro[i].clip, "the polygon that terrain and water were clipped to (default: the buffered AOI)");
        around[i]->add_option("--exclude", aro[i].exclude, "nothing in these polygons (GeoJSON or workspaces; repeatable)");
        around[i]->add_option("--threads", aro[i].threads);
    }

    RoadsOptions ro;
    auto* roads = app.add_subcommand("roads", "OSM roads as textured ribbons draped on the DEM, with painted lines and bridges");
    roads->add_option("--ws", ro.ws, "workspace directory")->required();
    roads->add_option("--out", ro.out, "output tileset directory")->required();
    roads->add_option("--textures", ro.textures, "texture folder with textures.json (\"\" for untextured)")->capture_default_str();
    roads->add_option("--view-error", ro.viewError, "error of the per-tile parents: roads load within ~29x this (m)")
        ->capture_default_str();
    roads->add_option("--surface-offset", ro.surfaceOffset, "metres above the DEM")->capture_default_str();
    roads->add_option("--step", ro.step, "metres between cross-sections")->capture_default_str();
    roads->add_flag("--sidewalks", ro.sidewalks,
                    "raised sidewalks with a kerb along town streets (sides with buildings near the road)");
    roads->add_option("--sidewalk-width", ro.sidewalkWidth, "metres, at most")->capture_default_str();
    roads->add_option("--kerb-height", ro.kerbHeight, "metres above the road surface")->capture_default_str();
    roads->add_option("--sidewalk-reach", ro.sidewalkReach,
                      "a side gets a sidewalk when a building is within this many metres of the road edge")
        ->capture_default_str();
    roads->add_flag("!--no-normal-maps", ro.normalMaps,
                    "leave out the surfaces' normal maps and tangents (smaller tiles, flat-looking asphalt)");
    roads->add_option("--threads", ro.threads);

    FurnitureOptions fo;
    auto* furniture = app.add_subcommand("furniture", "OSM street furniture (lamps, signs, bus stops, benches, gates...) as 3D models");
    furniture->add_option("--ws", fo.ws, "workspace directory")->required();
    furniture->add_option("--out", fo.out, "output tileset directory")->required();
    furniture->add_option("--assets", fo.assets, "folder with models.json and furniture.json")->capture_default_str();
    furniture->add_option("--view-error", fo.viewError, "error of the per-tile parents: how far away objects are seen (20: small ones to 450 m, big ones to 1800 m)")
        ->capture_default_str();
    furniture->add_flag("!--no-street-lamps", fo.streetLamps, "only the street lamps that are in the map, no rows of them along the other streets of towns");
    furniture->add_option("--threads", fo.threads);

    AirportOptions apo;
    auto* airport = app.add_subcommand("airport", "OSM airports: runways, taxiways and aprons with ICAO markings, lights and signs");
    airport->add_option("--ws", apo.ws, "workspace directory")->required();
    airport->add_option("--out", apo.out, "output tileset directory")->required();
    airport->add_option("--textures", apo.textures, "texture folder with textures.json (asphalt, concrete; \"\" for untextured)")->capture_default_str();
    airport->add_option("--texture-scale", apo.textureScale, "pavement texture size multiplier")->capture_default_str();
    airport->add_option("--light-strength", apo.lightStrength, "multiplies the lights' emissive strength (4-8 by colour)")->capture_default_str();
    airport->add_option("--threads", apo.threads);

    PowerOptions pwo;
    auto* power = app.add_subcommand("power", "OSM overhead power lines: lattice towers, poles and sagging conductors");
    power->add_option("--ws", pwo.ws, "workspace directory")->required();
    power->add_option("--out", pwo.out, "output tileset directory")->required();
    power->add_option("--assets", pwo.assets, "folder with models.json")->capture_default_str();
    power->add_option("--view-error", pwo.viewError, "error of the per-tile parents: lines load within ~29x this (m)")
        ->capture_default_str();
    power->add_option("--threads", pwo.threads);

    // Procedural OSM object layers, all with the same options.
    struct ObjCmd { const char* name; const char* help; double viewError; int level; int (*run)(const ObjectLayerOptions&); };
    static const ObjCmd kObj[] = {
        {"rail", "OSM railways: ballast, sleepers, rails, overhead lines, bridges and tunnel portals", 120.0, 16, runRail},
        {"stations", "railway stations: platforms, roofs, signs, signals, and trains on sidings (build step stations)", 120.0, 17, runStations},
        {"motorway", "motorway signs, gantries, guard rails, noise barriers, toll plazas and petrol stations (build step motorway)", 160.0, 17, runMotorway},
        {"barriers", "OSM walls, fences, hedges and guard rails", 40.0, 17, runBarriers},
        {"greenhouses", "OSM greenhouses and greenhouse farmland (plastic tunnels)", 120.0, 16, runGreenhouses},
        {"energy", "OSM solar fields, wind turbines and substations", 200.0, 15, runEnergy},
        {"masts", "OSM communication masts and towers, chimneys and water towers; warning lights of tall buildings", 200.0, 15, runMasts},
        {"countryside", "farm machines, bales, irrigation booms, quarries, pasture fences, huts and wells; where birds live", 60.0, 16, runCountryside},
        {"places", "cemeteries, beaches, salt pans, landfills, windmills, ski lifts and cable cars", 60.0, 16, runPlaces},
        {"structures", "road bridge piers and parapets, road tunnel portals (OSM bridge=* / tunnel=*)", 120.0, 15, runStructures},
        {"tunnels", "road tunnels: walls, ceilings, mouths, cuttings, lamps and signs (build step roadnet)", 120.0, 16, runTunnels},
        {"helipads", "helicopter landing places: roof decks, slabs, clearings, platforms at sea (build step helipads)", 200.0, 15, runHelipads}};
    std::vector<std::pair<CLI::App*, ObjectLayerOptions>> objCmds;
    objCmds.reserve(std::size(kObj));
    for (const ObjCmd& c : kObj) {
        objCmds.push_back({app.add_subcommand(c.name, c.help), ObjectLayerOptions{}});
        auto& [cmd, opt] = objCmds.back();
        opt.viewError = c.viewError;
        opt.contentLevel = c.level;
        if (c.run == runStations || c.run == runMotorway) opt.assets = "assets/transport";
        cmd->add_option("--ws", opt.ws, "workspace directory")->required();
        cmd->add_option("--out", opt.out, "output tileset directory")->required();
        cmd->add_option("--assets", opt.assets, "folder with models.json")->capture_default_str();
        cmd->add_option("--textures", opt.textures, "texture folder with plots/ and roads/ (\"\" for plain colours)")->capture_default_str();
        cmd->add_option("--detail-error", opt.detailError, "copings, wires, fastenings and hoops within ~29x this (m)")->capture_default_str();
        cmd->add_option("--view-error", opt.viewError, "error of the per-tile parents: the layer loads within ~29x this (m)")
            ->capture_default_str();
        cmd->add_option("--threads", opt.threads);
    }

    WaterworksOptions wwo;
    auto* waterworks = app.add_subcommand("waterworks", "dams, weirs, piers, breakwaters, groynes and quays");
    waterworks->add_option("--ws", wwo.ws, "workspace directory")->required();
    waterworks->add_option("--out", wwo.out, "output tileset directory")->required();
    waterworks->add_option("--textures", wwo.textures, "texture folder with waterworks/ and roads/ (\"\" for plain colours)")->capture_default_str();
    waterworks->add_option("--view-error", wwo.viewError, "error of the per-tile parents: the layer loads within ~29x this (m)")->capture_default_str();
    waterworks->add_option("--detail-error", wwo.detailError, "single stones, joints, railings and bollards within ~29x this (m)")->capture_default_str();
    waterworks->add_option("--threads", wwo.threads);

    WatersideOptions wso;
    auto* waterside = app.add_subcommand("waterside", "reeds along rivers and lakes, rocks in river beds");
    waterside->add_option("--ws", wso.ws, "workspace directory")->required();
    waterside->add_option("--out", wso.out, "output tileset directory")->required();
    waterside->add_option("--assets", wso.assets, "folder with waterside.json")->capture_default_str();
    waterside->add_option("--reed-spacing", wso.reedSpacing, "metres along the shore between two rows of reeds")->capture_default_str()->check(CLI::Range(0.3, 20.0));
    waterside->add_option("--view-scale", wso.viewScale, "multiplies the distances from which reeds and rocks are seen")->capture_default_str();
    waterside->add_option("--threads", wso.threads);

    PlotsOptions plo[2];
    static const std::pair<const char*, const char*> kPlots[] = {
        {"pools", "swimming pools with their terraces (build step plots); the terrain is cut out over them"},
        {"plots", "walls, fences, hedges and gates along plot lines (build step plots)"}};
    CLI::App* plotCmds[2];
    plo[1].contentLevel = 17;  // (much detail: small tiles)
    for (int i = 0; i < 2; ++i) {
        CLI::App* c = plotCmds[i] = app.add_subcommand(kPlots[i].first, kPlots[i].second);
        c->add_option("--ws", plo[i].ws, "workspace directory")->required();
        c->add_option("--out", plo[i].out, "output tileset directory")->required();
        c->add_option("--textures", plo[i].textures, "texture folder with plots/ and roads/ (\"\" for plain colours)")->capture_default_str();
        c->add_option("--view-error", plo[i].viewError, "error of the per-tile parents: the layer loads within ~29x this (m)")->capture_default_str();
        c->add_option("--detail-error", plo[i].detailError, "bars, wires, leaves and loungers within ~29x this (m)")->capture_default_str();
        c->add_option("--threads", plo[i].threads);
    }

    std::array<GroundsOptions, 2> gro;
    CLI::App* groundCmds[2];
    for (size_t i = 0; i < 2; ++i) {
        auto* c = groundCmds[i] = i ? app.add_subcommand("sites", "building sites: half-built houses, tower cranes, huts, machines, heaps, hoardings")
                                    : app.add_subcommand("sports", "sports grounds, playgrounds, golf, camping and bullrings");
        c->add_option("--ws", gro[i].ws, "workspace directory")->required();
        c->add_option("--out", gro[i].out, "output tileset directory")->required();
        c->add_option("--textures", gro[i].textures, "texture folder with sports/, plots/ and industry/ (\"\" for plain colours)")->capture_default_str();
        c->add_option("--view-error", gro[i].viewError, "error of the per-tile parents: the layer loads within ~29x this (m)")->capture_default_str();
        c->add_option("--detail-error", gro[i].detailError, "nets, seats, ropes and machinery within ~29x this (m)")->capture_default_str();
        c->add_option("--threads", gro[i].threads);
    }

    std::array<IndustryOptions, 2> indo;
    CLI::App* industry[2];
    for (size_t i = 0; i < 2; ++i) {
        auto* c = industry[i] = i ? app.add_subcommand("ships", "ships at their quays, at anchor and in marinas")
                                  : app.add_subcommand("industry", "ports and industry: storage tanks, silos, cranes, container stacks, pipes, refinery units, flares");
        c->add_option("--ws", indo[i].ws, "workspace directory")->required();
        c->add_option("--out", indo[i].out, "output tileset directory")->required();
        c->add_option("--textures", indo[i].textures, "texture folder with industry/, waterworks/ and roads/ (\"\" for plain colours)")->capture_default_str();
        c->add_option("--view-error", indo[i].viewError, "error of the per-tile parents: the layer loads within ~29x this (m)")->capture_default_str();
        c->add_option("--detail-error", indo[i].detailError, "wheels, pipes, machinery and lettering within ~29x this (m)")->capture_default_str();
        c->add_option("--close-error", indo[i].closeError, "railings, stairs, ladders and small fittings within ~29x this (m)")->capture_default_str();
        c->add_option("--far-level", indo[i].farLevel, "beyond the detail distance the tiles in one of this level are drawn as one (0: never)")->capture_default_str();
        c->add_option("--threads", indo[i].threads);
    }

    LandmarksOptions lmo;
    auto* landmarks = app.add_subcommand("landmarks", "placed 3D models (landmarks/landmarks.yaml, via the build step landmarks)");
    landmarks->add_option("--ws", lmo.ws, "workspace directory")->required();
    landmarks->add_option("--out", lmo.out, "output tileset directory")->required();
    landmarks->add_option("--clip", lmo.clip, "keep only landmarks anchored inside this polygon (default: the buffered AOI)");
    landmarks->add_option("--exclude", lmo.exclude, "leave out landmarks anchored in these polygons (GeoJSON or workspaces; repeatable)");

    DistrictOptions dio;
    auto* district = app.add_subcommand("district", "detailed districts made with Blender (<ws>/detail/, from tools/district.py), with distance levels");
    district->add_option("--ws", dio.ws, "workspace directory")->required();
    district->add_option("--out", dio.out, "output tileset directory")->required();
    district->add_option("--cell", dio.cell, "size of the closest tiles, m (twice and four times as large for the next levels)")->capture_default_str();
    district->add_option("--distance-per-error", dio.distancePerError,
                         "distance / geometric error at which the client changes levels (44: 1080 px, 75 degree view, screen-space error 16)")->capture_default_str();
    district->add_option("--view-distance", dio.viewDistance, "how far away buildings and ground are drawn, m")->capture_default_str();
    district->add_option("--skirt", dio.skirt, "depth of the walls down the edge of the district's ground, m")->capture_default_str();
    district->add_option("--threads", dio.threads);

    QueryOptions qo;
    auto* queryCmd = app.add_subcommand("query", "query/: ground, buildings and trees for height and line of sight questions anywhere, made from the finished layers");
    queryCmd->add_option("--out", qo.out, "tileset directory")->required();
    queryCmd->add_option("--threads", qo.threads);

    AssembleOptions ao;
    auto* assemble = app.add_subcommand("assemble", "root tileset.json + attribution + viewer + validation");
    assemble->add_option("--out", ao.out, "output tileset directory")->required();
    assemble->add_option("--style", ao.style, "folder web/ of talos-style (external/talos-style/web), for the look of the viewer");
    assemble->add_option("--validator", ao.validator, "validator command (default: npx --yes 3d-tiles-validator)");
    assemble->add_flag("!--no-validate", ao.validate, "skip 3d-tiles-validator");
    assemble->add_option("--validate-jobs", ao.validateJobs, "layer validators run at once")->capture_default_str();
    assemble->add_flag("--revalidate", ao.revalidate, "validate every layer, also those unchanged since their last report");

    WorldOptions wdo;
    auto* world = app.add_subcommand("world", "root tileset.json that loads several area tilesets as one");
    world->add_option("--out", wdo.out, "directory for the world tileset.json")->required();
    world->add_option("--tileset", wdo.tilesets, "area tileset directory (repeatable)")->required();

    MaterialsOptions mto;
    auto* materialsCmd = app.add_subcommand("materials", "rewrite materials.json (the physical material catalogue) in existing tileset folders");
    materialsCmd->add_option("dirs", mto.dirs, "tileset directories")->required();

    RegroupOptions rgo;
    auto* regroup = app.add_subcommand("regroup", "group the root's children of existing tilesets into a quadtree (faster traversal; same tiles drawn); re-running redoes it");
    regroup->add_option("tilesets", rgo.tilesets, "tileset.json files or their directories")->required();

    app.add_flag("--meshopt", Compression::meshopt,
                 "all layers: vertex and index data with EXT_meshopt_compression (lossless; clients need the extension)");
    app.add_flag("--ktx2", Compression::ktx2, "baked imagery as KTX2 / Basis Universal (KHR_texture_basisu)");

    app.add_option("--detail", Detail::names,
                   "use the detailed districts of the workspace: names, or \"all\". Give it to every layer: they leave the districts' "
                   "ground free, and `district` writes them")
        ->delimiter(',')->allow_extra_args(false);

    CLI11_PARSE(app, argc, argv);
    try {
        initGdal(argv[0]);
        // Every layer is made beside the finished one, which it replaces when it is complete (stage.hpp).
        const std::vector<std::string> options = lookOptions(argc, argv);
        const std::string name = app.get_subcommands().front()->get_name();
        auto layer = [&](auto opt, auto run) {
            StageRequest r{name, opt.ws, opt.out, false, false, options};
            if constexpr (requires { opt.resume; }) {
                r.resume = opt.resume;
                r.keep = true;  // its finished tiles, for --resume
            }
            return buildStaged(r, [&](const std::filesystem::path& folder) {
                opt.out = folder;
                return run(opt);
            });
        };
        if (*terrain) {
            if (!to.classTex) to.classTex = to.tex;
            return layer(to, runTerrain);
        }
        if (*buildings) return layer(bo, runBuildings);
        if (*trees) return layer(tro, runTrees);
        if (*crops) return layer(cro, runCrops);
        if (*water) return layer(wo, runWater);
        if (*ring[0]) return layer(hoo[0], runHorizon);
        if (*ring[1]) return layer(hoo[1], runHorizonWater);
        if (*around[0]) return layer(aro[0], runHorizonTowns);
        if (*around[1]) return layer(aro[1], runHorizonTrees);
        if (*around[2]) return layer(aro[2], runHorizonWoods);
        if (*roads) return layer(ro, runRoads);
        if (*furniture) return layer(fo, runFurniture);
        if (*airport) return layer(apo, runAirport);
        if (*power) return layer(pwo, runPower);
        if (*district) return layer(dio, runDistrict);
        if (*plotCmds[0]) return layer(plo[0], runPools);
        if (*plotCmds[1]) return layer(plo[1], runPlots);
        if (*waterworks) return layer(wwo, runWaterworks);
        if (*waterside) return layer(wso, runWaterside);
        if (*groundCmds[0]) return layer(gro[0], runSports);
        if (*groundCmds[1]) return layer(gro[1], runSites);
        if (*industry[0]) return layer(indo[0], runIndustry);
        if (*industry[1]) return layer(indo[1], runShips);
        if (*landmarks) return layer(lmo, runLandmarks);
        for (size_t i = 0; i < objCmds.size(); ++i)
            if (*objCmds[i].first) return layer(objCmds[i].second, kObj[i].run);
        if (*queryCmd)
            return buildStaged({name, "", qo.out, false, false, options}, [&](const std::filesystem::path& folder) {
                qo.in = qo.out;
                qo.out = folder;
                return runQuery(qo);
            });
        if (*assemble) return runAssemble(ao);
        if (*world) return runWorld(wdo);
        if (*regroup) return runRegroup(rgo);
        if (*materialsCmd) return runMaterials(mto);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
