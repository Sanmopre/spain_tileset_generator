// Area masks for the terrain layer: keep only the inside of a polygon (--clip) and / or cut out polygons
// (--exclude), so tilesets of different resolution can sit side by side without overlapping.
#pragma once
#include <array>
#include <filesystem>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

namespace st {

// Polygons of a GeoJSON file (lon/lat). An AOI file written by spain-fetch (workspace aoi.geojson) gives its
// "buffered" polygon; any other file gives all its polygons. A directory is read as <dir>/aoi.geojson.
MultiPolygon readMaskPolygons(const std::filesystem::path& p);
// A GeoJSON Polygon or MultiPolygon geometry (anything else, or null, gives no polygon).
MultiPolygon parseGeoJsonGeometry(const nlohmann::json& geometry);

struct MaskSeg {
    double ax, ay, bx, by;
};

class AreaMask {
public:
    MultiPolygon keep;                 // empty: no clip
    std::vector<MultiPolygon> drop;    // excluded areas

    bool active() const { return !keep.polys.empty() || !drop.empty(); }
    bool kept(double lon, double lat) const;
    // Polygon edges whose bounding box touches `r` (slightly enlarged).
    std::vector<MaskSeg> edgesNear(const GeoRect& r) const;
};

// A vertex of a clipped mesh: lon/lat and height.
struct MaskVertex {
    double lon, lat, h;
};

// Cuts a triangle mesh (lon/lat/height vertices, triangle index list) with the mask, given the polygon edges near
// the tile. Every triangle crossed by an edge is split along that edge's line (convex pieces, heights interpolated
// linearly, so the surface does not change); pieces are kept or dropped by their centroid. Shared vertices are
// merged, so the result stays one connected surface.
void clipMesh(const AreaMask& mask, const std::vector<MaskSeg>& segs, std::vector<MaskVertex>& vs,
              std::vector<uint32_t>& tris);

// True if (lon, lat) lies on one of the segments (within tol degrees).
bool onSegments(const std::vector<MaskSeg>& segs, double lon, double lat, double tol = 1e-9);

}  // namespace st
