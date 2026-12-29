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

struct Lamp {
    double s, t;
    const char* kind;    // rwe edge, rwt threshold and runway end, rwc centreline, tdz touchdown zone, als approach, papi
    const char* colour;
    int face;            // +1: shines along s, -1: against it, 0: both ways
    int end;             // the end of the runway it belongs to (0, 1), -1: the whole of it
};

inline std::vector<Lamp> runwayLights(const RunwayFrame& f) {
    std::vector<Lamp> out;
    const double h = f.width / 2, L = f.length();
    // what an edge or centreline lamp at s shows to the traffic of one direction
    auto edgeColour = [&](double s, int dir) -> const char* {
        const double before = dir > 0 ? f.thr[0] - s : s - f.thr[1], left = dir > 0 ? f.end - s : s - f.start;
        if (before > 1) return "red";                        // displaced threshold, seen on the approach
        return left < std::min(600.0, L / 3) ? "yellow" : "white";
    };
    auto centreColour = [&](double s, int dir, int i) -> const char* {
        const double left = dir > 0 ? f.end - s : s - f.start;
        return left < 300 || (left < 900 && i % 2) ? "red" : "white";
    };
    auto both = [&](double s, double t, const char* kind, const char* forward, const char* back) {
        if (std::string(forward) == back) out.push_back({s, t, kind, forward, 0, -1});
        else { out.push_back({s, t, kind, forward, -1, -1}); out.push_back({s, t, kind, back, +1, -1}); }
    };
    const int n = std::max(1, int(std::lround(L / 60)));
    for (int i = 1; i < n; ++i) {
        const double s = f.start + L * i / n;
        for (double t : {h + 1.5, -h - 1.5}) both(s, t, "rwe", edgeColour(s, 1), edgeColour(s, -1));
    }
    if (f.instrument()) {
        const int m = int(L / 15);
        for (int i = 1; i < m; ++i) both(f.start + L * i / m, 0.6, "rwc", centreColour(f.start + L * i / m, 1, i), centreColour(f.start + L * i / m, -1, i));
    }
    for (int end = 0; end < 2; ++end) {
        const int dir = end == 0 ? 1 : -1;                   // of the landing
        const double thr = f.thr[end], stop = end == 0 ? f.start : f.end;
        auto at = [&](double in, double left, const char* kind, const char* colour) { out.push_back({thr + dir * in, dir * left, kind, colour, -dir, end}); };
        const int k = std::max(6, int(f.width / 3));
        for (int i = 0; i <= k; ++i) at(-1.5, -h + f.width * i / k, "rwt", "green");
        if (f.instrument())
            for (int i = 1; i <= 5; ++i) { at(-1.5, h + 1.5 * i, "rwt", "green"); at(-1.5, -h - 1.5 * i, "rwt", "green"); }
        for (int i = 0; i < 6; ++i) out.push_back({stop - dir * 1.8, -h + f.width * (i + 0.5) / 6, "rwt", "red", dir, end});  // end of the runway for the other direction
        if (f.instrument()) {
            for (double in = 300; in <= 900; in += 30)
                for (double t : {9.0, 10.5, 12.0}) { at(in, t, "tdz", "white"); at(in, -t, "tdz", "white"); }
            for (double before = 30; before <= 900; before += 30) {
                for (int i = -2; i <= 2; ++i) at(-before, i, "als", "white");
                if (before == 300) for (double t = 4.5; t <= 15.1; t += 1.5) { at(-before, t, "als", "white"); at(-before, -t, "als", "white"); }
            }
        } else if (f.width >= 29) {
            for (double before = 60; before <= 420; before += 60) at(-before, 0, "als", "white");
            for (double t = 3; t <= 9; t += 3) { at(-300, t, "als", "white"); at(-300, -t, "als", "white"); }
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
