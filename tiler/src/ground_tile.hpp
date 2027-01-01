// A tile of ground as the layers terrain and horizon write it: a mesh over a tile of the geographic quadtree with skirts,
// its photo, its map of land-cover classes and its normal map (terrain.cpp).
#pragma once
#include <filesystem>
#include <functional>
#include <vector>

#include "common.hpp"
#include "geo.hpp"
#include "mask.hpp"
#include "workspace.hpp"

namespace st {

struct TileResult {
    bool ok = false;
    Region region;
    size_t vertices = 0, triangles = 0, bytes = 0;
};

struct GroundTile {
    TileId id;
    std::vector<MaskVertex> vs;
    std::vector<uint32_t> tris;
    std::vector<MaskSeg> segs;  // open edges on these get skirts, like those on the border of the tile
    double skirt = 5;           // m
    std::function<bool(const MaskVertex&, const MaskVertex&)> shallow;  // edges over a road tunnel: hardly any skirt (none: all deep)
    std::vector<uint8_t> rgb, cls, normals;  // tex^2 RGB, classTex^2, normalPx^2 RGB (empty: no normal map)
    int tex = 256, classTex = 256, normalPx = 0;
    int jpegQuality = 88;
    bool unlit = false, metadata = true, ktx2 = false;
};

// Heights without data become a pit, so that Rtin refines down to its border; `valid` says which had data.
void markHoles(std::vector<float>& h, std::vector<uint8_t>& valid);
// Tangent-space normal map (tangent = east, bitangent = north) of (px + 1)^2 heights that span the tile edge to edge.
std::vector<uint8_t> normalMap(const GeoRect& r, int z, int px, const std::vector<float>& heights);
// Writes <outDir>/<z>/<x>/<y>.glb.
TileResult writeGroundTile(GroundTile& g, const Workspace& ws, const fs::path& outDir);

}  // namespace st
