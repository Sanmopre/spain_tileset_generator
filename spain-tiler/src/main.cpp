// spain-tiler: workspace (spain-fetch) -> self-contained 3D Tiles 1.1 folder.
#include <cstdio>
#include <exception>

#include <CLI/CLI.hpp>

#include "commands.hpp"
#include "common.hpp"
#include "workspace.hpp"

int main(int argc, char** argv) {
    using namespace st;
    CLI::App app{"spain-tiler: turn a spain-fetch workspace into a 3D Tiles 1.1 folder"};
    app.require_subcommand(1);

    TerrainOptions to;
    auto* terrain = app.add_subcommand("terrain", "textured terrain with baked imagery and land-cover class maps");
    terrain->add_option("--ws", to.ws, "workspace directory")->required();
    terrain->add_option("--out", to.out, "output tileset directory")->required();
    terrain->add_option("--leaf-level", to.leafLevel, "deepest (imagery) level")->capture_default_str();
    terrain->add_option("--geom-level", to.geomLevel, "level where geometry stops gaining detail")->capture_default_str();
    terrain->add_option("--mesh-error", to.meshError, "mesh height tolerance at the geometry level, m (0.5 for MDT05; 2 for MDT25)")->capture_default_str();
    terrain->add_option("--min-level", to.minLevel, "root level (default: auto from the AOI)");
    terrain->add_option("--split-level", to.splitLevel, "external sub-tileset level")->capture_default_str();
    terrain->add_option("--tex", to.tex, "colour texture size (px)")->capture_default_str();
    terrain->add_option("--class-tex", to.classTex, "class map size (px, default = --tex)");
    terrain->add_option("--jpeg-quality", to.jpegQuality)->capture_default_str();
    terrain->add_option("--texel-error", to.texelError,
                        "imagery geometric error in texels (16 = ~1 texel per pixel at the default SSE of 16)")
        ->capture_default_str();
    terrain->add_option("--threads", to.threads, "worker threads (default: all cores)");
    terrain->add_option("--clip", to.clip, "keep only the inside of this polygon (GeoJSON, or a workspace: its buffered AOI)");
    terrain->add_option("--exclude", to.exclude, "cut out these polygons (GeoJSON or workspaces; repeatable)");
    terrain->add_flag("--unlit", to.unlit, "add KHR_materials_unlit (orthos already contain shadows)");
    terrain->add_flag("!--no-metadata", to.metadata, "omit EXT_mesh_features / EXT_structural_metadata");
    terrain->add_flag("--implicit", to.implicit, "implicit tiling (M7, not implemented)");
    terrain->add_flag("--ktx2", to.ktx2, "KTX2/Basis textures (M7, not implemented)");
    terrain->add_flag("--meshopt", to.meshopt, "EXT_meshopt_compression (M7, not implemented)");

    BuildingsOptions bo;
    auto* buildings = app.add_subcommand("buildings", "extruded OSM building footprints with metadata");
    buildings->add_option("--ws", bo.ws, "workspace directory")->required();
    buildings->add_option("--out", bo.out, "output tileset directory")->required();
    buildings->add_option("--threads", bo.threads);
    buildings->add_option("--textures", bo.textures, "facade/roof texture folder with textures.json (\"\" for untextured)")
        ->capture_default_str();
    buildings->add_option("--box-min-area", bo.coarseMinArea, "smallest footprint (m^2) that gets a distant box")
        ->capture_default_str();
    buildings->add_option("--detail-error", bo.detailError, "geometric error of the box level (sets the detail distance)")
        ->capture_default_str();

    TreesOptions tro;
    auto* trees = app.add_subcommand("trees", "trees from OSM points and forest/shrub land cover");
    trees->add_option("--ws", tro.ws, "workspace directory")->required();
    trees->add_option("--out", tro.out, "output tileset directory")->required();
    trees->add_flag("!--no-instancing", tro.instancing, "write merged meshes instead of EXT_mesh_gpu_instancing");
    trees->add_option("--density-scale", tro.densityScale, "multiply classes.yaml densities")->capture_default_str();
    trees->add_option("--seed", tro.seed)->capture_default_str();
    trees->add_option("--assets", tro.assets, "tree asset folder with trees.json (\"\" for procedural models)")->capture_default_str();
    trees->add_flag("--textured", tro.textured, "add the textured models close up (default: low-poly proxies only)");
    trees->add_option("--asset-error", tro.assetError, "geometric error of the proxy tiles; textured models within ~29x")->capture_default_str();
    trees->add_flag("!--no-billboards", tro.billboards, "draw the coarse levels with the low-poly models instead of billboards");
    trees->add_option("--lod-errors", tro.lodErrors, "geometric errors of the coarse levels 11, 13, 14 (distance ~44x at 1080 px)")
        ->expected(3)->capture_default_str();
    trees->add_option("--far-share", tro.farShare, "share of the trees in the far level beyond the coarsest one (0 = none)")->capture_default_str();
    trees->add_option("--far-error", tro.farError, "geometric error of the far level (coarsest level within ~44x at 1080 px)")->capture_default_str();
    trees->add_option("--shadow-min-level", tro.shadowMinLevel, "billboard levels below this one (and the far level) cast no shadows")->capture_default_str();
    trees->add_option("--root-error", tro.rootError, "no trees beyond ~44x this at 1080 px")->capture_default_str();
    trees->add_option("--threads", tro.threads);

    WaterOptions wo;
    auto* water = app.add_subcommand("water", "water surfaces (OSM water polygons + waterways) for engine water materials");
    water->add_option("--ws", wo.ws, "workspace directory")->required();
    water->add_option("--out", wo.out, "output tileset directory")->required();
    water->add_option("--waterways", wo.waterways, "OSM waterway kinds drawn as flowing water (e.g. river canal stream)")
        ->capture_default_str();
    water->add_option("--surface-offset", wo.surfaceOffset, "metres above the water level")->capture_default_str();
    water->add_option("--max-edge", wo.maxEdge, "longest triangle edge on lakes (m)")->capture_default_str();
    water->add_option("--sea-max-edge", wo.seaMaxEdge, "longest triangle edge on the sea (m)")->capture_default_str();
    water->add_option("--clip", wo.clip, "keep only the inside of this polygon (default: the buffered AOI)");
    water->add_option("--exclude", wo.exclude, "cut out these polygons (GeoJSON or workspaces; repeatable)");
    water->add_option("--threads", wo.threads);

    RoadsOptions ro;
    auto* roads = app.add_subcommand("roads", "OSM roads as textured ribbons draped on the DEM, with painted lines and bridges");
    roads->add_option("--ws", ro.ws, "workspace directory")->required();
    roads->add_option("--out", ro.out, "output tileset directory")->required();
    roads->add_option("--textures", ro.textures, "texture folder with textures.json (\"\" for untextured)")->capture_default_str();
    roads->add_option("--view-error", ro.viewError, "error of the per-tile parents: roads load within ~29x this (m)")
        ->capture_default_str();
    roads->add_option("--surface-offset", ro.surfaceOffset, "metres above the DEM")->capture_default_str();
    roads->add_option("--step", ro.step, "metres between cross-sections")->capture_default_str();
    roads->add_option("--threads", ro.threads);

    FurnitureOptions fo;
    auto* furniture = app.add_subcommand("furniture", "OSM street furniture (lamps, signs, bus stops, benches, gates...) as 3D models");
    furniture->add_option("--ws", fo.ws, "workspace directory")->required();
    furniture->add_option("--out", fo.out, "output tileset directory")->required();
    furniture->add_option("--assets", fo.assets, "folder with furniture.json")->capture_default_str();
    furniture->add_option("--view-error", fo.viewError, "error of the per-tile parents: objects load within ~29x this (m)")
        ->capture_default_str();
    furniture->add_option("--threads", fo.threads);

    AirportOptions apo;
    auto* airport = app.add_subcommand("airport", "OSM airports: runways, taxiways and aprons with ICAO markings, lights and signs");
    airport->add_option("--ws", apo.ws, "workspace directory")->required();
    airport->add_option("--out", apo.out, "output tileset directory")->required();
    airport->add_option("--textures", apo.textures, "texture folder with textures.json (asphalt, concrete; \"\" for untextured)")->capture_default_str();
    airport->add_option("--texture-scale", apo.textureScale, "pavement texture size multiplier")->capture_default_str();
    airport->add_option("--light-strength", apo.lightStrength, "multiplies the lights' emissive strength (4-8 by colour)")->capture_default_str();
    airport->add_option("--threads", apo.threads);

    AssembleOptions ao;
    auto* assemble = app.add_subcommand("assemble", "root tileset.json + attribution + viewer + validation");
    assemble->add_option("--out", ao.out, "output tileset directory")->required();
    assemble->add_option("--validator", ao.validator, "validator command (default: npx --yes 3d-tiles-validator)");
    assemble->add_flag("!--no-validate", ao.validate, "skip 3d-tiles-validator");

    WorldOptions wdo;
    auto* world = app.add_subcommand("world", "root tileset.json that loads several area tilesets as one");
    world->add_option("--out", wdo.out, "directory for the world tileset.json")->required();
    world->add_option("--tileset", wdo.tilesets, "area tileset directory (repeatable)")->required();

    RegroupOptions rgo;
    auto* regroup = app.add_subcommand("regroup", "group the root's children of existing tilesets into a quadtree (faster traversal; same tiles drawn); re-running redoes it");
    regroup->add_option("tilesets", rgo.tilesets, "tileset.json files or their directories")->required();

    CLI11_PARSE(app, argc, argv);
    try {
        initGdal(argv[0]);
        if (*terrain) return runTerrain(to.classTex ? to : [&] { auto c = to; c.classTex = c.tex; return c; }());
        if (*buildings) return runBuildings(bo);
        if (*trees) return runTrees(tro);
        if (*water) return runWater(wo);
        if (*roads) return runRoads(ro);
        if (*furniture) return runFurniture(fo);
        if (*airport) return runAirport(apo);
        if (*assemble) return runAssemble(ao);
        if (*world) return runWorld(wdo);
        if (*regroup) return runRegroup(rgo);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
