// tiler assemble: root tileset.json over terrain/buildings/trees/water/roads/furniture/airport/landmarks, attribution, viewer, validation.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

#include "commands.hpp"
#include "common.hpp"
#include "materials.hpp"

namespace st {

namespace {

const char* kViewer = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Digital twin - reference viewer</title>
<!-- CesiumJS is loaded from a CDN for convenience; the tileset itself has no network references. -->
<script src="https://cdn.jsdelivr.net/npm/cesium@1.120.0/Build/Cesium/Cesium.js"></script>
<link href="https://cdn.jsdelivr.net/npm/cesium@1.120.0/Build/Cesium/Widgets/widgets.css" rel="stylesheet">
<!-- The TALOS style, copied here by "tiler assemble --style". Without it the page works, but looks bare. -->
<link href="style/talos.css" rel="stylesheet">
<style>
  html, body, #c { width: 100%; height: 100%; margin: 0; overflow: hidden; }
  #panel { position: absolute; top: 14px; left: 14px; width: 330px; max-height: calc(100% - 28px); overflow: auto; padding: 14px 16px; }
  #panel h1 { margin: 0 0 8px; }
  #panel label { display: flex; align-items: center; justify-content: space-between; gap: 10px; min-height: 28px; font-size: 13px; }
  #panel hr { border: 0; border-top: 1px solid var(--line, #888); margin: 8px 0; }
  #legend { font-size: 12px; line-height: 1.7; color: var(--soft, inherit); }
  #legend span { display: inline-block; width: 10px; height: 10px; margin: 0 4px 0 8px; border-radius: 3px; }
  #info { margin-top: 8px; white-space: pre-wrap; overflow-wrap: anywhere; font-size: 12px; font-variant-numeric: tabular-nums; color: var(--cyan, inherit); }
</style>
</head>
<body>
<div id="c"></div>
<div id="panel" class="glass">
  <h1>Digital twin</h1>
  <label>Terrain (baked orthophoto) <input type="checkbox" id="tTerrain" checked></label>
  <label>Buildings <input type="checkbox" id="tBuildings" checked></label>
  <label>Trees <input type="checkbox" id="tTrees" checked></label>
  <label>Water <input type="checkbox" id="tWater" checked></label>
  <label>Roads <input type="checkbox" id="tRoads" checked></label>
  <label>Street furniture <input type="checkbox" id="tFurniture" checked></label>
  <label>Airport <input type="checkbox" id="tAirport" checked></label>
  <label>Landmarks (placed models) <input type="checkbox" id="tLandmarks" checked></label>
  <label>Detailed districts <input type="checkbox" id="tDistrict" checked></label>
  <hr>
  <label>Colour terrain by land-cover class <input type="checkbox" id="tClasses"></label>
  <label>Lit terrain (orthos already contain sun shadows) <input type="checkbox" id="tLit"></label>
  <label>Screen-space error <input type="range" id="sse" min="1" max="32" value="16"> <b id="sseV">16</b></label>
  <div id="legend"></div>
  <div id="info">click a building or the terrain</div>
</div>
<script type="module">
const base = new URL('../', window.location.href);
const viewer = new Cesium.Viewer('c', {
  baseLayer: false, baseLayerPicker: false, geocoder: false, timeline: false, animation: false,
  sceneModePicker: false, navigationHelpButton: false, infoBox: false, selectionIndicator: false,
  terrainProvider: new Cesium.EllipsoidTerrainProvider()
});
viewer.scene.globe.baseColor = Cesium.Color.fromCssColorString('#1b2732');
viewer.scene.globe.showGroundAtmosphere = false;
viewer.scene.skyAtmosphere.show = true;

const classes = (await (await fetch(new URL('landcover_classes.json', base))).json()).classes;
document.getElementById('legend').innerHTML = classes.map(c =>
  `<span style="background:rgb(${c.color.join(',')})"></span>${c.name}`).join('');
const glslColor = 'vec3 classColor(int id) {\n' + classes.map(c =>
  `  if (id == ${c.id}) return vec3(${c.color.map(v => (v / 255).toFixed(3)).join(', ')});`).join('\n') +
  '\n  return vec3(1.0, 0.0, 1.0);\n}\n';
const photoUnlit = new Cesium.CustomShader({ lightingModel: Cesium.LightingModel.UNLIT });
const photoLit = new Cesium.CustomShader({ lightingModel: Cesium.LightingModel.PBR });
const classShader = new Cesium.CustomShader({
  lightingModel: Cesium.LightingModel.UNLIT,
  fragmentShaderText: glslColor + `
void fragmentMain(FragmentInput fsInput, inout czm_modelMaterial material) {
  // the feature ID set is labelled "landcover" in EXT_mesh_features; Cesium exposes it by label
  int id = fsInput.featureIds.landcover;
  material.diffuse = mix(material.diffuse, classColor(id), 0.8);
}`
});

async function load(path, opts = {}) {
  try { return viewer.scene.primitives.add(await Cesium.Cesium3DTileset.fromUrl(new URL(path, base).href, opts)); }
  catch (e) { console.warn('could not load', path, e); return null; }
}
// 16 = the cesium-native default (Godot, Unreal, Unity): the tileset's errors are tuned for it
const terrain = await load('terrain/tileset.json', { maximumScreenSpaceError: 16 });
const buildings = await load('buildings/tileset.json');
const trees = await load('trees/tileset.json');
const water = await load('water/tileset.json');
const roads = await load('roads/tileset.json');
const furniture = await load('furniture/tileset.json');
const airport = await load('airport/tileset.json');
const landmarks = await load('landmarks/tileset.json');
const district = await load('district/tileset.json');
const sets = { tTerrain: terrain, tBuildings: buildings, tTrees: trees, tWater: water, tRoads: roads, tFurniture: furniture, tAirport: airport, tLandmarks: landmarks, tDistrict: district };
// URL parameters: ?lon=&lat=&h=&heading=&pitch= sets the camera, ?classes=1 starts in class mode
const q = new URLSearchParams(window.location.search);
if (q.has('classes')) document.getElementById('tClasses').checked = true;
if (terrain) terrain.customShader = photoUnlit;
if (q.has('lon')) {
  viewer.camera.setView({
    destination: Cesium.Cartesian3.fromDegrees(Number(q.get('lon')), Number(q.get('lat')), Number(q.get('h') || 3000)),
    orientation: { heading: Cesium.Math.toRadians(Number(q.get('heading') || 0)),
                   pitch: Cesium.Math.toRadians(Number(q.get('pitch') || -45)), roll: 0 } });
} else if (terrain) viewer.zoomTo(terrain);

function shade() {
  if (!terrain) return;
  if (document.getElementById('tClasses').checked) terrain.customShader = classShader;
  else terrain.customShader = document.getElementById('tLit').checked ? photoLit : photoUnlit;
}
for (const id of Object.keys(sets))
  document.getElementById(id).onchange = e => { if (sets[id]) sets[id].show = e.target.checked; };
document.getElementById('tClasses').onchange = shade;
document.getElementById('tLit').onchange = shade;
shade();
document.getElementById('sse').oninput = e => {
  document.getElementById('sseV').textContent = e.target.value;
  for (const t of Object.values(sets)) if (t) t.maximumScreenSpaceError = Number(e.target.value);
};

new Cesium.ScreenSpaceEventHandler(viewer.scene.canvas).setInputAction(ev => {
  const info = document.getElementById('info');
  const f = viewer.scene.pick(ev.position);
  const p = viewer.scene.pickPosition(ev.position);
  let txt = '';
  if (Cesium.defined(p)) {
    const c = Cesium.Cartographic.fromCartesian(p);
    txt += `lon ${Cesium.Math.toDegrees(c.longitude).toFixed(6)}  lat ${Cesium.Math.toDegrees(c.latitude).toFixed(6)}\n` +
           `h_ellipsoid ${c.height.toFixed(2)} m\n`;
  }
  if (f instanceof Cesium.Cesium3DTileFeature)
    for (const k of f.getPropertyIds()) txt += `${k}: ${f.getProperty(k)}\n`;
  else if (f && f.content && f.content.tile && f.content.tile.metadata) {  // landmarks: tile metadata
    const m = f.content.tile.metadata;
    for (const k of m.getPropertyIds()) txt += `${k}: ${m.getProperty(k)}\n`;
  }
  info.textContent = txt || 'nothing picked';
}, Cesium.ScreenSpaceEventType.LEFT_CLICK);
</script>
</body>
</html>
)HTML";

std::string nowIso() {
    const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    char buf[32];
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

}  // namespace

int runAssemble(const AssembleOptions& o) {
    const fs::path out = fs::absolute(o.out);
    Region total;
    double maxErr = 0;
    json children = json::array();
    std::vector<std::string> layers;
    // Every layer is a 3D Tiles 1.1 group, so clients can tell from the root tileset.json what a content is
    // and which material it wants (water/tileset.json -> material "water").
    struct LayerInfo { const char* name; const char* material; bool water; };
    static const LayerInfo kLayers[] = {{"terrain", "terrain", false},
                                        {"buildings", "building", false},
                                        {"trees", "tree", false},
                                        {"crops", "tree", false},
                                        {"water", "water", true},
                                        {"roads", "road", false},
                                        {"furniture", "furniture", false},
                                        {"airport", "airport", false},
                                        {"power", "power", false},
                                        {"rail", "rail", false},
                                        {"barriers", "barrier", false},
                                        {"plots", "barrier", false},
                                        {"pools", "pool", false},
                                        {"greenhouses", "greenhouse", false},
                                        {"energy", "energy", false},
                                        {"masts", "mast", false},
                                        {"structures", "structure", false},
                                        {"waterworks", "structure", false},
                                        {"industry", "structure", false},
                                        {"ships", "structure", false},
                                        {"district", "district", false},
                                        {"landmarks", "model", false}};
    json groups = json::array();
    for (const auto& [layer, material, isWater] : kLayers) {
        const fs::path p = out / layer / "tileset.json";
        if (!fs::exists(p)) {
            std::printf("assemble: no %s layer, skipping\n", layer);
            continue;
        }
        const json t = readJsonFile(p);
        const Region r = Region::fromJson(t["root"]["boundingVolume"]);
        const double ge = t["geometricError"].get<double>();
        total.add(r);
        maxErr = std::max(maxErr, ge);
        children.push_back({{"boundingVolume", r.toJson()}, {"geometricError", ge},
                            {"content", {{"uri", std::string(layer) + "/tileset.json"}, {"group", groups.size()}}}});
        groups.push_back({{"class", "layer"},
                          {"properties", {{"name", layer}, {"material", material}, {"is_water", isWater}}}});
        layers.push_back(layer);
    }
    if (children.empty()) throw std::runtime_error("nothing to assemble in " + out.string());

    json extras = {{"digital_twin", {{"generated", nowIso()}, {"layers", layers}}}};
    // Physical material catalogue: every glTF material carries extras.surface_material = one of its ids.
    writeJson(out / "materials.json", materials::catalogueDocument(), 1);
    extras["digital_twin"]["materials"] = "materials.json";
    // Lists of the buildings that can be named and switched (tiler district); the paths are relative to this file.
    if (fs::exists(out / "district" / "buildings.json")) extras["digital_twin"]["buildings"] = json::array({"district/buildings.json"});
    if (fs::exists(out / "source_manifest.json")) extras["digital_twin"]["sources"] = readJsonFile(out / "source_manifest.json");
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", maxErr}, {"refine", "ADD"}, {"children", children}};
    json doc = tilesetDoc(root, maxErr * 2, extras);
    doc["schema"] = {{"id", "layers"},
                     {"classes",
                      {{"layer",
                        {{"name", "Tileset layer"},
                         {"properties",
                          {{"name", {{"type", "STRING"}, {"description", "terrain, buildings, trees, crops, water, roads, furniture, airport, district or landmarks"}}},
                           {"material",
                            {{"type", "STRING"}, {"description", "material family a client should render it with"}}},
                           {"is_water", {{"type", "BOOLEAN"}}}}}}}}}};
    doc["groups"] = groups;
    writeJson(out / "tileset.json", doc, 1);

    // Attribution
    std::ostringstream att;
    att << "Digital twin tileset - data attribution\n\n";
    json lines = extras["digital_twin"].value("sources", json::object()).value("attribution", json::array());
    if (lines.empty()) {
        std::printf("assemble: WARNING the workspace manifest lists no attribution: ATTRIBUTION.txt is incomplete\n");
        lines = {"(the workspace manifest lists no attribution: add the sources' credits here)"};
    }
    for (auto& l : lines) att << "- " << l.get<std::string>() << "\n";
    for (const auto& [layer, title] : {std::pair{"landmarks", "3D models placed as landmarks"}, {"district", "Detailed districts"}}) {
        if (!fs::exists(out / layer / "tileset.json")) continue;  // these carry their own credits and licences
        const json lm = readJsonFile(out / layer / "tileset.json");
        const json credits = lm["asset"].value("extras", json::object()).value("digital_twin", json::object()).value("attribution", json::array());
        if (!credits.empty()) att << "\n" << title << ":\n";
        for (auto& l : credits) att << "- " << l.get<std::string>() << "\n";
    }
    att << "\nThis tileset is a derived database of OpenStreetMap data: if you share it, the ODbL terms apply to it.\n";
    std::ofstream(out / "ATTRIBUTION.txt", std::ios::binary) << att.str();

    fs::create_directories(out / "viewer");
    std::ofstream(out / "viewer" / "index.html", std::ios::binary) << kViewer;
    if (!o.style.empty()) {
        const fs::path from = o.style, to = out / "viewer" / "style";
        fs::create_directories(to);
        for (const char* name : {"talos.css", "manrope.woff2", "manrope.LICENSE.txt"}) {
            std::error_code err;
            fs::copy_file(from / name, to / name, fs::copy_options::overwrite_existing, err);
            if (err) std::printf("assemble: the viewer goes without %s: %s\n", (from / name).string().c_str(), err.message().c_str());
        }
    }
    std::printf("assemble: wrote tileset.json (%zu layers), ATTRIBUTION.txt, viewer/index.html\n", children.size());
    std::printf("          view: python -m http.server 8000 --directory \"%s\"  then open http://localhost:8000/viewer/\n",
                out.string().c_str());

    if (!o.validate) return 0;
    std::string cmd = o.validator;
    if (cmd.empty()) {
        const char* env = std::getenv("TILER_VALIDATOR");
        cmd = env ? env : "npx --yes 3d-tiles-validator";
    }
    // Validation in parts: the assembled root alone (external tilesets not followed: seconds), then every layer in
    // its own validator process, `validateJobs` at a time. A layer whose tileset.json is older than its last report
    // keeps that report (every layer step rewrites its tileset.json), so a rerun validates only the layers rebuilt.
    // validation_report.json sums them up.
    auto runValidator = [&](const std::string& command, const fs::path& tileset, const fs::path& report) {
        fs::remove(report);
        const std::string full = command + " --tilesetFile \"" + tileset.string() + "\" --reportFile \"" + report.string() + "\"";
#ifdef _WIN32
        const int rc = std::system(("\"" + full + "\" > NUL 2>&1").c_str());
#else
        const int rc = std::system((full + " > /dev/null 2>&1").c_str());
#endif
        return fs::exists(report) ? json(readJsonFile(report)) : json({{"validator_exit", rc}});
    };
    // the root: the same options plus "do not follow external tilesets"
    std::string rootCmd = cmd;
    {
        json opts = json::object();
        const std::string key = "--optionsFile ";
        if (const size_t k = rootCmd.find(key); k != std::string::npos) {
            size_t a = k + key.size(), e;
            if (rootCmd[a] == '"') { e = rootCmd.find('"', a + 1); opts = readJsonFile(rootCmd.substr(a + 1, e - a - 1)); ++e; }
            else { e = rootCmd.find(' ', a); if (e == std::string::npos) e = rootCmd.size(); opts = readJsonFile(rootCmd.substr(a, e - a)); }
            rootCmd.erase(k, e - k);
        }
        opts["excludeContentTypes"] = json::array({"CONTENT_TYPE_TILESET"});
        writeJson(out / "validation_root_options.json", opts, 1);
        rootCmd += " --optionsFile \"" + (out / "validation_root_options.json").string() + "\"";
    }
    std::printf("validate: %s (root; then %zu layers, %u at a time)\n", cmd.c_str(), layers.size(), o.validateJobs);
    std::fflush(stdout);
    Timer vt;
    json rootRep = runValidator(rootCmd, out / "tileset.json", out / "validation_root.json");
    fs::remove(out / "validation_root_options.json");
    std::vector<json> layerReps(layers.size());
    std::vector<char> reused(layers.size(), 0);
    std::vector<size_t> todo;
    for (size_t i = 0; i < layers.size(); ++i) {
        const fs::path dir = out / layers[i];
        const fs::path rep = dir / "validation_report.json";
        if (!o.revalidate && fs::exists(rep) && fs::last_write_time(rep) >= fs::last_write_time(dir / "tileset.json")) {
            layerReps[i] = readJsonFile(rep);
            reused[i] = 1;
        } else {
            todo.push_back(i);
        }
    }
    // layers with the most files first, so the long ones (terrain) start at once
    std::vector<size_t> files(layers.size(), 0);
    for (size_t i : todo)
        for (auto it = fs::recursive_directory_iterator(out / layers[i]); it != fs::recursive_directory_iterator(); ++it) ++files[i];
    std::sort(todo.begin(), todo.end(), [&](size_t a, size_t b) { return files[a] > files[b]; });
    parallelFor(todo.size(), std::max(1u, o.validateJobs), [&](size_t k, unsigned) {
        const size_t i = todo[k];
        const fs::path dir = out / layers[i];
        Timer t;
        layerReps[i] = runValidator(cmd, dir / "tileset.json", dir / "validation_report.json");
        std::printf("validate: %-12s %d errors, %d warnings (%.0fs)\n", layers[i].c_str(),
                    layerReps[i].value("numErrors", -1), layerReps[i].value("numWarnings", -1), t.seconds());
        std::fflush(stdout);
    });
    // summary report
    int errors = 0, warnings = 0, infos = 0;
    bool missing = false;
    json issues = json::array();
    auto addRep = [&](const json& r, const std::string& path) {
        if (!r.contains("numErrors")) {
            missing = true;
            return;
        }
        errors += r.value("numErrors", 0);
        warnings += r.value("numWarnings", 0);
        infos += r.value("numInfos", 0);
        if (r.contains("issues") && !r["issues"].empty())
            issues.push_back({{"type", "LAYER_VALIDATION"}, {"path", path}, {"severity", r.value("numErrors", 0) ? "ERROR" : "WARNING"},
                              {"message", path + " caused validation issues"}, {"causes", r["issues"]}});
    };
    addRep(rootRep, "tileset.json");
    json perLayer = json::object();
    for (size_t i = 0; i < layers.size(); ++i) {
        const std::string l = layers[i];
        addRep(layerReps[i], l + "/tileset.json");
        perLayer[l] = {{"errors", layerReps[i].value("numErrors", -1)}, {"warnings", layerReps[i].value("numWarnings", -1)},
                       {"reused", bool(reused[i])}};
    }
    const fs::path report = out / "validation_report.json";
    writeJson(report, {{"numErrors", errors}, {"numWarnings", warnings}, {"numInfos", infos}, {"layers", perLayer},
                       {"issues", issues}}, 1);
    if (missing) {
        std::printf("validate: the validator did not run for some parts; install Node.js and 3d-tiles-validator\n");
        return 2;
    }
    size_t nReused = 0;
    for (char r : reused) nReused += r;
    std::printf("validate: %d errors, %d warnings, %d infos (%zu layers validated, %zu unchanged since their last report; "
                "%.0fs; report: %s)\n", errors, warnings, infos, todo.size(), nReused, vt.seconds(), report.string().c_str());
    // print the first few issues
    int shown = 0;
    std::function<void(const json&, int)> walk = [&](const json& list, int depth) {
        for (auto& i : list) {
            if (shown >= 12) return;
            std::printf("  %*s%s %s: %s\n", depth * 2, "", i.value("severity", "").c_str(), i.value("type", "").c_str(),
                        i.value("message", "").substr(0, 200).c_str());
            ++shown;
            if (i.contains("causes")) walk(i["causes"], depth + 1);
        }
    };
    walk(issues, 0);
    return errors ? 1 : 0;
}

}  // namespace st
