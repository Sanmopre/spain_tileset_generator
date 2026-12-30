// Right-triangulated irregular network (Martini-style) on a (2^k+1)^2 height grid.
// Port of the algorithm in mapbox/martini (ISC licence), with grid row 0 = north.
#pragma once
#include <cstdint>
#include <vector>

namespace st {

class Rtin {
public:
    explicit Rtin(int gridSize);
    int gridSize() const { return size_; }

    struct Mesh {
        std::vector<uint16_t> vertices;  // (x, y) grid coordinates per vertex
        std::vector<uint32_t> triangles;
    };
    // heights: gridSize*gridSize, row-major, row 0 = north. Returns the simplified mesh where every
    // removed vertex has an interpolation error <= maxError.
    // upScale (optional, gridSize*gridSize): where the mesh would pass ABOVE a sample, that excess counts upScale times,
    // so it stays <= maxError / upScale there (e.g. under roads, which are draped a little above the DEM).
    // scale (optional): the same for both directions (e.g. on fields, where low plants and stones stand on the DEM).
    Mesh build(const std::vector<float>& heights, float maxError, const std::vector<float>* upScale = nullptr,
               const std::vector<float>* scale = nullptr) const;

private:
    int size_;
    int numTriangles_, numParentTriangles_;
    std::vector<uint16_t> coords_;
};

}  // namespace st
