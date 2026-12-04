// Shared helpers: parallel loops, 3D Tiles JSON, file output.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

namespace st {

namespace fs = std::filesystem;
using json = nlohmann::json;

inline void parallelFor(size_t n, unsigned threads, const std::function<void(size_t, unsigned)>& fn) {
    threads = std::max(1u, std::min<unsigned>(threads, unsigned(std::max<size_t>(n, 1))));
    std::atomic<size_t> next{0};
    std::vector<std::jthread> pool;
    for (unsigned t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            for (size_t i; (i = next.fetch_add(1)) < n;) fn(i, t);
        });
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
    json toJson() const { return {{"region", {w, s, e, n, lo, hi}}}; }
    static Region fromJson(const json& bv) {
        auto& r = bv.at("region");
        return {r[0], r[1], r[2], r[3], r[4], r[5]};
    }
};

inline void writeFile(const fs::path& p, const std::vector<uint8_t>& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

inline void writeJson(const fs::path& p, const json& j, int indent = -1) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p);
    f << j.dump(indent);
}

inline json readJsonFile(const fs::path& p) {
    std::ifstream f(p);
    return json::parse(f);
}

inline json tilesetDoc(const json& root, double geometricError, const json& extras = nullptr) {
    json asset = {{"version", "1.1"}, {"generator", "spain-tiler 0.1.0"}};
    if (!extras.is_null()) asset["extras"] = extras;
    return {{"asset", asset}, {"geometricError", geometricError}, {"root", root}};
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
// Groups carry extras.spatial_group so `spain-tiler regroup` can undo and redo them.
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
