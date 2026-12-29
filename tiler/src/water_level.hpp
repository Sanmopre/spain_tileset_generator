// The level of standing water, for the layers that need it: the water itself, and what stands in it (waterworks).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "workspace.hpp"

namespace st {

// Median orthometric DEM height of the cells whose centres fall inside the polygons (rings, exterior first; scanline
// fill) within the box. NaN when no centre does.
inline double medianLevel(Sampler& s, const std::vector<std::vector<std::vector<std::array<double, 2>>>>& polys, double x0,
                          double y0, double x1, double y1) {
    Sampler::Window w;
    if (!s.readDemOrthometric(x0, y0, x1, y1, w)) return NAN;
    std::vector<float> vals;
    for (int r = 0; r < w.h; ++r) {
        const double y = w.y1 - (r + 0.5) * w.res;
        std::vector<double> xs;
        for (auto& poly : polys)
            for (auto& ring : poly)
                for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
                    if ((ring[i][1] > y) != (ring[j][1] > y))
                        xs.push_back((ring[j][0] - ring[i][0]) * (y - ring[i][1]) / (ring[j][1] - ring[i][1]) + ring[i][0]);
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int c0 = std::max(0, int(std::ceil((xs[k] - w.x0) / w.res - 0.5)));
            const int c1 = std::min(w.w - 1, int(std::floor((xs[k + 1] - w.x0) / w.res - 0.5)));
            for (int c = c0; c <= c1; ++c) {
                const float v = w.data[size_t(r) * w.w + c];
                if (v > -9000.f) vals.push_back(v);
            }
        }
    }
    if (vals.empty()) return NAN;
    auto mid = vals.begin() + vals.size() / 2;
    std::nth_element(vals.begin(), mid, vals.end());
    return *mid;
}

// A mapped level replaces the DEM's when it is above it by a plausible amount and not above the dam.
inline bool useMappedLevel(double dem, double mapped, double damCrest, double maxRaise) {
    return std::isfinite(mapped) && mapped > dem && mapped - dem <= maxRaise && !(mapped > damCrest);
}

}  // namespace st
