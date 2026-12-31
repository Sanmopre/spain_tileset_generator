#include "stage.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>
#include <thread>

#include "common.hpp"
#include "district.hpp"
#include "layers.hpp"
#include "workspace.hpp"

namespace st {

namespace {

// Virus scanners and indexers on Windows hold a new folder for a moment.
void moveTo(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    for (int attempt = 0; attempt < 20; ++attempt) {
        fs::rename(from, to, ec);
        if (!ec) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw std::runtime_error("cannot move " + from.string() + " to " + to.string() + ": " + ec.message() +
                             " (is a viewer using the tileset? Close it and run the step again)");
}

// The files that the build steps of this layer say they wrote have to be there: without them the layer would come out empty
// or half empty, as if there were nothing on the map.
void checkInputs(const Workspace& ws, const LayerInfo& info) {
    const json build = ws.manifest.value("build", json::object());
    for (const std::string& step : info.reads) {
        if (!build.contains(step)) continue;  // (not in this profile, or a workspace from before that step)
        for (const json& o : build[step].value("outputs", json::array())) {
            const std::string file = o.get<std::string>();
            const fs::path p = ws.root / file.substr(0, file.find('#'));
            if (!fs::exists(p))
                throw std::runtime_error(info.name + ": the workspace has no " + p.string() + ", which its build step " + step +
                                         " wrote: run that step again");
        }
    }
}

json madeFrom(const StageRequest& r) {
    json note = {{"layer", r.layer}, {"options", r.options}, {"build", json::object()}, {"districts", json::object()}};
    if (r.ws.empty()) return note;
    const Workspace ws = Workspace::load(r.ws);
    const json build = ws.manifest.value("build", json::object());
    for (const std::string& step : layerInfo(r.layer).reads)
        if (build.contains(step)) note["build"][step] = build[step].value("built_at", "");
    for (const District& d : loadDistricts(ws)) note["districts"][d.name] = fileHash(d.dir / "district.json");
    checkInputs(ws, layerInfo(r.layer));
    return note;
}

}  // namespace

std::string fileHash(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot read " + p.string());
    uint64_t h = 0xcbf29ce484222325ull;
    std::vector<char> buf(1 << 16);
    while (f.read(buf.data(), std::streamsize(buf.size())), f.gcount() > 0)
        for (std::streamsize i = 0; i < f.gcount(); ++i) h = (h ^ uint8_t(buf[size_t(i)])) * 0x100000001b3ull;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    return hex;
}

std::vector<std::string> lookOptions(int argc, const char* const* argv) {
    std::vector<std::string> out;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--resume") continue;
        if (a == "--ws" || a == "--out" || a == "--threads") ++i;
        else out.push_back(a);
    }
    return out;
}

int buildStaged(const StageRequest& r, const std::function<int(const fs::path&)>& run) {
    const fs::path out = fs::absolute(r.out), work = out / ".building", stage = work / r.layer, old = work / (r.layer + ".old");
    const fs::path layer = out / r.layer;
    // A run that was stopped between the two moves below: the last good layer is still aside.
    if (fs::exists(old)) {
        if (fs::exists(layer)) fs::remove_all(old);
        else moveTo(old, layer);
    }
    json note = madeFrom(r);
    if (!r.resume) fs::remove_all(stage);
    fs::create_directories(stage);

    Timer timer;
    auto drop = [&] {
        std::error_code ec;
        if (!r.keep) fs::remove_all(stage, ec);
        fs::remove(work, ec);  // (only when it is empty)
    };
    int code = 0;
    try {
        code = run(stage);
    } catch (...) {
        drop();
        throw;
    }
    if (code != 0) {
        drop();
        return code;
    }

    const bool drawn = r.layer == "query" ? fs::exists(stage / r.layer) : fs::exists(stage / r.layer / "tileset.json");
    // (a town without farms has no tiles of the countryside, but its birds)
    const bool kept = drawn || fs::exists(stage / r.layer / "animals.json");
    if (fs::exists(layer)) moveTo(layer, old);
    if (kept) {
        try {
            moveTo(stage / r.layer, layer);
        } catch (...) {
            std::error_code ec;
            fs::rename(old, layer, ec);
            throw;
        }
    }
    for (const auto& e : fs::directory_iterator(stage))
        if (e.is_regular_file()) moveTo(e.path(), out / e.path().filename());
    note["drawn"] = drawn;
    note["seconds"] = timer.seconds();
    writeJson(out / ".built" / (r.layer + ".json"), note, 1);
    std::error_code ec;
    fs::remove_all(old, ec);
    fs::remove_all(stage, ec);
    fs::remove(work, ec);
    return 0;
}

}  // namespace st
