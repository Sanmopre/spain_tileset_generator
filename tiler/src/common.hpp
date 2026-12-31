// Shared helpers: parallel loops, 3D Tiles JSON, file output.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

namespace st {

namespace fs = std::filesystem;
using json = nlohmann::json;

// Runs fn(i, thread) for every i below n. When one call throws, the threads take no more work and the first exception is
// thrown here, once they have all stopped: a worker's error reaches the caller instead of ending the program.
inline void parallelFor(size_t n, unsigned threads, const std::function<void(size_t, unsigned)>& fn) {
    threads = std::max(1u, std::min<unsigned>(threads, unsigned(std::max<size_t>(n, 1))));
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    std::mutex errorMutex;
    {
        std::vector<std::jthread> pool;
        for (unsigned t = 0; t < threads; ++t)
            pool.emplace_back([&, t] {
                try {
                    for (size_t i; (i = next.fetch_add(1)) < n;) fn(i, t);
                } catch (...) {
                    next = n;
                    std::lock_guard lock(errorMutex);
                    if (!error) error = std::current_exception();
                }
            });
    }
    if (error) std::rethrow_exception(error);
}

inline unsigned defaultThreads() { return std::max(1u, std::thread::hardware_concurrency()); }

// 3D Tiles region: [west, south, east, north] radians, [minH, maxH] metres.
struct Region {
    double w = 1e9, s = 1e9, e = -1e9, n = -1e9, lo = 1e9, hi = -1e9;
    bool valid() const { return w <= e && s <= n && lo <= hi; }
    void addRect(const GeoRect& r) {
        w = std::min(w, r.west * kDeg); e = std::max(e, r.east * kDeg);
        s = std::min(s, r.south * kDeg); n = std::max(n, r.north * kDeg);
    }
    void addHeight(double h) { lo = std::min(lo, h); hi = std::max(hi, h); }
    void add(const Region& o) {
        if (!o.valid()) return;
        w = std::min(w, o.w); e = std::max(e, o.e); s = std::min(s, o.s); n = std::max(n, o.n);
        lo = std::min(lo, o.lo); hi = std::max(hi, o.hi);
    }
    // Horizontal diagonal in metres (spherical approximation, good enough for geometric errors).
    double diagonalM() const {
        if (!valid()) return 0;
        const double dy = (n - s) * kA, dx = (e - w) * kA * std::cos(0.5 * (s + n));
        return std::sqrt(dx * dx + dy * dy);
    }
    // Rounded outwards (1e-9 rad, about 6 mm; 1 cm in height): never cuts content, and short numbers keep the
    // tileset.json files small.
    json toJson() const {
        auto dn = [](double v, double q) { return std::floor(v / q) * q; };
        auto up = [](double v, double q) { return std::ceil(v / q) * q; };
        return {{"region", {dn(w, 1e-9), dn(s, 1e-9), up(e, 1e-9), up(n, 1e-9), dn(lo, 0.01), up(hi, 0.01)}}};
    }
    static Region fromJson(const json& bv) {
        auto& r = bv.at("region");
        return {r[0], r[1], r[2], r[3], r[4], r[5]};
    }
};

// Writes a whole file or throws. The bytes go to a file next to it that takes the name only once it is complete, so what
// has the name is never half a file (disk full, program stopped).
inline void writeBytes(const fs::path& p, const char* data, size_t size) {
    if (!p.parent_path().empty()) fs::create_directories(p.parent_path());
    fs::path part = p;
    part += ".part";
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f.write(data, std::streamsize(size));
    f.close();  // the last bytes may only fail here
    std::error_code ec;
    if (!f) {
        fs::remove(part, ec);
        throw std::runtime_error("cannot write " + p.string() + " (is the disk full?)");
    }
    fs::rename(part, p, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::remove(part, ec);
        throw std::runtime_error("cannot write " + p.string() + ": " + why);
    }
}

inline void writeFile(const fs::path& p, const std::vector<uint8_t>& bytes) {
    writeBytes(p, reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

inline void writeText(const fs::path& p, const std::string& text) { writeBytes(p, text.data(), text.size()); }

inline void writeJson(const fs::path& p, const json& j, int indent = -1) { writeText(p, j.dump(indent)); }

inline json readJsonFile(const fs::path& p) {
    std::ifstream f(p);
    return json::parse(f);
}

// The format of the tilesets this tiler writes, as contract/tileset.md describes it: what a client (Iris, godot_twin) must
// know beyond 3D Tiles 1.1 to show them right: the names in extras, the property tables, materials.json,
// landcover_classes.json. Raise it, with contract/tileset.json, when a client written for the previous number would show
// a new tileset wrongly; a client warns about a number it does not know. Additions that old clients ignore do not count.
constexpr int kTilesetFormat = 1;

#ifndef TILER_VERSION
#define TILER_VERSION "0.0.0"
#endif
// "tiler <version>" (CMake's project version): written into every tileset.json and glTF.
inline std::string generatorName() { return std::string("tiler ") + TILER_VERSION; }

inline json tilesetDoc(const json& root, double geometricError, const json& extras = nullptr) {
    json asset = {{"version", "1.1"}, {"generator", generatorName()}};
    asset["extras"] = extras.is_null() ? json::object() : extras;
    asset["extras"]["digital_twin"]["format"] = kTilesetFormat;
    return {{"asset", asset}, {"geometricError", geometricError}, {"root", root}};
}

// Writes a layer's tileset.json, moving subtrees into external tilesets (sub/<n>.json, compact JSON): a node whose
// children hold between minTiles and maxTiles content tiles keeps its place, error and own content in the parent
// file, and its children move to the external file behind one child that references it. Clients load that file only
// when they refine the node, so for layers that appear with distance (roads, furniture: contentless "holes"; the
// building levels) it is read only when the camera comes near, and the file read at start-up stays small. Content
// URIs inside the external files get "../".
inline size_t writeLayerTileset(const std::filesystem::path& dir, json doc, size_t maxTiles = 512, size_t minTiles = 16) {
    std::filesystem::remove_all(dir / "sub");
    std::function<size_t(const json&)> count = [&](const json& n) -> size_t {
        size_t c = n.contains("content") ? 1 : 0;
        if (n.contains("children"))
            for (const json& k : n["children"]) c += count(k);
        return c;
    };
    std::function<void(json&)> prefix = [&](json& n) {
        if (n.contains("content")) n["content"]["uri"] = "../" + n["content"]["uri"].get<std::string>();
        if (n.contains("children"))
            for (json& k : n["children"]) prefix(k);
    };
    size_t files = 0;
    std::function<void(json&)> visit = [&](json& n) {
        if (!n.contains("children")) return;
        for (json& c : n["children"]) {
            const size_t k = count(c) - (c.contains("content") ? 1 : 0);  // content tiles below c
            if (!c.contains("children") || k < minTiles || k > maxTiles) {
                visit(c);
                continue;
            }
            const std::string uri = "sub/" + std::to_string(files++) + ".json";
            const json bv = c["boundingVolume"], ge = c["geometricError"];
            json sub = {{"boundingVolume", bv}, {"geometricError", ge}, {"refine", "REPLACE"},
                        {"children", std::move(c["children"])}};
            prefix(sub);
            writeJson(dir / uri, tilesetDoc(sub, ge.get<double>()));
            c["children"] = json::array({{{"boundingVolume", bv}, {"geometricError", ge}, {"content", {{"uri", uri}}}}});
        }
    };
    visit(doc["root"]);
    writeJson(dir / "tileset.json", doc, 1);
    return files;
}

// Groups sibling tiles into a balanced quadtree of contentless REPLACE nodes, so a client's traversal culls whole
// areas instead of testing every tile against the view (thousands of flat siblings cost cesium-native several ms per
// frame). What is drawn does not change. cesium-native reads a contentless tile by comparing its geometric error with
// its nearest ancestor that is not a placeholder: an error at least as large makes it a placeholder (always refined:
// a pure culling group), a smaller one a "hole" (draws nothing until it refines). So a group of
//   - children with content (drawn as soon as their parent refines) takes `parentError`, the error of the node the
//     tree hangs from: a placeholder, exactly like a flat list;
//   - only contentless "hole" children (roads, furniture: tiles that appear with distance) takes their largest error
//     times 1.001: a hole that refines whenever one of its children would, and also skips whole areas by distance.
// Groups carry extras.spatial_group so `tiler regroup` can undo and redo them.
inline json spatialTree(std::vector<json> nodes, double parentError, size_t maxChildren = 8) {
    if (nodes.size() <= maxChildren) return json(std::move(nodes));
    auto region = [](const json& n) { return Region::fromJson(n.at("boundingVolume")); };
    auto group = [&](std::vector<json> part) -> json {
        if (part.size() == 1) return std::move(part[0]);
        json children = spatialTree(std::move(part), parentError, maxChildren);
        Region r;
        double err = 0.0;
        bool placeholder = false;
        for (const json& c : children) {
            r.add(region(c));
            const double ce = c.value("geometricError", 0.0);
            placeholder |= c.contains("content") || ce <= 0.0 || ce >= parentError;
            err = std::max(err, ce);
        }
        err = placeholder ? parentError : std::min(err * 1.001, parentError);
        return {{"boundingVolume", r.toJson()}, {"geometricError", err}, {"refine", "REPLACE"},
                {"children", std::move(children)}, {"extras", {{"spatial_group", true}}}};
    };
    // Median split by longitude, then each half by latitude: four groups of (nearly) equal size.
    auto byCenter = [&](bool lon) {
        return [&, lon](const json& a, const json& b) {
            const Region ra = region(a), rb = region(b);
            return lon ? ra.w + ra.e < rb.w + rb.e : ra.s + ra.n < rb.s + rb.n;
        };
    };
    std::sort(nodes.begin(), nodes.end(), byCenter(true));
    const size_t half = nodes.size() / 2;
    std::vector<json> west(std::make_move_iterator(nodes.begin()), std::make_move_iterator(nodes.begin() + half));
    std::vector<json> east(std::make_move_iterator(nodes.begin() + half), std::make_move_iterator(nodes.end()));
    json out = json::array();
    for (auto* side : {&west, &east}) {
        std::sort(side->begin(), side->end(), byCenter(false));
        const size_t h = side->size() / 2;
        std::vector<json> a(std::make_move_iterator(side->begin()), std::make_move_iterator(side->begin() + h));
        std::vector<json> b(std::make_move_iterator(side->begin() + h), std::make_move_iterator(side->end()));
        if (!a.empty()) out.push_back(group(std::move(a)));
        if (!b.empty()) out.push_back(group(std::move(b)));
    }
    return out;
}
inline json spatialTree(const json& children, double parentError, size_t maxChildren = 8) {
    return spatialTree(children.get<std::vector<json>>(), parentError, maxChildren);
}
// The inverse: the children with every spatial_group node replaced by its children (recursively).
inline std::vector<json> flattenSpatialGroups(const json& children) {
    std::vector<json> out;
    for (const json& c : children) {
        if (c.contains("extras") && c["extras"].value("spatial_group", false)) {
            for (json& g : flattenSpatialGroups(c.at("children"))) out.push_back(std::move(g));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

struct Timer {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double seconds() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
};

// Thread-safe progress line.
class Progress {
public:
    Progress(std::string label, size_t total) : label_(std::move(label)), total_(total) {}
    void tick() {
        const size_t d = ++done_;
        if (d % 250 == 0 || d == total_) {
            std::lock_guard lk(m_);
            std::printf("  %s %zu/%zu (%.0fs)\n", label_.c_str(), d, total_, t_.seconds());
            std::fflush(stdout);
        }
    }
private:
    std::string label_;
    size_t total_;
    std::atomic<size_t> done_{0};
    std::mutex m_;
    Timer t_;
};

}  // namespace st
