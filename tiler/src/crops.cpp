// tiler crops: farmland, from the database layers of the build step crops (fetch_core/build/crops.py): olive, fruit and citrus
// trees and bush vines where the photo shows them, vines on wires and tree hedges along their rows, cereals, maize, sunflowers,
// stubble and furrows on arable land, along its longest side and in the colour the field has in the photo.
//
// Models: assets/crops (tools/make_crop_assets.py), each with three levels: 0 close, 1, and 2 pictures on cards. They are stored
// once per tileset (crops/assets/) and instanced (EXT_mesh_gpu_instancing). Two tile trees, refine REPLACE; distances at 1080 px:
//   plants   level 13: a third of the trees, cards, grown       to ~5 km (vines and hedges: only the photo)
//            level 15: every plant, cards; rows in strips       from ~1.3 km
//            level 17: model level 1                            from ~200 m
//            level 18: model level 0, with wires and posts      from ~40 m
//            (their shadows are those of the next level: extras.shadow_stand_in and shadow_only, as in district.cpp)
//   fields   level 16: squares of 4 m, level 1                  from ~400 m
//            level 18: squares of 2 m, level 0; clods and dry grass on the ground of groves  from ~40 m
#include "crops.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <tuple>

#include <gdal_priv.h>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "ktx2.hpp"
#include "landmarks.hpp"
#include "plots.hpp"
#include "query.hpp"
#include "workspace.hpp"

namespace st {

// ------------------------------------------------------------------ the ground of the plants
int64_t CropGround::key(double x, double y) {
    return (int64_t(std::floor(x / kCell)) << 32) ^ (int64_t(std::floor(y / kCell)) & 0xffffffff);
}

void CropGround::add(double x, double y, double reach) {
    for (double dy = -reach; dy <= reach + 1e-6; dy += std::max(reach, 1.0))
        for (double dx = -reach; dx <= reach + 1e-6; dx += std::max(reach, 1.0)) cells_.insert(key(x + dx, y + dy));
}

namespace {

struct Db {
    GDALDataset* d;
    explicit Db(const Workspace& ws)
        : d(GDALDataset::FromHandle(GDALOpenEx(ws.db().string().c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr))) {}
    ~Db() { if (d) GDALClose(d); }
    OGRLayer* layer(const char* name) const { return d ? d->GetLayerByName(name) : nullptr; }
};

}  // namespace

CropGround CropGround::load(const Workspace& ws) {
    CropGround g;
    Db db(ws);
    if (OGRLayer* l = db.layer("crop_trees"))
        for (auto& f : *l)
            if (auto* p = f->GetGeometryRef()) g.add(p->toPoint()->getX(), p->toPoint()->getY(), f->GetFieldAsDouble("radius") + 1.5);
    if (OGRLayer* l = db.layer("crop_rows"))
        for (auto& f : *l) {
            auto* p = f->GetGeometryRef();
            if (!p || wkbFlatten(p->getGeometryType()) != wkbLineString) continue;
            const OGRLineString* s = p->toLineString();
            for (double at = 0; at <= s->get_Length(); at += 3.0) {
                OGRPoint q;
                s->Value(at, &q);
                g.add(q.getX(), q.getY(), 2.0);
            }
        }
    return g;
}

namespace {

// ------------------------------------------------------------------ models
struct Prim {
    std::string material;
    size_t vertices = 0, indices = 0;
    json min, max;
    size_t pos = 0, nrm = 0, uv = 0, idx = 0;  // byte offsets
};
struct Level {
    std::string file;
    size_t bytes = 0;
    std::vector<Prim> prims;  // none: not drawn at this level
};
struct Model {
    std::string name;
    double height = 1, radius = 1, halfWidth = 1;
    std::array<Level, 3> levels;
    json foliage = json::array();  // for `tiler query`: [x, z, base, bottom, top, radius, trunk, shape] of the cards
};
struct Assets {
    fs::path dir;
    json materials, source;
    std::vector<Model> models;
    std::map<std::string, int> byName;
    int at(const std::string& n) const {
        const auto it = byName.find(n);
        if (it == byName.end()) throw std::runtime_error("crops.json has no model " + n);
        return it->second;
    }
};

constexpr double kStrip = 4;  // a card of a row stands for so many pieces

Assets loadAssets(const fs::path& dir) {
    const json j = readJsonFile(dir / "crops.json");
    Assets a;
    a.dir = dir;
    a.materials = j.at("materials");
    a.source = j.at("source");
    for (auto& [name, m] : j.at("models").items()) {
        Model o;
        o.name = name;
        o.height = m.at("height_m");
        o.radius = m.at("radius_m");
        o.halfWidth = m.at("half_width_m");
        for (size_t l = 0; l < 3; ++l) {
            if (m["levels"][l].is_null()) continue;
            o.levels[l].file = m["levels"][l].at("file");
            o.levels[l].bytes = m["levels"][l].at("byte_length");
            if (!fs::exists(dir / o.levels[l].file)) throw std::runtime_error("crop asset missing: " + (dir / o.levels[l].file).string());
            for (const json& p : m["levels"][l]["primitives"]) {
                const json& at = p.at("offsets");
                o.levels[l].prims.push_back({p.at("material"), p.at("vertex_count"), p.at("index_count"), p.at("min"), p.at("max"),
                                       at.at("POSITION"), at.at("NORMAL"), at.at("TEXCOORD_0"), at.at("indices")});
            }
        }
        const float h = float(o.height), r = float(o.radius);
        if (!o.levels[2].prims.empty() && name.find("row") == std::string::npos && name.find("hedge") == std::string::npos)
            o.foliage.push_back({0, 0, 0, h * 0.2f, h, r, r * 0.08f, query::Foliage::kEllipsoid});
        a.byName[name] = int(a.models.size());
        a.models.push_back(std::move(o));
    }
    return a;
}

// The cards of a row piece, kStrip times one after the other: one instance per 8 m of row.
Model stripOf(const Assets& a, const Model& m, const fs::path& out) {
    std::vector<uint8_t> in(m.levels[2].bytes);
    std::ifstream(a.dir / m.levels[2].file, std::ios::binary).read(reinterpret_cast<char*>(in.data()), std::streamsize(in.size()));
    const Prim& p = m.levels[2].prims.at(0);
    std::vector<float> pos, nrm, uv;
    std::vector<uint32_t> idx;
    auto f = [&](size_t offset, size_t i) { float v; std::memcpy(&v, &in[offset + 4 * i], 4); return v; };
    for (int k = 0; k < int(kStrip); ++k) {
        const uint32_t base = uint32_t(pos.size() / 3);
        for (size_t i = 0; i < p.vertices; ++i) {
            pos.insert(pos.end(), {f(p.pos, 3 * i) + float((k - (kStrip - 1) / 2) * 2.0), f(p.pos, 3 * i + 1), f(p.pos, 3 * i + 2)});
            for (int c = 0; c < 3; ++c) nrm.push_back(f(p.nrm, 3 * i + c));
            for (int c = 0; c < 2; ++c) uv.push_back(f(p.uv, 2 * i + c));
        }
        for (size_t i = 0; i < p.indices; ++i) { uint32_t v; std::memcpy(&v, &in[p.idx + 4 * i], 4); idx.push_back(base + v); }
    }
    Model s;
    s.name = m.name + "_strip";
    s.height = m.height; s.radius = m.radius; s.halfWidth = m.halfWidth;
    std::vector<uint8_t> bytes;
    auto put = [&](const auto& v) { const size_t at = bytes.size(); const auto* b = reinterpret_cast<const uint8_t*>(v.data()); bytes.insert(bytes.end(), b, b + v.size() * 4); return at; };
    Prim q{p.material, pos.size() / 3, idx.size(), p.min, p.max, 0, 0, 0, 0};
    q.min[0] = p.min[0].get<double>() - (kStrip - 1); q.max[0] = p.max[0].get<double>() + (kStrip - 1);
    q.pos = put(pos); q.nrm = put(nrm); q.uv = put(uv); q.idx = put(idx);
    s.levels[2] = {"models/" + s.name + "_2.bin", bytes.size(), {q}};
    for (int k = 0; k < int(kStrip); ++k)
        s.foliage.push_back({(k - (kStrip - 1) / 2) * 2.0, 0, 0, m.height * 0.3, m.height, std::min(0.6, m.halfWidth), 0.04, query::Foliage::kColumn});
    writeFile(out / s.levels[2].file, bytes);
    return s;
}

void copyTextures(const Assets& a, const fs::path& out) {
    std::map<std::string, std::pair<double, bool>> files;  // cutoff, normal map
    for (const auto& [name, m] : a.materials.items()) {
        if (m.contains("texture")) files[m["texture"]] = {m.value("cutoff", 0.0), false};
        if (m.contains("normal")) files[m["normal"]] = {0.0, true};
    }
    fs::create_directories(out);
    std::vector<std::pair<std::string, std::pair<double, bool>>> list(files.begin(), files.end());
    std::string error;
    std::mutex m;
    parallelFor(list.size(), defaultThreads(), [&](size_t i, unsigned) {
        const auto& [file, how] = list[i];
        const fs::path from = a.dir / "textures" / file;
        try {
            if (!Compression::ktx2) { fs::copy_file(from, out / file, fs::copy_options::overwrite_existing); return; }
            const fs::path to = (out / file).replace_extension(".ktx2");
            if (from.extension() == ".jpg") { writeFile(to, jpegToKtx2(from, how.second)); return; }
            GDALDataset* d = GDALDataset::FromHandle(GDALOpen(from.string().c_str(), GA_ReadOnly));
            if (!d || d->GetRasterCount() != 4) throw std::runtime_error("cannot read RGBA image " + from.string());
            const int w = d->GetRasterXSize(), h = d->GetRasterYSize();
            std::vector<uint8_t> px(size_t(w) * h * 4);
            int bands[4] = {1, 2, 3, 4};
            const CPLErr err = d->RasterIO(GF_Read, 0, 0, w, h, px.data(), w, h, GDT_Byte, 4, bands, 4, 4 * w, 1, nullptr);
            GDALClose(d);
            if (err != CE_None) throw std::runtime_error("cannot read " + from.string());
            writeFile(to, encodeKtx2(px, w, h, 4, true, true, 128, float(how.first)));
        } catch (const std::exception& e) {
            std::lock_guard lk(m);
            error = e.what();
        }
    });
    if (!error.empty()) throw std::runtime_error(error);
}

// ------------------------------------------------------------------ what is planted
struct Plant {
    double x, y;             // workspace CRS
    float yaw, wide, tall;   // scale
    int model;
    float rank;
};
// A straight piece of something: row pieces lie along it, squares of a field stand on it.
struct Piece {
    double x, y;             // its middle
    float dx, dy;            // half of it
    float wide, tall;        // scale across and up
    int model;
    bool square = false;
    int field = -1;          // colour
};
struct FieldInfo {
    std::string crop, species;
    double angle = 0, spacing = NAN;
    std::array<double, 3> color{};  // of the photo, linear
};

struct Placed {
    double lon, lat, h;
    std::array<float, 4> q;
    std::array<float, 3> s;
    int model, field;
    float reach;
};

std::array<float, 4> quaternion(const Vec3& X, const Vec3& Y, const Vec3& Z) {
    const double m00 = X[0], m10 = X[1], m20 = X[2], m01 = Y[0], m11 = Y[1], m21 = Y[2], m02 = Z[0], m12 = Z[1], m22 = Z[2], t = m00 + m11 + m22;
    std::array<double, 4> q;
    if (t > 0) { const double s = 2 * std::sqrt(1 + t); q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4}; }
    else if (m00 > m11 && m00 > m22) { const double s = 2 * std::sqrt(1 + m00 - m11 - m22); q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s}; }
    else if (m11 > m22) { const double s = 2 * std::sqrt(1 + m11 - m00 - m22); q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s}; }
    else { const double s = 2 * std::sqrt(1 + m22 - m00 - m11); q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s}; }
    return {float(q[0]), float(q[1]), float(q[2]), float(q[3])};
}

double linear(double srgb) { return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4); }

// ------------------------------------------------------------------ tiles
class Writer {
public:
    Writer(const Assets& a, const std::vector<FieldInfo>& fields) : a_(a), fields_(fields) {}

    // prefix: from the tile to crops/assets/
    enum Shadows { kNone, kOwn, kNextLevel };
    std::vector<uint8_t> glb(const std::vector<Placed>& list, int level, const std::string& prefix, Shadows shadows) const {
        double lon = 0, lat = 0, h = 0;
        for (auto& p : list) { lon += p.lon; lat += p.lat; h += p.h; }
        const double n = double(list.size());
        const Enu f = enuFrame(lon / n, lat / n, h / n);
        const Vec3 c0 = toYUp(f.east), c1 = toYUp(f.up), c2 = toYUp(f.north * -1.0), c3 = toYUp(f.origin);
        const json matrix = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};
        GltfBuilder g;
        const int sampler = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);
        std::map<std::string, int> textures;
        auto texture = [&](const std::string& file) {
            const auto [it, fresh] = textures.try_emplace(file, 0);
            const std::string uri = prefix + "textures/" + file;
            if (fresh) it->second = Compression::ktx2 ? g.addTextureBasisu(g.addImageUri(fs::path(uri).replace_extension(".ktx2").generic_string()), sampler)
                                                      : g.addTexture(g.addImageUri(uri), sampler);
            return it->second;
        };
        std::map<std::tuple<std::string, int, bool>, int> materials;
        auto material = [&](const std::string& name, int field, bool shadowOnly) {
            const json& m = a_.materials.at(name);
            const bool tint = field >= 0 && m.value("tint", false);
            const auto [it, fresh] = materials.try_emplace({name, tint ? field : -1, shadowOnly}, 0);
            if (!fresh) return it->second;
            std::array<double, 4> c{1, 1, 1, 1};
            if (m.contains("factor")) for (int k = 0; k < 3; ++k) c[k] = m["factor"][k];
            if (tint) {  // the field keeps the colour it has from the air; its hue at least, where the picture is too dark for it
                double top = 1.0;
                for (int k = 0; k < 3; ++k) top = std::max(top, c[k] = fields_[field].color[k] / m["mean"][k].get<double>());
                for (int k = 0; k < 3; ++k) c[k] = std::round(std::clamp(c[k] / top, 0.15, 1.0) * 200) / 200;
            }
            json pbr = {{"baseColorFactor", c}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.9}};
            if (m.contains("texture")) pbr["baseColorTexture"] = {{"index", texture(m["texture"])}};
            json o = {{"name", "crop_" + name}, {"pbrMetallicRoughness", pbr}, {"doubleSided", m.contains("cutoff") && !m.value("one_sided", false)}, {"extras", {{"surface_material", m.at("surface")}}}};
            if (m.contains("cutoff")) { o["alphaMode"] = "MASK"; o["alphaCutoff"] = m["cutoff"]; }
            if (m.contains("normal")) o["normalTexture"] = {{"index", texture(m["normal"])}};
            if (shadows == kNone || !m.value("shadows", true)) o["extras"]["cast_shadows"] = false;
            if (shadows == kNextLevel) o["extras"]["shadow_stand_in"] = true;
            if (shadowOnly) {  // seen by nobody, but the sun
                o["name"] = "crop_" + name + "_shadow";
                o["alphaMode"] = "BLEND";
                o.erase("alphaCutoff");
                o["pbrMetallicRoughness"]["baseColorFactor"] = {1, 1, 1, 0};
                o["extras"]["shadow_only"] = true;
                o["extras"].erase("shadow_stand_in");
            }
            return it->second = g.addMaterial(o);
        };
        std::map<std::pair<int, int>, std::vector<const Placed*>> byModel;
        for (auto& p : list) byModel[{p.model, p.field}].push_back(&p);
        std::map<std::pair<int, int>, int> buffers;
        std::map<std::pair<int, int>, json> places;
        auto add = [&](std::pair<int, int> key, const std::vector<const Placed*>& sel, int level, bool shadowOnly) {
            const Model& m = a_.models[key.first];
            const Level& lod = m.levels[level];
            if (lod.prims.empty()) return;
            const auto [bit, fresh] = buffers.try_emplace({key.first, level}, 0);
            if (fresh) bit->second = g.addExternalBuffer(prefix + lod.file, lod.bytes);
            json prims = json::array();
            for (const Prim& p : lod.prims) {
                auto view = [&](size_t at, size_t bytes, int target) { return g.addExternalBufferView(bit->second, at, bytes, target); };
                const int pa = g.addAccessor(view(p.pos, p.vertices * 12, gl::ARRAY_BUFFER), gl::FLOAT, p.vertices, "VEC3", p.min, p.max);
                const int na = g.addAccessor(view(p.nrm, p.vertices * 12, gl::ARRAY_BUFFER), gl::FLOAT, p.vertices, "VEC3");
                const int ta = g.addAccessor(view(p.uv, p.vertices * 8, gl::ARRAY_BUFFER), gl::FLOAT, p.vertices, "VEC2");
                const int ia = g.addAccessor(view(p.idx, p.indices * 4, gl::ELEMENT_ARRAY_BUFFER), gl::UNSIGNED_INT, p.indices, "SCALAR");
                prims.push_back({{"attributes", {{"POSITION", pa}, {"NORMAL", na}, {"TEXCOORD_0", ta}}}, {"indices", ia}, {"material", material(p.material, key.second, shadowOnly)}});
            }
            json mesh = {{"name", m.name}, {"primitives", prims}, {"extras", {{"prototype", "crop_" + m.name + "_" + std::to_string(level) + (shadowOnly ? "_shadow" : "")}}}};
            if (level == 2) mesh["extras"]["foliage"] = m.foliage;
            const int mi = g.addMesh(mesh);
            json& attrs = places[key];  // (the same for a model and its shadows)
            std::vector<float> tr, rot, sc;
            if (attrs.is_null()) for (auto* p : sel) {
                const Vec3 d = geodeticToEcef(p->lon, p->lat, p->h) - f.origin;
                tr.insert(tr.end(), {float(dot(d, f.east)), float(dot(d, f.up)), float(-dot(d, f.north))});
                rot.insert(rot.end(), p->q.begin(), p->q.end());
                sc.insert(sc.end(), p->s.begin(), p->s.end());
            }
            if (attrs.is_null()) attrs = {{"TRANSLATION", g.addAccessor(g.addBufferView(tr), gl::FLOAT, sel.size(), "VEC3")},
                                {"ROTATION", g.addAccessor(g.addBufferView(rot), gl::FLOAT, sel.size(), "VEC4")},
                                {"SCALE", g.addAccessor(g.addBufferView(sc), gl::FLOAT, sel.size(), "VEC3")}};
            g.addNode({{"mesh", mi}, {"matrix", matrix}, {"extensions", {{"EXT_mesh_gpu_instancing", {{"attributes", attrs}}}}}});
        };
        for (auto& [key, sel] : byModel) {
            add(key, sel, level, false);
            if (shadows == kNextLevel) add(key, sel, level + 1, true);
        }
        g.useExtension("EXT_mesh_gpu_instancing", true);
        return g.toGlb();
    }

    Region region(const std::vector<Placed>& list) const {
        Region r;
        double pad = 0;
        for (auto& p : list) {
            r.addRect({p.lon, p.lat, p.lon, p.lat});
            r.addHeight(p.h - 0.7);
            r.addHeight(p.h + a_.models[p.model].height * p.s[1] + 0.3);
            pad = std::max(pad, double(p.reach));
        }
        const double lat = (pad + 0.5) / 111320.0 * kDeg, lon = lat / std::cos(r.s);
        r.w -= lon; r.e += lon; r.s -= lat; r.n += lat;
        return r;
    }

private:
    const Assets& a_;
    const std::vector<FieldInfo>& fields_;
};

}  // namespace

int runCrops(const CropsOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "crops";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    Db db(ws);
    OGRLayer *lf = db.layer("crop_fields"), *lt = db.layer("crop_trees"), *lr = db.layer("crop_rows");
    if (!lf || (!lt && !lr) || lf->GetFeatureCount() == 0) {
        std::printf("crops: no farmland in the workspace (build step crops), no layer written\n");
        return 0;
    }
    Assets assets = loadAssets(o.assets);
    fs::create_directories(out / "assets");
    fs::copy(assets.dir / "models", out / "assets" / "models", fs::copy_options::recursive);
    copyTextures(assets, out / "assets" / "textures");
    std::map<int, int> strip;
    for (int i = 0, n = int(assets.models.size()); i < n; ++i) {
        const std::string name = assets.models[i].name;
        if (name.find("row_") == std::string::npos && name.find("hedge_") == std::string::npos) continue;
        strip[i] = int(assets.models.size());
        assets.models.push_back(stripOf(assets, assets.models[i], out / "assets"));
    }
    auto pick = [&](const std::string& base, const char* letters, float u) {
        const size_t n = std::strlen(letters);
        return assets.at(base + "_" + letters[std::min(n - 1, size_t(u * n))]);
    };

    Projector proj(ws);
    const LandmarkFootprints replaced = LandmarkFootprints::load(ws, "trees");  // detailed districts have their own plants
    const plots::KeepOut taken = plots::KeepOut::load(ws, 0.8);  // swimming pools, and walls and fences between plots
    auto wanted = [&](double x, double y, double& lon, double& lat) {
        if (replaced.covers({x, y}) || taken.covers({x, y})) return false;
        lon = x; lat = y;
        proj.toGeo(lon, lat);
        return ws.aoiBuffered.contains(lon, lat);
    };
    std::mt19937 rng(o.seed);
    std::uniform_real_distribution<float> U(0, 1);

    // the fields; those of arable land are sown square by square
    std::vector<FieldInfo> fields;
    struct Bucket { std::vector<Plant> plants; std::vector<Piece> rows, strips, small, large; };
    std::map<TileId, Bucket> tiles;  // level 15
    constexpr int kTile = 15;
    std::map<std::string, size_t> count;
    for (auto& f : *lf) {
        FieldInfo i;
        i.crop = f->GetFieldAsString("crop");
        i.species = f->GetFieldAsString("species");
        i.angle = f->GetFieldAsDouble("row_angle") * kDeg;
        i.spacing = f->GetFieldAsDouble("spacing");
        const char* names[3] = {"red", "green", "blue"};
        for (int k = 0; k < 3; ++k) i.color[k] = linear(f->GetFieldAsDouble(names[k]) / 255);
        const int id = int(fields.size());
        const std::string kind = i.species;
        const double ca = std::isfinite(i.angle) ? std::cos(i.angle) : 1, sa = std::isfinite(i.angle) ? std::sin(i.angle) : 0;
        fields.push_back(i);
        // what lies on the ground of groves and vineyards: squares too, only close
        const bool grove = i.crop != "arable" && std::string(f->GetFieldAsString("planting")) != "none";
        if (!o.fields || (!grove && (i.crop != "arable" || kind.empty() || !assets.byName.contains(kind + "_a")))) continue;
        const OGRGeometry* geom = f->GetGeometryRef();
        if (!geom || geom->IsEmpty()) continue;
        std::unique_ptr<OGRGeometry> inner(geom->Buffer(grove ? -1.8 : -1.2));
        if (!inner || inner->IsEmpty()) continue;
        if (!grove) ++count[kind];
        for (const double side : grove ? std::vector<double>{4.0} : std::vector<double>{4.0, 2.0}) {
            // in the frame of its rows; row by row of squares, cut at the boundary
            std::vector<std::vector<std::array<double, 2>>> rings;
            std::function<void(const OGRGeometry*)> take = [&](const OGRGeometry* q) {
                if (wkbFlatten(q->getGeometryType()) == wkbPolygon) {
                    for (const auto* ring : *q->toPolygon()) {
                        auto& r = rings.emplace_back();
                        for (int k = 0; k < ring->getNumPoints(); ++k) r.push_back({ring->getX(k) * ca + ring->getY(k) * sa, -ring->getX(k) * sa + ring->getY(k) * ca});
                    }
                } else if (OGR_GT_IsSubClassOf(wkbFlatten(q->getGeometryType()), wkbGeometryCollection)) {
                    for (const auto* part : *q->toGeometryCollection()) take(part);
                }
            };
            take(inner.get());
            double v0 = 1e18, v1 = -1e18;
            for (auto& r : rings) for (auto& p : r) { v0 = std::min(v0, p[1]); v1 = std::max(v1, p[1]); }
            for (double v = std::floor(v0 / side) * side + side / 2; v < v1; v += side) {
                std::vector<double> cuts;
                for (auto& r : rings)
                    for (size_t k = 0; k + 1 < r.size(); ++k)
                        if ((r[k][1] <= v) != (r[k + 1][1] <= v)) cuts.push_back(r[k][0] + (v - r[k][1]) / (r[k + 1][1] - r[k][1]) * (r[k + 1][0] - r[k][0]));
                std::sort(cuts.begin(), cuts.end());
                for (size_t c = 0; c + 1 < cuts.size(); c += 2)
                    for (double u = std::ceil((cuts[c]) / side) * side + side / 2; u + side / 2 - 0.4 < cuts[c + 1]; u += side) {
                        const double x = u * ca - v * sa, y = u * sa + v * ca;
                        double lon, lat;
                        if (!wanted(x, y, lon, lat)) continue;
                        const bool turn = U(rng) < 0.5f;
                        const float h = float(side / 2) * (turn ? -1 : 1);
                        Piece p{x, y, float(ca) * h, float(sa) * h, 1, 0.92f + 0.16f * U(rng), grove ? pick("litter", "abc", U(rng)) : pick(kind, "ab", U(rng)), true, id};
                        Bucket& b = tiles[tileAt(kTile, lon, lat)];
                        (side == 4.0 && !grove ? b.large : b.small).push_back(p);
                    }
            }
        }
    }
    if (lt)
        for (auto& f : *lt) {
            const auto* p = f->GetGeometryRef();
            if (!p) continue;
            const double x = p->toPoint()->getX(), y = p->toPoint()->getY();
            double lon, lat;
            if (!wanted(x, y, lon, lat)) continue;
            const std::string crop = f->GetFieldAsString("crop");
            const int field = f->GetFieldAsInteger("field");
            const double r = f->GetFieldAsDouble("radius"), h = f->GetFieldAsDouble("height");
            const double gap = field >= 0 && field < int(fields.size()) ? fields[field].spacing : NAN;
            // traditional groves stand far apart, two or three stems to a tree; new ones closer, on one stem
            const int m = crop == "olive" ? (gap >= 8.0 ? pick("olive", "bc", U(rng)) : gap >= 6.5 ? pick("olive", "abc", U(rng)) : assets.at("olive_a"))
                          : crop == "vineyard" ? pick("bush_vine", "ab", U(rng)) : pick(crop == "citrus" ? "citrus" : "fruit", "ab", U(rng));
            const Model& mm = assets.models[m];
            tiles[tileAt(kTile, lon, lat)].plants.push_back({x, y, U(rng) * 6.2832f, float(r / mm.radius), float(h / mm.height), m, crop == "vineyard" ? 2.f : U(rng)});
            ++count[crop];
        }
    double rowM = 0;
    if (lr)
        for (auto& f : *lr) {
            const auto* p = f->GetGeometryRef();
            if (!p || wkbFlatten(p->getGeometryType()) != wkbLineString) continue;
            const OGRLineString* line = p->toLineString();
            const double L = line->get_Length();
            if (L < 1) continue;
            const std::string crop = f->GetFieldAsString("crop");
            const bool vine = crop == "vineyard";
            const double width = f->GetFieldAsDouble("width"), height = f->GetFieldAsDouble("height");
            rowM += L;
            auto cut = [&](double step, auto&& use) {
                const int n = std::max(1, int(std::lround(L / step)));
                OGRPoint a, b;
                line->Value(0, &a);
                for (int k = 0; k < n; ++k, a = b) {
                    line->Value(L * (k + 1) / n, &b);
                    double lon, lat;
                    const double x = (a.getX() + b.getX()) / 2, y = (a.getY() + b.getY()) / 2;
                    if (wanted(x, y, lon, lat)) use(k, n, Piece{x, y, float(b.getX() - a.getX()) / 2, float(b.getY() - a.getY()) / 2, 1, 1, 0}, tiles[tileAt(kTile, lon, lat)]);
                }
            };
            auto dress = [&](Piece q, int m) {
                const Model& mm = assets.models[m];
                q.model = m;
                q.wide = float(std::clamp(width / (2 * mm.halfWidth), 0.7, 1.4));
                q.tall = float(height / mm.height) * (0.95f + 0.1f * U(rng));
                return q;
            };
            const std::string base = vine ? "vine_row" : crop == "olive" ? "olive_hedge" : "fruit_hedge";
            const char* kinds = vine ? "abc" : crop == "olive" ? "ab" : "a";
            cut(2.0, [&](int k, int n, Piece q, Bucket& b) {
                if (U(rng) < 0.5f) { q.dx = -q.dx; q.dy = -q.dy; }
                b.rows.push_back(dress(q, pick(base, kinds, U(rng))));
                if (!vine) return;
                Piece w = q;
                w.model = assets.at("vine_wires"); w.tall = float(height / assets.models[pick(base, "a", 0)].height);
                b.rows.push_back(w);
                if (k % 3 == 0 || k == n - 1) { w.model = assets.at("vine_post"); b.rows.push_back(w); }
            });
            cut(2.0 * kStrip, [&](int, int, Piece q, Bucket& b) { q = dress(q, pick(base, kinds, U(rng))); q.model = strip.at(q.model); b.strips.push_back(q); });
        }
    if (tiles.empty()) throw std::runtime_error("no farmland inside the area");

    const Writer writer(assets, fields);
    struct Written { Region region; size_t n; };
    std::map<TileId, Written> plants, squares;
    std::map<TileId, std::vector<Placed>> far;
    std::mutex mtx;
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    std::vector<std::unique_ptr<Sampler>> samplers;
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned i = 0; i < threads; ++i) {
        samplers.push_back(std::make_unique<Sampler>(ws));
        projs.push_back(std::make_unique<Projector>(ws));
    }
    std::vector<std::pair<TileId, const Bucket*>> jobs;
    for (auto& [id, b] : tiles) jobs.push_back({id, &b});
    Progress prog("crop tiles", jobs.size());
    parallelFor(jobs.size(), threads, [&](size_t ji, unsigned th) {
        const auto& [id, b] = jobs[ji];
        const Projector& pj = *projs[th];
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        auto grow = [&](double x, double y) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); };
        for (auto& p : b->plants) grow(p.x, p.y);
        for (auto* l : {&b->rows, &b->strips, &b->small, &b->large}) for (auto& p : *l) grow(p.x, p.y);
        Sampler::Window dem;
        samplers[th]->readDem(x0 - 20, y0 - 20, x1 + 20, y1 + 20, dem);
        auto ground = [&](double x, double y) { return double(dem.bilinear(x, y, -9999.f)); };
        auto stand = [&](const Plant& p) {
            Placed q{p.x, p.y, ground(p.x, p.y) - 0.05, {0.f, std::sin(p.yaw / 2), 0.f, std::cos(p.yaw / 2)}, {p.wide, p.tall, p.wide}, p.model, -1,
                     float(assets.models[p.model].radius * p.wide) * 1.2f};
            pj.toGeo(q.lon, q.lat);
            return q;
        };
        // the angle between grid north and true north
        const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        double la = cx, lb = cy, lc = cx, ld = cy + 100;
        pj.toGeo(la, lb); pj.toGeo(lc, ld);
        const double turn = std::atan2((lc - la) * std::cos(lb * kDeg), ld - lb), ct = std::cos(turn), stn = std::sin(turn);
        auto lay = [&](const Piece& p) {
            const double L = std::hypot(p.dx, p.dy), ux = p.dx / L, uy = p.dy / L;
            const double ha = ground(p.x - p.dx, p.y - p.dy), hb = ground(p.x + p.dx, p.y + p.dy);
            auto local = [&](double e, double n, double up) { return Vec3{e * ct + n * stn, up, -(n * ct - e * stn)}; };  // east, up, south
            const Vec3 X = normalize(local(2 * p.dx, 2 * p.dy, hb - ha));
            Vec3 Z;
            double h = (ha + hb) / 2;
            if (p.square) {  // lies on the ground both ways
                const double hc = ground(p.x + uy * L, p.y - ux * L), hd = ground(p.x - uy * L, p.y + ux * L);
                Z = normalize(local(2 * uy * L, -2 * ux * L, hc - hd));
                h = (h + (hc + hd) / 2) / 2;
            } else {
                Z = normalize(local(uy, -ux, 0));
            }
            const Vec3 Y = normalize(cross(Z, X));
            Z = cross(X, Y);
            const double unit = (assets.models[p.model].name.ends_with("_strip") ? kStrip : 1.0);  // half its length
            Placed q{p.x, p.y, h - (p.square ? 0.0 : 0.04), quaternion(X, Y, Z), {float(p.square ? 1.0 : L / unit), p.tall, p.wide}, p.model, p.field, float(L) * 1.5f + 1.f};
            if (h < -9000 || ha < -9000 || hb < -9000) q.h = -9999;
            pj.toGeo(q.lon, q.lat);
            return q;
        };
        std::vector<Placed> cards, near, thin;
        for (auto& p : b->plants) {
            const Placed q = stand(p);
            if (q.h < -9000) continue;
            cards.push_back(q);
            near.push_back(q);
            if (p.rank < o.farShare) {
                thin.push_back(q);
                for (float& s : thin.back().s) s *= std::pow(1.f / float(o.farShare), 0.3f);
            }
        }
        auto layAll = [&](const std::vector<Piece>& from, std::vector<Placed>& to) {
            for (auto& p : from) if (const Placed q = lay(p); q.h > -9000) to.push_back(q);
        };
        layAll(b->strips, cards);
        layAll(b->rows, near);
        auto split = [&](const std::vector<Placed>& l, int z) {
            std::map<TileId, std::vector<Placed>> m;
            for (auto& p : l) {
                TileId t = tileAt(z, p.lon, p.lat);
                if (t.ancestor(kTile) != id) {  // by a hair on the other side of the edge
                    const GeoRect r = tileRect(id);
                    t = tileAt(z, std::clamp(p.lon, r.west + 1e-9, r.east - 1e-9), std::clamp(p.lat, r.south + 1e-9, r.north - 1e-9));
                }
                m[t].push_back(p);
            }
            return m;
        };
        // tiles are at crops/{plants,fields}/{z}/{x}/{y}.glb
        auto write = [&](const char* tree, std::map<TileId, Written>& list, const TileId& t, const std::vector<Placed>& l, int level, Writer::Shadows shadows) {
            if (l.empty()) return;
            writeFile(out / tree / (t.path() + ".glb"), writer.glb(l, level, "../../../assets/", shadows));
            std::lock_guard lk(mtx);
            list[t] = {writer.region(l), l.size()};
        };
        write("plants", plants, id, cards, 2, Writer::kOwn);
        for (auto& [t, l] : split(near, 17)) write("plants", plants, t, l, 1, Writer::kNextLevel);
        for (auto& [t, l] : split(near, 18)) write("plants", plants, t, l, 0, Writer::kNextLevel);
        std::vector<Placed> large, small;
        layAll(b->large, large);
        layAll(b->small, small);
        for (auto& [t, l] : split(large, 16)) write("fields", squares, t, l, 1, Writer::kNone);
        for (auto& [t, l] : split(small, 18)) write("fields", squares, t, l, 0, Writer::kOwn);
        if (!thin.empty()) {
            std::lock_guard lk(mtx);
            auto& l = far[id.ancestor(13)];
            l.insert(l.end(), thin.begin(), thin.end());
        }
        prog.tick();
    });
    samplers.clear();
    for (auto& [t, l] : far) {
        writeFile(out / "plants" / (t.path() + ".glb"), writer.glb(l, 2, "../../../assets/", Writer::kNone));
        plants[t] = {writer.region(l), l.size()};
    }

    // The tile trees.
    struct Node { Region region; bool content = false; std::map<TileId, Node> kids; };
    auto forest = [&](const char* name, const std::map<TileId, Written>& list, const std::vector<int>& levels, const std::vector<double>& errors) {
        std::map<TileId, Node> top;
        for (auto& [id, w] : list) {
            std::map<TileId, Node>* at = &top;
            for (int z : levels) {
                Node& n = (*at)[id.ancestor(z)];
                if (id.z == z) { n.content = true; n.region.add(w.region); break; }
                at = &n.kids;
            }
        }
        std::function<json(const TileId&, Node&, size_t)> node = [&](const TileId& id, Node& n, size_t depth) -> json {
            json j = {{"geometricError", errors[depth]}};
            if (!n.kids.empty()) {
                json kids = json::array();
                for (auto& [k, c] : n.kids) { kids.push_back(node(k, c, depth + 1)); n.region.add(c.region); }
                j["refine"] = "REPLACE";
                j["children"] = kids;
            } else {
                j["geometricError"] = 0.0;
            }
            j["boundingVolume"] = n.region.toJson();
            if (n.content) j["content"] = {{"uri", std::string(name) + "/" + id.path() + ".glb"}};
            return j;
        };
        std::vector<json> r;
        for (auto& [id, n] : top) r.push_back(node(id, n, 0));
        return r;
    };
    std::vector<json> nodes = forest("plants", plants, {13, 15, 17, 18}, {o.cardError, o.modelError, o.closeError, 0.0});
    for (json& n : forest("fields", squares, {16, 18}, {o.closeError, 0.0}))  // empty until the camera is near
        nodes.push_back({{"boundingVolume", n["boundingVolume"]}, {"geometricError", o.fieldError}, {"refine", "REPLACE"}, {"children", json::array({n})}});
    Region all;
    for (const json& n : nodes) all.add(Region::fromJson(n["boundingVolume"]));
    const json root = {{"boundingVolume", all.toJson()}, {"geometricError", o.rootError}, {"refine", "REPLACE"}, {"children", spatialTree(std::move(nodes), o.rootError)}};
    json extras = {{"layer", "crops"}, {"plants", count}, {"row_km", std::round(rowM / 100) / 10}, {"refine", "REPLACE"}, {"models", {{"source", assets.source}}},
                   {"credits", json::array({"Crop models: " + assets.source.value("name", std::string()) + ", " + assets.source.value("license", std::string())})}};
    writeLayerTileset(out, tilesetDoc(root, o.rootError * 2, extras));
    std::printf("crops:");
    for (auto& [k, n] : count) std::printf(" %zu %s;", n, k.c_str());
    std::printf(" %.1f km of rows; %zu plant tiles, %zu field tiles, %.1fs\n", rowM / 1000, plants.size(), squares.size(), timer.seconds());
    return 0;
}

}  // namespace st
