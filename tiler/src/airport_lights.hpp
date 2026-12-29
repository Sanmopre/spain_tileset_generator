// Where the lights, holding positions and signs of an airport stand when the map does not say (pure functions,
// unit-tested). After ICAO Annex 14, Vol. I, chapter 5. Runway coordinates: s metres along the chain of the runway,
// t metres to the left of it.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace st::airport {

struct RunwayFrame {
    double start = 0, end = 0;   // the usable runway, without the stopways
    double thr[2] = {0, 0};      // thresholds of the end at `start` and of the one at `end`
    double width = 45;
    double length() const { return end - start; }
    // Wide and long enough for an instrument landing system: centreline, touchdown zone and 900 m of approach lights.
    bool instrument() const { return width >= 44 && length() >= 1800; }
};

// kind: rwe edge, rwt threshold and runway end, rwb wing bars of the threshold, rwc centreline, tdz touchdown zone,
// als approach. Their colours and directions follow from their place (LightPlacer in airport.cpp).
struct Lamp {
    double s, t;
    const char* kind;
};

inline std::vector<Lamp> runwayLights(const RunwayFrame& f) {
    std::vector<Lamp> out;
    const double h = f.width / 2, L = f.length();
    const int n = std::max(1, int(std::lround(L / 60)));
    for (int i = 1; i < n; ++i)
        for (double t : {h + 1.5, -h - 1.5}) out.push_back({f.start + L * i / n, t, "rwe"});
    if (f.instrument())
        for (int i = 1, m = int(L / 15); i < m; ++i) out.push_back({f.start + L * i / m, 0.6, "rwc"});  // beside the painted line
    for (int end = 0; end < 2; ++end) {
        const int dir = end == 0 ? 1 : -1;  // of the landing
        auto at = [&](double in, double left, const char* kind) { out.push_back({f.thr[end] + dir * in, dir * left, kind}); };
        for (int i = 0, k = std::max(6, int(f.width / 3)); i <= k; ++i) at(-1.5, -h + f.width * i / k, "rwt");
        if (f.instrument()) {
            for (int i = 1; i <= 5; ++i) { at(-1.5, h + 1.5 * i, "rwb"); at(-1.5, -h - 1.5 * i, "rwb"); }
            for (double in = 300; in <= 900; in += 30)
                for (double t : {9.0, 10.5, 12.0}) { at(in, t, "tdz"); at(in, -t, "tdz"); }
            for (double before = 30; before <= 900; before += 30) {
                for (int i = -2; i <= 2; ++i) at(-before, i, "als");
                if (before == 300) for (double t = 4.5; t <= 15.1; t += 1.5) { at(-before, t, "als"); at(-before, -t, "als"); }
            }
        } else if (f.width >= 29) {
            for (double before = 60; before <= 420; before += 60) at(-before, 0, "als");
            for (double t = 3; t <= 9; t += 3) { at(-300, t, "als"); at(-300, -t, "als"); }
        }
    }
    return out;
}

// How far from the centreline aircraft wait (Annex 14, table 3-2).
inline double holdDistance(const RunwayFrame& f) { return f.instrument() ? 90.0 : f.width >= 29 ? 75.0 : 40.0; }

// A sign beside a taxiway: its panels from left to right as the pilot reads them. '<', '>', '^' are arrows.
struct SignPanel { std::string text; char look; };  // 'L' location (yellow on black), 'D' direction (black on yellow), 'M' mandatory (white on red)

// The sign before a junction: `own` is the taxiway one is on, `others` the ones that leave the junction, each with its
// angle from straight on (radians, to the left positive). Left turns come first, then the own taxiway, then the right turns.
inline std::vector<SignPanel> directionSign(const std::string& own, std::vector<std::pair<std::string, double>> others) {
    std::vector<SignPanel> out;
    std::sort(others.begin(), others.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::vector<std::string> seen{own};
    auto add = [&](const std::string& ref, double a, bool left) {
        if (std::find(seen.begin(), seen.end(), ref + (left ? "<" : ">")) != seen.end()) return;
        seen.push_back(ref + (left ? "<" : ">"));
        const bool ahead = std::fabs(a) < 0.35;
        out.push_back({left ? (ahead ? "^" : "<") + ref : ref + (ahead ? "^" : ">"), 'D'});
    };
    for (auto& [ref, a] : others) if (a > 0) add(ref, a, true);
    if (!own.empty()) out.push_back({own, 'L'});
    for (auto& [ref, a] : others) if (a <= 0) add(ref, a, false);
    return out;
}

}  // namespace st::airport
