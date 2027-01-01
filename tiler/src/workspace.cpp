#include "workspace.hpp"

#include "materials.hpp"

#include <atomic>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

#include <cpl_conv.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal_priv.h>
#include <gdal_utils.h>
#include <ogr_spatialref.h>

namespace st {

static json readJson(const fs::path& p) {
    std::ifstream f(p);
    if (!f) throw std::runtime_error("cannot open " + p.string());
    return json::parse(f);
}

static MultiPolygon parseGeom(const json& g) {
    MultiPolygon mp;
    auto ring = [](const json& r) {
        std::vector<std::array<double, 2>> out;
        for (auto& p : r) out.push_back({p[0].get<double>(), p[1].get<double>()});
        return out;
    };
    auto poly = [&](const json& rings) {
        Polygon p;
        for (auto& r : rings) p.rings.push_back(ring(r));
        return p;
    };
    if (g["type"] == "Polygon") mp.polys.push_back(poly(g["coordinates"]));
    else if (g["type"] == "MultiPolygon")
        for (auto& c : g["coordinates"]) mp.polys.push_back(poly(c));
    return mp;
}

Workspace Workspace::load(const fs::path& root) {
    Workspace ws;
    ws.root = fs::absolute(root);
    ws.manifest = readJson(ws.root / "manifest.json");
    const std::string ver = ws.manifest.value("schema_version", "0");
    if (ver.substr(0, 2) != "2.")
        throw std::runtime_error("unsupported workspace schema_version " + ver +
                                 " (2.x needed: upgrade the workspace with its fetcher, e.g. `<fetcher> upgrade --ws`)");
    const json& w = ws.manifest.at("workspace");
    ws.crs = w.value("crs", std::string());
    if (ws.crs.empty()) throw std::runtime_error("manifest.json: workspace.crs is missing");
    const json r = w.value("region", json::object());
    RegionInfo& g = ws.region;
    g.country = r.value("country", g.country);
    g.drivingSide = r.value("driving_side", g.drivingSide);
    if (g.drivingSide != "right" && g.drivingSide != "left")
        throw std::runtime_error("manifest.json: workspace.region.driving_side must be right or left");
    g.verticalDatum = r.value("vertical_datum", g.verticalDatum);
    g.railGaugeM = r.value("rail_gauge_m", g.railGaugeM);
    g.wallMaterial = r.value("wall_material", g.wallMaterial);
    const json cad = r.value("cadastre", json::object());
    g.cadastreId = cad.value("id", g.cadastreId);
    g.cadastreName = cad.value("name", g.cadastreName);
    g.cadastreUseCodes = cad.value("use_codes", g.cadastreUseCodes);
    const json hyd = r.value("hydrography", json::object());
    g.hydrographyId = hyd.value("id", g.hydrographyId);
    g.hydrographyName = hyd.value("name", g.hydrographyName);
    // forest species groups (build step forest): band-2 code -> model group and height range
    const json build = ws.manifest.value("build", json::object());
    if (build.contains("forest")) {
        // named: items() refers to the object, and a temporary would be gone (GCC before 15)
        const json groups = build["forest"].value("species_groups", json::object());
        for (const auto& [code, s] : groups.items()) {
            SpeciesGroup sg;
            sg.code = std::stoi(code);
            sg.name = s.at("name");
            sg.modelGroup = s.at("model_group");
            sg.h0 = s.at("height_range_m")[0];
            sg.h1 = s.at("height_range_m")[1];
            const json kinds = s.value("species", json::object());
            for (const auto& [name, share] : kinds.items()) sg.species.push_back({name, share.get<double>()});
            if (sg.code <= 0 || sg.code > 254) throw std::runtime_error("forest species code out of range: " + sg.name);
            if (ws.species.size() <= size_t(sg.code)) ws.species.resize(sg.code + 1);
            ws.species[sg.code] = sg;
        }
    }
    ws.classesDoc = readJson(ws.root / "classes.json");
    for (auto& c : ws.classesDoc["classes"]) {
        LandClass lc;
        lc.id = c["id"];
        lc.name = c["name"];
        lc.color = {uint8_t(c["color"][0].get<int>()), uint8_t(c["color"][1].get<int>()), uint8_t(c["color"][2].get<int>())};
        lc.roughness = c.value("roughness", 1.0f);
        lc.friction = c.value("friction", 0.5f);
        lc.treeDensity = c.value("tree_density_per_ha", 0.0f);
        lc.isWater = c.value("is_water", false);
        lc.extras = c.value("extras", json::object());
        ws.classes.push_back(lc);
    }
    std::sort(ws.classes.begin(), ws.classes.end(), [](auto& a, auto& b) { return a.id < b.id; });
    auto aoi = readJson(ws.root / "aoi.geojson");
    for (auto& f : aoi["features"]) {
        const std::string role = f["properties"].value("role", "");
        if (role == "buffered") ws.aoiBuffered = parseGeom(f["geometry"]);
        else if (role == "near") ws.aoiNear = parseGeom(f["geometry"]);
        else if (role == "original") ws.aoi = parseGeom(f["geometry"]);
    }
    if (ws.aoiBuffered.polys.empty()) throw std::runtime_error("aoi.geojson has no buffered polygon");
    return ws;
}

int Workspace::classId(const std::string& name) const {
    for (const auto& c : classes)
        if (c.name == name) return c.id;
    return -1;
}

fs::path Workspace::db() const {
    std::string n = root.filename().string();
    std::replace(n.begin(), n.end(), '-', '_');
    return root / "db" / ("ws_" + n + ".gpkg");
}

json Workspace::landcoverClassesJson() const {
    json arr = json::array();
    for (auto& c : classes)
        arr.push_back({{"id", c.id}, {"name", c.name}, {"color", c.color}, {"roughness", c.roughness},
                       {"friction", c.friction}, {"is_water", c.isWater}, {"tree_density_per_ha", c.treeDensity},
                       {"material", materials::idForLandcoverClass(c.name)}, {"extras", c.extras}});
    return {{"version", classesDoc.value("version", 1)},
            {"description", "Land-cover class id -> material properties. The class map texture of each terrain tile "
                            "stores these ids (8-bit, nearest sampled, same UVs as the colour texture)."},
            {"classes", arr}};
}

json Workspace::manifestSummary() const {
    json files = json::object();
    const json listed = manifest.value("files", json::object());
    for (auto& [k, v] : listed.items()) {
        const std::string s = v.value("source", "?");
        files[s] = files.value(s, 0) + 1;
    }
    json s = {{"workspace", manifest["workspace"]},
              {"vintages", manifest.value("vintages", json::object())},
              {"files_per_source", files},
              {"attribution", manifest.value("attribution", json::array())}};
    if (manifest.contains("build")) {
        json b = json::object();
        for (auto& [k, v] : manifest["build"].items()) {
            json e = {{"built_at", v.value("built_at", "")}};
            if (k == "landcover") {
                e["source_share"] = v.value("source_share", json::object());
                e["class_area_km2"] = v.value("class_area_km2", json::object());
            }
            if (k == "dem") e["geoid"] = v.value("geoid", json::object());
            b[k] = e;
        }
        s["build"] = b;
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
void initGdal(const char* argv0) {
    // Make the PROJ / GDAL data next to the executable discoverable (copied there by CMake).
    fs::path exe = fs::absolute(argv0 ? argv0 : ".").parent_path();
    if (!std::getenv("PROJ_DATA") && fs::exists(exe / "proj" / "proj.db")) {
        const std::string p = (exe / "proj").string();
        CPLSetConfigOption("PROJ_DATA", p.c_str());
        const char* paths[] = {p.c_str(), nullptr};
        OSRSetPROJSearchPaths(paths);
    }
    if (!std::getenv("GDAL_DATA") && fs::exists(exe / "gdal-data"))
        CPLSetConfigOption("GDAL_DATA", (exe / "gdal-data").string().c_str());
    CPLSetConfigOption("GDAL_NUM_THREADS", "1");
    CPLSetConfigOption("GDAL_CACHEMAX", "1024");
    GDALAllRegister();
}

Projector::Projector(const std::string& crs) {
    OGRSpatialReference utm, geo;
    if (utm.SetFromUserInput(crs.c_str()) != OGRERR_NONE) throw std::runtime_error("unknown CRS " + crs);
    if (!utm.IsProjected() || std::abs(utm.GetLinearUnits() - 1.0) > 1e-9)
        throw std::runtime_error("the workspace CRS " + crs + " must be projected, in metres");
    geo.importFromEPSG(4326);
    utm.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    geo.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    toGeo_ = OGRCreateCoordinateTransformation(&utm, &geo);
    toUtm_ = OGRCreateCoordinateTransformation(&geo, &utm);
    if (!toGeo_ || !toUtm_) throw std::runtime_error("cannot create " + crs + " <-> EPSG:4326 transform (PROJ data?)");
}
Projector::~Projector() {
    OGRCoordinateTransformation::DestroyCT(toGeo_);
    OGRCoordinateTransformation::DestroyCT(toUtm_);
}
bool Projector::toGeo(double& x, double& y) const { return toGeo_->Transform(1, &x, &y) == TRUE; }
bool Projector::toUtm(double& x, double& y) const { return toUtm_->Transform(1, &x, &y) == TRUE; }

// ---------------------------------------------------------------------------------------------
static GDALDataset* openRaster(const fs::path& p) {
    if (!fs::exists(p)) return nullptr;
    GDALDataset* d = GDALDataset::FromHandle(GDALOpenEx(p.string().c_str(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!d) throw std::runtime_error("cannot read " + p.string() + ": " + CPLGetLastErrorMsg());
    return d;
}

// A raster that is there but cannot be read (cut short, disk error) must not pass for one without data.
static std::runtime_error unreadable(GDALDataset* d) {
    return std::runtime_error(std::string("cannot read ") + d->GetDescription() + ": " + CPLGetLastErrorMsg());
}

Sampler::Sampler(const Workspace& ws, bool rawPhoto) : ws_(ws) {
    dem_ = openRaster(ws.dem());
    ortho_ = openRaster(!rawPhoto && fs::exists(ws.orthoClean()) ? ws.orthoClean() : ws.ortho());
    lc_ = openRaster(ws.landcover());
    demOrtho_ = openRaster(ws.demOrthometric());
    forest_ = openRaster(ws.forest());
    water_ = openRaster(ws.water());
    if (!dem_) throw std::runtime_error("cannot open " + ws.dem().string());
}
Sampler::~Sampler() {
    if (dem_) GDALClose(dem_);
    if (ortho_) GDALClose(ortho_);
    if (lc_) GDALClose(lc_);
    if (demOrtho_) GDALClose(demOrtho_);
    if (forest_) GDALClose(forest_);
    if (water_) GDALClose(water_);
}

bool Sampler::warp(GDALDataset* src, const GeoRect& te, int w, int h, const char* resampling, const char* dstNodata,
                   int bands, int gdalType, void* out, int firstBand) {
    if (!src) return false;
    auto num = [](double v) { std::ostringstream s; s.precision(17); s << v; return s.str(); };
    CPLStringList args;
    for (const char* a : {"-of", "MEM", "-t_srs", "EPSG:4326", "-r", resampling, "-et", "0", "-wo", "NUM_THREADS=1"})
        args.AddString(a);
    args.AddString("-te");
    for (double v : {te.west, te.south, te.east, te.north}) args.AddString(num(v).c_str());
    args.AddString("-ts");
    args.AddString(std::to_string(w).c_str());
    args.AddString(std::to_string(h).c_str());
    if (dstNodata) {
        args.AddString("-dstnodata");
        args.AddString(dstNodata);
    }
    GDALWarpAppOptions* opt = GDALWarpAppOptionsNew(args.List(), nullptr);
    GDALDatasetH srcH = GDALDataset::ToHandle(src);
    int usageError = 0;
    GDALDatasetH dst = GDALWarp("", nullptr, 1, &srcH, opt, &usageError);
    GDALWarpAppOptionsFree(opt);
    if (!dst) throw unreadable(src);
    auto* d = GDALDataset::FromHandle(dst);
    const int dtSize = GDALGetDataTypeSizeBytes(GDALDataType(gdalType));
    int bandMap[4] = {firstBand, firstBand + 1, firstBand + 2, firstBand + 3};
    const CPLErr e = d->RasterIO(GF_Read, 0, 0, w, h, out, w, h, GDALDataType(gdalType), bands, bandMap,
                                 GSpacing(dtSize) * bands, GSpacing(dtSize) * bands * w, dtSize, nullptr);
    GDALClose(dst);
    if (e != CE_None) throw unreadable(src);
    return true;
}

bool Sampler::heights(const GeoRect& r, int n, std::vector<float>& out) {
    // n samples edge to edge: expand by half a sample so pixel centres fall exactly on the edges.
    const double dx = r.width() / (n - 1), dy = r.height() / (n - 1);
    const GeoRect te{r.west - dx / 2, r.south - dy / 2, r.east + dx / 2, r.north + dy / 2};
    out.assign(size_t(n) * n, 0.f);
    if (!warp(dem_, te, n, n, "bilinear", "-9999", 1, GDT_Float32, out.data())) return false;
    bool any = false;
    for (auto& v : out) {
        if (v <= -9000.f || !std::isfinite(v)) v = std::numeric_limits<float>::quiet_NaN();
        else any = true;
    }
    std::vector<float> drop;
    if (any && water_) {
        drop.assign(out.size(), 0.f);
        if (warp(water_, te, n, n, "bilinear", "0", 1, GDT_Float32, drop.data(), 2))
            for (size_t i = 0; i < out.size(); ++i)
                if (drop[i] > 0 && std::isfinite(out[i])) out[i] -= drop[i];
    }
    return any;
}

bool Sampler::ortho(const GeoRect& r, int px, std::vector<uint8_t>& rgb) {
    rgb.assign(size_t(px) * px * 3, 0);
    return warp(ortho_, r, px, px, "bilinear", nullptr, 3, GDT_Byte, rgb.data());
}

bool Sampler::classes(const GeoRect& r, int px, bool mode, std::vector<uint8_t>& cls) {
    cls.assign(size_t(px) * px, 0);
    return warp(lc_, r, px, px, mode ? "mode" : "near", nullptr, 1, GDT_Byte, cls.data());
}

bool Sampler::readNative(GDALDataset* src, double x0, double y0, double x1, double y1, Window& out, int band) {
    if (!src) return false;
    double gt[6];
    src->GetGeoTransform(gt);
    const int W = src->GetRasterXSize(), H = src->GetRasterYSize();
    int c0 = int(std::floor((x0 - gt[0]) / gt[1])), c1 = int(std::ceil((x1 - gt[0]) / gt[1]));
    int r0 = int(std::floor((y1 - gt[3]) / gt[5])), r1 = int(std::ceil((y0 - gt[3]) / gt[5]));
    c0 = std::clamp(c0, 0, W); c1 = std::clamp(c1, 0, W);
    r0 = std::clamp(r0, 0, H); r1 = std::clamp(r1, 0, H);
    out.w = c1 - c0;
    out.h = r1 - r0;
    out.res = gt[1];
    out.x0 = gt[0] + c0 * gt[1];
    out.y1 = gt[3] + r0 * gt[5];
    out.data.assign(size_t(std::max(out.w, 0)) * std::max(out.h, 0), 0.f);
    if (out.w <= 0 || out.h <= 0) return false;
    if (src->GetRasterBand(band)->RasterIO(GF_Read, c0, r0, out.w, out.h, out.data.data(), out.w, out.h, GDT_Float32,
                                           0, 0, nullptr) != CE_None)
        throw unreadable(src);
    return true;
}
bool Sampler::readDem(double x0, double y0, double x1, double y1, Window& out) { return readNative(dem_, x0, y0, x1, y1, out); }
bool Sampler::readClasses(double x0, double y0, double x1, double y1, Window& out) { return readNative(lc_, x0, y0, x1, y1, out); }
bool Sampler::readForest(int band, double x0, double y0, double x1, double y1, Window& out) {
    return forest_ && band <= forest_->GetRasterCount() && readNative(forest_, x0, y0, x1, y1, out, band);
}
bool Sampler::readWater(int band, double x0, double y0, double x1, double y1, Window& out) {
    return water_ && band <= water_->GetRasterCount() && readNative(water_, x0, y0, x1, y1, out, band);
}
bool Sampler::readDemOrthometric(double x0, double y0, double x1, double y1, Window& out) {
    return readNative(demOrtho_, x0, y0, x1, y1, out);
}

float Sampler::Window::at(double x, double y, float fallback) const {
    const int c = int(std::floor((x - x0) / res)), r = int(std::floor((y1 - y) / res));
    if (c < 0 || r < 0 || c >= w || r >= h) return fallback;
    return data[size_t(r) * w + c];
}
float Sampler::Window::bilinear(double x, double y, float fallback) const {
    const double fc = (x - x0) / res - 0.5, fr = (y1 - y) / res - 0.5;
    const int c = int(std::floor(fc)), r = int(std::floor(fr));
    if (c < 0 || r < 0 || c + 1 >= w || r + 1 >= h) return at(x, y, fallback);
    const double tx = fc - c, ty = fr - r;
    const float v00 = data[size_t(r) * w + c], v01 = data[size_t(r) * w + c + 1];
    const float v10 = data[size_t(r + 1) * w + c], v11 = data[size_t(r + 1) * w + c + 1];
    if (v00 < -9000 || v01 < -9000 || v10 < -9000 || v11 < -9000) return at(x, y, fallback);
    return float((v00 * (1 - tx) + v01 * tx) * (1 - ty) + (v10 * (1 - tx) + v11 * tx) * ty);
}

// ---------------------------------------------------------------------------------------------
static std::atomic<uint64_t> gMemCounter{0};

static std::vector<uint8_t> encode(const char* driver, const std::vector<uint8_t>& px, int w, int h, int bands,
                                   const char* const* options) {
    GDALDriver* mem = GetGDALDriverManager()->GetDriverByName("MEM");
    GDALDriver* drv = GetGDALDriverManager()->GetDriverByName(driver);
    if (!mem || !drv) throw std::runtime_error(std::string("GDAL driver missing: ") + driver);
    GDALDataset* ds = mem->Create("", w, h, bands, GDT_Byte, nullptr);
    if (!ds) throw std::runtime_error("cannot make a picture of " + std::to_string(w) + " x " + std::to_string(h));
    int bandMap[4] = {1, 2, 3, 4};
    const CPLErr filled = ds->RasterIO(GF_Write, 0, 0, w, h, const_cast<uint8_t*>(px.data()), w, h, GDT_Byte, bands, bandMap,
                                       bands, GSpacing(bands) * w, 1, nullptr);
    if (filled != CE_None) {
        GDALClose(ds);
        throw std::runtime_error(std::string("encode failed: ") + driver);
    }
    const std::string path = "/vsimem/st_" + std::to_string(gMemCounter++) + (bands == 3 ? ".jpg" : ".png");
    GDALDataset* out = drv->CreateCopy(path.c_str(), ds, FALSE, const_cast<char**>(options), nullptr, nullptr);
    GDALClose(ds);
    if (!out) throw std::runtime_error(std::string("encode failed: ") + driver);
    GDALClose(out);
    vsi_l_offset len = 0;
    GByte* buf = VSIGetMemFileBuffer(path.c_str(), &len, TRUE);
    std::vector<uint8_t> bytes(buf, buf + len);
    CPLFree(buf);
    VSIUnlink((path + ".aux.xml").c_str());
    return bytes;
}

std::vector<uint8_t> encodeJpeg(const std::vector<uint8_t>& rgb, int w, int h, int quality) {
    const std::string q = "QUALITY=" + std::to_string(quality);
    const char* opts[] = {q.c_str(), "WRITE_EXIF_METADATA=NO", nullptr};
    return encode("JPEG", rgb, w, h, 3, opts);
}

std::vector<uint8_t> encodePng(const std::vector<uint8_t>& gray, int w, int h) {
    const char* opts[] = {"ZLEVEL=9", "WORLDFILE=NO", nullptr};
    return encode("PNG", gray, w, h, 1, opts);
}

std::vector<uint8_t> encodePngRgba(const std::vector<uint8_t>& rgba, int w, int h) {
    const char* opts[] = {"ZLEVEL=9", "WORLDFILE=NO", nullptr};
    return encode("PNG", rgba, w, h, 4, opts);
}

}  // namespace st
