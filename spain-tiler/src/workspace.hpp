// Read-only access to a spain-fetch workspace (the contract): manifest, classes, AOI, rasters, vectors.
#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "geo.hpp"

class GDALDataset;
class OGRCoordinateTransformation;

namespace st {

namespace fs = std::filesystem;
using json = nlohmann::json;

struct LandClass {
    int id;
    std::string name;
    std::array<uint8_t, 3> color;
    float roughness, friction, treeDensity;
    bool isWater;
    json extras;
};

struct Workspace {
    fs::path root;
    json manifest;
    json classesDoc;
    std::vector<LandClass> classes;
    MultiPolygon aoi, aoiBuffered;  // lon/lat

    static Workspace load(const fs::path& root);
    fs::path dem() const { return root / "norm" / "dem_ellipsoidal.tif"; }
    fs::path demOrthometric() const { return root / "norm" / "dem_orthometric.tif"; }
    fs::path ortho() const { return root / "norm" / "ortho.tif"; }
    fs::path landcover() const { return root / "norm" / "landcover.tif"; }
    fs::path db() const;
    json landcoverClassesJson() const;  // the plain fallback table written next to the tileset
    json manifestSummary() const;       // what goes in asset.extras
};

// EPSG:25830 <-> EPSG:4326 (lon/lat order). One instance per thread.
class Projector {
public:
    Projector();
    ~Projector();
    Projector(const Projector&) = delete;
    Projector& operator=(const Projector&) = delete;
    bool toGeo(double& x, double& y) const;  // in: easting/northing, out: lon/lat
    bool toUtm(double& x, double& y) const;  // in: lon/lat, out: easting/northing
private:
    OGRCoordinateTransformation* toGeo_ = nullptr;
    OGRCoordinateTransformation* toUtm_ = nullptr;
};

// Per-thread raster access: warped reads in EPSG:4326 over tile bounds.
class Sampler {
public:
    explicit Sampler(const Workspace& ws);
    ~Sampler();
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    // Heights at n x n points spanning the rect edge to edge (pixel-is-point), row 0 = north.
    // Invalid samples are NaN. Returns false if nothing is valid.
    bool heights(const GeoRect& r, int n, std::vector<float>& out);
    // RGB texture (px x px, interleaved), pixel-is-area over the rect. Returns false if no ortho.
    bool ortho(const GeoRect& r, int px, std::vector<uint8_t>& rgb);
    // Class map (px x px). mode=true for coarse levels so small classes survive.
    bool classes(const GeoRect& r, int px, bool mode, std::vector<uint8_t>& cls);

    // Native EPSG:25830 window reads (trees): fills `out` with the raster over [x0,x1]x[y0,y1].
    struct Window {
        double x0, y1, res;  // top-left and pixel size
        int w = 0, h = 0;
        std::vector<float> data;
        float at(double x, double y, float fallback) const;
        float bilinear(double x, double y, float fallback) const;
    };
    bool readDem(double x0, double y0, double x1, double y1, Window& out);
    bool readClasses(double x0, double y0, double x1, double y1, Window& out);
    // Orthometric (REDNAP) DEM; false if the workspace has none.
    bool readDemOrthometric(double x0, double y0, double x1, double y1, Window& out);

private:
    const Workspace& ws_;
    GDALDataset* dem_ = nullptr;
    GDALDataset* ortho_ = nullptr;
    GDALDataset* lc_ = nullptr;
    GDALDataset* demOrtho_ = nullptr;
    bool warp(GDALDataset* src, const GeoRect& te, int w, int h, const char* resampling, const char* dstNodata,
              int bands, int gdalType, void* out);
    bool readNative(GDALDataset* src, double x0, double y0, double x1, double y1, Window& out);
};

std::vector<uint8_t> encodeJpeg(const std::vector<uint8_t>& rgb, int w, int h, int quality);
std::vector<uint8_t> encodePng(const std::vector<uint8_t>& gray, int w, int h);

void initGdal(const char* argv0);

}  // namespace st
