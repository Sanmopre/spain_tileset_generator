#include "rtin.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace st {

Rtin::Rtin(int gridSize) : size_(gridSize) {
    const int tile = gridSize - 1;
    if (tile < 1 || (tile & (tile - 1))) throw std::invalid_argument("grid size must be 2^k+1");
    numTriangles_ = tile * tile * 2 - 2;
    numParentTriangles_ = numTriangles_ - tile * tile;
    coords_.resize(size_t(numTriangles_) * 4);
    for (int i = 0; i < numTriangles_; ++i) {
        int id = i + 2;
        int ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
        if (id & 1) {
            bx = by = cx = tile;
        } else {
            ax = ay = cy = tile;
        }
        while ((id >>= 1) > 1) {
            const int mx = (ax + bx) >> 1, my = (ay + by) >> 1;
            if (id & 1) {
                bx = ax; by = ay;
                ax = cx; ay = cy;
            } else {
                ax = bx; ay = by;
                bx = cx; by = cy;
            }
            cx = mx; cy = my;
        }
        const size_t k = size_t(i) * 4;
        coords_[k] = uint16_t(ax);
        coords_[k + 1] = uint16_t(ay);
        coords_[k + 2] = uint16_t(bx);
        coords_[k + 3] = uint16_t(by);
    }
}

Rtin::Mesh Rtin::build(const std::vector<float>& h, float maxError, const std::vector<float>* upScale,
                       const std::vector<float>* scale) const {
    const int size = size_;
    std::vector<float> errors(size_t(size) * size, 0.f);
    for (int i = numTriangles_ - 1; i >= 0; --i) {
        const size_t k = size_t(i) * 4;
        const int ax = coords_[k], ay = coords_[k + 1], bx = coords_[k + 2], by = coords_[k + 3];
        const int mx = (ax + bx) >> 1, my = (ay + by) >> 1;
        const int cx = mx + my - ay, cy = my + ax - mx;
        const float interp = (h[size_t(ay) * size + ax] + h[size_t(by) * size + bx]) * 0.5f;
        const size_t mid = size_t(my) * size + mx;
        float e = std::abs(interp - h[mid]);
        if (upScale && interp > h[mid]) e = std::max(e, (interp - h[mid]) * (*upScale)[mid]);
        if (scale) e = std::max(e, std::abs(interp - h[mid]) * (*scale)[mid]);
        errors[mid] = std::max(errors[mid], e);
        if (i < numParentTriangles_) {
            const size_t l = size_t((ay + cy) >> 1) * size + ((ax + cx) >> 1);
            const size_t r = size_t((by + cy) >> 1) * size + ((bx + cx) >> 1);
            errors[mid] = std::max({errors[mid], errors[l], errors[r]});
        }
    }

    std::vector<uint32_t> index(size_t(size) * size, 0);
    uint32_t numVertices = 0;
    Mesh mesh;
    const int max = size - 1;
    // Iterative traversal (an explicit stack avoids deep recursion at 257 / 513 grids)
    struct T { int ax, ay, bx, by, cx, cy; };
    auto walk = [&](T root, bool emit) {
        std::vector<T> stack{root};
        while (!stack.empty()) {
            T t = stack.back();
            stack.pop_back();
            const int mx = (t.ax + t.bx) >> 1, my = (t.ay + t.by) >> 1;
            if (std::abs(t.ax - t.cx) + std::abs(t.ay - t.cy) > 1 && errors[size_t(my) * size + mx] > maxError) {
                // push in reverse so the left child is processed first (same order as the recursive version)
                stack.push_back({t.bx, t.by, t.cx, t.cy, mx, my});
                stack.push_back({t.cx, t.cy, t.ax, t.ay, mx, my});
            } else {
                const size_t ia = size_t(t.ay) * size + t.ax, ib = size_t(t.by) * size + t.bx,
                             ic = size_t(t.cy) * size + t.cx;
                if (!emit) {
                    if (!index[ia]) index[ia] = ++numVertices;
                    if (!index[ib]) index[ib] = ++numVertices;
                    if (!index[ic]) index[ic] = ++numVertices;
                } else {
                    const uint32_t a = index[ia] - 1, b = index[ib] - 1, c = index[ic] - 1;
                    mesh.vertices[2 * a] = uint16_t(t.ax); mesh.vertices[2 * a + 1] = uint16_t(t.ay);
                    mesh.vertices[2 * b] = uint16_t(t.bx); mesh.vertices[2 * b + 1] = uint16_t(t.by);
                    mesh.vertices[2 * c] = uint16_t(t.cx); mesh.vertices[2 * c + 1] = uint16_t(t.cy);
                    mesh.triangles.insert(mesh.triangles.end(), {a, b, c});
                }
            }
        }
    };
    walk({0, 0, max, max, max, 0}, false);
    walk({max, max, 0, 0, 0, max}, false);
    mesh.vertices.assign(size_t(numVertices) * 2, 0);
    walk({0, 0, max, max, max, 0}, true);
    walk({max, max, 0, 0, 0, max}, true);
    return mesh;
}

}  // namespace st
