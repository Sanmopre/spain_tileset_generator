// tiler assemble: root tileset.json over every layer (layers.json), attribution, viewer, validation.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

#include "commands.hpp"
#include "common.hpp"
#include "layers.hpp"
#include "materials.hpp"

namespace st {

namespace {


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
    json forViewer = json::array();
    json groups = json::array();
    for (const LayerInfo& info : layerList()) {
        const std::string& layer = info.name;
        const fs::path p = out / layer / "tileset.json";
        if (!fs::exists(p)) {
            std::printf("assemble: no %s layer, skipping\n", layer.c_str());
            continue;
        }
        const json t = readJsonFile(p);
        const Region r = Region::fromJson(t["root"]["boundingVolume"]);
        const double ge = t["geometricError"].get<double>();
        total.add(r);
        maxErr = std::max(maxErr, ge);
        children.push_back({{"boundingVolume", r.toJson()}, {"geometricError", ge},
                            {"content", {{"uri", layer + "/tileset.json"}, {"group", groups.size()}}}});
        groups.push_back({{"class", "layer"},
                          {"properties", {{"name", layer}, {"material", info.material}, {"is_water", info.isWater}}}});
        forViewer.push_back({{"name", layer}, {"title", info.title}, {"uri", layer + "/tileset.json"}});
        layers.push_back(layer);
    }
    if (children.empty()) throw std::runtime_error("nothing to assemble in " + out.string());

    json extras = {{"digital_twin", {{"generated", nowIso()}, {"layers", layers}}}};
    // Physical material catalogue: every glTF material carries extras.surface_material = one of its ids.
    writeJson(out / "materials.json", materials::catalogueDocument(), 1);
    extras["digital_twin"]["materials"] = "materials.json";
    // Lists of the buildings that can be named and switched (tiler district); the paths are relative to this file.
    if (fs::exists(out / "district" / "buildings.json")) extras["digital_twin"]["buildings"] = json::array({"district/buildings.json"});
    // Where animals live (tiler countryside): a client draws and moves them.
    if (fs::exists(out / "countryside" / "animals.json")) extras["digital_twin"]["animals"] = json::array({"countryside/animals.json"});
    if (fs::exists(out / "source_manifest.json")) extras["digital_twin"]["sources"] = readJsonFile(out / "source_manifest.json");
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", maxErr}, {"refine", "ADD"}, {"children", children}};
    json doc = tilesetDoc(root, maxErr * 2, extras);
    std::string names;
    for (const LayerInfo& l : layerList()) names += (names.empty() ? "" : ", ") + l.name;
    doc["schema"] = {{"id", "layers"},
                     {"classes",
                      {{"layer",
                        {{"name", "Tileset layer"},
                         {"properties",
                          {{"name", {{"type", "STRING"}, {"description", names}}},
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
    writeText(out / "ATTRIBUTION.txt", att.str());

    fs::create_directories(out / "viewer");
    writeText(out / "viewer" / "index.html", viewerPage());
    writeJson(out / "viewer" / "layers.json", forViewer, 1);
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
