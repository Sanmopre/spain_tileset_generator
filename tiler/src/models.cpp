#include "models.hpp"

#include <cmath>
#include <fstream>
#include <mutex>

#include <gdal_priv.h>

#include "ktx2.hpp"

namespace st::models {

size_t Level::triangles() const {
    size_t n = 0;
    for (const Prim& p : prims) n += p.indices / 3;
    return n;
}

Library Library::load(const fs::path& manifest) {
    if (!fs::exists(manifest)) throw std::runtime_error("no " + manifest.string() + " (tools/make_model_assets.py, tools/make_tree_assets.py)");
    const json j = readJsonFile(manifest);
    Library l;
    l.dir = manifest.parent_path();
    l.materials = j.at("materials");
    l.source = j.at("source");
    for (const auto& [name, m] : j.at("models").items()) {
        Model o;
        o.name = name;
        o.group = m.value("group", "");
        o.share = m.value("share", 1.0);
        o.species = m.value("species", std::vector<std::string>());
        o.height = m.at("height_m");
        o.extent = m.contains("half_extent_m") ? m["half_extent_m"].get<double>() : m.at("radius_m").get<double>();
        o.width = m.value("width_m", 2 * o.extent);
        o.motion = m.value("motion", json());
        if (m.contains("crown_m")) {  // a tree
            const double h = o.height, r = o.extent;
            o.foliage = json::array({json::array({0, 0, 0, m["crown_m"], h, r, r * 0.07, 0})});
        }
        for (size_t i = 0; i < 3; ++i) {
            const json& lv = m.at("levels")[i];
            Level& to = o.levels[i];
            to.file = lv.at("file");
            to.bytes = lv.at("byte_length");
            if (!fs::exists(l.dir / to.file)) throw std::runtime_error("model missing: " + (l.dir / to.file).string());
            for (const json& p : lv.at("primitives")) {
                Prim q{p.at("material"), p.at("vertex_count"), p.at("index_count"), p.at("index_type"), p.at("min"), p.at("max"), {}};
                for (json* b : {&q.min, &q.max})
                    for (auto& v : *b) v = brief(v.get<float>());
                for (const auto& [k, v] : p.at("offsets").items()) q.at[k] = v.get<size_t>();
                if (!l.materials.contains(q.material)) throw std::runtime_error(manifest.string() + ": unknown material " + q.material);
                to.prims.push_back(std::move(q));
            }
        }
        l.byName[name] = int(l.models.size());
        l.models.push_back(std::move(o));
    }
    return l;
}

int Library::at(const std::string& name) const {
    const auto it = byName.find(name);
    if (it == byName.end()) throw std::runtime_error((dir / "").string() + " has no model " + name);
    return it->second;
}

void Library::copyTo(const fs::path& assets, const std::set<int>& used) const {
    struct Picture { double cutoff = 0; bool normal = false; };
    std::map<std::string, Picture> pictures;
    std::set<std::string> views;  // pictures of a tree from all sides
    for (int i : used)
        for (const Level& l : models[size_t(i)].levels) {
            const fs::path to = assets / l.file;
            fs::create_directories(to.parent_path());
            fs::copy_file(dir / l.file, to, fs::copy_options::overwrite_existing);
            for (const Prim& p : l.prims) {
                const json& m = materials.at(p.material);
                std::string own;
                if (m.contains("views")) views.insert(own = m["views"]["name"].get<std::string>());
                if (m.contains("texture") && (own.empty() || m["texture"] != own + "_colour.png")) pictures[m["texture"]] = {m.value("cutoff", 0.0), false};
                if (m.contains("normal")) pictures[m["normal"]] = {0, true};
            }
        }
    if (fs::exists(dir / "LICENSE.txt")) fs::copy_file(dir / "LICENSE.txt", assets / "LICENSE.txt", fs::copy_options::overwrite_existing);
    fs::create_directories(assets / "textures");
    const std::vector<std::pair<std::string, Picture>> list(pictures.begin(), pictures.end());
    std::string error;
    std::mutex mtx;
    parallelFor(list.size(), defaultThreads(), [&](size_t i, unsigned) {
        const auto& [file, how] = list[i];
        const fs::path from = dir / "textures" / file, to = assets / "textures" / file;
        try {
            if (!Compression::ktx2) { fs::copy_file(from, to, fs::copy_options::overwrite_existing); return; }
            if (from.extension() == ".jpg") { writeFile(fs::path(to).replace_extension(".ktx2"), jpegToKtx2(from, how.normal)); return; }
            writeFile(fs::path(to).replace_extension(".ktx2"), rgbaToKtx2(from, float(how.cutoff)));
        } catch (const std::exception& e) {
            std::lock_guard lk(mtx);
            error = e.what();
        }
    });
    // two atlases, each out of two files: red, green, blue and what goes into alpha
    const std::vector<std::string> sets(views.begin(), views.end());
    parallelFor(sets.size() * 2, defaultThreads(), [&](size_t i, unsigned) {
        const bool normal = i % 2;
        const std::string name = sets[i / 2] + (normal ? "_normal" : "_colour");
        const fs::path rgb = dir / "textures" / (name + ".jpg"), alpha = dir / "textures" / (sets[i / 2] + (normal ? "_height.jpg" : "_cover.jpg"));
        try {
            const fs::path to = assets / "textures" / name;
            if (Compression::ktx2) writeFile(fs::path(to).concat(".ktx2"), jointToKtx2(rgb, alpha, !normal, normal ? 0.f : 0.4f));
            else jointToPng(rgb, alpha, fs::path(to).concat(".png"));
        } catch (const std::exception& e) {
            std::lock_guard lk(mtx);
            error = e.what();
        }
    });
    if (!error.empty()) throw std::runtime_error(error);
}

std::array<float, 4> yawTo(double east, double north) {
    const double yaw = std::atan2(east, -north);
    return {0.f, float(std::sin(yaw / 2)), 0.f, float(std::cos(yaw / 2))};
}

std::array<float, 4> basis(const Vec3& X, const Vec3& Y, const Vec3& Z) {
    const double m00 = X[0], m10 = X[1], m20 = X[2], m01 = Y[0], m11 = Y[1], m21 = Y[2], m02 = Z[0], m12 = Z[1], m22 = Z[2], t = m00 + m11 + m22;
    std::array<double, 4> q;
    if (t > 0) { const double s = 2 * std::sqrt(1 + t); q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4}; }
    else if (m00 > m11 && m00 > m22) { const double s = 2 * std::sqrt(1 + m00 - m11 - m22); q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s}; }
    else if (m11 > m22) { const double s = 2 * std::sqrt(1 + m11 - m00 - m22); q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s}; }
    else { const double s = 2 * std::sqrt(1 + m22 - m00 - m11); q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s}; }
    return {float(q[0]), float(q[1]), float(q[2]), float(q[3])};
}

void setMotion(json& material, const json& motion) {
    material["extras"]["motion"] = motion.at(0);
    if (motion.size() > 1) material["extras"]["motion_values"] = json(motion.begin() + 1, motion.end());
}

std::vector<uint8_t> glb(const Library& lib, const std::vector<Copy>& list, int level, const std::string& prefix, Shadows shadows, const Features* features,
                         bool distant) {
    double lon = 0, lat = 0, h = 0;
    for (const Copy& c : list) { lon += c.lon; lat += c.lat; h += c.h; }
    const double n = double(list.size());
    const Enu f = enuFrame(lon / n, lat / n, h / n);
    const Vec3 c0 = toYUp(f.east), c1 = toYUp(f.up), c2 = toYUp(f.north * -1.0), c3 = toYUp(f.origin);
    const json frame = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};  // x east, y up, z south
    GltfBuilder g;
    int sampler = -1;
    std::map<std::string, int> textures;
    auto texture = [&](const std::string& file) {
        const auto [it, fresh] = textures.try_emplace(file, 0);
        if (!fresh) return it->second;
        if (sampler < 0) sampler = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);
        const std::string uri = prefix + "textures/" + file;
        return it->second = Compression::ktx2 ? g.addTextureBasisu(g.addImageUri(fs::path(uri).replace_extension(".ktx2").generic_string()), sampler)
                                              : g.addTexture(g.addImageUri(uri), sampler);
    };
    std::map<std::tuple<std::string, bool, std::string>, int> materials;
    auto material = [&](const std::string& name, bool shadowOnly, const json& moves) {  // moves: Model::motion
        const auto [it, fresh] = materials.try_emplace({name, shadowOnly, moves.is_null() ? "" : moves.dump()}, 0);
        if (!fresh) return it->second;
        const json& m = lib.materials.at(name);
        json c = json::array({1.0, 1.0, 1.0, m.value("alpha", 1.0)});
        if (m.contains("factor")) for (size_t k = 0; k < 3; ++k) c[k] = m["factor"][k];
        json pbr = {{"baseColorFactor", c}, {"metallicFactor", m.value("metallic", 0.0)}, {"roughnessFactor", m.value("roughness", 0.9)}};
        if (m.contains("texture")) pbr["baseColorTexture"] = {{"index", texture(m["texture"])}};
        json o = {{"name", name}, {"pbrMetallicRoughness", pbr}, {"extras", {{"surface_material", m.at("surface")}}}};
        if (m.contains("emissive")) {  // screens, signals, bulbs
            o["emissiveFactor"] = m["emissive"];
            if (m.contains("texture")) o["emissiveTexture"] = {{"index", texture(m["texture"])}};
        }
        if (m.contains("views") && !shadowOnly) {  // the same tree from all sides, for programs that turn a card to the camera (loader: TileMaterialData)
            const json& v = m["views"];
            const std::string file = v["name"];
            o["extras"]["tree_views"] = {{"grid", v["grid"]}, {"centre", v["centre"]}, {"radius", v["radius"]}, {"colour", texture(file + "_colour.png")}, {"normal", texture(file + "_normal.png")}};
            if (distant) o["name"] = name + "_distant";  // (Iris then leaves out the exact depth of every leaf, which costs much in a wood)
        }
        if (const json& how = moves.is_null() && m.contains("motion") ? m["motion"] : moves; !how.is_null()) setMotion(o, how);
        if (m.value("double_sided", false)) o["doubleSided"] = true;
        if (m.contains("cutoff")) { o["alphaMode"] = "MASK"; o["alphaCutoff"] = m["cutoff"]; }
        if (m.contains("alpha")) { o["alphaMode"] = "BLEND"; o["extras"]["cast_shadows"] = false; }
        if (m.contains("normal") && level == 0 && !shadowOnly) o["normalTexture"] = {{"index", texture(m["normal"])}};
        if (shadows == Shadows::None) o["extras"]["cast_shadows"] = false;
        if (shadows == Shadows::NextLevel) o["extras"]["shadow_stand_in"] = true;
        if (shadowOnly) {  // seen by nobody, but the sun
            o["name"] = name + "_shadow";
            o["alphaMode"] = "BLEND";
            o.erase("alphaCutoff");
            o["pbrMetallicRoughness"]["baseColorFactor"] = {1, 1, 1, 0};
            o["extras"]["shadow_only"] = true;
            o["extras"].erase("shadow_stand_in");
        }
        return it->second = g.addMaterial(o);
    };
    std::map<int, int> rowOf;
    std::vector<int> rows;
    std::map<int, std::vector<const Copy*>> byModel;
    for (const Copy& c : list) {
        byModel[c.model].push_back(&c);
        if (features && rowOf.try_emplace(c.row, int(rows.size())).second) rows.push_back(c.row);
    }
    std::map<int, json> places;
    auto add = [&](int model, const std::vector<const Copy*>& sel, int lv, bool shadowOnly) {
        const Model& m = lib.models[size_t(model)];
        const Level& lod = m.levels[size_t(lv)];
        const int buffer = g.addExternalBuffer(prefix + lod.file, lod.bytes);
        json prims = json::array();
        // one view of the file for all parts with the same stride: far fewer lines in every tile
        std::map<size_t, int> views;
        auto read = [&](const Prim& p, const std::string& k, size_t stride, int type, size_t count, const char* shape, const json& mn = nullptr, const json& mx = nullptr) {
            const bool index = k == "indices";
            const auto [it, fresh] = views.try_emplace(index ? 0 : stride, 0);
            if (fresh) it->second = g.addExternalBufferView(buffer, 0, lod.bytes, index ? gl::ELEMENT_ARRAY_BUFFER : gl::ARRAY_BUFFER, index ? 0 : stride);
            const int a = g.addAccessor(it->second, type, count, shape, mn, mx, type == gl::UNSIGNED_BYTE);
            if (p.at.at(k)) g.offset(a, p.at.at(k));
            return a;
        };
        for (const Prim& p : lod.prims) {
            if (shadowOnly && lib.materials.at(p.material).contains("alpha")) continue;
            const size_t v = p.vertices;
            json a = {{"POSITION", read(p, "POSITION", 12, gl::FLOAT, v, "VEC3", p.min, p.max)},
                      {"NORMAL", read(p, "NORMAL", 12, gl::FLOAT, v, "VEC3")}};
            const json& mat = lib.materials.at(p.material);
            if (mat.contains("texture")) a["TEXCOORD_0"] = read(p, "TEXCOORD_0", 8, gl::FLOAT, v, "VEC2");
            if (p.at.contains("TEXCOORD_1") && !shadowOnly) a["TEXCOORD_1"] = read(p, "TEXCOORD_1", 8, gl::FLOAT, v, "VEC2");
            if (p.at.contains("TANGENT") && mat.contains("normal") && lv == 0 && !shadowOnly) a["TANGENT"] = read(p, "TANGENT", 16, gl::FLOAT, v, "VEC4");
            if (p.at.contains("COLOR_0") && !shadowOnly) a["COLOR_0"] = read(p, "COLOR_0", 4, gl::UNSIGNED_BYTE, v, "VEC4");
            const int idx = read(p, "indices", 0, p.indexType, p.indices, "SCALAR");
            prims.push_back({{"attributes", a}, {"indices", idx}, {"material", material(p.material, shadowOnly, m.motion)}});
        }
        if (prims.empty()) return;
        json mesh = {{"name", m.name}, {"primitives", prims}, {"extras", {{"prototype", m.name + "_" + std::to_string(lv) + (shadowOnly ? "_shadow" : "")}}}};
        if (lv == 2 && !m.foliage.is_null()) mesh["extras"]["foliage"] = m.foliage;
        json& attrs = places[model];  // (the same for a model and its shadows)
        if (attrs.is_null()) {
            std::vector<float> tr, rot, sc, fid;
            for (const Copy* c : sel) {
                const Vec3 d = geodeticToEcef(c->lon, c->lat, c->h) - f.origin;
                tr.insert(tr.end(), {float(dot(d, f.east)), float(dot(d, f.up)), float(-dot(d, f.north))});
                rot.insert(rot.end(), c->q.begin(), c->q.end());
                sc.insert(sc.end(), c->s.begin(), c->s.end());
                if (features) fid.push_back(float(rowOf[c->row]));
            }
            const size_t k = sel.size();
            attrs = {{"TRANSLATION", g.addAccessor(g.addBufferView(tr), gl::FLOAT, k, "VEC3")}, {"ROTATION", g.addAccessor(g.addBufferView(rot), gl::FLOAT, k, "VEC4")},
                     {"SCALE", g.addAccessor(g.addBufferView(sc), gl::FLOAT, k, "VEC3")}};
            if (features) attrs["_FEATURE_ID_0"] = g.addAccessor(g.addBufferView(fid), gl::FLOAT, k, "SCALAR");
        }
        json node = {{"name", m.name}, {"mesh", g.addMesh(mesh)}, {"matrix", frame}, {"extensions", {{"EXT_mesh_gpu_instancing", {{"attributes", attrs}}}}}};
        if (features)
            node["extensions"]["EXT_instance_features"] = {{"featureIds", json::array({{{"featureCount", rows.size()}, {"attribute", 0}, {"propertyTable", 0}, {"label", features->label}}})}};
        g.addNode(node);
    };
    for (const auto& [model, sel] : byModel) {
        add(model, sel, level, false);
        if (shadows == Shadows::NextLevel) add(model, sel, std::min(level + 1, 2), true);
    }
    g.useExtension("EXT_mesh_gpu_instancing", true);
    if (features) {
        g.useExtension("EXT_instance_features");
        g.useExtension("EXT_structural_metadata");
        features->table(g, rows);
    }
    return g.toGlb();
}

Region region(const Library& lib, const std::vector<Copy>& list) {
    Region r;
    double pad = 0;
    for (const Copy& c : list) {
        const Model& m = lib.models[size_t(c.model)];
        const double k = std::max({c.s[0], c.s[1], c.s[2]});
        const bool upright = std::abs(c.q[0]) < 1e-3f && std::abs(c.q[2]) < 1e-3f;
        r.addRect({c.lon, c.lat, c.lon, c.lat});
        r.addHeight(c.h - (upright ? 0.5 : m.size() * k));
        r.addHeight(c.h + (upright ? m.height * c.s[1] : m.size() * k) + 0.5);
        pad = std::max(pad, (upright ? m.extent * 1.42 : m.size()) * k);
    }
    const double lat = (pad + 0.5) / 111320.0 * kDeg, lon = lat / std::cos(r.s);
    r.w -= lon; r.e += lon; r.s -= lat; r.n += lat;
    return r;
}

Result writeTiles(const fs::path& layer, const Library& lib, const std::vector<Copy>& copies, const Options& o, const Features* features) {
    // by size: tiles of the far level and of the closer ones; the distances at which the middle and the close level come, and beyond which nothing is seen (m)
    struct Class { double size; int far, near; double mid, close, seen; };
    static constexpr Class kClasses[] = {{0.7, 16, 18, 50, 16, 250}, {1.6, 16, 18, 80, 26, 450}, {4, 16, 18, 150, 45, 900}, {12, 16, 18, 400, 100, 1800},
                                         {40, 15, 17, 1200, 280, 4000}, {1e9, 14, 16, 3500, 800, 10500}};
    constexpr double kSse = 44;  // m per m of error at 1080 px
    Result res;
    std::map<std::pair<size_t, TileId>, std::map<TileId, std::vector<Copy>>> tiles;
    std::set<int> used;
    for (const Copy& c : copies) {
        const Model& m = lib.models.at(size_t(c.model));
        const double size = m.size() * std::max({c.s[0], c.s[1], c.s[2]});
        size_t k = 0;
        while (size > kClasses[k].size) ++k;
        tiles[{k, tileAt(kClasses[k].far, c.lon, c.lat)}][tileAt(kClasses[k].near, c.lon, c.lat)].push_back(c);
        used.insert(c.model);
        for (size_t l = 0; l < 3; ++l) res.triangles[l] += m.levels[l].triangles();
    }
    if (tiles.empty()) return res;
    // where little stands, one close tile is enough
    for (auto& [id, near] : tiles) {
        size_t all = 0;
        for (const auto& [t, list] : near)
            for (const Copy& c : list) all += lib.models[size_t(c.model)].levels[0].triangles();
        if (near.size() < 2 || all > 150000) continue;
        std::vector<Copy> list;
        for (auto& [t, l] : near) list.insert(list.end(), l.begin(), l.end());
        const TileId first = near.begin()->first;
        near.clear();
        near[first] = std::move(list);
    }
    lib.copyTo(layer / "assets", used);
    const std::string prefix = o.folder.empty() ? "../../assets/" : "../../../assets/";
    std::vector<std::pair<std::pair<size_t, TileId>, const std::map<TileId, std::vector<Copy>>*>> jobs;
    for (const auto& [id, near] : tiles) jobs.push_back({id, &near});
    // beyond the distance of the middle level, four far tiles are drawn as one
    std::map<std::pair<size_t, TileId>, std::vector<size_t>> wide;
    for (size_t i = 0; i < jobs.size(); ++i) wide[{jobs[i].first.first, jobs[i].first.second.ancestor(jobs[i].first.second.z - 1)}].push_back(i);
    std::vector<json> middle(jobs.size());
    std::vector<Region> regions(jobs.size());
    std::mutex mtx;
    parallelFor(jobs.size(), o.threads ? o.threads : defaultThreads(), [&](size_t i, unsigned) {
        const auto& [key, near] = jobs[i];
        const Class& c = kClasses[key.first];
        const std::string tag = "_" + std::string(1, char('a' + key.first));
        std::vector<Copy> all;
        json kids = json::array();
        for (const auto& [id, list] : *near) {
            all.insert(all.end(), list.begin(), list.end());
            const std::string name = o.folder + id.path() + tag;
            writeFile(layer / (name + "1.glb"), glb(lib, list, 1, prefix, Shadows::Own, features));
            writeFile(layer / (name + "0.glb"), glb(lib, list, 0, prefix, Shadows::Own, features));
            const json bounds = region(lib, list).toJson();
            kids.push_back({{"boundingVolume", bounds}, {"geometricError", c.close / kSse}, {"refine", "REPLACE"}, {"content", {{"uri", name + "1.glb"}}},
                            {"children", json::array({{{"boundingVolume", bounds}, {"geometricError", 0.0}, {"content", {{"uri", name + "0.glb"}}}}})}});
        }
        const std::string name = o.folder + key.second.path() + tag + "2.glb";
        writeFile(layer / name, glb(lib, all, 2, prefix, Shadows::Own, features));
        regions[i] = region(lib, all);
        const json bounds = regions[i].toJson();
        middle[i] = {{"boundingVolume", bounds}, {"geometricError", c.mid / kSse}, {"refine", "REPLACE"}, {"content", {{"uri", name}}}, {"children", kids}};
        std::lock_guard lk(mtx);
        res.tiles += 1 + 2 * near->size();
    });
    const std::vector<std::pair<std::pair<size_t, TileId>, std::vector<size_t>>> groups(wide.begin(), wide.end());
    res.nodes.resize(groups.size());
    parallelFor(groups.size(), o.threads ? o.threads : defaultThreads(), [&](size_t g, unsigned) {
        const auto& [key, members] = groups[g];
        const Class& c = kClasses[key.first];
        json top = middle[members[0]];
        Region r = regions[members[0]];
        if (members.size() > 1) {
            std::vector<Copy> all;
            json kids = json::array();
            for (size_t i : members) {
                r.add(regions[i]);
                kids.push_back(middle[i]);
                for (const auto& [id, list] : *jobs[i].second) all.insert(all.end(), list.begin(), list.end());
            }
            const std::string name = o.folder + key.second.path() + "_" + std::string(1, char('a' + key.first)) + "3.glb";
            writeFile(layer / name, glb(lib, all, 2, prefix, Shadows::Own, features));
            top = {{"boundingVolume", r.toJson()}, {"geometricError", c.mid / kSse}, {"refine", "REPLACE"}, {"content", {{"uri", name}}}, {"children", kids}};
            std::lock_guard lk(mtx);
            ++res.tiles;
        }
        // contentless parent: from beyond its distance nothing is drawn
        res.nodes[g] = {{"boundingVolume", r.toJson()}, {"geometricError", o.viewScale * c.seen / kSse}, {"refine", "REPLACE"}, {"children", json::array({top})}};
    });
    for (const Region& r : regions) res.region.add(r);
    return res;
}

}  // namespace st::models
