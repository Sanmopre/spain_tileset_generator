// spain-tiler assemble: root tileset.json over terrain/buildings/trees/water/roads/furniture/airport/landmarks, attribution, viewer, validation.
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
<title>Spain Digital Twin - reference viewer</title>
<!-- CesiumJS is loaded from a CDN for convenience; the tileset itself has no network references. -->
<script src="https://cdn.jsdelivr.net/npm/cesium@1.120.0/Build/Cesium/Cesium.js"></script>
<link href="https://cdn.jsdelivr.net/npm/cesium@1.120.0/Build/Cesium/Widgets/widgets.css" rel="stylesheet">
<style>
  html, body, #c { width: 100%; height: 100%; margin: 0; overflow: hidden; font: 13px system-ui, sans-serif; }
  #panel { position: absolute; top: 8px; left: 8px; background: rgba(30,32,36,.88); color: #eee; padding: 10px 12px;
           border-radius: 6px; max-width: 340px; line-height: 1.6; }
  #panel h1 { font-size: 14px; margin: 0 0 6px; }
  #info { margin-top: 8px; white-space: pre-wrap; font-family: ui-monospace, monospace; font-size: 12px; }
  #legend span { display: inline-block; width: 10px; height: 10px; margin: 0 4px 0 8px; border-radius: 2px; }
  label { display: block; }
</style>
</head>
<body>
<div id="c"></div>
<div id="panel">
  <h1>Spain Digital Twin &mdash; reference viewer</h1>
  <label><input type="checkbox" id="tTerrain" checked> terrain (baked PNOA)</label>
  <label><input type="checkbox" id="tBuildings" checked> buildings</label>
  <label><input type="checkbox" id="tTrees" checked> trees</label>
  <label><input type="checkbox" id="tWater" checked> water</label>
  <label><input type="checkbox" id="tRoads" checked> roads</label>
  <label><input type="checkbox" id="tFurniture" checked> street furniture</label>
  <label><input type="checkbox" id="tAirport" checked> airport</label>
  <label><input type="checkbox" id="tLandmarks" checked> landmarks (placed models)</label>
  <label><input type="checkbox" id="tClasses"> colour terrain by land-cover class</label>
  <label><input type="checkbox" id="tLit"> lit terrain (orthos already contain sun shadows)</label>
  <label>screen-space error <input type="range" id="sse" min="1" max="32" value="16"> <span id="sseV">16</span></label>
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
viewer.scene.globe.baseColor = Cesium.Color.fromCssColorString('#2a2e33');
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
const sets = { tTerrain: terrain, tBuildings: buildings, tTrees: trees, tWater: water, tRoads: roads, tFurniture: furniture, tAirport: airport, tLandmarks: landmarks };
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
                                        {"water", "water", true},
                                        {"roads", "road", false},
                                        {"furniture", "furniture", false},
                                        {"airport", "airport", false},
                                        {"power", "power", false},
                                        {"rail", "rail", false},
                                        {"barriers", "barrier", false},
                                        {"greenhouses", "greenhouse", false},
                                        {"energy", "energy", false},
                                        {"structures", "structure", false},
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

    json extras = {{"spain_digital_twin", {{"generated", nowIso()}, {"layers", layers}}}};
    // Physical material catalogue: every glTF material carries extras.spain_material = one of its ids.
    writeJson(out / "materials.json",
              {{"description", "Physical surface materials for sensor simulation (thermal IR, LiDAR, radar, friction). "
                               "Each glTF material names its entry in extras.spain_material; terrain pixels through "
                               "landcover_classes.json (material)."},
               {"materials", materials::catalogue()}},
              1);
    extras["spain_digital_twin"]["materials"] = "materials.json";
    if (fs::exists(out / "source_manifest.json")) extras["spain_digital_twin"]["sources"] = readJsonFile(out / "source_manifest.json");
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", maxErr}, {"refine", "ADD"}, {"children", children}};
    json doc = tilesetDoc(root, maxErr * 2, extras);
    doc["schema"] = {{"id", "spain_layers"},
                     {"classes",
                      {{"layer",
                        {{"name", "Tileset layer"},
                         {"properties",
                          {{"name", {{"type", "STRING"}, {"description", "terrain, buildings, trees, water, roads, furniture, airport or landmarks"}}},
                           {"material",
                            {{"type", "STRING"}, {"description", "material family a client should render it with"}}},
                           {"is_water", {{"type", "BOOLEAN"}}}}}}}}}};
    doc["groups"] = groups;
    writeJson(out / "tileset.json", doc, 1);

    // Attribution
    std::ostringstream att;
    att << "Spain Digital Twin tileset - data attribution\n\n";
    json lines = extras["spain_digital_twin"].value("sources", json::object()).value("attribution", json::array());
    if (lines.empty())
        lines = {"© Instituto Geográfico Nacional de España (MDT05, PNOA, SIOSE AR), CC BY 4.0",
                 "ESA WorldCover 2021 v200, © ESA WorldCover project, CC BY 4.0",
                 "© OpenStreetMap contributors, ODbL 1.0"};
    for (auto& l : lines) att << "- " << l.get<std::string>() << "\n";
    if (fs::exists(out / "landmarks" / "tileset.json")) {  // placed models carry their own credits and licences
        const json lm = readJsonFile(out / "landmarks" / "tileset.json");
        const json credits = lm["asset"].value("extras", json::object()).value("spain_digital_twin", json::object()).value("attribution", json::array());
        if (!credits.empty()) att << "\n3D models placed as landmarks:\n";
        for (auto& l : credits) att << "- " << l.get<std::string>() << "\n";
    }
    att << "\nThis tileset is a derived database of OpenStreetMap data: if you share it, the ODbL terms apply to it.\n";
    std::ofstream(out / "ATTRIBUTION.txt", std::ios::binary) << att.str();

    fs::create_directories(out / "viewer");
    std::ofstream(out / "viewer" / "index.html", std::ios::binary) << kViewer;
    std::printf("assemble: wrote tileset.json (%zu layers), ATTRIBUTION.txt, viewer/index.html\n", children.size());
    std::printf("          view: python -m http.server 8000 --directory \"%s\"  then open http://localhost:8000/viewer/\n",
                out.string().c_str());

    if (!o.validate) return 0;
    std::string cmd = o.validator;
    if (cmd.empty()) {
        const char* env = std::getenv("SPAIN_TILER_VALIDATOR");
        cmd = env ? env : "npx --yes 3d-tiles-validator";
    }
    const fs::path report = out / "validation_report.json";
    fs::remove(report);
    const std::string full = cmd + " --tilesetFile \"" + (out / "tileset.json").string() + "\" --reportFile \"" +
                             report.string() + "\"";
    std::printf("validate: %s\n", full.c_str());
    std::fflush(stdout);
#ifdef _WIN32
    const int rc = std::system(("\"" + full + "\" > NUL 2>&1").c_str());
#else
    const int rc = std::system((full + " > /dev/null 2>&1").c_str());
#endif
    if (!fs::exists(report)) {
        std::printf("validate: validator did not run (exit %d); install Node.js and 3d-tiles-validator\n", rc);
        return 2;
    }
    const json rep = readJsonFile(report);
    const int errors = rep.value("numErrors", 0), warnings = rep.value("numWarnings", 0), infos = rep.value("numInfos", 0);
    std::printf("validate: %d errors, %d warnings, %d infos (report: %s)\n", errors, warnings, infos,
                report.string().c_str());
    // print the first few issues
    int shown = 0;
    std::function<void(const json&, int)> walk = [&](const json& issues, int depth) {
        for (auto& i : issues) {
            if (shown >= 12) return;
            std::printf("  %*s%s %s: %s\n", depth * 2, "", i.value("severity", "").c_str(), i.value("type", "").c_str(),
                        i.value("message", "").substr(0, 200).c_str());
            ++shown;
            if (i.contains("causes")) walk(i["causes"], depth + 1);
        }
    };
    if (rep.contains("issues")) walk(rep["issues"], 0);
    return errors ? 1 : 0;
}

}  // namespace st
