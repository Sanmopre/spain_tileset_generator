// tiler district: the detailed districts of the workspace (district.hpp) as 3D Tiles with distance levels.
//
// A package holds one GLB per block (about 100 m), metres from the district's origin, with some levels of detail for
// everything that stands on the ground (node extras lod_group, lod). Blocks are read and written one after the other, so
// a district may be as large as a city. Here these become tiles:
//   - one `transform` per district takes the local frame to the globe. Its columns are the derivatives of the
//     projection at the origin, so a point lands where the CRS says (scale and convergence included), to about a
//     centimetre at 400 m;
//   - per block three families, each a grid that is refined with the level of detail: buildings, street things, trees. A tile of
//     level n is replaced by its children (level n - 1, a quarter of its area) at the distance the generator gives
//     for that change. A building is always whole, in the tile of its centre;
//   - the ground has one level, cut along the grid, with walls down its outer edge that close the seam with the
//     terrain (which `tiler terrain --detail` lowers under the district);
//   - pieces that repeat a lot stay instances (EXT_mesh_gpu_instancing); the others are merged by material, which
//     keeps the number of draw calls low. The larger of them lie once in district/assets/, for all tiles that show them;
//   - geometry is always packed (packMesh: EXT_meshopt_compression, rounded to half a millimetre and coarser far away);
//   - textures are written once (district/assets/) and shared by all tiles; nothing is scaled or recompressed unless
//     --ktx2 asks for GPU formats, and then in the best one (UASTC);
//   - buildings also hold their plain volumes, a little inside the walls, as a primitive for rays only (material
//     extras.ray_only, fully transparent): windows and other instanced pieces have no ray data in the Godot client;
//   - every vertex and repeated piece of a building carries its number in the tile's table of buildings
//     (EXT_mesh_features, EXT_instance_features, EXT_structural_metadata; class "building", its key is `ref`), so a client can
//     name a building, or leave it out;
//   - damaged and collapsed versions of the buildings (packages made with "states") are small tilesets of their own in
//     district/states/, which a client loads when it leaves the building out. district/buildings.json lists all buildings
//     with what is known about them and where their versions are.
//   - trees far away are cards, and carry the pictures from all sides that the package has of them (tree_views/): one that turns
//     to the camera in Iris (material extras.tree_views, as the trees of models.cpp);
//   - the closest trees are too detailed for the shadow maps, which draw them up to four times more: next to them lie the
//     same trees of the next level (material extras.shadow_only, fully transparent), and only those cast shadows in the
//     Godot client (the detailed ones have extras.shadow_stand_in).
#include "district.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <tuple>

#include <gdal_priv.h>
#include <mapbox/earcut.hpp>
#include <ogrsf_frmts.h>

#include "commands.hpp"
#include "common.hpp"
#include "gltf.hpp"
#include "ktx2.hpp"
#include "materials.hpp"
#include "tunnels.hpp"
#include "workspace.hpp"

namespace st {

namespace {

constexpr int kContract = TILER_DISTRICT_CONTRACT;  // of district.json: contract/generator.json
using Mat = std::array<double, 16>;  // column-major

constexpr Mat kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

Mat mul(const Mat& a, const Mat& b) {
    Mat o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    return o;
}
Vec3 transformed(const Mat& m, const Vec3& p) {
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}
Vec3 column(const Mat& m, int c) { return {m[c * 4], m[c * 4 + 1], m[c * 4 + 2]}; }

Mat nodeMatrix(const json& n) {
    if (n.contains("matrix")) return n["matrix"].get<Mat>();
    const auto t = n.value("translation", std::array<double, 3>{0, 0, 0});
    const auto q = n.value("rotation", std::array<double, 4>{0, 0, 0, 1});
    const auto s = n.value("scale", std::array<double, 3>{1, 1, 1});
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    return {(1 - 2 * (y * y + z * z)) * s[0], 2 * (x * y + z * w) * s[0], 2 * (x * z - y * w) * s[0], 0,
            2 * (x * y - z * w) * s[1], (1 - 2 * (x * x + z * z)) * s[1], 2 * (y * z + x * w) * s[1], 0,
            2 * (x * z + y * w) * s[2], 2 * (y * z - x * w) * s[2], (1 - 2 * (x * x + y * y)) * s[2], 0,
            t[0], t[1], t[2], 1};
}

struct Box {
    Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    bool valid() const { return lo[0] <= hi[0]; }
    void add(const Vec3& p) {
        for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
    }
    void add(const Box& b) { if (b.valid()) { add(b.lo); add(b.hi); } }
    Vec3 corner(int i) const { return {i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2]}; }
    Box moved(const Mat& m) const {
        Box o;
        if (valid()) for (int i = 0; i < 8; ++i) o.add(transformed(m, corner(i)));
        return o;
    }
};

// One primitive of the package's meshes, in memory.
struct Prim {
    int material = -1;
    std::vector<float> pos, nrm, uv;
    std::vector<uint32_t> idx;
};
struct Mesh {
    std::vector<Prim> prims;
    Box box;
    size_t tris = 0;
    std::string key;  // the same for equal meshes, whatever tile or district they are in
    int views = -1;   // of a tree far away: its entry in Views::trees
};

// Pictures of the trees from all sides (package: tree_views/views.json, from scripts/tree_views.py of the generator).
struct Views {
    fs::path dir;
    int grid = 0;
    json trees = json::array();

    explicit Views(const fs::path& package) : dir(package / "tree_views") {
        if (!fs::exists(dir / "views.json")) return;  // (made before there were any)
        const json doc = json::parse(std::ifstream(dir / "views.json"));
        grid = doc.at("grid");
        trees = doc.at("trees");
    }
    // The tree on a card: all of them share one picture, and the first card shows the part with its middle at `at` (v upwards).
    int of(const Mesh& m, const json& materials) const {
        if (trees.empty() || m.prims.size() != 1 || m.tris > 24 || m.prims[0].material < 0) return -1;
        const Prim& p = m.prims[0];
        if (!materials[p.material].value("name", "").starts_with("Foliage_Far") || p.idx.size() < 6) return -1;
        float lo[2] = {9, 9}, hi[2] = {-9, -9};
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p.uv[2 * p.idx[i] + k]), hi[k] = std::max(hi[k], p.uv[2 * p.idx[i] + k]);
        for (size_t i = 0; i < trees.size(); ++i)
            if (std::abs(trees[i]["at"][0].get<double>() - (lo[0] + hi[0]) / 2) < 0.003 && std::abs(1 - trees[i]["at"][1].get<double>() - (lo[1] + hi[1]) / 2) < 0.003) return int(i);
        return -1;
    }
    // TEXCOORD_1: the corners of the first card, which turns to the camera; the others fold up.
    static std::vector<float> corners(const Prim& p) {
        std::vector<float> out(p.pos.size() / 3 * 2, 9.f);
        Box b;
        for (int i = 0; i < 6; ++i) b.add(Vec3{p.pos[3 * p.idx[i]], p.pos[3 * p.idx[i] + 1], p.pos[3 * p.idx[i] + 2]});
        const int wide = b.hi[0] - b.lo[0] > b.hi[2] - b.lo[2] ? 0 : 2;
        const auto at = [&](int i, int k) { return double(p.pos[3 * p.idx[i] + k]); };
        // (counter-clockwise, as the file has it, whichever way the card faces)
        const double turn = (at(1, wide) - at(0, wide)) * (at(2, 1) - at(0, 1)) - (at(2, wide) - at(0, wide)) * (at(1, 1) - at(0, 1));
        for (int i = 0; i < 6; ++i) {
            const double side = at(i, wide) > (b.lo[wide] + b.hi[wide]) / 2 ? 1 : -1;
            out[2 * p.idx[i]] = float(turn > 0 ? side : -side);
            out[2 * p.idx[i] + 1] = at(i, 1) > (b.lo[1] + b.hi[1]) / 2 ? 1.f : -1.f;
        }
        return out;
    }
};

// A mesh placed in the district (glTF frame of the package: x east, y up, z south).
struct Item {
    int mesh;
    Mat m;
    int building = -1;
};

enum Family { kBuildings, kStreet, kTrees, kFamilies };
constexpr const char* kFamilyName[] = {"buildings", "street", "trees"};

uint64_t fnv(uint64_t h, const void* p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull;
    return h;
}

// Every {"index": i, ...} of a texture in a material, with what it is used for ("baseColorTexture", ...).
template <class Fn>
void eachTexture(json& material, Fn fn) {
    std::function<void(json&)> walk = [&](json& j) {
        if (!j.is_object()) return;
        for (auto& [k, v] : j.items()) {
            if (k.size() > 7 && k.ends_with("Texture") && v.is_object() && v.contains("index")) fn(k, v);
            else if (k != "extras") walk(v);
        }
    };
    walk(material);
}

std::vector<uint8_t> toKtx2(const fs::path& src, bool srgb) {
    GDALDataset* d = GDALDataset::FromHandle(GDALOpen(src.string().c_str(), GA_ReadOnly));
    if (!d) throw std::runtime_error("cannot read the texture " + src.string());
    const int w = d->GetRasterXSize(), h = d->GetRasterYSize(), n = d->GetRasterCount();
    const int ch = n >= 4 || n == 2 ? 4 : 3;
    std::vector<uint8_t> px(size_t(w) * h * ch, 255);
    CPLErr e = CE_None;
    for (int c = 0; c < ch && e == CE_None; ++c) {
        const int band = n >= 3 ? c + 1 : (c == 3 ? 2 : 1);
        e = d->GetRasterBand(band)->RasterIO(GF_Read, 0, 0, w, h, px.data() + c, w, h, GDT_Byte, ch, size_t(w) * ch);
    }
    GDALClose(d);
    if (e != CE_None) throw std::runtime_error("cannot read the texture " + src.string());
    return encodeKtx2(px, w, h, ch, srgb, true);
}

// The textures of the packages, copied (or encoded) once into <layer>/assets/.
class Assets {
public:
    explicit Assets(fs::path dir) : dir_(std::move(dir)) {}
    // The file name in assets/ of a picture of a package.
    std::string add(const fs::path& src, bool srgb) {
        const std::string name = Compression::ktx2 ? src.stem().string() + (srgb ? "" : "_l") + ".ktx2" : src.filename().string();
        files_.try_emplace(name, src, srgb);
        return name;
    }
    // A picture out of two files, the second one its alpha (src_colour.jpg and _cover.jpg, or src_normal.jpg and _height.jpg).
    std::string addJoint(const fs::path& src, bool colour) {
        const std::string name = "tree_" + src.filename().string() + (colour ? "_colour" : "_normal") + (Compression::ktx2 ? ".ktx2" : ".png");
        joint_.try_emplace(name, src, colour);
        return name;
    }
    size_t write(unsigned threads) {
        fs::create_directories(dir_);
        std::vector<std::pair<std::string, std::pair<fs::path, bool>>> all(files_.begin(), files_.end());
        const size_t whole = all.size();
        all.insert(all.end(), joint_.begin(), joint_.end());
        std::atomic<size_t> bytes{0};
        std::mutex m;
        std::string error;
        Progress prog("district textures", all.size());
        parallelFor(all.size(), threads, [&](size_t i, unsigned) {
            try {
                const auto& [src, srgb] = all[i].second;
                if (i >= whole) {
                    const fs::path rgb = fs::path(src).concat(srgb ? "_colour.jpg" : "_normal.jpg"), alpha = fs::path(src).concat(srgb ? "_cover.jpg" : "_height.jpg");
                    if (Compression::ktx2) writeFile(dir_ / all[i].first, jointToKtx2(rgb, alpha, srgb, srgb ? 0.4f : 0.f));
                    else jointToPng(rgb, alpha, dir_ / all[i].first);
                } else if (Compression::ktx2) {
                    // encoding takes minutes, and a picture's name is the hash of its content: kept next to the package
                    const fs::path kept = src.parent_path() / "ktx2" / all[i].first;
                    if (!fs::exists(kept)) writeFile(kept, toKtx2(src, srgb));
                    fs::copy_file(kept, dir_ / all[i].first, fs::copy_options::overwrite_existing);
                } else {
                    fs::copy_file(src, dir_ / all[i].first, fs::copy_options::overwrite_existing);
                }
                bytes += fs::file_size(dir_ / all[i].first);
            } catch (const std::exception& e) {
                std::lock_guard lk(m);
                error = e.what();
            }
            prog.tick();
        });
        if (!error.empty()) throw std::runtime_error(error);
        return bytes;
    }
    size_t size() const { return files_.size() + joint_.size(); }
    // Geometry that many tiles show, written at once.
    void share(const std::string& name, const std::vector<const PackedView*>& views) {
        if (!shared_.insert(name).second) return;
        std::vector<uint8_t> all;
        for (const PackedView* v : views) all.insert(all.end(), v->bytes.begin(), v->bytes.end());
        writeFile(dir_ / name, all);
        sharedBytes_ += all.size();
    }
    size_t shared() const { return shared_.size(); }
    size_t sharedBytes() const { return sharedBytes_; }

private:
    fs::path dir_;
    std::map<std::string, std::pair<fs::path, bool>> files_, joint_;
    std::set<std::string> shared_;
    size_t sharedBytes_ = 0;
};

// Geometry of one tile under construction: triangles by material.
struct Soup {
    std::vector<float> pos, nrm, uv, fid;  // fid: the building of each vertex, only in tiles of buildings
    std::vector<uint32_t> idx;
};

constexpr int kLevels = 8;  // of detail, at most

// A GLB of the package: meshes, materials, and what stands where.
struct Block {
    json doc;
    fs::path dir;
    std::vector<Mesh> meshes;
    std::vector<Item> items[kFamilies][kLevels];
    std::vector<Item> ground;
    std::vector<Box> buildings;            // by the index in Item::building
    std::vector<std::string> buildingRef;
    std::vector<std::string> buildingState;  // empty: as it stands
    mutable std::map<int, std::vector<PackedMesh>> packed;  // the pieces that repeat, made when a tile needs them

    const std::vector<PackedMesh>& pack(int mesh) const {
        auto [it, fresh] = packed.try_emplace(mesh);
        if (fresh)
            for (const Prim& p : meshes[mesh].prims) it->second.push_back(packMesh(p.pos, p.nrm, p.uv, p.idx, -13));  // 0.1 mm
        return it->second;
    }
};

int familyOf(const std::string& group) { return group == "Buildings" ? kBuildings : group == "Trees" ? kTrees : kStreet; }

Block readBlock(const fs::path& p, const json& surfaces, const Views& views) {
    GlbFile f = GlbFile::read(p);
    materials::nameSurfaces(f.doc, surfaces);
    Block b;
    b.dir = p.parent_path();
    for (const json& m : f.doc.at("meshes")) {
        Mesh out;
        uint64_t h = 1469598103934665603ull;
        for (const json& pr : m.at("primitives")) {
            if (pr.value("mode", 4) != 4) continue;
            Prim q;
            q.material = pr.value("material", -1);
            const json& at = pr.at("attributes");
            q.pos = f.floats(at.at("POSITION"), 3);
            const size_t n = q.pos.size() / 3;
            if (at.contains("NORMAL")) q.nrm = f.floats(at["NORMAL"], 3);
            else throw std::runtime_error(p.string() + ": a mesh without normals");
            if (at.contains("TEXCOORD_0")) q.uv = f.floats(at["TEXCOORD_0"], 2);
            else q.uv.assign(n * 2, 0.f);
            if (pr.contains("indices")) q.idx = f.indices(pr["indices"]);
            else for (uint32_t i = 0; i < n; ++i) q.idx.push_back(i);
            for (size_t i = 0; i < n; ++i) out.box.add(Vec3{q.pos[3 * i], q.pos[3 * i + 1], q.pos[3 * i + 2]});
            out.tris += q.idx.size() / 3;
            h = fnv(h, q.pos.data(), q.pos.size() * 4);
            h = fnv(h, q.nrm.data(), q.nrm.size() * 4);
            h = fnv(h, q.uv.data(), q.uv.size() * 4);
            h = fnv(h, q.idx.data(), q.idx.size() * 4);
            if (q.material >= 0) {
                json mat = f.doc["materials"][q.material];
                eachTexture(mat, [&](const std::string&, json& t) {
                    t["index"] = f.doc["images"][f.doc["textures"][t["index"].get<int>()].at("source").get<int>()].value("uri", "");
                });
                const std::string s = mat.dump();
                h = fnv(h, s.data(), s.size());
            }
            out.prims.push_back(std::move(q));
        }
        char key[32];
        std::snprintf(key, sizeof key, "district:%016llx", (unsigned long long)h);
        out.key = key;
        out.views = views.of(out, f.doc.value("materials", json::array()));
        b.meshes.push_back(std::move(out));
    }
    b.doc = f.doc;
    std::map<std::string, int> buildingOf;
    std::function<void(int, const Mat&, std::string, int, int)> visit = [&](int i, const Mat& up, std::string group, int lod, int building) {
        const json& n = b.doc["nodes"][i];
        const Mat m = mul(up, nodeMatrix(n));
        if (n.contains("extras")) {
            group = n["extras"].value("lod_group", group);
            lod = n["extras"].value("lod", lod);
        }
        if (n.contains("mesh") && b.meshes[n["mesh"].get<int>()].tris) {
            Item it{n["mesh"].get<int>(), m, building};
            if (group.empty()) b.ground.push_back(it);
            else b.items[familyOf(group)][std::clamp(lod, 0, kLevels - 1)].push_back(it);
            if (building >= 0) b.buildings[building].add(b.meshes[it.mesh].box.moved(m));
        }
        for (const json& c : n.value("children", json::array())) visit(c.get<int>(), m, group, lod, building);
    };
    for (const json& r : b.doc["scenes"][b.doc.value("scene", 0)]["nodes"]) {
        const std::string name = b.doc["nodes"][r.get<int>()].value("name", "");
        int building = -1;
        if (name.starts_with("B_")) {
            building = int(b.buildings.size());
            b.buildings.push_back({});
            b.buildingRef.push_back(name.substr(2));
            const json& n = b.doc["nodes"][r.get<int>()];
            b.buildingState.push_back(n.contains("extras") ? n["extras"].value("state", "") : "");
            if (const std::string& s = b.buildingState.back(); !s.empty()) b.buildingRef.back().resize(b.buildingRef.back().size() - s.size() - 1);  // B_<ref>_<state>
        }
        visit(r.get<int>(), kIdentity, "", 0, building);
    }
    return b;
}

// Repeated pieces stay instances when that saves this many triangles in the tile; else they join their material's mesh.
constexpr size_t kInstanceSaves = 3000;
// Repeated pieces of at least this many bytes lie once in assets/; smaller ones are not worth a file of their own.
constexpr size_t kShareBytes = 4096;

// The simpler pieces (level 1) that stand where these do: they cast the shadows. None if one of these has no such piece.
std::vector<const Item*> standInsOf(const std::vector<const Item*>& items, const std::vector<Item>& simpler) {
    std::vector<const Item*> out;
    auto place = [](const Item& i) {
        return std::array<long, 3>{std::lround(i.m[12] * 100), std::lround(i.m[13] * 100), std::lround(i.m[14] * 100)};
    };
    std::set<std::array<long, 3>> at, found;
    for (const Item* i : items) at.insert(place(*i));
    for (const Item& i : simpler)
        if (at.count(place(i))) { out.push_back(&i); found.insert(place(i)); }
    if (found.size() != at.size()) out.clear();
    return out;
}

struct TileWriter {
    const Block& b;
    Assets& assets;
    const Views& views;
    std::map<int, Soup> soups;
    std::map<int, std::vector<const Item*>> repeated;
    std::vector<Soup> rays;
    Box box;
    const std::map<std::string, const json*>* about = nullptr;  // what is known about the buildings, by ref; null: no table
    std::vector<int> features;                                   // the buildings in the tile, by number

    // The number of a building in the table of this tile.
    float feature(int building) {
        const auto it = std::find(features.begin(), features.end(), building);
        if (it == features.end()) features.push_back(building);
        return float(it - features.begin());
    }
    std::set<int> shadowMeshes{};  // those in `repeated` that are only there for their shadow
    bool standIns = false;         // the shadows of this tile come from simpler pieces

    // Pieces for the shadow only: materials of their own, counted on after those of the block.
    int shadowed(int material) const { return material + 1 + int(b.doc.value("materials", json::array()).size()); }

    void bake(const Item& it, const std::function<bool(const Vec3&)>& keep = nullptr, bool shadow = false) {
        const Mesh& mesh = b.meshes[it.mesh];
        const Vec3 cx = column(it.m, 0), cy = column(it.m, 1), cz = column(it.m, 2);
        const Vec3 nx = cross(cy, cz), ny = cross(cz, cx), nz = cross(cx, cy);  // cofactors: normals of a scaled piece
        const double det = dot(cx, nx), sign = det < 0 ? -1.0 : 1.0;
        const float id = about ? feature(it.building) : 0;
        for (const Prim& p : mesh.prims) {
            Soup& s = soups[shadow ? shadowed(p.material) : p.material];
            std::vector<int64_t> to(p.pos.size() / 3, -1);
            auto vertex = [&](uint32_t i) {
                if (to[i] >= 0) return uint32_t(to[i]);
                to[i] = int64_t(s.pos.size() / 3);
                const Vec3 q = transformed(it.m, {p.pos[3 * i], p.pos[3 * i + 1], p.pos[3 * i + 2]});
                const Vec3 n = normalize((nx * p.nrm[3 * i] + ny * p.nrm[3 * i + 1] + nz * p.nrm[3 * i + 2]) * sign);
                box.add(q);
                for (int k = 0; k < 3; ++k) { s.pos.push_back(float(q[k])); s.nrm.push_back(float(n[k])); }
                s.uv.insert(s.uv.end(), {p.uv[2 * i], p.uv[2 * i + 1]});
                if (about) s.fid.push_back(id);
                return uint32_t(to[i]);
            };
            for (size_t i = 0; i + 2 < p.idx.size(); i += 3) {
                uint32_t v[3] = {p.idx[i], p.idx[i + 1], p.idx[i + 2]};
                if (keep) {
                    Vec3 c{0, 0, 0};
                    for (uint32_t k : v) c = c + Vec3{p.pos[3 * k], p.pos[3 * k + 1], p.pos[3 * k + 2]};
                    if (!keep(transformed(it.m, c * (1.0 / 3)))) continue;
                }
                if (det < 0) std::swap(v[1], v[2]);
                for (uint32_t k : v) s.idx.push_back(vertex(k));
            }
        }
    }

    void add(const std::vector<const Item*>& items, bool shadow = false) {
        standIns |= shadow && !items.empty();
        std::map<int, std::vector<const Item*>> byMesh;
        for (const Item* i : items) byMesh[i->mesh].push_back(i);
        for (auto& [mesh, list] : byMesh) {
            std::array<float, 3> t, s;
            std::array<float, 4> r;
            const bool plain = std::all_of(list.begin(), list.end(), [&](const Item* i) { return decomposeTrs(i->m, t, r, s); });
            // (a card that turns to the camera needs to know where its tree stands: always an instance)
            if (plain && ((list.size() - 1) * b.meshes[mesh].tris >= kInstanceSaves || b.meshes[mesh].views >= 0)) {
                for (const Item* i : list) box.add(b.meshes[mesh].box.moved(i->m));
                repeated[mesh] = list;
                if (shadow) shadowMeshes.insert(mesh);
            } else {
                for (const Item* i : list) bake(*i, nullptr, shadow);
            }
        }
    }

    bool empty() const { return soups.empty() && repeated.empty(); }

    // The cards of a tree far away, with a material of its own: that of all trees and the pictures of this one from all sides.
    json turning(GltfBuilder& g, const Prim& p, const json& tree, int like) const {
        const std::string name = tree["name"];
        const int s = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR);
        auto picture = [&](bool colour) {
            const int image = g.addImageUri("../assets/" + assets.addJoint(views.dir / name, colour));
            return Compression::ktx2 ? g.addTextureBasisu(image, s) : g.addTexture(image, s);
        };
        json m = g.doc()["materials"][size_t(like)];
        m["name"] = "Foliage_Far_" + name;
        m["extras"]["tree_views"] = {{"grid", views.grid}, {"centre", tree["centre"]}, {"radius", tree["radius"]}, {"colour", picture(true)}, {"normal", picture(false)}};
        return {{"attributes", {{"POSITION", g.addVec3(p.pos, true)}, {"NORMAL", g.addVec3(p.nrm, false)}, {"TEXCOORD_0", g.addVec2(p.uv)}, {"TEXCOORD_1", g.addVec2(Views::corners(p))}}},
                {"indices", g.addIndices(p.idx, uint32_t(p.pos.size() / 3))}, {"material", g.addMaterial(m)}, {"mode", 4}};
    }

    json featureIds() const {
        return json::array({{{"featureCount", features.size()}, {"attribute", 0}, {"propertyTable", 0}, {"label", "building"}}});
    }

    // The GLB; its vertices are relative to the middle of the tile.
    std::vector<uint8_t> write(const std::string& name, int level, const std::string& district) {
        const int exp = std::min(-11 + std::max(level - 1, 0), -9);  // positions: 0.5 mm, 2 mm in the far levels
        GltfBuilder g;
        std::map<int, int> materialOf, samplerOf;
        std::map<std::pair<std::string, int>, int> textureOf;
        std::map<std::string, int> imageOf;
        const json& doc = b.doc;
        auto sampler = [&](const json& tex) {
            const int src = tex.value("sampler", -1);
            auto [it, fresh] = samplerOf.try_emplace(src, 0);
            if (fresh) {
                const json s = src >= 0 ? doc["samplers"][src] : json::object();
                it->second = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, s.value("wrapS", 10497), s.value("wrapT", 10497));
            }
            return it->second;
        };
        auto material = [&](int src) {
            if (src < 0) src = -1;
            auto [it, fresh] = materialOf.try_emplace(src, 0);
            if (!fresh) return it->second;
            const int count = shadowed(-1);  // (no material at all is number -1)
            const bool shadow = src >= count;
            const int of = shadow ? src - count - 1 : src;
            json m = of < 0 ? json{{"name", "generic"}} : doc["materials"][of];
            if (shadow) m = shadowMaterial(m);
            else if (standIns) m["extras"]["shadow_stand_in"] = true;
            eachTexture(m, [&](const std::string& use, json& t) {
                const json& tex = doc["textures"][t["index"].get<int>()];
                const json& img = doc["images"][tex.at("source").get<int>()];
                const std::string uri = "../assets/" + assets.add(b.dir / img.at("uri").get<std::string>(), use == "baseColorTexture" || use == "emissiveTexture");
                const int s = sampler(tex);
                auto [ti, newTex] = textureOf.try_emplace({uri, s}, 0);
                if (newTex) {
                    auto [ii, newImg] = imageOf.try_emplace(uri, 0);
                    if (newImg) ii->second = g.addImageUri(uri);
                    ti->second = Compression::ktx2 ? g.addTextureBasisu(ii->second, s) : g.addTexture(ii->second, s);
                }
                t["index"] = ti->second;
                if (t.contains("extensions"))
                    for (auto& [e, _] : t["extensions"].items()) g.useExtension(e);
            });
            if (m.contains("extensions"))
                for (auto& [e, _] : m["extensions"].items()) g.useExtension(e);
            // Street lamps, lit signs, shop windows and the rooms behind the windows: the client can switch them, district by district
            const json x = m.value("extras", json::object());
            const auto glow = m.value("emissiveFactor", std::vector<double>{});
            const bool lamp = x.value("surface_material", materials::idForMaterialName(m.value("name", ""))) == "light";
            if (!x.contains("light_group") && (lamp || x.contains("lit_share") || std::any_of(glow.begin(), glow.end(), [](double c) { return c > 0; })))
                m["extras"]["light_group"] = "district/" + district;
            return it->second = g.addMaterial(m);
        };
        const Vec3 mid{(box.lo[0] + box.hi[0]) / 2, box.lo[1], (box.lo[2] + box.hi[2]) / 2};
        auto primitive = [&](const std::vector<float>& pos, const std::vector<float>& nrm, const std::vector<float>& uv,
                             const std::vector<uint32_t>& idx, const std::vector<float>& fid, int mat) {
            const PackedMesh m = packMesh(pos, nrm, uv, idx, exp, fid);
            json at = {{"POSITION", g.addPacked(m.pos)}, {"NORMAL", g.addPacked(m.nrm)}};
            if (m.uv.count) at["TEXCOORD_0"] = g.addPacked(m.uv);
            json p = {{"attributes", at}, {"indices", g.addPacked(m.idx)}, {"material", mat}, {"mode", 4}};
            if (m.fid.count) {
                p["attributes"]["_FEATURE_ID_0"] = g.addPacked(m.fid);
                p["extensions"]["EXT_mesh_features"]["featureIds"] = featureIds();
                g.useExtension("EXT_mesh_features");
            }
            return p;
        };
        json prims = json::array();
        for (auto& [src, s] : soups) {
            if (s.idx.empty()) continue;
            for (size_t i = 0; i < s.pos.size(); ++i) s.pos[i] = float(s.pos[i] - mid[i % 3]);
            prims.push_back(primitive(s.pos, s.nrm, s.uv, s.idx, s.fid, material(src)));
        }
        if (!rays.empty()) {
            Soup all;
            for (const Soup& s : rays) {
                const uint32_t base = uint32_t(all.pos.size() / 3);
                for (size_t i = 0; i < s.pos.size(); ++i) all.pos.push_back(float(s.pos[i] - mid[i % 3]));
                all.nrm.insert(all.nrm.end(), s.nrm.begin(), s.nrm.end());
                all.fid.insert(all.fid.end(), s.fid.begin(), s.fid.end());
                for (uint32_t i : s.idx) all.idx.push_back(base + i);
            }
            const int m = g.addMaterial({{"name", "ray_proxy"}, {"alphaMode", "MASK"}, {"alphaCutoff", 0.5},
                                         {"pbrMetallicRoughness", {{"baseColorFactor", {1, 1, 1, 0}}, {"metallicFactor", 0.0}}},
                                         {"extras", {{"ray_only", true}, {"cast_shadows", false}, {"surface_material", "glass"}}}});
            prims.push_back(primitive(all.pos, all.nrm, {}, all.idx, all.fid, m));
        }
        if (!prims.empty())
            g.addNode({{"name", name}, {"mesh", g.addMesh({{"name", name}, {"primitives", prims}})}, {"translation", {mid[0], mid[1], mid[2]}}});
        for (auto& [mi, list] : repeated) {
            const Mesh& mesh = b.meshes[mi];
            const bool shadow = shadowMeshes.count(mi);
            json mp = json::array();
            const bool turns = mesh.views >= 0 && !shadow;
            if (turns) mp.push_back(turning(g, mesh.prims[0], views.trees[size_t(mesh.views)], material(mesh.prims[0].material)));
            static const std::vector<PackedMesh> none;
            const std::vector<PackedMesh>& packed = turns ? none : b.pack(mi);
            size_t size = 0;
            for (const PackedMesh& m : packed) size += m.bytes();
            int buffer = -1;
            if (size >= kShareBytes) {
                const std::string file = mesh.key.substr(mesh.key.find(':') + 1) + ".bin";
                std::vector<const PackedView*> views;
                for (const PackedMesh& m : packed) views.insert(views.end(), {&m.pos, &m.nrm, &m.uv, &m.idx});
                assets.share(file, views);
                buffer = g.addExternalBuffer("../assets/" + file, size);
            }
            size_t offset = 0;
            auto view = [&](const PackedView& v) {
                const int a = buffer < 0 ? g.addPacked(v) : g.addPacked(v, buffer, offset);
                offset += v.bytes.size();
                return a;
            };
            for (size_t i = 0; i < packed.size(); ++i) {
                const PackedMesh& m = packed[i];
                json at;
                at["POSITION"] = view(m.pos);  // (in the order of the file)
                at["NORMAL"] = view(m.nrm);
                if (m.uv.count) at["TEXCOORD_0"] = view(m.uv);
                mp.push_back({{"attributes", at}, {"indices", view(m.idx)}, {"material", material(shadow ? shadowed(mesh.prims[i].material) : mesh.prims[i].material)}, {"mode", 4}});
            }
            const int mo = g.addMesh({{"primitives", mp}, {"extras", {{"prototype", mesh.key + (shadow ? ":shadow" : standIns ? ":drawn" : "")}}}});
            std::vector<float> t, r, s, fid;
            for (const Item* i : list) {
                if (about) fid.push_back(feature(i->building));
                std::array<float, 3> ti, si;
                std::array<float, 4> ri;
                Mat m = i->m;
                for (int k = 0; k < 3; ++k) m[12 + k] -= mid[k];
                decomposeTrs(m, ti, ri, si);
                t.insert(t.end(), ti.begin(), ti.end());
                r.insert(r.end(), ri.begin(), ri.end());
                s.insert(s.end(), si.begin(), si.end());
            }
            json at = {{"TRANSLATION", g.addAccessor(g.addBufferView(t), gl::FLOAT, list.size(), "VEC3")},
                             {"ROTATION", g.addAccessor(g.addBufferView(r), gl::FLOAT, list.size(), "VEC4")},
                             {"SCALE", g.addAccessor(g.addBufferView(s), gl::FLOAT, list.size(), "VEC3")}};
            json ext = json::object();
            if (about) {
                at["_FEATURE_ID_0"] = g.addAccessor(g.addBufferView(fid), gl::FLOAT, list.size(), "SCALAR");
                ext["EXT_instance_features"]["featureIds"] = featureIds();
                g.useExtension("EXT_instance_features");
            }
            ext["EXT_mesh_gpu_instancing"] = {{"attributes", at}};
            g.addNode({{"mesh", mo}, {"translation", {mid[0], mid[1], mid[2]}}, {"extensions", ext}});
            g.useExtension("EXT_mesh_gpu_instancing", true);
        }
        if (about && !features.empty()) table(g);
        return g.toGlb();
    }

    // The table of the buildings in the tile, one row for each number.
    void table(GltfBuilder& g) const {
        std::vector<std::string> ref, name, use, state;
        std::vector<float> height, levels, year;
        static const json none = json::object();
        for (int i : features) {
            const bool is = i >= 0;
            const auto it = is ? about->find(b.buildingRef[i]) : about->end();
            const json& a = it == about->end() ? none : *it->second;
            ref.push_back(is ? b.buildingRef[i] : "");
            state.push_back(is && !b.buildingState[i].empty() ? b.buildingState[i] : "intact");
            name.push_back(a.value("name", ""));
            use.push_back(a.value("use", ""));
            height.push_back(a.value("height", -1.f));
            levels.push_back(a.value("levels", -1.f));
            year.push_back(a.value("year_built", -1.f));
        }
        const json text = {{"type", "STRING"}}, number = {{"type", "SCALAR"}, {"componentType", "FLOAT32"}, {"noData", -1.0}};
        json props = {{"ref", text}, {"state", text}, {"height", number}, {"levels", number}, {"year_built", number}};
        json columns = {{"ref", g.stringColumn(ref)}, {"state", g.stringColumn(state)}, {"height", g.floatColumn(height)},
                        {"levels", g.floatColumn(levels)}, {"year_built", g.floatColumn(year)}};
        // (a column of empty strings only cannot be written, and a property without a column confuses the validator)
        for (auto& [key, v] : {std::pair<const char*, const std::vector<std::string>&>{"name", name}, {"use", use}})
            if (std::any_of(v.begin(), v.end(), [](const std::string& x) { return !x.empty(); })) {
                props[key] = text;
                columns[key] = g.stringColumn(v);
            }
        g.doc()["extensions"]["EXT_structural_metadata"] = {
            {"schema", {{"id", "district"}, {"classes", {{"building", {{"properties", props}}}}}}},
            {"propertyTables", json::array({{{"class", "building"}, {"count", features.size()}, {"properties", columns}}})}};
        g.useExtension("EXT_structural_metadata");
    }
};

// The plain volumes of a building, `inset` metres inside its walls, in the local glTF frame.
Soup rayVolumes(const json& building, const json& origin, double inset) {
    Soup out;
    const double ox = origin[0], oy = origin[1], oz = origin[2];
    for (const json& part : building.at("parts")) {
        OGRLinearRing ring;
        for (const json& p : part.at("poly")) ring.addPoint(p[0].get<double>() - ox, p[1].get<double>() - oy);
        ring.closeRings();
        if (ring.getNumPoints() < 4) continue;
        // inset: every edge moves inwards (mitred). Sharp corners of a narrow part may cross, such a part stays as it is.
        std::vector<std::array<double, 2>> r;
        for (int i = 0; i + 1 < ring.getNumPoints(); ++i) r.push_back({ring.getX(i), ring.getY(i)});
        auto area = [](const std::vector<std::array<double, 2>>& q) {
            double a = 0;
            for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) a += q[j][0] * q[i][1] - q[i][0] * q[j][1];
            return a / 2;
        };
        if (area(r) < 0) std::reverse(r.begin(), r.end());
        std::vector<std::array<double, 2>> in;
        for (size_t i = 0; i < r.size(); ++i) {
            const auto &a = r[(i + r.size() - 1) % r.size()], &c = r[i], &e = r[(i + 1) % r.size()];
            const double l1 = std::hypot(c[0] - a[0], c[1] - a[1]), l2 = std::hypot(e[0] - c[0], e[1] - c[1]);
            if (l1 < 1e-6 || l2 < 1e-6) continue;
            const double n1x = -(c[1] - a[1]) / l1, n1y = (c[0] - a[0]) / l1, n2x = -(e[1] - c[1]) / l2, n2y = (e[0] - c[0]) / l2;
            const double k = inset / std::max(0.35, 1 + n1x * n2x + n1y * n2y);
            in.push_back({c[0] + (n1x + n2x) * k, c[1] + (n1y + n2y) * k});
        }
        if (in.size() < 3 || area(in) < 0.3 * area(r)) in = r;
        const double z0 = building.at("base").get<double>() - oz, z1 = z0 + part.at("height").get<double>() - inset;
        auto push = [&](double x, double y, double z, const Vec3& n) {
            out.pos.insert(out.pos.end(), {float(x), float(z), float(-y)});
            out.nrm.insert(out.nrm.end(), {float(n[0]), float(n[1]), float(n[2])});
            return uint32_t(out.pos.size() / 3 - 1);
        };
        for (size_t i = 0; i < in.size(); ++i) {
            const auto &a = in[i], &c = in[(i + 1) % in.size()];
            const double l = std::hypot(c[0] - a[0], c[1] - a[1]);
            if (l < 1e-6) continue;
            const Vec3 n{(c[1] - a[1]) / l, 0, (c[0] - a[0]) / l};  // outwards of a counter-clockwise ring
            const uint32_t v = push(a[0], a[1], z0, n);
            push(c[0], c[1], z0, n); push(c[0], c[1], z1, n); push(a[0], a[1], z1, n);
            out.idx.insert(out.idx.end(), {v, v + 1, v + 2, v, v + 2, v + 3});
        }
        const std::vector<std::vector<std::array<double, 2>>> poly{in};
        const auto roof = mapbox::earcut<uint32_t>(poly);
        std::vector<uint32_t> top;
        for (const auto& p : in) top.push_back(push(p[0], p[1], z1, {0, 1, 0}));
        for (size_t i = 0; i + 2 < roof.size(); i += 3) {
            const auto &a = in[roof[i]], &c = in[roof[i + 1]], &e = in[roof[i + 2]];
            const bool ccw = (c[0] - a[0]) * (e[1] - a[1]) - (e[0] - a[0]) * (c[1] - a[1]) > 0;
            out.idx.insert(out.idx.end(), {top[roof[i]], top[roof[ccw ? i + 1 : i + 2]], top[roof[ccw ? i + 2 : i + 1]]});
        }
    }
    return out;
}

// Places in the frame of the district (x, z) where its ground is open: the ramps of road tunnels, which the layers roads and tunnels draw.
struct Openings {
    struct Place { std::vector<Ring2> rings; double x0 = 1e300, z0 = 1e300, x1 = -1e300, z1 = -1e300; };
    std::vector<Place> places;
    void add(const std::vector<Ring2>& polygon, double e0, double n0, double wider = 0.15) {
        Place p;
        for (size_t k = 0; k < polygon.size(); ++k) {
            Ring2 r = tunnels::movedOut(polygon[k], wider, k > 0);
            if (r.size() < 3) continue;
            for (auto& q : r) {
                q = {q[0] - e0, n0 - q[1]};
                p.x0 = std::min(p.x0, q[0]); p.x1 = std::max(p.x1, q[0]);
                p.z0 = std::min(p.z0, q[1]); p.z1 = std::max(p.z1, q[1]);
            }
            p.rings.push_back(std::move(r));
        }
        if (!p.rings.empty()) places.push_back(std::move(p));
    }
    bool has(double x, double z) const {
        for (const Place& p : places)
            if (x > p.x0 && x < p.x1 && z > p.z0 && z < p.z1 && inRings(p.rings, x, z)) return true;
        return false;
    }
    // Whether a thing may not stand where it is: its middle is over an opening, or, if it is low (a parked car, a bench, not a lamp with its
    // arm), any part of it.
    bool under(const Box& box, const Mat& m) const {
        if (places.empty()) return false;
        const Box out = box.moved(m);
        if (has((out.lo[0] + out.hi[0]) / 2, (out.lo[2] + out.hi[2]) / 2)) return true;
        if (out.hi[1] - out.lo[1] > 3 || std::max(out.hi[0] - out.lo[0], out.hi[2] - out.lo[2]) > 12) return false;
        constexpr int n = 8;
        for (int i = 0; i <= n; ++i)
            for (int k = 0; k <= n; ++k) {
                const Vec3 q = transformed(m, {box.lo[0] + (box.hi[0] - box.lo[0]) * i / n, box.lo[1], box.lo[2] + (box.hi[2] - box.lo[2]) * k / n});
                if (has(q[0], q[2])) return true;
            }
        return false;
    }
};

// Cuts them out of the ground: triangles that an edge of an opening crosses are split along it, and the pieces inside are left out.
void cutOut(std::map<int, Soup>& soups, const Openings& open) {
    using V = std::array<float, 8>;  // place, normal, texture
    using Piece = std::vector<V>;
    for (auto& [_, s] : soups) {
        std::vector<uint32_t> kept;
        const size_t was = s.idx.size();
        for (size_t i = 0; i + 2 < was; i += 3) {
            const uint32_t t[3] = {s.idx[i], s.idx[i + 1], s.idx[i + 2]};
            double x0 = 1e300, z0 = 1e300, x1 = -1e300, z1 = -1e300;
            Piece whole;
            for (uint32_t v : t) {
                whole.push_back({s.pos[3 * v], s.pos[3 * v + 1], s.pos[3 * v + 2], s.nrm[3 * v], s.nrm[3 * v + 1], s.nrm[3 * v + 2], s.uv[2 * v], s.uv[2 * v + 1]});
                x0 = std::min<double>(x0, s.pos[3 * v]); x1 = std::max<double>(x1, s.pos[3 * v]);
                z0 = std::min<double>(z0, s.pos[3 * v + 2]); z1 = std::max<double>(z1, s.pos[3 * v + 2]);
            }
            std::vector<Piece> pieces{whole};
            bool near = false;
            for (const auto& p : open.places) {
                if (p.x0 > x1 || p.x1 < x0 || p.z0 > z1 || p.z1 < z0) continue;
                near = true;
                for (const Ring2& r : p.rings)
                    for (size_t k = 0; k < r.size(); ++k) {
                        const auto &a = r[k], &b = r[(k + 1) % r.size()];
                        if (std::max(a[0], b[0]) < x0 || std::min(a[0], b[0]) > x1 || std::max(a[1], b[1]) < z0 || std::min(a[1], b[1]) > z1) continue;
                        const double dx = b[0] - a[0], dz = b[1] - a[1], len = std::hypot(dx, dz);
                        if (len < 1e-6) continue;
                        std::vector<Piece> next;
                        for (Piece& q : pieces) {
                            std::vector<double> off, along;
                            for (const V& v : q) {
                                off.push_back((dx * (v[2] - a[1]) - dz * (v[0] - a[0])) / len);
                                along.push_back((dx * (v[0] - a[0]) + dz * (v[2] - a[1])) / len);
                            }
                            const auto [lo, hi] = std::minmax_element(off.begin(), off.end());
                            double from = 1e300, to = -1e300;  // where the line of the edge runs through the piece
                            for (size_t m = 0; m < q.size(); ++m) {
                                const size_t n = (m + 1) % q.size();
                                if ((off[m] > 0) == (off[n] > 0)) continue;
                                const double at = along[m] + (along[n] - along[m]) * off[m] / (off[m] - off[n]);
                                from = std::min(from, at); to = std::max(to, at);
                            }
                            if (*lo > -1e-4 || *hi < 1e-4 || to < 0 || from > len) { next.push_back(std::move(q)); continue; }
                            Piece half[2];
                            for (size_t m = 0; m < q.size(); ++m) {
                                const size_t n = (m + 1) % q.size();
                                half[off[m] > 0].push_back(q[m]);
                                if ((off[m] > 0) == (off[n] > 0)) continue;
                                const float u = float(off[m] / (off[m] - off[n]));
                                V v;
                                for (size_t c = 0; c < v.size(); ++c) v[c] = q[m][c] + (q[n][c] - q[m][c]) * u;
                                half[0].push_back(v); half[1].push_back(v);
                            }
                            for (Piece& h : half) if (h.size() >= 3) next.push_back(std::move(h));
                        }
                        pieces = std::move(next);
                    }
            }
            if (!near) { kept.insert(kept.end(), t, t + 3); continue; }
            std::vector<const Piece*> stay;
            for (const Piece& q : pieces) {
                double x = 0, z = 0;
                for (const V& v : q) { x += v[0]; z += v[2]; }
                if (!open.has(x / double(q.size()), z / double(q.size()))) stay.push_back(&q);
            }
            if (stay.size() == pieces.size()) { kept.insert(kept.end(), t, t + 3); continue; }
            for (const Piece* q : stay) {
                const uint32_t first = uint32_t(s.pos.size() / 3);
                for (const V& v : *q) {
                    s.pos.insert(s.pos.end(), v.begin(), v.begin() + 3);
                    const Vec3 n = normalize(Vec3{v[3], v[4], v[5]});
                    for (int c = 0; c < 3; ++c) s.nrm.push_back(float(n[c]));
                    s.uv.insert(s.uv.end(), v.begin() + 6, v.end());
                }
                for (uint32_t m = 1; m + 1 < q->size(); ++m) kept.insert(kept.end(), {first, first + m, first + m + 1});
            }
        }
        s.idx = std::move(kept);
    }
}

// Walls down the outer edge of the ground: its open edges that lie on the outline of the district (segments x0, z0, x1, z1).
// Over a road tunnel they are only a hand deep, or they would hang into it.
void groundSkirt(std::map<int, Soup>& soups, const std::vector<std::array<double, 4>>& outline, const Openings& tunnels, double deep) {
    constexpr double tol = 0.02;
    auto on = [&](const std::array<double, 4>& l, double x, double z) {
        const double dx = l[2] - l[0], dz = l[3] - l[1], q = std::clamp(((x - l[0]) * dx + (z - l[1]) * dz) / (dx * dx + dz * dz), 0.0, 1.0);
        return std::hypot(x - l[0] - q * dx, z - l[1] - q * dz) < tol;
    };
    for (auto& [mat, s] : soups) {
        std::map<std::array<int64_t, 3>, uint32_t> at;  // vertices by place: seams of normals and textures do not count
        std::vector<uint32_t> id(s.pos.size() / 3);
        for (size_t i = 0; i < id.size(); ++i)
            id[i] = at.try_emplace({std::llround(s.pos[3 * i] * 1000.0), std::llround(s.pos[3 * i + 1] * 1000.0), std::llround(s.pos[3 * i + 2] * 1000.0)}, uint32_t(i)).first->second;
        std::vector<std::vector<int>> side(id.size());  // the segments a vertex lies on
        for (size_t v = 0; v < id.size(); ++v)
            for (size_t k = 0; k < outline.size(); ++k)
                if (on(outline[k], s.pos[3 * v], s.pos[3 * v + 2])) side[v].push_back(int(k));
        std::map<std::pair<uint32_t, uint32_t>, std::pair<int, std::pair<uint32_t, uint32_t>>> edges;
        for (size_t i = 0; i + 2 < s.idx.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = s.idx[i + k], c = s.idx[i + (k + 1) % 3];
                if (std::none_of(side[a].begin(), side[a].end(), [&](int l) { return std::find(side[c].begin(), side[c].end(), l) != side[c].end(); })) continue;
                auto& e = edges[{std::min(id[a], id[c]), std::max(id[a], id[c])}];
                ++e.first;
                e.second = {a, c};
            }
        for (auto& [_, e] : edges) {
            if (e.first != 1) continue;
            const auto [a, c] = e.second;
            double depth = deep;
            if (!tunnels.places.empty()) {
                const double x = s.pos[3 * a], z = s.pos[3 * a + 2], dx = s.pos[3 * c] - x, dz = s.pos[3 * c + 2] - z;
                const int n = 1 + int(std::hypot(dx, dz) / 0.5);
                for (int k = 0; k <= n && depth == deep; ++k)
                    if (tunnels.has(x + dx * k / n, z + dz * k / n)) depth = std::min(deep, 0.15);
            }
            const uint32_t v = uint32_t(s.pos.size() / 3);
            for (const auto& [src, down] : {std::pair{a, 0.0}, {c, 0.0}, {c, depth}, {a, depth}}) {
                s.pos.insert(s.pos.end(), {s.pos[3 * src], float(s.pos[3 * src + 1] - down), s.pos[3 * src + 2]});
                s.nrm.insert(s.nrm.end(), {s.nrm[3 * src], s.nrm[3 * src + 1], s.nrm[3 * src + 2]});  // (lit like the ground)
                s.uv.insert(s.uv.end(), {s.uv[2 * src], s.uv[2 * src + 1] + float(down)});
            }
            s.idx.insert(s.idx.end(), {v, v + 2, v + 1, v, v + 3, v + 2});  // outwards: right of a counter-clockwise edge
        }
    }
}

}  // namespace

// --- reading ---------------------------------------------------------------------------------------------------------
GlbFile GlbFile::read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot read " + p.string());
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, b.data() + o, 4); return v; };
    if (b.size() < 20 || u32(0) != 0x46546C67 || u32(4) != 2) throw std::runtime_error(p.string() + " is not a binary glTF 2.0 file");
    GlbFile g;
    for (size_t o = 12; o + 8 <= b.size();) {
        const size_t len = u32(o), type = u32(o + 4);
        if (o + 8 + len > b.size()) throw std::runtime_error(p.string() + " is cut off");
        if (type == 0x4E4F534A) g.doc = json::parse(b.begin() + o + 8, b.begin() + o + 8 + len);
        else if (type == 0x004E4942 && g.bin.empty()) g.bin.assign(b.begin() + o + 8, b.begin() + o + 8 + len);
        o += 8 + len;
    }
    return g;
}

namespace {
// Start and stride of an accessor's data, checked against the buffer.
std::tuple<size_t, size_t, size_t> layout(const GlbFile& g, int accessor, size_t element) {
    const json& a = g.doc.at("accessors").at(accessor);
    if (!a.contains("bufferView") || a.contains("sparse")) throw std::runtime_error("glTF: sparse accessors are not supported");
    const json& v = g.doc.at("bufferViews").at(a["bufferView"].get<int>());
    if (v.contains("extensions") || v.value("buffer", 0) != 0) throw std::runtime_error("glTF: compressed or external buffers are not supported");
    const size_t start = v.value("byteOffset", size_t(0)) + a.value("byteOffset", size_t(0)), stride = v.value("byteStride", element), n = a.at("count");
    if (n && start + (n - 1) * stride + element > g.bin.size()) throw std::runtime_error("glTF: an accessor passes the end of the buffer");
    return {start, stride, n};
}
}  // namespace

std::vector<float> GlbFile::floats(int accessor, int components) const {
    static const std::map<std::string, int> kComponents{{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
    const json& a = doc.at("accessors").at(accessor);
    if (a.at("componentType") != gl::FLOAT || kComponents.at(a.at("type")) != components)
        throw std::runtime_error("glTF: unexpected accessor type");
    const auto [start, stride, n] = layout(*this, accessor, components * 4);
    std::vector<float> out(n * components);
    for (size_t i = 0; i < n; ++i) std::memcpy(&out[i * components], bin.data() + start + i * stride, components * 4);
    return out;
}

std::vector<uint32_t> GlbFile::indices(int accessor) const {
    const int type = doc.at("accessors").at(accessor).at("componentType");
    const size_t size = type == gl::UNSIGNED_INT ? 4 : type == gl::UNSIGNED_SHORT ? 2 : 1;
    const auto [start, stride, n] = layout(*this, accessor, size);
    std::vector<uint32_t> out(n, 0);
    for (size_t i = 0; i < n; ++i) std::memcpy(&out[i], bin.data() + start + i * stride, size);  // (little endian)
    return out;
}

bool decomposeTrs(const Mat& m, std::array<float, 3>& t, std::array<float, 4>& r, std::array<float, 3>& s) {
    const Vec3 c[3] = {column(m, 0), column(m, 1), column(m, 2)};
    const double l[3] = {norm(c[0]), norm(c[1]), norm(c[2])};
    if (l[0] < 1e-9 || l[1] < 1e-9 || l[2] < 1e-9 || dot(c[0], cross(c[1], c[2])) <= 0) return false;
    const Vec3 x = c[0] * (1 / l[0]), y = c[1] * (1 / l[1]), z = c[2] * (1 / l[2]);
    if (std::abs(dot(x, y)) > 1e-3 || std::abs(dot(y, z)) > 1e-3 || std::abs(dot(x, z)) > 1e-3) return false;
    double q[4];
    const double tr = x[0] + y[1] + z[2];
    if (tr > 0) {
        const double k = std::sqrt(tr + 1) * 2;
        q[3] = k / 4; q[0] = (y[2] - z[1]) / k; q[1] = (z[0] - x[2]) / k; q[2] = (x[1] - y[0]) / k;
    } else if (x[0] > y[1] && x[0] > z[2]) {
        const double k = std::sqrt(1 + x[0] - y[1] - z[2]) * 2;
        q[3] = (y[2] - z[1]) / k; q[0] = k / 4; q[1] = (y[0] + x[1]) / k; q[2] = (z[0] + x[2]) / k;
    } else if (y[1] > z[2]) {
        const double k = std::sqrt(1 + y[1] - x[0] - z[2]) * 2;
        q[3] = (z[0] - x[2]) / k; q[0] = (y[0] + x[1]) / k; q[1] = k / 4; q[2] = (z[1] + y[2]) / k;
    } else {
        const double k = std::sqrt(1 + z[2] - x[0] - y[1]) * 2;
        q[3] = (x[1] - y[0]) / k; q[0] = (z[0] + x[2]) / k; q[1] = (z[1] + y[2]) / k; q[2] = k / 4;
    }
    const double len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; ++k) r[k] = float(q[k] / len);
    for (int k = 0; k < 3; ++k) { t[k] = float(m[12 + k]); s[k] = float(l[k]); }
    return true;
}

std::vector<District> loadDistricts(const Workspace& ws) {
    std::vector<District> out;
    if (Detail::names.empty()) return out;
    const fs::path dir = ws.root / "detail";
    std::set<std::string> want(Detail::names.begin(), Detail::names.end());
    const bool all = want.erase("all") > 0;
    std::vector<fs::path> files;
    if (fs::is_directory(dir))
        for (const auto& e : fs::directory_iterator(dir))
            if (fs::exists(e.path() / "district.json")) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& p : files) {
        District d;
        d.dir = p;
        d.doc = readJsonFile(p / "district.json");
        d.name = d.doc.at("name");
        if (!want.erase(d.name) && !all) continue;
        if (d.doc.value("contract", 0) != kContract)
            throw std::runtime_error("district " + d.name + ": contract " + std::to_string(d.doc.value("contract", 0)) + ", this tiler reads " +
                                     std::to_string(kContract) + " (tools/district.py makes it again)");
        if (d.doc.at("crs") != ws.crs) throw std::runtime_error("district " + d.name + " is in " + d.doc["crs"].get<std::string>() + ", the workspace in " + ws.crs);
        d.footprints = d.doc.at("footprints").get<std::vector<std::vector<std::array<double, 2>>>>();
        d.replaces = d.doc.value("replaces", std::vector<std::string>{});
        out.push_back(std::move(d));
    }
    if (!want.empty()) throw std::runtime_error("no detailed district \"" + *want.begin() + "\" in " + dir.string() + " (tools/district.py makes it)");
    return out;
}

json shadowMaterial(const json& m) {
    json pbr = {{"baseColorFactor", {1, 1, 1, 0}}, {"metallicFactor", 0.0}};
    if (m.value("alphaMode", "OPAQUE") != "OPAQUE" && m.contains("pbrMetallicRoughness") && m["pbrMetallicRoughness"].contains("baseColorTexture"))
        pbr["baseColorTexture"] = m["pbrMetallicRoughness"]["baseColorTexture"];
    json extras = {{"shadow_only", true}};
    for (const char* k : {"motion", "motion_values"})  // the shadow of a flag waves too
        if (m.contains("extras") && m["extras"].contains(k)) extras[k] = m["extras"][k];
    return {{"name", m.value("name", "generic") + "_shadow"}, {"alphaMode", "BLEND"}, {"doubleSided", m.value("doubleSided", false)},
            {"pbrMetallicRoughness", pbr}, {"extras", extras}};
}

Built builtUnder(const std::vector<District>& districts, const std::vector<std::array<double, 2>>& outline) {
    constexpr double cell = 0.4;
    Built out;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& q : outline) { x0 = std::min(x0, q[0]); x1 = std::max(x1, q[0]); y0 = std::min(y0, q[1]); y1 = std::max(y1, q[1]); }
    const int nx = std::max(1, int((x1 - x0) / cell)), ny = std::max(1, int((y1 - y0) / cell));
    const std::vector<std::vector<std::array<double, 2>>> rings{outline};
    std::vector<double> high(size_t(nx) * ny, -1e300);  // the highest surface in the middle of each cell
    for (const District& d : districts) {
        const double e0 = d.doc.at("origin")[0], n0 = d.doc.at("origin")[1], h0 = d.doc.at("origin")[2];
        bool found = false;
        for (const json& block : d.doc.at("blocks")) {
            const json& b = block.at("box");  // (buildings stand out of it at its edges)
            if (b[0].get<double>() > x1 + 60 || b[2].get<double>() < x0 - 60 || b[1].get<double>() > y1 + 60 || b[3].get<double>() < y0 - 60) continue;
            const GlbFile f = GlbFile::read(d.dir / block.at("uri").get<std::string>());
            std::function<void(int, const Mat&, int)> visit = [&](int i, const Mat& up, int lod) {
                const json& n = f.doc["nodes"][i];
                const Mat m = mul(up, nodeMatrix(n));
                if (n.contains("extras")) lod = n["extras"].value("lod", lod);
                if (n.contains("mesh") && lod == 0)
                    for (const json& pr : f.doc["meshes"][n["mesh"].get<int>()].at("primitives")) {
                        if (pr.value("mode", 4) != 4) continue;
                        const json& a = f.doc["accessors"][pr["attributes"]["POSITION"].get<int>()];
                        Box box;
                        for (int k = 0; k < 3; ++k) { box.lo[k] = a.at("min")[k]; box.hi[k] = a.at("max")[k]; }
                        box = box.moved(m);
                        if (e0 + box.lo[0] > x1 || e0 + box.hi[0] < x0 || n0 - box.hi[2] > y1 || n0 - box.lo[2] < y0) continue;
                        const std::vector<float> pos = f.floats(pr["attributes"]["POSITION"], 3);
                        std::vector<Vec3> v;
                        for (size_t k = 0; k + 2 < pos.size(); k += 3) {
                            const Vec3 q = transformed(m, {pos[k], pos[k + 1], pos[k + 2]});
                            v.push_back({e0 + q[0], n0 - q[2], h0 + q[1]});
                            if (v.back()[2] > out.top && inRings(rings, v.back()[0], v.back()[1])) { out.top = v.back()[2]; found = true; }
                        }
                        std::vector<uint32_t> idx;
                        if (pr.contains("indices")) idx = f.indices(pr["indices"]);
                        else for (uint32_t k = 0; k < v.size(); ++k) idx.push_back(k);
                        for (size_t k = 0; k + 2 < idx.size(); k += 3) {
                            const Vec3 &A = v[idx[k]], &B = v[idx[k + 1]], &C = v[idx[k + 2]];
                            const double det = (B[0] - A[0]) * (C[1] - A[1]) - (C[0] - A[0]) * (B[1] - A[1]);
                            if (std::abs(det) < 1e-9) continue;
                            auto span = [&](int axis, double from, int count) {
                                const double lo = std::min({A[axis], B[axis], C[axis]}), hi = std::max({A[axis], B[axis], C[axis]});
                                return std::pair{std::max(0, int(std::ceil((lo - from) / cell - 0.5))), std::min(count - 1, int(std::floor((hi - from) / cell - 0.5)))};
                            };
                            const auto [i0, i1] = span(0, x0, nx);
                            const auto [j0, j1] = span(1, y0, ny);
                            for (int j = j0; j <= j1; ++j)
                                for (int c = i0; c <= i1; ++c) {
                                    const double px = x0 + (c + 0.5) * cell - A[0], py = y0 + (j + 0.5) * cell - A[1];
                                    const double u = (px * (C[1] - A[1]) - (C[0] - A[0]) * py) / det, w = ((B[0] - A[0]) * py - px * (B[1] - A[1])) / det;
                                    if (u < 0 || w < 0 || u + w > 1) continue;
                                    double& h = high[size_t(j) * nx + c];
                                    h = std::max(h, A[2] + u * (B[2] - A[2]) + w * (C[2] - A[2]));
                                }
                        }
                    }
                for (const json& c : n.value("children", json::array())) visit(c.get<int>(), m, lod);
            };
            for (const json& r : f.doc["scenes"][f.doc.value("scene", 0)]["nodes"]) {
                const json& n = f.doc["nodes"][r.get<int>()];
                if (n.value("name", "").starts_with("B_") && (!n.contains("extras") || n["extras"].value("state", "").empty())) visit(r.get<int>(), kIdentity, 0);
            }
        }
        if (found) out.origin = {e0, n0};
    }
    std::vector<double> roof;
    size_t all = 0;
    for (int j = 0; j < ny; ++j)
        for (int c = 0; c < nx; ++c) {
            if (!inRings(rings, x0 + (c + 0.5) * cell, y0 + (j + 0.5) * cell)) continue;
            ++all;
            if (const double h = high[size_t(j) * nx + c]; h > -1e299) roof.push_back(h);
        }
    if (roof.empty()) return {};
    std::nth_element(roof.begin(), roof.begin() + roof.size() / 2, roof.end());
    out.roof = roof[roof.size() / 2];
    out.top = std::max(out.top, *std::max_element(roof.begin(), roof.end()));
    out.share = double(roof.size()) / double(all);
    return out;
}

MultiPolygon districtAreas(const Workspace& ws) {
    MultiPolygon out;
    const std::vector<District> ds = loadDistricts(ws);
    if (ds.empty()) return out;
    const Projector proj(ws);
    for (const District& d : ds)
        for (const auto& ring : d.footprints) {
            Polygon p;
            p.rings.emplace_back();
            for (auto [x, y] : ring) {
                proj.toGeo(x, y);
                p.rings[0].push_back({x, y});
            }
            p.rings[0].push_back(p.rings[0].front());
            out.polys.push_back(std::move(p));
        }
    return out;
}

// --- the layer -------------------------------------------------------------------------------------------------------
int runDistrict(const DistrictOptions& o) {
    Timer timer;
    const Workspace ws = Workspace::load(o.ws);
    const fs::path out = fs::absolute(o.out) / "district";
    fs::remove_all(out);  // a layer is always rebuilt whole: no stale tiles
    if (Detail::names.empty()) Detail::names = {"all"};
    const std::vector<District> districts = loadDistricts(ws);
    if (districts.empty()) {
        std::printf("district: none in this workspace (tools/district.py), layer not written\n");
        return 0;
    }
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    const Projector proj(ws);
    Sampler sampler(ws);
    DemCache dem(sampler);
    const tunnels::Places ramps = tunnels::Places::load(ws);
    Assets assets(out / "assets");
    json roots = json::array(), credits = json::array(), about = json::array(), index = json::array();
    Region total;
    size_t tiles = 0, bytes = 0, triangles = 0, drawn = 0, stateFiles = 0, stateBytes = 0;
    const double top = std::max(o.viewDistance / o.distancePerError, 1.0);

    for (const District& d : districts) {
        const json& origin = d.doc.at("origin");
        const double e0 = origin[0], n0 = origin[1], h0 = origin[2];
        const double geoid = dem.undulation(e0, n0);
        if (!std::isfinite(geoid)) throw std::runtime_error("district " + d.name + ": no elevation at its origin");
        // local (x east, y north, z up) -> ECEF
        auto ecef = [&](double e, double n, double h) {
            proj.toGeo(e, n);
            return geodeticToEcef(e, n, h + geoid);
        };
        constexpr double step = 50.0;
        const Vec3 at = ecef(e0, n0, h0);
        const Vec3 ex = (ecef(e0 + step, n0, h0) - ecef(e0 - step, n0, h0)) * (0.5 / step);
        const Vec3 ny = (ecef(e0, n0 + step, h0) - ecef(e0, n0 - step, h0)) * (0.5 / step);
        const Vec3 up = (ecef(e0, n0, h0 + step) - at) * (1 / step);
        const json transform = {ex[0], ex[1], ex[2], 0, ny[0], ny[1], ny[2], 0, up[0], up[1], up[2], 0, at[0], at[1], at[2], 1};
        auto region = [&](const Box& b) {
            Region r;
            for (int i = 0; i < 8; ++i) {
                const Vec3 c = b.corner(i);
                const Vec3 g = ecefToGeodetic(at + ex * c[0] + ny * -c[2] + up * c[1]);
                r.w = std::min(r.w, g[0] * kDeg); r.e = std::max(r.e, g[0] * kDeg);
                r.s = std::min(r.s, g[1] * kDeg); r.n = std::max(r.n, g[1] * kDeg);
                r.addHeight(g[2]);
            }
            return r;
        };
        Box rect;
        std::vector<std::array<double, 4>> outline;
        for (const auto& ring : d.footprints)
            for (size_t i = 0; i < ring.size(); ++i) {
                const auto &p = ring[i], &q = ring[(i + 1) % ring.size()];
                rect.add(Vec3{p[0] - e0, 0, n0 - p[1]});
                if (p != q) outline.push_back({p[0] - e0, n0 - p[1], q[0] - e0, n0 - q[1]});
            }

        Openings open, tunnels;  // tunnels: also where they are covered
        for (const auto* list : {&ramps.open, &ramps.lid})
            for (const auto& p : *list) open.add(p, e0, n0);
        for (const auto* list : {&ramps.open, &ramps.lid, &ramps.covered})
            for (const auto& p : *list) tunnels.add(p, e0, n0, 0.6);

        // distances at which the levels change, by family: the largest of the generator's groups in it
        double range[kFamilies][kLevels] = {};
        int levels[kFamilies] = {};
        for (auto& [group, r] : d.doc.at("lod_ranges").items())
            for (size_t i = 0; i < std::min<size_t>(kLevels, r.size()); ++i) {
                levels[familyOf(group)] = std::max(levels[familyOf(group)], int(i) + 1);
                double& v = range[familyOf(group)][i];
                v = std::max(v, r[i].is_array() ? r[i][1].get<double>() : r[i].get<double>());
            }
        std::map<std::string, const json*> plain;
        for (const json& b : d.doc.at("buildings")) plain[b.at("ref")] = &b;
        const Views views(d.dir);

        // damaged and collapsed versions: a tileset for each, its levels one in the other
        std::map<std::string, json> versions;  // by ref: state -> uri
        auto writeStates = [&](const Block& b) {
            const int last = std::max(levels[kBuildings], 1) - 1;
            for (int i = 0; i < int(b.buildings.size()); ++i) {
                const std::string& state = b.buildingState[i];
                if (state.empty()) continue;
                std::string stem = b.buildingRef[i] + "_" + state;
                for (char& c : stem) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
                json tile;
                Region of;
                for (int lod = 0; lod <= last; ++lod) {
                    TileWriter w{b, assets, views, {}, {}, {}, {}, &plain, {}};
                    std::vector<const Item*> mine;
                    for (const Item& it : b.items[kBuildings][lod]) if (it.building == i) mine.push_back(&it);
                    if (mine.empty()) continue;
                    w.add(mine);
                    if (w.empty()) continue;
                    of.add(region(w.box));
                    const std::string file = stem + "_" + std::to_string(lod) + ".glb";
                    const auto glb = w.write(stem, lod, d.name);
                    writeFile(out / "states" / file, glb);
                    ++stateFiles;
                    stateBytes += glb.size();
                    json t = {{"boundingVolume", of.toJson()}, {"refine", "REPLACE"}, {"content", {{"uri", file}}},
                              {"geometricError", tile.is_null() ? 0.0 : range[kBuildings][lod - 1] / o.distancePerError}};
                    if (!tile.is_null()) t["children"] = json::array({tile});
                    tile = std::move(t);
                }
                if (tile.is_null()) continue;
                tile["transform"] = transform;
                writeJson(out / "states" / (stem + ".json"), tilesetDoc(tile, top));
                versions[b.buildingRef[i]][state] = "states/" + stem + ".json";
            }
        };

        json blocks = json::array();
        Region whole;
        Progress prog("district " + d.name, d.doc.at("blocks").size());
        for (const json& bl : d.doc.at("blocks")) {
            const Block b = readBlock(d.dir / bl.at("uri").get<std::string>(), d.doc.value("materials", json::object()), views);
            const std::string stem = d.name + "/" + bl.at("id").get<std::string>() + "_";
            json families = json::array();
            Region of;
            // the grid of the block. What reaches over its border (a building stands where its middle is) stays in the last cell
            const std::array<double, 4> bb = bl.at("box").get<std::array<double, 4>>();
            const double size[2] = {bb[2] - bb[0], bb[3] - bb[1]}, corner[2] = {bb[0] - e0, n0 - bb[3]};
            const int cellsAcross[2] = {std::max(1, int(std::lround(size[0] / o.cell))), std::max(1, int(std::lround(size[1] / o.cell)))};
            using Cell = std::array<int, 2>;
            auto cellAt = [&](const Vec3& p, int level) {
                Cell c;
                for (int k = 0; k < 2; ++k)
                    c[k] = std::clamp(int(std::floor((p[2 * k] - corner[k]) / size[k] * cellsAcross[k])), 0, cellsAcross[k] - 1) >> level;
                return c;
            };
            auto put = [&](TileWriter& w, const std::string& name, int level) {
                const auto glb = w.write(name, level, d.name);
                writeFile(out / (stem + name + ".glb"), glb);
                ++tiles;
                bytes += glb.size();
                for (auto& [_, s] : w.soups) { triangles += s.idx.size() / 3; ++drawn; }
                for (auto& [m, l] : w.repeated) { triangles += b.meshes[m].tris * l.size(); drawn += b.meshes[m].prims.size(); }
                return json{{"uri", stem + name + ".glb"}};
            };

            // the ground
            std::map<Cell, json> ground;
            {
                std::set<Cell> cells;
                Box all;
                for (const Item& i : b.ground) all.add(b.meshes[i.mesh].box.moved(i.m));
                if (all.valid()) {
                    const Cell a = cellAt(all.lo, 1), z = cellAt(all.hi, 1);
                    for (int x = a[0]; x <= z[0]; ++x)
                        for (int y = a[1]; y <= z[1]; ++y) cells.insert({x, y});
                }
                json kids = json::array();
                Region r;
                for (const Cell& c : cells) {
                    TileWriter w{b, assets, views, {}, {}, {}, {}, nullptr, {}};
                    for (const Item& i : b.ground) w.bake(i, [&](const Vec3& p) { return cellAt(p, 1) == c; });
                    if (!open.places.empty()) cutOut(w.soups, open);
                    std::erase_if(w.soups, [](const auto& s) { return s.second.idx.empty(); });
                    if (w.empty()) continue;
                    groundSkirt(w.soups, outline, tunnels, o.skirt);
                    w.box.lo[1] -= o.skirt;
                    const Region tr = region(w.box);
                    r.add(tr);
                    kids.push_back({{"boundingVolume", tr.toJson()}, {"geometricError", 0.0},
                                    {"content", put(w, "ground_" + std::to_string(c[0]) + "_" + std::to_string(c[1]), 0)}});
                }
                if (!kids.empty()) {
                    families.push_back({{"boundingVolume", r.toJson()}, {"geometricError", top}, {"refine", "REPLACE"}, {"children", spatialTree(kids, top)}});
                    of.add(r);
                }
            }

            for (int fam = 0; fam < kFamilies; ++fam) {
                std::map<Cell, std::vector<const Item*>> cells[kLevels];
                std::set<Cell> used[kLevels];
                const int last = std::max(levels[fam], 1) - 1;
                for (int lod = 0; lod <= last; ++lod)
                    for (const Item& i : b.items[fam][lod]) {
                        const Box box = i.building >= 0 ? b.buildings[i.building] : b.meshes[i.mesh].box.moved(i.m);
                        const Vec3 mid = (box.lo + box.hi) * 0.5;
                        if (fam != kBuildings && open.under(b.meshes[i.mesh].box, i.m)) continue;  // nothing stands over a ramp
                        cells[lod][cellAt(mid, lod)].push_back(&i);
                        for (int l = lod; l <= last; ++l) used[l].insert(cellAt(mid, l));
                    }
                struct Out { json tile; Region region; };
                std::function<std::optional<Out>(const Cell&, int)> node = [&](const Cell& c, int lod) -> std::optional<Out> {
                    json kids = json::array();
                    Region r;
                    if (lod > 0)
                        for (int k = 0; k < 4; ++k) {
                            const Cell cc{c[0] * 2 + (k & 1), c[1] * 2 + (k >> 1)};
                            if (!used[lod - 1].count(cc)) continue;
                            if (auto n = node(cc, lod - 1)) { r.add(n->region); kids.push_back(std::move(n->tile)); }
                        }
                    TileWriter w{b, assets, views, {}, {}, {}, {}, fam == kBuildings ? &plain : nullptr, {}};
                    if (auto it = cells[lod].find(c); it != cells[lod].end()) {
                        w.add(it->second);
                        if (fam == kTrees && lod == 0) w.add(standInsOf(it->second, b.items[fam][1]), true);
                    }
                    json t = {{"refine", "REPLACE"}, {"geometricError", lod ? range[fam][lod - 1] / o.distancePerError : 0.0}};
                    if (!w.empty()) {
                        if (fam == kBuildings) {
                            std::set<int> in;
                            for (const Item* i : cells[lod][c]) in.insert(i->building);
                            for (int i : in)
                                if (i >= 0 && plain.count(b.buildingRef[i])) {
                                    w.rays.push_back(rayVolumes(*plain[b.buildingRef[i]], origin, 0.45));
                                    w.rays.back().fid.assign(w.rays.back().pos.size() / 3, w.feature(i));
                                }
                        }
                        r.add(region(w.box));
                        t["content"] = put(w, std::string(kFamilyName[fam]) + std::to_string(lod) + "_" + std::to_string(c[0]) + "_" + std::to_string(c[1]), lod);
                    } else if (kids.empty()) {
                        return std::nullopt;
                    }
                    t["boundingVolume"] = r.toJson();
                    if (!kids.empty()) t["children"] = kids;
                    return Out{std::move(t), r};
                };
                json kids = json::array();
                Region r;
                for (const Cell& c : used[last])
                    if (auto n = node(c, last)) { r.add(n->region); kids.push_back(std::move(n->tile)); }
                if (kids.empty()) continue;
                const double err = fam == kBuildings ? top : range[fam][last] / o.distancePerError;
                families.push_back({{"boundingVolume", r.toJson()}, {"geometricError", err}, {"refine", "REPLACE"}, {"children", spatialTree(kids, err)}});
                of.add(r);
            }
            if (bl.contains("states")) writeStates(readBlock(d.dir / bl.at("states").get<std::string>(), d.doc.value("materials", json::object()), views));
            prog.tick();
            if (families.empty()) continue;
            blocks.push_back({{"boundingVolume", of.toJson()}, {"geometricError", top}, {"refine", "REPLACE"}, {"children", families}});
            whole.add(of);
        }
        total.add(whole);
        roots.push_back({{"boundingVolume", whole.toJson()}, {"geometricError", top}, {"refine", "REPLACE"}, {"transform", transform}, {"children", spatialTree(blocks, top)}});
        for (const json& b : d.doc["buildings"]) {
            Box box;
            const Soup v = rayVolumes(b, origin, 0.0);
            for (size_t i = 0; i + 2 < v.pos.size(); i += 3) box.add(Vec3{v.pos[i], v.pos[i + 1], v.pos[i + 2]});
            if (!box.valid()) continue;
            const Region r = region(box);
            json e = {{"ref", b.at("ref")}, {"district", d.name}, {"box", {r.w, r.s, r.e, r.n}}, {"ground", r.lo}, {"top", r.hi}};
            for (const char* k : {"name", "use", "height", "levels", "year_built"}) if (b.contains(k)) e[k] = b[k];
            json outlines = json::array();
            for (const json& part : b.at("parts")) {
                json ring = json::array();
                for (const json& p : part.at("poly")) {
                    double x = p[0], y = p[1];
                    proj.toGeo(x, y);
                    ring.push_back({std::round(x * 1e8) / 1e8, std::round(y * 1e8) / 1e8});
                }
                outlines.push_back(ring);
            }
            e["outlines"] = outlines;
            if (const auto it = versions.find(b.at("ref").get<std::string>()); it != versions.end()) e["states"] = it->second;
            index.push_back(e);
        }
        for (const json& c : d.doc.value("credits", json::array()))
            if (std::find(credits.begin(), credits.end(), c) == credits.end()) credits.push_back(c);
        about.push_back({{"name", d.name}, {"buildings", d.doc["buildings"].size()}, {"generator", d.doc.value("generator", json())}});
        std::printf("district: %s, %zu buildings in %zu block(s), %.0f x %.0f m\n", d.name.c_str(), d.doc["buildings"].size(), d.doc["blocks"].size(), rect.hi[0] - rect.lo[0], rect.hi[2] - rect.lo[2]);
    }
    const size_t assetBytes = assets.write(threads);
    const double rootErr = std::max(2 * top, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"}, {"children", roots}};
    writeJson(out / "buildings.json", {{"buildings", index}});
    writeJson(out / "tileset.json", tilesetDoc(root, rootErr, {{"digital_twin", {{"layer", "district"}, {"districts", about}, {"attribution", credits}}}}), 1);
    std::printf("district: %zu tiles (%.1f MB, %.2f M triangles and %zu draw calls over all levels), %zu shared textures (%.1f MB) and pieces (%zu, %.1f MB), %.1fs\n",
                tiles, bytes / 1e6, triangles / 1e6, drawn, assets.size(), assetBytes / 1e6, assets.shared(), assets.sharedBytes() / 1e6, timer.seconds());
    if (stateFiles) std::printf("district: damaged and collapsed versions of the buildings: %zu files (%.1f MB)\n", stateFiles, stateBytes / 1e6);
    return 0;
}

}  // namespace st
