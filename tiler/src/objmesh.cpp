#include "objmesh.hpp"

#include <cmath>
#include <memory>

#include "ktx2.hpp"
#include "materials.hpp"

namespace st::obj {

V3 unit(const V3& a) {
    const double n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return n > 0 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 1};
}

bool Mesh::empty() const {
    for (auto& [k, p] : parts_)
        if (!p.idx.empty()) return false;
    return std::all_of(placed.begin(), placed.end(), [](const auto& p) { return p.second.empty(); });
}
size_t Mesh::triangles() const {
    size_t n = 0;
    for (auto& [k, p] : parts_) n += p.idx.size() / 3;
    return n;
}

uint32_t Mesh::vert(Part& p, const V3& x, const V3& n, const Rgb& c) {
    const double ax = std::abs(n[0]), ay = std::abs(n[1]), az = std::abs(n[2]);
    return vert(p, x, n, c, az >= ax && az >= ay ? Pt{x[0], -x[1]} : ax >= ay ? Pt{x[1], -x[2]} : Pt{x[0], -x[2]});
}
uint32_t Mesh::vert(Part& p, const V3& x, const V3& n, const Rgb& c, const Pt& uv) {
    p.uv.push_back(uv);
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

void Mesh::flue(const std::string& mat, const V3& at, double size, double radius, double above, const Rgb& c) {
    Part& p = part(mat);
    uint32_t v[8];
    for (int k = 0; k < 8; ++k) {
        const double a = k * 3.14159265358979 / 4;
        v[k] = vert(p, {at[0] + size * std::cos(a), at[1] + size * std::sin(a), at[2]}, {0, 0, 1}, c, {radius, above});
    }
    for (int k = 1; k < 7; ++k) p.idx.insert(p.idx.end(), {v[0], v[k], v[k + 1]});
}

void Mesh::tube(const std::string& mat, const std::vector<V3>& line, double r, const Rgb& c, int sides, const std::vector<Pt>* own) {
    const size_t n = line.size();
    if (n < 2) return;
    Part& p = part(mat);
    const uint32_t base = uint32_t(p.pos.size());
    V3 u{};
    for (size_t i = 0; i < n; ++i) {
        const V3 d = unit(sub(line[std::min(i + 1, n - 1)], line[i == 0 ? 0 : i - 1]));
        // the rings follow each other round the bends: a new start at each point would twist the pipe
        const V3 along = sub(u, mul(d, dot(u, d)));
        u = i && dot(along, along) > 0.04 ? unit(along) : unit(cross(d, std::abs(d[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0}));
        const V3 v = cross(d, u);  // (u, v, d) right-handed: the ring turns CCW about d
        // the ring of a bend lies slanted in the pipe, and is longer that way
        V3 m{};
        double wide = 0;
        if (i && i + 1 < n) {
            const V3 in = unit(sub(line[i], line[i - 1])), out = unit(sub(line[i + 1], line[i])), turn = sub(out, in);
            if (dot(turn, turn) > 1e-6) m = unit(turn), wide = 1 / std::max(0.6, dot(d, in)) - 1;
        }
        for (int k = 0; k < sides; ++k) {
            const double a = k * 2 * 3.14159265358979 / sides + 1.5707963267948966;
            const V3 o = add(mul(u, std::cos(a)), mul(v, std::sin(a)));
            const V3 x = add(line[i], mul(add(o, mul(m, dot(o, m) * wide)), r));
            own ? vert(p, x, o, c, (*own)[i]) : vert(p, x, o, c);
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
                const std::vector<double>& z1, double t, const Rgb& c, double along) {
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
    std::vector<double> run(n, along);
    for (size_t i = 1; i < n; ++i) run[i] = run[i - 1] + std::hypot(line[i][0] - line[i - 1][0], line[i][1] - line[i - 1][1]);
    auto add_ = [&](const V3& x, const V3& nn, double u, double v) { return std::isnan(along) ? vert(p, x, nn, c) : vert(p, x, nn, c, {u, v}); };
    auto pt = [&](size_t i, double side, double z) { return V3{line[i][0] + nrm[i][0] * t * side, line[i][1] + nrm[i][1] * t * side, z}; };
    for (double side : {1.0, -1.0}) {
        const uint32_t base = uint32_t(p.pos.size());
        for (size_t i = 0; i < n; ++i) {
            const V3 nn = unit({nrm[i][0] * side, nrm[i][1] * side, 0});
            add_(pt(i, side, z0[i]), nn, run[i] * side, -z0[i]);
            add_(pt(i, side, z1[i]), nn, run[i] * side, -z1[i]);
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
            add_(pt(i, 1, z1[i]), {0, 0, 1}, run[i], -t);
            add_(pt(i, -1, z1[i]), {0, 0, 1}, run[i], t);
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

// How a material moves, by the end of its name (docs/guide/moving.md), or "".
std::string motionOf(const std::string& name) {
    const auto at = name.find('#');
    const std::string end = at == std::string::npos ? "" : name.substr(at + 1);
    return end == "wire" ? "hang" : end == "gangway" ? "afloat" : end == "smoke" || end == "steam" || end == "windsock" ? end : "";
}

// The material that something afloat is made of.
std::string ashore(const std::string& name) {
    return name.ends_with(kAfloat) ? name.substr(0, name.size() - kAfloat.size()) : name;
}

void Mesh::take(const Mesh& m, const std::string& suffix) {
    for (const auto& [mat, from] : m.parts()) {
        Part& to = part(mat + suffix);
        const uint32_t base = uint32_t(to.pos.size());
        to.pos.insert(to.pos.end(), from.pos.begin(), from.pos.end());
        to.nrm.insert(to.nrm.end(), from.nrm.begin(), from.nrm.end());
        to.col.insert(to.col.end(), from.col.begin(), from.col.end());
        to.fid.insert(to.fid.end(), from.fid.begin(), from.fid.end());
        to.uv.insert(to.uv.end(), from.uv.begin(), from.uv.end());
        for (uint32_t i : from.idx) to.idx.push_back(base + i);
    }
}

json gltfMaterial(const std::string& name) {
    const std::string id = name.substr(0, name.find('#'));
    json pbr = {{"baseColorFactor", {1, 1, 1, 1}}, {"metallicFactor", 0.0}, {"roughnessFactor", 0.85}};
    json m = {{"name", name}};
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
        if (name.find('#') != std::string::npos) {  // with a picture of its wires
            pbr["baseColorFactor"] = {1, 1, 1, 1};
            pbr["metallicFactor"] = 0.0;
        }
    } else if (name == "painted_metal#marks") {  // lettering: painted on the thing behind it
        pbr["roughnessFactor"] = 0.6;
        m["alphaMode"] = "MASK";
        m["alphaCutoff"] = 0.5;
    } else if (name == "vegetation#sprig") {
        m["alphaMode"] = "MASK";
        m["alphaCutoff"] = 0.4;
    } else if (name == "water#brine") {  // thick water of its own colour, no bottom to be seen (salt pans)
        pbr["roughnessFactor"] = 0.07;
    } else if (id == "water") {  // clear water over a floor (pools); seas and lakes are the layer water
        pbr["baseColorFactor"] = {0.02, 0.25, 0.34, 0.40};
        pbr["roughnessFactor"] = 0.03;
        m["alphaMode"] = "BLEND";
    } else if (id == "falling_water") {
        pbr["baseColorFactor"] = {1.0, 1.0, 1.0, 0.85};
        pbr["roughnessFactor"] = 0.35;
        m["alphaMode"] = "BLEND";
        m["extras"]["cast_shadows"] = false;
    } else if (id == "painted_metal") {
        pbr["roughnessFactor"] = 0.45;
    } else if (id == "vegetation" || id == "gravel" || id == "soil") {
        pbr["roughnessFactor"] = 0.95;
    }
    m["pbrMetallicRoughness"] = pbr;
    m["extras"] = {{"surface_material", id}};
    if (const std::string how = motionOf(name); !how.empty()) models::setMotion(m, name.ends_with(kGangway) ? json::array({how, 1}) : json::array({how}));
    return m;
}

void Mesh::modelAlong(const std::string& name, const V3& p, const V3& up, const V3& front, const std::array<float, 3>& scale) {
    const V3 y = unit(up), x = unit(cross(y, front));
    library.push_back({name, p, x, y, cross(x, y), scale});
}
void Mesh::model(const std::string& name, const V3& p, const Pt& front, const std::array<float, 3>& scale) {
    modelAlong(name, p, {0, 0, 1}, {front[0], front[1], 0}, scale);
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

std::string assetName(const std::string& file) {
    return Compression::ktx2 ? fs::path(file).replace_extension(".ktx2").generic_string() : file;
}

// Whole copies of the picture are taken away, so the pattern goes on in the next tile. For each connected piece by itself: one may
// count metres along a wall, another workspace coordinates (millions), and a float holds both only near zero.
// (`says`: the coordinates of falling water tell a client which opening it is and how long it has fallen: they stay.)
std::vector<float> textureCoordinates(const Part& p, double size, bool says) {
    std::vector<uint32_t> piece(p.pos.size());
    for (uint32_t i = 0; i < piece.size(); ++i) piece[i] = i;
    auto root = [&](uint32_t i) {
        while (piece[i] != i) i = piece[i] = piece[piece[i]];
        return i;
    };
    for (size_t i = 0; i + 2 < p.idx.size(); i += 3)
        for (int k = 1; k < 3; ++k) piece[root(p.idx[i + size_t(k)])] = root(p.idx[i]);
    std::vector<Pt> low(p.pos.size(), {1e300, 1e300});
    for (uint32_t i = 0; i < piece.size(); ++i) {
        Pt& l = low[root(i)];
        l = {std::min(l[0], p.uv[i][0]), std::min(l[1], p.uv[i][1])};
    }

    std::vector<float> uv;
    for (uint32_t i = 0; i < piece.size(); ++i) {
        const Pt& l = low[root(i)];
        uv.push_back(float(p.uv[i][0] / size - (says ? 0.0 : std::floor(l[0] / size))));
        uv.push_back(float(p.uv[i][1] / size - (says ? 0.0 : std::floor(l[1] / size))));
    }
    return uv;
}

void addTable(GltfBuilder& g, const LayerSpec& spec, const std::vector<int>& rows) {
    g.useExtension("EXT_structural_metadata");
    g.doc()["extensions"]["EXT_structural_metadata"] = {
        {"schema", {{"id", spec.schemaId}, {"classes", {{spec.className, {{"name", spec.label}, {"properties", spec.classProps}}}}}}},
        {"propertyTables", json::array({{{"class", spec.className}, {"count", rows.size()}, {"properties", spec.columns(g, rows)}}})}};
}

// One tile: a primitive per material, and a node of copies per model.
TileOut buildTile(const Projector& pj, const LayerSpec& spec, const Mesh& mesh, const std::vector<int>& rows) {
    TileOut r;
    double clon = 0, clat = 0, ch = 0;
    size_t n = 0;
    auto place = [&](const V3& x, double pad) {
        double lon = x[0], lat = x[1];
        pj.toGeo(lon, lat);
        r.region.addRect({lon, lat, lon, lat});
        r.region.addHeight(x[2] - pad);
        r.region.addHeight(x[2] + pad);
        clon += lon; clat += lat; ch += x[2];
        ++n;
        return geodeticToEcef(lon, lat, x[2]);
    };
    std::map<std::string, std::vector<Vec3>> ecef;
    for (auto& [mat, p] : mesh.parts())
        for (auto& x : p.pos) ecef[mat].push_back(place(x, 0));
    std::map<int, std::vector<Vec3>> copies;
    double reach = 1.0;
    for (auto& [mi, list] : mesh.placed)
        for (auto& c : list) {
            const double s = std::max({c.scale[0], c.scale[1], c.scale[2]});
            reach = std::max(reach, s);
            copies[mi].push_back(place(c.p, s));
        }
    const Enu f = enuFrame(clon / n, clat / n, ch / n);
    const double padLat = reach / 111320.0 * kDeg, padLon = padLat / std::cos(r.region.s);
    r.region.w -= padLon; r.region.e += padLon; r.region.s -= padLat; r.region.n += padLat;
    r.region.lo -= 1.0; r.region.hi += 1.0;

    GltfBuilder g;
    std::map<std::string, int> materials;
    int sampler = -1;
    auto materialFor = [&](const std::string& id) {
        if (auto it = materials.find(id); it != materials.end()) return it->second;
        if (auto own = spec.materials.find(id); own != spec.materials.end()) {
            if (own->second.contains("extensions"))
                for (const auto& [name, value] : own->second["extensions"].items()) g.useExtension(name);
            json whole = own->second;
            if (!spec.motion.empty()) models::setMotion(whole, json::array({spec.motion}));
            return materials[id] = g.addMaterial(whole);
        }
        const std::string made = ashore(id);
        json m = gltfMaterial(made);
        m["name"] = id;
        if (made != id) models::setMotion(m, json::array({"afloat"}));
        else if (!spec.motion.empty() && motionOf(id).empty()) models::setMotion(m, json::array({spec.motion}));
        if (auto t = spec.textures.find(made); t != spec.textures.end()) {
            if (sampler < 0) sampler = g.addSampler(gl::LINEAR, gl::LINEAR_MIPMAP_LINEAR, 10497, 10497);
            auto tex = [&](const std::string& file) {  // tiles are at <layer>/{z}/{x}/{y}.glb
                const int img = g.addImageUri("../../assets/" + assetName(file));
                return Compression::ktx2 ? g.addTextureBasisu(img, sampler) : g.addTexture(img, sampler);
            };
            if (!t->second.file.empty()) m["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", tex(t->second.file)}};
            m["pbrMetallicRoughness"]["roughnessFactor"] = t->second.roughness;
            if (!t->second.normalFile.empty()) m["normalTexture"] = {{"index", tex(t->second.normalFile)}};
        }
        return materials[id] = g.addMaterial(m);
    };
    // attributes of a part whose positions and normals are in the frame of the tile (y up) already
    auto attributes = [&](const std::string& mat, const Part& p, const std::vector<float>& pos, const std::vector<float>& nr) {
        std::vector<float> col;
        for (auto& c : p.col) col.insert(col.end(), c.begin(), c.end());
        json a = {{"POSITION", g.addVec3(pos, true)}, {"NORMAL", g.addVec3(nr, false)}, {"COLOR_0", g.addColor(col)}};
        if (!motionOf(mat).empty()) {  // (numbers for the movement, not a place in a picture)
            std::vector<float> uv;
            for (auto& q : p.uv) uv.insert(uv.end(), {float(q[0]), float(q[1])});
            a["TEXCOORD_0"] = g.addVec2(uv);
        } else if (auto t = spec.textures.find(ashore(mat)); t != spec.textures.end()) {
            const std::vector<float> uv = textureCoordinates(p, t->second.size, mat == "falling_water");
            a["TEXCOORD_0"] = g.addVec2(uv);
            if (!t->second.normalFile.empty()) a["TANGENT"] = g.addVec4(computeTangents(pos, nr, uv, p.idx));
        }
        return a;
    };
    json prims = json::array();
    for (auto& [mat, p] : mesh.parts()) {
        if (p.idx.empty()) continue;
        std::vector<float> pos, nr;
        const auto& e = ecef[mat];
        for (size_t i = 0; i < p.pos.size(); ++i) {
            const Vec3 q = toYUp(e[i] - f.origin);
            const Vec3 nn = toYUp(normalize(f.east * p.nrm[i][0] + f.north * p.nrm[i][1] + f.up * p.nrm[i][2]));
            pos.insert(pos.end(), {float(q[0]), float(q[1]), float(q[2])});
            nr.insert(nr.end(), {float(nn[0]), float(nn[1]), float(nn[2])});
        }
        r.tris += p.idx.size() / 3;
        json a = attributes(mat, p, pos, nr);
        a["_FEATURE_ID_0"] = g.addScalarF(p.fid);
        prims.push_back({{"attributes", a},
                         {"indices", g.addIndices(p.idx, uint32_t(p.pos.size()))},
                         {"material", materialFor(mat)},
                         {"mode", 4},
                         {"extensions", {{"EXT_mesh_features", {{"featureIds", json::array({{{"featureCount", rows.size()},
                             {"attribute", 0}, {"propertyTable", 0}, {"label", spec.label}}})}}}}}});
    }
    if (!prims.empty()) {
        const int m = g.addMesh({{"name", spec.layer}, {"primitives", prims}});
        const Vec3 c3 = toYUp(f.origin);
        g.addNode({{"mesh", m}, {"translation", {c3[0], c3[1], c3[2]}}});
        g.useExtension("EXT_mesh_features");
    }
    // copies: in a local frame x east, y up, z south
    const Vec3 c0 = toYUp(f.east), c1 = toYUp(f.up), c2 = toYUp(f.north * -1.0), c3 = toYUp(f.origin);
    const json frame = {c0[0], c0[1], c0[2], 0, c1[0], c1[1], c1[2], 0, c2[0], c2[1], c2[2], 0, c3[0], c3[1], c3[2], 1};
    for (auto& [mi, list] : mesh.placed) {
        if (list.empty()) continue;
        const Model& mo = spec.models.at(size_t(mi));
        std::vector<float> pos, nr, tr, rot, sc, fid;
        for (auto& x : mo.part.pos) pos.insert(pos.end(), {float(x[0]), float(x[2]), float(-x[1])});
        for (auto& x : mo.part.nrm) nr.insert(nr.end(), {float(x[0]), float(x[2]), float(-x[1])});
        for (size_t i = 0; i < list.size(); ++i) {
            const Placed& c = list[i];
            const Vec3 d = copies[mi][i] - f.origin;
            tr.insert(tr.end(), {float(dot(d, f.east)), float(dot(d, f.up)), float(-dot(d, f.north))});
            rot.insert(rot.end(), {float(c.q[0]), float(c.q[2]), float(-c.q[1]), float(c.q[3])});
            sc.insert(sc.end(), {float(c.scale[0]), float(c.scale[2]), float(c.scale[1])});
            fid.push_back(c.fid);
        }
        r.tris += list.size() * mo.part.idx.size() / 3;
        const int m = g.addMesh({{"name", mo.name}, {"primitives", json::array({{
            {"attributes", attributes(mo.material, mo.part, pos, nr)},
            {"indices", g.addIndices(mo.part.idx, uint32_t(mo.part.pos.size()))},
            {"material", materialFor(mo.material)}, {"mode", 4}}})}});
        const size_t k = list.size();
        g.addNode({{"name", mo.name}, {"mesh", m}, {"matrix", frame},
                   {"extensions",
                    {{"EXT_mesh_gpu_instancing",
                      {{"attributes", {{"TRANSLATION", g.addAccessor(g.addBufferView(tr), gl::FLOAT, k, "VEC3")},
                                       {"ROTATION", g.addAccessor(g.addBufferView(rot), gl::FLOAT, k, "VEC4")},
                                       {"SCALE", g.addAccessor(g.addBufferView(sc), gl::FLOAT, k, "VEC3")},
                                       {"_FEATURE_ID_0", g.addAccessor(g.addBufferView(fid), gl::FLOAT, k, "SCALAR")}}}}},
                     {"EXT_instance_features",
                      {{"featureIds", json::array({{{"featureCount", rows.size()}, {"attribute", 0}, {"propertyTable", 0},
                                                    {"label", spec.label}}})}}}}}});
        g.useExtension("EXT_mesh_gpu_instancing", true);
        g.useExtension("EXT_instance_features");
    }
    addTable(g, spec, rows);
    r.glb = g.toGlb();
    return r;
}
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
        Mesh mesh, detail, close;
        std::vector<int> rows;
    };
    std::vector<Job> jobs;
    std::vector<models::Copy> copies;
    auto takeModels = [&](Mesh& m, int row) {
        if (!m.library.empty() && !spec.library) throw std::runtime_error(spec.layer + ": no library for its models");
        for (const FromLibrary& c : m.library) {
            double lon = c.p[0], lat = c.p[1], e = c.p[0], n = c.p[1] + 10;
            proj.toGeo(lon, lat);
            proj.toGeo(e, n);
            // the grid's north against the true one
            const double g = std::atan2((e - lon) * std::cos(lat * kDeg), n - lat), cs = std::cos(g), sn = std::sin(g);
            auto turned = [&](const V3& a) { return Vec3{a[0] * cs + a[1] * sn, a[2], -(a[1] * cs - a[0] * sn)}; };
            copies.push_back({lon, lat, c.p[2], models::basis(turned(c.x), turned(c.y), turned(c.z)), c.scale, spec.library->at(c.model), row});
        }
        m.library.clear();
    };
    std::map<TileId, std::vector<size_t>> wide;  // tiles of the far level: which jobs
    std::vector<Job> wideJobs;
    for (auto& [id, items] : byTile) {
        Job j{id, {}, {}, {}, {}};
        std::map<int, int> rowOf;
        for (size_t it : items) {
            const int key = spec.featureOf(it);
            auto [r, fresh] = rowOf.try_emplace(key, int(j.rows.size()));
            if (fresh) j.rows.push_back(key);
            j.mesh.feature = j.detail.feature = j.close.feature = float(r->second);
            spec.emit(it, j.mesh);
            takeModels(j.mesh, key);
            if (spec.emitDetail) {
                j.detail.close = spec.closeError > 0 ? &j.close : nullptr;
                spec.emitDetail(it, j.detail);
                j.detail.close = nullptr;
            }
        }
        if (j.mesh.empty()) continue;
        if (spec.farLevel > 0 && spec.farLevel < spec.contentLevel && spec.emitDetail) wide[id.ancestor(spec.farLevel)].push_back(jobs.size());
        jobs.push_back(std::move(j));
    }
    std::erase_if(wide, [](const auto& w) { return w.second.size() < 2; });
    for (const auto& [id, list] : wide) {
        Job j{id, {}, {}, {}, {}};
        j.mesh.farAway = true;
        std::map<int, int> rowOf;
        for (size_t ji : list)
            for (size_t it : byTile.at(jobs[ji].id)) {
                const int key = spec.featureOf(it);
                const auto [r, fresh] = rowOf.try_emplace(key, int(j.rows.size()));
                if (fresh) j.rows.push_back(key);
                j.mesh.feature = float(r->second);
                spec.emit(it, j.mesh);
                j.mesh.library.clear();  // (taken already)
            }
        wideJobs.push_back(std::move(j));
    }
    if (jobs.empty() && spec.lamps.empty() && copies.empty()) return res;
    struct Picture { std::string file, material; bool normal; };
    std::map<std::string, Picture> pictures;  // by the name of the copy: several materials may share one
    for (const auto& [id, t] : spec.textures)
        for (const std::string& file : {t.file, t.normalFile})
            if (!file.empty()) pictures.insert_or_assign(assetName(file), Picture{file, id, file == t.normalFile});
    std::vector<std::pair<std::string, Picture>> pictureList(pictures.begin(), pictures.end());
    if (!pictureList.empty()) fs::create_directories(out / "assets");
    for (const auto& [name, q] : pictureList) fs::create_directories((out / "assets" / name).parent_path());
    parallelFor(pictureList.size(), spec.threads ? spec.threads : defaultThreads(), [&](size_t i, unsigned) {
        const auto& [name, q] = pictureList[i];
        const fs::path to = out / "assets" / name, from = spec.textureDir / q.file;
        if (Compression::ktx2)
            writeFile(to, from.extension() == ".png" ? rgbaToKtx2(from, float(gltfMaterial(q.material).value("alphaCutoff", 0.0))) : jpegToKtx2(from, q.normal));
        else fs::copy_file(from, to, fs::copy_options::overwrite_existing);
    });

    std::vector<TileOut> results(jobs.size()), details(jobs.size()), closes(jobs.size());
    const unsigned threads = spec.threads ? spec.threads : defaultThreads();
    std::vector<std::unique_ptr<Projector>> projs;
    for (unsigned t = 0; t < threads; ++t) projs.push_back(std::make_unique<Projector>(ws));
    parallelFor(jobs.size(), threads, [&](size_t ji, unsigned t) {
        const Job& j = jobs[ji];
        results[ji] = buildTile(*projs[t], spec, j.mesh, j.rows);
        if (!j.detail.empty()) details[ji] = buildTile(*projs[t], spec, j.detail, j.rows);
        if (!j.close.empty()) closes[ji] = buildTile(*projs[t], spec, j.close, j.rows);
    });

    std::vector<TileOut> wides(wideJobs.size());
    parallelFor(wideJobs.size(), threads, [&](size_t i, unsigned t) { wides[i] = buildTile(*projs[t], spec, wideJobs[i].mesh, wideJobs[i].rows); });

    Region total;
    json children = json::array();
    std::map<TileId, std::pair<Region, json>> under;  // of the tiles of the far level
    for (size_t i = 0; i < jobs.size(); ++i) {
        TileOut& r = results[i];
        TileOut &d = details[i], &c = closes[i];
        const std::string name = jobs[i].id.path();
        writeFile(out / (name + ".glb"), r.glb);
        Region all = r.region;
        if (!d.glb.empty()) {
            writeFile(out / (name + "_detail.glb"), d.glb);
            all.add(d.region);
        }
        if (!c.glb.empty()) {
            writeFile(out / (name + "_close.glb"), c.glb);
            all.add(c.region);
        }
        total.add(all);
        res.triangles += r.tris + d.tris + c.tris;
        res.tiles += 1 + !d.glb.empty() + !c.glb.empty();
        json leaf = {{"boundingVolume", all.toJson()}, {"geometricError", 0.0}, {"content", {{"uri", name + ".glb"}}}};
        json closest;
        if (!c.glb.empty()) closest = {{"boundingVolume", c.region.toJson()}, {"geometricError", 0.0}, {"content", {{"uri", name + "_close.glb"}}}};
        if (!d.glb.empty()) {
            leaf["geometricError"] = spec.detailError;
            leaf["refine"] = spec.detailReplaces ? "REPLACE" : "ADD";
            leaf["children"] = json::array({{{"boundingVolume", d.region.toJson()}, {"geometricError", 0.0},
                                             {"content", {{"uri", name + "_detail.glb"}}}}});
            if (!closest.is_null()) {
                json& next = leaf["children"][0];
                next["boundingVolume"] = all.toJson();
                next["geometricError"] = spec.closeError;
                next["refine"] = "ADD";
                next["children"] = json::array({closest});
            }
        } else if (!closest.is_null()) {
            leaf["geometricError"] = spec.closeError;
            leaf["refine"] = "ADD";
            leaf["children"] = json::array({closest});
        }
        if (const TileId w = jobs[i].id.ancestor(spec.farLevel > 0 ? spec.farLevel : jobs[i].id.z); wide.contains(w)) {
            auto& [region, kids] = under[w];
            region.add(all);
            kids.push_back(leaf);
            continue;
        }
        children.push_back({{"boundingVolume", all.toJson()}, {"geometricError", spec.viewError},
                            {"refine", "REPLACE"}, {"children", json::array({leaf})}});
    }
    for (size_t i = 0; i < wideJobs.size(); ++i) {
        const std::string name = wideJobs[i].id.path() + "_far.glb";
        writeFile(out / name, wides[i].glb);
        ++res.tiles;
        auto& [region, kids] = under.at(wideJobs[i].id);
        region.add(wides[i].region);
        const json bounds = region.toJson();
        children.push_back({{"boundingVolume", bounds}, {"geometricError", spec.viewError}, {"refine", "REPLACE"},
                            {"children", json::array({{{"boundingVolume", bounds}, {"geometricError", spec.detailError}, {"refine", "REPLACE"},
                                                       {"content", {{"uri", name}}}, {"children", kids}}})}});
    }
    if (!copies.empty()) {
        const models::Features features{spec.label, [&](GltfBuilder& g, const std::vector<int>& rows) { addTable(g, spec, rows); }};
        models::Result made = models::writeTiles(out, *spec.library, copies, {"models/", 1.0, threads}, &features);
        for (json& n : made.nodes) children.push_back(std::move(n));
        total.add(made.region);
        res.tiles += made.tiles;
        res.triangles += made.triangles[0];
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
    if (!copies.empty()) {
        extras["models"] = copies.size();
        if (!extras.contains("credits")) extras["credits"] = json::array();
        extras["credits"].push_back("Models: " + spec.library->source.value("name", std::string()) + ", " + spec.library->source.value("license", std::string()));
    }
    extras["layer"] = spec.layer;
    extras["content_level"] = spec.contentLevel;
    extras["view_error"] = spec.viewError;
    if (!lamps.empty()) extras["warning_lamps"] = lamps.size();
    writeLayerTileset(out, tilesetDoc(root, rootErr, extras));
    return res;
}

}  // namespace st::obj
