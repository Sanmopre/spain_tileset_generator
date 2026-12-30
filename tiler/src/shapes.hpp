// Points and rings in the CRS of the workspace, and the few questions that every layer asks about them.
#pragma once
#include <array>
#include <vector>

namespace st {

using Pt2 = std::array<double, 2>;
using Ring2 = std::vector<Pt2>;  // open: the last point is not the first one again

// > 0 for counter-clockwise. Relative to the first point: with coordinates in the millions the plain sum loses digits.
inline double ringArea(const Ring2& r) {
    double a = 0;
    if (r.empty()) return 0;
    const Pt2 o = r[0];
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        a += (r[j][0] - o[0]) * (r[i][1] - o[1]) - (r[i][0] - o[0]) * (r[j][1] - o[1]);
    return a / 2;
}

// Even-odd: of one ring, or over all rings of a polygon with its holes.
inline bool inRing(const Ring2& r, double x, double y) {
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        if ((r[i][1] > y) != (r[j][1] > y) && x < (r[j][0] - r[i][0]) * (y - r[i][1]) / (r[j][1] - r[i][1]) + r[i][0]) in = !in;
    return in;
}
inline bool inRings(const std::vector<Ring2>& rings, double x, double y) {
    bool in = false;
    for (const Ring2& r : rings) in ^= inRing(r, x, y);
    return in;
}
inline bool inRings(const std::vector<Ring2>& rings, const Pt2& p) { return inRings(rings, p[0], p[1]); }

}  // namespace st
