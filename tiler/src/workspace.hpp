// Read-only access to a workspace (the contract in contract/manifest.schema.json, written by a fetcher): manifest,
// classes, AOI, rasters, vectors. Everything regional (projection, vertical datum, driving side, species, cadastre
// and hydrography names) comes from the workspace, never from the tiler.
#pragma once
#include <map>
#include <array>
#include <cmath>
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

// A species group of the forest raster (band 2), as the fetcher defines it: the model group drawn for it
// (conifer, broadleaf or shrub) and the height range used where the canopy raster has no height.
struct SpeciesGroup {
    int code = 0;
    std::string name, modelGroup;
    float h0 = 6, h1 = 12;
    std::vector<std::pair<std::string, double>> species;  // scientific names and their shares in the stand, where known
};

// Regional facts the fetcher states in manifest.workspace.region (all optional; the defaults are neutral).
struct RegionInfo {
    std::string country;                  // ISO 3166-1 alpha-2, informational
    std::string drivingSide = "right";    // "right" or "left": traffic signs stand on this side of the road
    std::string verticalDatum = "the vertical datum of the orthometric DEM";
    double railGaugeM = 1.435;            // track gauge of untagged railways
    std::string wallMaterial = "plaster"; // barrier walls without a material tag
    std::string cadastreId;               // id of the national building source with floors (cadastre) in
                                          // osm_buildings.source, e.g. <id> or <id>+osm
    std::string cadastreName;             // its name, for descriptions
    std::string cadastreUseCodes;         // its use codes, for the metadata description
    std::string hydrographyId;            // id of the national water source in water_bodies.source
    std::string hydrographyName;          // its name, for descriptions
    bool leftHandTraffic() const { return drivingSide == "left"; }
};

struct Workspace {
    fs::path root;
    std::string crs;  // projected CRS of every workspace raster and vector (metres), e.g. a UTM zone
    RegionInfo region;
    // index = band-2 code (manifest build.forest.species_groups: {"<code>": {name, model_group, height_range_m}});
    // empty without a forest step
    std::vector<SpeciesGroup> species;
    json manifest;
    json classesDoc;
    std::vector<LandClass> classes;
    MultiPolygon aoi, aoiBuffered;  // lon/lat
    MultiPolygon aoiNear;           // norm/around only: the part of the ring next to the area

    static Workspace load(const fs::path& root);
    fs::path dem() const { return root / "norm" / "dem_ellipsoidal.tif"; }
    fs::path demOrthometric() const { return root / "norm" / "dem_orthometric.tif"; }
    fs::path ortho() const { return root / "norm" / "ortho.tif"; }
    fs::path orthoClean() const { return root / "norm" / "ortho_clean.tif"; }   // without shadows and cars (build step clean_photo)
    fs::path landcover() const { return root / "norm" / "landcover.tif"; }
    // build step forest: canopy height m / species group / stand cover %, uint8, 255 = no data
    fs::path forest() const { return root / "norm" / "forest.tif"; }
    // geoid undulation N (m) on a lon/lat grid, the one the DEM build used: h_ellipsoidal = H_orthometric + N
    fs::path geoid() const { return root / "norm" / "geoid.tif"; }
    // inland water (build step hydro), 4 bands on the DEM's grid: level of the surface (orthometric), how far the bed lies
    // under the DEM (m), flow direction east, north (length 1 to 2: 1 + share of white water); -9999 where there is none
    fs::path water() const { return root / "norm" / "water.tif"; }
    // id of a land-cover class by name (classes.json); -1 when the workspace has no such class
    int classId(const std::string& name) const;
    fs::path db() const;
    json landcoverClassesJson() const;  // the plain fallback table written next to the tileset
    json manifestSummary() const;       // what goes in asset.extras
};

// Workspace CRS (projected, metres) <-> EPSG:4326 (lon/lat order). One instance per thread.
class Projector {
public:
    explicit Projector(const Workspace& ws) : Projector(ws.crs) {}
    explicit Projector(const std::string& crs);
    ~Projector();
    Projector(const Projector&) = delete;
    Projector& operator=(const Projector&) = delete;
    bool toGeo(double& x, double& y) const;  // in: easting/northing, out: lon/lat
    bool toUtm(double& x, double& y) const;  // in: lon/lat, out: easting/northing in the workspace CRS
private:
    OGRCoordinateTransformation* toGeo_ = nullptr;
    OGRCoordinateTransformation* toUtm_ = nullptr;
};

// Per-thread raster access: warped reads in EPSG:4326 over tile bounds.
class Sampler {
public:
    explicit Sampler(const Workspace& ws, bool rawPhoto = false);
    ~Sampler();
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    // Heights at n x n points spanning the rect edge to edge (pixel-is-point), row 0 = north.
    // The ground as it is drawn: under rivers and lakes, their bed. Invalid samples are NaN. Returns false if nothing is valid.
    bool heights(const GeoRect& r, int n, std::vector<float>& out);
    // RGB texture (px x px, interleaved), pixel-is-area over the rect. Returns false if no ortho.
    bool ortho(const GeoRect& r, int px, std::vector<uint8_t>& rgb);
    // Class map (px x px). mode=true for coarse levels so small classes survive.
    bool classes(const GeoRect& r, int px, bool mode, std::vector<uint8_t>& cls);

    // Native window reads in the workspace CRS (trees): fills `out` with the raster over [x0,x1]x[y0,y1].
    struct Window {
        double x0, y1, res;  // top-left and pixel size
        int w = 0, h = 0;
        std::vector<float> data;
        float at(double x, double y, float fallback) const;
        float bilinear(double x, double y, float fallback) const;
    };
    bool readDem(double x0, double y0, double x1, double y1, Window& out);
    bool readClasses(double x0, double y0, double x1, double y1, Window& out);
    // Orthometric DEM (the workspace's vertical datum); false if the workspace has none.
    bool readDemOrthometric(double x0, double y0, double x1, double y1, Window& out);
    // Forest raster band (1 canopy height, 2 species group, 3 stand cover); false if the workspace has none.
    bool readForest(int band, double x0, double y0, double x1, double y1, Window& out);
    // Inland water band (Workspace::water, from 1); false if the workspace has none.
    bool readWater(int band, double x0, double y0, double x1, double y1, Window& out);
    bool hasWater() const { return water_ != nullptr; }
    bool hasForest() const { return forest_ != nullptr; }

private:
    const Workspace& ws_;
    GDALDataset* dem_ = nullptr;
    GDALDataset* ortho_ = nullptr;
    GDALDataset* lc_ = nullptr;
    GDALDataset* demOrtho_ = nullptr;
    GDALDataset* forest_ = nullptr;
    GDALDataset* water_ = nullptr;
    bool warp(GDALDataset* src, const GeoRect& te, int w, int h, const char* resampling, const char* dstNodata,
              int bands, int gdalType, void* out, int firstBand = 1);
    bool readNative(GDALDataset* src, double x0, double y0, double x1, double y1, Window& out, int band = 1);
};

// Ellipsoidal and orthometric DEM and the inland water in 1 km blocks, loaded on demand (only where needed).
class DemCache {
public:
    explicit DemCache(Sampler& s) : s_(s) {}
    // Bilinear sample; NaN where there is no data.
    double ortho(double x, double y) { return sample(x, y, 1); }
    double ell(double x, double y) { return sample(x, y, 0); }
    // The ground with the beds of rivers and lakes, ellipsoidal (ell is the surface the survey saw: the water).
    double bed(double x, double y) { return ell(x, y) - drop(x, y); }
    double drop(double x, double y) {
        const double d = sample(x, y, 3);
        return std::isfinite(d) ? d : 0.0;
    }
    // Inland water: orthometric level of the surface, NaN away from it; flow direction (Workspace::water).
    double waterLevel(double x, double y) { return sample(x, y, 2); }
    std::array<double, 2> flow(double x, double y) {
        const double e = sample(x, y, 4), n = sample(x, y, 5);
        return std::isfinite(e) && std::isfinite(n) ? std::array<double, 2>{e, n} : std::array<double, 2>{0, 0};
    }
    // Geoid undulation N = h_ellipsoidal - H_orthometric.
    double undulation(double x, double y) {
        const double e = ell(x, y), o = ortho(x, y);
        return std::isfinite(e) && std::isfinite(o) ? e - o : NAN;
    }

private:
    static constexpr double kBlock = 1000.0;
    Sampler& s_;
    std::map<std::array<long long, 3>, Sampler::Window> blocks_;
    double sample(double x, double y, int what) {  // 0 ellipsoidal, 1 orthometric, 2.. water band what - 1
        const long long bx = (long long)std::floor(x / kBlock), by = (long long)std::floor(y / kBlock);
        auto key = std::array<long long, 3>{bx, by, what};
        auto it = blocks_.find(key);
        if (it == blocks_.end()) {
            Sampler::Window w;
            const double m = 20.0;  // margin so bilinear works at block edges
            const double x0 = bx * kBlock - m, y0 = by * kBlock - m, x1 = (bx + 1) * kBlock + m, y1 = (by + 1) * kBlock + m;
            if (what >= 2) s_.readWater(what - 1, x0, y0, x1, y1, w);
            else if (what == 1) s_.readDemOrthometric(x0, y0, x1, y1, w);
            else s_.readDem(x0, y0, x1, y1, w);
            it = blocks_.emplace(key, std::move(w)).first;
        }
        if (it->second.w == 0) return NAN;
        const float v = it->second.bilinear(x, y, -9999.f);
        return v < -9000.f ? NAN : double(v);
    }
};


std::vector<uint8_t> encodeJpeg(const std::vector<uint8_t>& rgb, int w, int h, int quality);
std::vector<uint8_t> encodePng(const std::vector<uint8_t>& gray, int w, int h);
std::vector<uint8_t> encodePngRgba(const std::vector<uint8_t>& rgba, int w, int h);

void initGdal(const char* argv0);

}  // namespace st
