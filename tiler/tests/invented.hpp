// A small invented workspace for the tests of whole layers: 1 km of ground, its database written by the test.
#pragma once
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <gdal_priv.h>
#include <nlohmann/json.hpp>
#include <ogrsf_frmts.h>

#include "workspace.hpp"

namespace st::invented {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr double X0 = 500000, Y0 = 5538700;  // EPSG:25832, near 9 E 50 N

inline void writeDem(const fs::path& p) {
    GDALDriver* tif = GetGDALDriverManager()->GetDriverByName("GTiff");
    const int n = 200;
    GDALDataset* d = tif->Create(p.string().c_str(), n, n, 1, GDT_Float32, nullptr);
    double t[6] = {X0, 5, 0, Y0 + 1000, 0, -5};
    d->SetGeoTransform(t);
    OGRSpatialReference s;
    s.importFromEPSG(25832);
    d->SetSpatialRef(&s);
    std::vector<float> v(size_t(n) * n);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double x = i * 5 + 2.5, y = 1000 - j * 5 - 2.5;
            // land in the west; a mole 300 x 30 m standing 5 m high in the sea
            v[size_t(j) * n + i] = x < 200 ? 3.f : x > 400 && x < 700 && y > 485 && y < 515 ? 5.f : 0.f;
        }
    ASSERT_EQ(d->GetRasterBand(1)->RasterIO(GF_Write, 0, 0, n, n, v.data(), n, n, GDT_Float32, 0, 0), CE_None);
    GDALClose(d);
}

inline void addLayer(GDALDataset* db, const char* name, const std::vector<std::pair<std::map<std::string, std::string>, std::string>>& rows) {
    OGRSpatialReference s;
    s.importFromEPSG(25832);
    OGRLayer* l = db->CreateLayer(name, &s, wkbUnknown, nullptr);
    std::map<std::string, std::string> all;
    for (auto& [fields, wkt] : rows) all.insert(fields.begin(), fields.end());
    for (auto& [k, v] : all) {
        OGRFieldDefn f(k.c_str(), OFTString);
        ASSERT_EQ(l->CreateField(&f), OGRERR_NONE);
    }
    for (auto& [fields, wkt] : rows) {
        OGRFeature f(l->GetLayerDefn());
        for (auto& [k, v] : fields) f.SetField(k.c_str(), v.c_str());
        OGRGeometry* g = nullptr;
        ASSERT_EQ(OGRGeometryFactory::createFromWkt(wkt.c_str(), &s, &g), OGRERR_NONE);
        f.SetGeometryDirectly(g);
        ASSERT_EQ(l->CreateFeature(&f), OGRERR_NONE);
    }
}

inline std::string box(double x0, double y0, double x1, double y1) {
    char b[400];
    std::snprintf(b, sizeof b, "((%f %f,%f %f,%f %f,%f %f,%f %f))", X0 + x0, Y0 + y0, X0 + x1, Y0 + y0, X0 + x1, Y0 + y1, X0 + x0, Y0 + y1, X0 + x0, Y0 + y0);
    return b;
}
inline std::string line(double x0, double y0, double x1, double y1) {
    char b[200];
    std::snprintf(b, sizeof b, "LINESTRING(%f %f,%f %f)", X0 + x0, Y0 + y0, X0 + x1, Y0 + y1);
    return b;
}

inline std::string glbText(const fs::path& dir) {  // the JSON parts and property tables of all tiles
    std::string all;
    for (auto& e : fs::recursive_directory_iterator(dir))
        if (e.path().extension() == ".glb") {
            std::ifstream f(e.path(), std::ios::binary);
            all.append(std::istreambuf_iterator<char>(f), {});
        }
    return all;
}

// The empty workspace; the caller adds the heights and the database (Workspace::load(ws).db()).
inline void makeWorkspace(const fs::path& ws, const fs::path& out) {
    fs::remove_all(ws);
    fs::remove_all(out);
    fs::create_directories(ws / "norm");
    fs::create_directories(ws / "db");
    std::ofstream(ws / "manifest.json") << json{{"schema_version", "2.0.0"}, {"workspace", {{"name", "harbour"}, {"crs", "EPSG:25832"}, {"region", {{"country", "DE"}}}}}}.dump();
    std::ofstream(ws / "classes.json") << json{{"version", 1}, {"classes", json::array({{{"id", 0}, {"name", "unknown"}, {"color", {1, 2, 3}}}})}}.dump();
    const json ring = json::array({json::array({{9.0, 50.0}, {9.014, 50.0}, {9.014, 50.009}, {9.0, 50.009}, {9.0, 50.0}})});
    std::ofstream(ws / "aoi.geojson") << json{{"type", "FeatureCollection"}, {"features", json::array({{{"type", "Feature"}, {"properties", {{"role", "original"}}}, {"geometry", {{"type", "Polygon"}, {"coordinates", ring}}}},
        {{"type", "Feature"}, {"properties", {{"role", "buffered"}}}, {"geometry", {{"type", "Polygon"}, {"coordinates", ring}}}}})}}.dump();
    writeDem(ws / "norm" / "dem_ellipsoidal.tif");
    writeDem(ws / "norm" / "dem_orthometric.tif");
}

}  // namespace st::invented
