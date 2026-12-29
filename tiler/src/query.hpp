// The query layer: what stands where, for height and line of sight questions, without pictures and without a view.
//
// `tiler query` reads the finished tiles of a tileset and writes <tileset>/query/: index.json and one small file per
// level-15 tile. A client (Iris, TerrainQueryLayer of godot_twin) loads the few files a question touches, wherever its
// cameras are. The format is described in contract/query.md; both sides carry kQueryVersion.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

namespace st::query {

constexpr int kQueryVersion = 1;
constexpr int kLevel = 15;

// What a surface counts as: the masks of a line of sight.
enum Class : uint8_t { kGround = 0, kWater = 1, kBuilding = 2, kObject = 3, kTree = 4 };

struct Triangle {
    std::array<std::array<float, 3>, 3> p;  // east, north, up of the tile's frame, m
    uint8_t surface = 0;                    // index in index.json "surfaces"
    uint16_t object = 0xFFFF;               // index in the tile's names
};

// A crown (or a piece of one) standing upright.
struct Foliage {
    enum Shape : uint32_t { kEllipsoid = 0, kCone = 1, kColumn = 2, kBush = 16 };  // kBush is a flag
    float x = 0, y = 0, base = 0;     // foot of the trunk
    float bottom = 0, top = 0;        // of the crown
    float radius = 0, trunk = 0;      // m; a column is a square of 2 x radius
    uint32_t shape = kEllipsoid;
};
static_assert(sizeof(Foliage) == 32);

// 16 bytes; bounds in steps of the tile's box. Inner: count 0, children first and first + 1. Leaf: first element, count.
struct Node {
    uint16_t lo[3], hi[3];
    uint32_t link;  // first << 4 | count
};
static_assert(sizeof(Node) == 16);

struct TileData {
    std::vector<Triangle> triangles;
    std::vector<Foliage> foliage;
    std::vector<uint8_t> classes;  // land cover, kClassGrid x kClassGrid, row 0 = north; empty: none
    std::vector<std::string> names;
};
constexpr int kClassGrid = 256;

// Bounds of the elements (lo xyz, hi xyz) -> nodes; `order` gives the elements in the order of the leaves.
std::vector<Node> buildTree(const std::vector<std::array<uint16_t, 6>>& bounds, std::vector<uint32_t>& order);

// Fewer triangles for the same surface: nothing moves more than `error` metres, edges stay where they are.
void simplify(std::vector<Triangle>& triangles, float error);

// Takes away the slabs that stand out of walls: balconies, cornices, sills. They would be "the ground" for whoever stands
// under them, and hide next to nothing.
void dropLedges(std::vector<Triangle>& triangles);

// The crown of a tree model: vertices (x east, y up, z south), standing at the origin.
Foliage crownOf(const std::vector<float>& pos);

struct Packed {
    std::vector<uint8_t> bytes;    // the file
    std::array<float, 3> lo, hi;   // box in the tile's frame
};
Packed pack(const TileData& t, const Vec3& origin /* lon, lat, height of the frame */);

}  // namespace st::query
