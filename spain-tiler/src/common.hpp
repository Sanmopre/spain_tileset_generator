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
