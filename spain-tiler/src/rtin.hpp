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
    Mesh build(const std::vector<float>& heights, float maxError) const;

private:
    int size_;
    int numTriangles_, numParentTriangles_;
    std::vector<uint16_t> coords_;
};

}  // namespace st
