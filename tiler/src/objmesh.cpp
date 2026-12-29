#include "objmesh.hpp"

#include <cmath>
#include <memory>

#include "materials.hpp"

namespace st::obj {

V3 unit(const V3& a) {
    const double n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return n > 0 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 1};
}

bool Mesh::empty() const {
    for (auto& [k, p] : parts_)
        if (!p.idx.empty()) return false;
    return true;
}
size_t Mesh::triangles() const {
    size_t n = 0;
    for (auto& [k, p] : parts_) n += p.idx.size() / 3;
    return n;
}

uint32_t Mesh::vert(Part& p, const V3& x, const V3& n, const Rgb& c) {
    p.pos.push_back(x);
    p.nrm.push_back(n);
    p.col.push_back(c);
    p.fid.push_back(feature);
    return uint32_t(p.pos.size() - 1);
}

void Mesh::tri(const std::string& mat, const V3& a, const V3& b, const V3& c, const Rgb& col) {
    Part& p = part(mat);
    const V3 n = unit(cross(sub(b, a), sub(c, a)));
    const uint32_t i = vert(p, a, n, col), j = vert(p, b, n, col), k = vert(p, c, n, col);
    p.idx.insert(p.idx.end(), {i, j, k});
}

void Mesh::quad(const std::string& mat, const V3& a, const V3& b, const V3& c, const V3& d, const Rgb& col) {
    Part& p = part(mat);
    const V3 n = unit(cross(sub(c, a), sub(d, b)));
    const uint32_t i = vert(p, a, n, col), j = vert(p, b, n, col), k = vert(p, c, n, col), l = vert(p, d, n, col);
    p.idx.insert(p.idx.end(), {i, j, k, i, k, l});
}

void Mesh::beam(const std::string& mat, const V3& a, const V3& b, double ta, double tb, const Rgb& c) {
    Part& p = part(mat);
    const V3 d = unit(sub(b, a));
    const V3 ref = std::abs(d[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
    const V3 u = unit(cross(d, ref)), v = cross(d, u);
    const double su[4] = {1, -1, -1, 1}, sv[4] = {1, 1, -1, -1};
    for (int f = 0; f < 4; ++f) {
        const int g = (f + 1) % 4;
        auto corner = [&](const V3& o, double t, int k) { return add(o, add(mul(u, su[k] * t), mul(v, sv[k] * t))); };
        const V3 n = unit(add(mul(u, su[f] + su[g]), mul(v, sv[f] + sv[g])));
        const uint32_t i0 = vert(p, corner(a, ta, f), n, c), i1 = vert(p, corner(a, ta, g), n, c),
                       i2 = vert(p, corner(b, tb, g), n, c), i3 = vert(p, corner(b, tb, f), n, c);
        p.idx.insert(p.idx.end(), {i0, i1, i2, i0, i2, i3});
    }
    // end caps (a mast or a post seen from above is not hollow); corners 0..3 turn CCW about d
    auto cap = [&](const V3& o, double t, int k) { return add(o, add(mul(u, su[k] * t), mul(v, sv[k] * t))); };
    quad(mat, cap(b, tb, 0), cap(b, tb, 1), cap(b, tb, 2), cap(b, tb, 3), c);
    quad(mat, cap(a, ta, 3), cap(a, ta, 2), cap(a, ta, 1), cap(a, ta, 0), c);
}

void Mesh::tube(const std::string& mat, const std::vector<V3>& line, double r, const Rgb& c, int sides) {
    const size_t n = line.size();
    if (n < 2) return;
    Part& p = part(mat);
    const uint32_t base = uint32_t(p.pos.size());
    for (size_t i = 0; i < n; ++i) {
        const V3 d = unit(sub(line[std::min(i + 1, n - 1)], line[i == 0 ? 0 : i - 1]));
        const V3 ref = std::abs(d[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
        const V3 u = unit(cross(d, ref)), v = cross(d, u);  // (u, v, d) right-handed: the ring turns CCW about d
        for (int k = 0; k < sides; ++k) {
            const double a = k * 2 * 3.14159265358979 / sides + 1.5707963267948966;
            const V3 o = add(mul(u, std::cos(a)), mul(v, std::sin(a)));
            vert(p, add(line[i], mul(o, r)), o, c);
        }
    }
    for (uint32_t i = 0; i + 1 < n; ++i)
        for (uint32_t k = 0; k < uint32_t(sides); ++k) {
            const uint32_t a0 = base + i * sides + k, a1 = base + i * sides + (k + 1) % sides, b0 = a0 + sides,
                           b1 = a1 + sides;
            p.idx.insert(p.idx.end(), {a0, a1, b1, a0, b1, b0});
        }
}

void Mesh::column(const std::string& mat, const V3& a, const V3& b, double ra, double rb, const Rgb& c, int sides,
                  bool cap) {
    Part& p = part(mat);
    const V3 d = unit(sub(b, a));
    const V3 ref = std::abs(d[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
    const V3 u = unit(cross(d, ref)), v = cross(d, u);
    const uint32_t base = uint32_t(p.pos.size());
    for (int k = 0; k < sides; ++k) {
        const double ang = k * 2 * 3.14159265358979 / sides;
        const V3 o = add(mul(u, std::cos(ang)), mul(v, std::sin(ang)));
        vert(p, add(a, mul(o, ra)), o, c);
        vert(p, add(b, mul(o, rb)), o, c);
    }
    for (uint32_t k = 0; k < uint32_t(sides); ++k) {
        const uint32_t k2 = (k + 1) % sides;
        const uint32_t a0 = base + 2 * k, b0 = a0 + 1, a1 = base + 2 * k2, b1 = a1 + 1;
        p.idx.insert(p.idx.end(), {a0, a1, b1, a0, b1, b0});
    }
    if (cap && rb > 0) {
        const uint32_t ctr = vert(p, b, d, c);
        std::vector<uint32_t> rim;
        for (int k = 0; k < sides; ++k) {
            const double ang = k * 2 * 3.14159265358979 / sides;
            rim.push_back(vert(p, add(b, mul(add(mul(u, std::cos(ang)), mul(v, std::sin(ang))), rb)), d, c));
        }
        for (int k = 0; k < sides; ++k) p.idx.insert(p.idx.end(), {ctr, rim[k], rim[(k + 1) % sides]});
    }
}

void Mesh::box(const std::string& mat, const V3& o, const Pt& ax, double hl, double hw, double h, const Rgb& c,
               bool bottom) {
    const V3 L = {ax[0] * hl, ax[1] * hl, 0}, W = {-ax[1] * hw, ax[0] * hw, 0}, H = {0, 0, h};
    const V3 p[4] = {add(sub(o, L), mul(W, -1)), add(add(o, L), mul(W, -1)), add(add(o, L), W), add(sub(o, L), W)};
    // corners counter-clockwise from above: (-L,-W) (+L,-W) (+L,+W) (-L,+W)
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        quad(mat, p[i], p[j], add(p[j], H), add(p[i], H), c);
    }
    quad(mat, add(p[0], H), add(p[1], H), add(p[2], H), add(p[3], H), c);
    if (bottom) quad(mat, p[3], p[2], p[1], p[0], c);
}

void Mesh::wall(const std::string& mat, const std::vector<Pt>& line, const std::vector<double>& z0,
                const std::vector<double>& z1, double t, const Rgb& c) {
    const size_t n = line.size();
    if (n < 2) return;
    // miter offsets
    std::vector<Pt> nrm(n);
    for (size_t i = 0; i < n; ++i) {
        auto dir = [&](size_t a, size_t b) {
            const double dx = line[b][0] - line[a][0], dy = line[b][1] - line[a][1], l = std::hypot(dx, dy);
            return l > 1e-9 ? Pt{dx / l, dy / l} : Pt{1, 0};
        };
        const Pt tin = i > 0 ? dir(i - 1, i) : dir(0, 1);
        const Pt tout = i + 1 < n ? dir(i, i + 1) : tin;
        Pt tt{tin[0] + tout[0], tin[1] + tout[1]};
        const double l = std::hypot(tt[0], tt[1]);
        tt = l > 1e-9 ? Pt{tt[0] / l, tt[1] / l} : tout;
        const double cosHalf = std::max(0.4, tt[0] * tout[0] + tt[1] * tout[1]);
        nrm[i] = {-tt[1] / cosHalf, tt[0] / cosHalf};
    }
    Part& p = part(mat);
    auto pt = [&](size_t i, double side, double z) { return V3{line[i][0] + nrm[i][0] * t * side, line[i][1] + nrm[i][1] * t * side, z}; };
    for (double side : {1.0, -1.0}) {
        const uint32_t base = uint32_t(p.pos.size());
        for (size_t i = 0; i < n; ++i) {
            const V3 nn = unit({nrm[i][0] * side, nrm[i][1] * side, 0});
            vert(p, pt(i, side, z0[i]), nn, c);
            vert(p, pt(i, side, z1[i]), nn, c);
        }
        for (uint32_t i = 0; i + 1 < n; ++i) {
            const uint32_t a0 = base + 2 * i, a1 = a0 + 1, b0 = a0 + 2, b1 = a0 + 3;
            if (side > 0) p.idx.insert(p.idx.end(), {a0, a1, b1, a0, b1, b0});  // left face, seen from the left
            else p.idx.insert(p.idx.end(), {a0, b0, b1, a0, b1, a1});
        }
    }
    {  // top
        const uint32_t base = uint32_t(p.pos.size());
        for (size_t i = 0; i < n; ++i) {
            vert(p, pt(i, 1, z1[i]), {0, 0, 1}, c);
            vert(p, pt(i, -1, z1[i]), {0, 0, 1}, c);
        }
        for (uint32_t i = 0; i + 1 < n; ++i) {
            const uint32_t l0 = base + 2 * i, r0 = l0 + 1, l1 = l0 + 2, r1 = l0 + 3;
            p.idx.insert(p.idx.end(), {r0, r1, l1, r0, l1, l0});
        }
    }
    // end caps
    for (size_t i : {size_t(0), n - 1}) {
        const Pt d = i == 0 ? Pt{line[0][0] - line[1][0], line[0][1] - line[1][1]}
                            : Pt{line[n - 1][0] - line[n - 2][0], line[n - 1][1] - line[n - 2][1]};
        const V3 nn = unit({d[0], d[1], 0});
        const uint32_t a = vert(p, pt(i, 1, z0[i]), nn, c), b = vert(p, pt(i, -1, z0[i]), nn, c),
                       cc = vert(p, pt(i, -1, z1[i]), nn, c), dd = vert(p, pt(i, 1, z1[i]), nn, c);
        if (i == 0) p.idx.insert(p.idx.end(), {a, b, cc, a, cc, dd});
        else p.idx.insert(p.idx.end(), {a, cc, b, a, dd, cc});
    }
}

json gltfMaterial(const std::string& id) {
    json pbr = {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.85}};
    json m = {{"name", id}};
    if (id == "steel" || id == "aluminium" || id == "metal_sheet") {
        pbr["metallicFactor"] = 0.5;
        pbr["roughnessFactor"] = 0.5;
    } else if (id == "glass" || id == "porcelain") {
        pbr["roughnessFactor"] = 0.2;
    } else if (id == "solar_panel") {
        pbr["metallicFactor"] = 0.4;
        pbr["roughnessFactor"] = 0.18;
    } else if (id == "plastic_film") {
        pbr["baseColorFactor"] = {1, 1, 1, 0.55};
        pbr["roughnessFactor"] = 0.35;
        m["alphaMode"] = "BLEND";
        m["doubleSided"] = true;
    } else if (id == "wire_mesh") {
        pbr["baseColorFactor"] = {1, 1, 1, 0.35};
        pbr["metallicFactor"] = 0.4;
        pbr["roughnessFactor"] = 0.6;
        m["alphaMode"] = "BLEND";
        m["doubleSided"] = true;
    } else if (id == "vegetation" || id == "gravel" || id == "soil") {
        pbr["roughnessFactor"] = 0.95;
    }
    m["pbrMetallicRoughness"] = pbr;
    m["extras"] = {{"surface_material", id}};
    return m;
}

bool anyText(const std::vector<std::string>& v) {
    return std::any_of(v.begin(), v.end(), [](const std::string& s) { return !s.empty(); });
}

namespace {
struct TileOut {
    std::vector<uint8_t> glb;
    Region region;
    size_t tris = 0;
};
}  // namespace

LayerResult writeLayer(const Workspace& ws, const fs::path& outRoot, const LayerSpec& spec) {
    const fs::path out = fs::absolute(outRoot) / spec.layer;
    fs::remove_all(out);
    LayerResult res;
    Projector proj(ws);
    // items by tile
    std::map<TileId, std::vector<size_t>> byTile;
    for (size_t i = 0; i < spec.items; ++i) {
        Pt a = spec.anchor(i);
        double lon = a[0], lat = a[1];
        if (!proj.toGeo(lon, lat) || !ws.aoiBuffered.contains(lon, lat)) continue;
        byTile[tileAt(spec.contentLevel, lon, lat)].push_back(i);
    }
    if (byTile.empty() && spec.lamps.empty()) return res;
    // geometry, one thread (layers may sample the DEM in emit)
    struct Job {
        TileId id;
        Mesh mesh;
        std::vector<int> rows;
    };
    std::vector<Job> jobs;
    for (auto& [id, items] : byTile) {
        Job j{id, {}, {}};
        std::map<int, int> rowOf;
        for (size_t it : items) {
            const int key = spec.featureOf(it);
            auto [r, fresh] = rowOf.try_emplace(key, int(j.rows.size()));
            if (fresh) j.rows.push_back(key);
            j.mesh.feature = float(r->second);
            spec.emit(it, j.mesh);
        }
        if (!j.mesh.empty()) jobs.push_back(std::move(j));
    }
    if (jobs.empty() && spec.lamps.empty()) return res;

    std::vector<TileOut> results(jobs.size());
    const unsigned threads = spec.threads ? spec.threads : defaultThreads();
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned t = 0; t < threads; ++t) projs.push_back(std::make_unique<Projector>(ws));
    parallelFor(jobs.size(), threads, [&](size_t ji, unsigned t) {
        const Projector& pj = *projs[t];
        const Job& j = jobs[ji];
        TileOut& r = results[ji];
        // tile centre
        double clon = 0, clat = 0, ch = 0;
        size_t n = 0;
        std::map<std::string, std::vector<Vec3>> ecef;
        for (auto& [mat, p] : j.mesh.parts()) {
            auto& e = ecef[mat];
            e.resize(p.pos.size());
            for (size_t i = 0; i < p.pos.size(); ++i) {
                double lon = p.pos[i][0], lat = p.pos[i][1];
                pj.toGeo(lon, lat);
                e[i] = geodeticToEcef(lon, lat, p.pos[i][2]);
                r.region.addRect({lon, lat, lon, lat});
                r.region.addHeight(p.pos[i][2]);
                clon += lon; clat += lat; ch += p.pos[i][2];
                ++n;
            }
        }
        const Enu f = enuFrame(clon / n, clat / n, ch / n);
        const double padLat = 1.0 / 111320.0 * kDeg, padLon = padLat / std::cos(r.region.s);
        r.region.w -= padLon; r.region.e += padLon; r.region.s -= padLat; r.region.n += padLat;
        r.region.lo -= 1.0; r.region.hi += 1.0;

        GltfBuilder g;
        json prims = json::array();
        for (auto& [mat, p] : j.mesh.parts()) {
            if (p.idx.empty()) continue;
            std::vector<float> pos, nr, col;
            const auto& e = ecef[mat];
            for (size_t i = 0; i < p.pos.size(); ++i) {
                const Vec3 q = toYUp(e[i] - f.origin);
                const Vec3 nn = toYUp(normalize(f.east * p.nrm[i][0] + f.north * p.nrm[i][1] + f.up * p.nrm[i][2]));
                pos.insert(pos.end(), {float(q[0]), float(q[1]), float(q[2])});
                nr.insert(nr.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
                col.insert(col.end(), p.col[i].begin(), p.col[i].end());
            }
            r.tris += p.idx.size() / 3;
            prims.push_back({{"attributes", {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nr, false)},
                                             {"COLOR_0", g.addVec3(col, false)}, {"_FEATURE_ID_0", g.addScalarF(p.fid)}}},
                             {"indices", g.addIndices(p.idx, uint32_t(p.pos.size()))},
                             {"material", g.addMaterial(gltfMaterial(mat))},
                             {"mode", 4},
                             {"extensions", {{"EXT_mesh_features", {{"featureIds", json::array({{{"featureCount", j.rows.size()},
                                 {"attribute", 0}, {"propertyTable", 0}, {"label", spec.label}}})}}}}}});
        }
        g.useExtension("EXT_mesh_features");
        g.useExtension("EXT_structural_metadata");
        g.doc()["extensions"]["EXT_structural_metadata"] = {
            {"schema", {{"id", spec.schemaId}, {"classes", {{spec.className, {{"name", spec.label}, {"properties", spec.classProps}}}}}}},
            {"propertyTables", json::array({{{"class", spec.className}, {"count", j.rows.size()},
                                             {"properties", spec.columns(g, j.rows)}}})}};
        const int mesh = g.addMesh({{"name", spec.layer}, {"primitives", prims}});
        const Vec3 c3 = toYUp(f.origin);
        g.addNode({{"mesh", mesh}, {"translation", {c3[0], c3[1], c3[2]}}});
        r.glb = g.toGlb();
    });

    Region total;
    json children = json::array();
    for (size_t i = 0; i < jobs.size(); ++i) {
        TileOut& r = results[i];
        if (r.glb.empty()) continue;
        writeFile(out / (jobs[i].id.path() + ".glb"), r.glb);
        total.add(r.region);
        res.triangles += r.tris;
        ++res.tiles;
        json leaf = {{"boundingVolume", r.region.toJson()}, {"geometricError", 0.0},
                     {"content", {{"uri", jobs[i].id.path() + ".glb"}}}};
        children.push_back({{"boundingVolume", r.region.toJson()}, {"geometricError", spec.viewError},
                            {"refine", "REPLACE"}, {"children", json::array({leaf})}});
    }
    std::vector<lights::Lamp> lamps;
    for (const lights::Lamp& l : spec.lamps) {
        double lon = l.p[0], lat = l.p[1];
        if (proj.toGeo(lon, lat) && ws.aoiBuffered.contains(lon, lat)) lamps.push_back(l);
    }
    for (json& node : lights::writeLampTiles(ws, out, lamps, total)) children.push_back(std::move(node));
    if (children.empty()) return res;
    const double rootErr = std::max(lamps.empty() ? 100.0 : 2 * lights::kLampError, total.diagonalM());
    json root = {{"boundingVolume", total.toJson()}, {"geometricError", rootErr}, {"refine", "REPLACE"},
                 {"children", spatialTree(children, rootErr)}};
    json extras = spec.extras;
    extras["layer"] = spec.layer;
    extras["content_level"] = spec.contentLevel;
    extras["view_error"] = spec.viewError;
    if (!lamps.empty()) extras["warning_lamps"] = lamps.size();
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));
    return res;
}

}  // namespace st::obj
