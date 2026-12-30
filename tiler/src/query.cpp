// tiler query: the query layer of a tileset (query.hpp, contract/query.md), made from its finished tiles, so it answers
// with the very surfaces a client draws up close:
//   - terrain, roads, water, buildings and every other layer of merged meshes: the triangles of the finest level,
//     without the small parts of buildings (balconies, signs), simplified by a few centimetres;
//   - detailed districts: the ground as it is, buildings from the level before the finest, without balconies and
//     cornices, with the plain volumes inside; trees as columns of leaves. Street furniture is left out, as in every layer;
//   - trees: the crown and trunk of each, as an ellipsoid or a cone;
//   - the land-cover classes of the terrain, on a coarser grid.
#include "query.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <unordered_map>

#include <cpl_conv.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal_priv.h>
#include <meshoptimizer.h>

#include "commands.hpp"
#include "common.hpp"
#include "layers.hpp"
#include "district.hpp"
#include "gltf.hpp"
#include "materials.hpp"

namespace st {

namespace query {

std::vector<Node> buildTree(const std::vector<std::array<uint16_t, 6>>& b, std::vector<uint32_t>& order) {
    constexpr uint32_t kLeaf = 4;
    order.resize(b.size());
    std::iota(order.begin(), order.end(), 0u);
    std::vector<Node> nodes;
    if (b.empty()) return nodes;
    nodes.reserve(b.size());
    nodes.push_back({});
    struct Task { uint32_t node, begin, end; };
    std::vector<Task> stack{{0, 0, uint32_t(b.size())}};
    while (!stack.empty()) {
        const Task t = stack.back();
        stack.pop_back();
        Node n{{65535, 65535, 65535}, {0, 0, 0}, 0};
        int clo[3] = {1 << 20, 1 << 20, 1 << 20}, chi[3] = {-1, -1, -1};
        for (uint32_t i = t.begin; i < t.end; ++i) {
            const auto& e = b[order[i]];
            for (int k = 0; k < 3; ++k) {
                n.lo[k] = std::min(n.lo[k], e[k]);
                n.hi[k] = std::max(n.hi[k], e[k + 3]);
                clo[k] = std::min(clo[k], int(e[k]) + e[k + 3]);
                chi[k] = std::max(chi[k], int(e[k]) + e[k + 3]);
            }
        }
        const uint32_t count = t.end - t.begin;
        if (count <= kLeaf) {
            n.link = t.begin << 4 | count;
            nodes[t.node] = n;
            continue;
        }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (chi[k] - clo[k] > chi[axis] - clo[axis]) axis = k;
        const uint32_t mid = t.begin + count / 2;
        std::nth_element(order.begin() + t.begin, order.begin() + mid, order.begin() + t.end, [&](uint32_t x, uint32_t y) {
            return int(b[x][axis]) + b[x][axis + 3] < int(b[y][axis]) + b[y][axis + 3];
        });
        const uint32_t left = uint32_t(nodes.size());
        n.link = left << 4;
        nodes[t.node] = n;
        nodes.push_back({});
        nodes.push_back({});
        stack.push_back({left, t.begin, mid});
        stack.push_back({left + 1, mid, t.end});
    }
    return nodes;
}

void simplify(std::vector<Triangle>& tris, float error) {
    // one surface of one building at a time: the seams between them stay closed because borders do not move
    std::map<std::pair<uint8_t, uint16_t>, std::vector<uint32_t>> groups;
    for (uint32_t i = 0; i < tris.size(); ++i) groups[{tris[i].surface, tris[i].object}].push_back(i);
    std::vector<Triangle> out;
    for (const auto& [key, list] : groups) {
        std::map<std::array<int32_t, 3>, uint32_t> at;
        std::vector<float> pos;
        std::vector<uint32_t> idx;
        for (uint32_t t : list)
            for (const auto& v : tris[t].p) {
                const auto [it, fresh] = at.try_emplace({int32_t(std::lround(v[0] * 200)), int32_t(std::lround(v[1] * 200)), int32_t(std::lround(v[2] * 200))},
                                                        uint32_t(pos.size() / 3));
                if (fresh) pos.insert(pos.end(), v.begin(), v.end());
                idx.push_back(it->second);
            }
        std::vector<uint32_t> r(idx.size());
        const float scale = meshopt_simplifyScale(pos.data(), pos.size() / 3, 12);
        r.resize(scale > 0 && error > 0 ? meshopt_simplify(r.data(), idx.data(), idx.size(), pos.data(), pos.size() / 3, 12, 0, error / scale, meshopt_SimplifyLockBorder)
                                        : (r = idx).size());
        for (size_t i = 0; i + 2 < r.size(); i += 3) {
            Triangle t;
            t.surface = key.first;
            t.object = key.second;
            for (int k = 0; k < 3; ++k) std::copy_n(&pos[3 * r[i + k]], 3, t.p[k].begin());
            const float ax = t.p[1][0] - t.p[0][0], ay = t.p[1][1] - t.p[0][1], az = t.p[1][2] - t.p[0][2];
            const float bx = t.p[2][0] - t.p[0][0], by = t.p[2][1] - t.p[0][1], bz = t.p[2][2] - t.p[0][2];
            if (std::hypot(ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx) > 1e-4f) out.push_back(t);
        }
    }
    tris = std::move(out);
}

void dropLedges(std::vector<Triangle>& tris) {
    // pieces: triangles that share a corner
    std::map<std::array<int32_t, 3>, uint32_t> at;
    std::vector<uint32_t> up;
    auto root = [&](uint32_t i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    };
    std::vector<uint32_t> corner;
    for (const Triangle& t : tris) {
        for (const auto& v : t.p) {
            const auto [it, fresh] = at.try_emplace({int32_t(std::lround(v[0] * 200)), int32_t(std::lround(v[1] * 200)), int32_t(std::lround(v[2] * 200))}, uint32_t(up.size()));
            if (fresh) up.push_back(it->second);
            corner.push_back(it->second);
        }
        const size_t n = corner.size();
        up[root(corner[n - 2])] = root(corner[n - 3]);
        up[root(corner[n - 1])] = root(corner[n - 3]);
    }
    // the size of each: height, and width across the narrowest of 16 directions
    constexpr int kDirections = 16;
    struct Size { std::array<float, kDirections + 1> lo, hi; };
    std::unordered_map<uint32_t, Size> size;
    for (size_t i = 0; i < corner.size(); ++i) {
        const auto [it, fresh] = size.try_emplace(root(corner[i]));
        if (fresh) { it->second.lo.fill(1e9f); it->second.hi.fill(-1e9f); }
        const auto& v = tris[i / 3].p[i % 3];
        for (int k = 0; k <= kDirections; ++k) {
            const float a = 3.14159265f * float(k) / kDirections, d = k == kDirections ? v[2] : v[0] * std::cos(a) + v[1] * std::sin(a);
            it->second.lo[k] = std::min(it->second.lo[k], d);
            it->second.hi[k] = std::max(it->second.hi[k], d);
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < tris.size(); ++i) {
        const Size& s = size.at(root(corner[3 * i]));
        float width = 1e9f;
        for (int k = 0; k < kDirections; ++k) width = std::min(width, s.hi[k] - s.lo[k]);
        if (s.hi[kDirections] - s.lo[kDirections] < 0.5f && width < 2.f) continue;
        tris[kept++] = tris[i];
    }
    tris.resize(kept);
}

Foliage crownOf(const std::vector<float>& pos) {
    Foliage f;
    float foot = 1e9f, top = -1e9f, wide = 0;
    for (size_t i = 0; i < pos.size(); i += 3) {
        wide = std::max(wide, std::hypot(pos[i], pos[i + 2]));
        foot = std::min(foot, pos[i + 1]);
        top = std::max(top, pos[i + 1]);
    }
    float bottom = top, rim = 0;
    int rims = 0;
    for (size_t i = 0; i < pos.size(); i += 3) {
        const float r = std::hypot(pos[i], pos[i + 2]);
        if (r > 0.3f * wide) bottom = std::min(bottom, pos[i + 1]);
        if (r > 0.8f * wide) { rim += pos[i + 1]; ++rims; }
    }
    float trunk = 0;
    for (size_t i = 0; i < pos.size(); i += 3)
        if (pos[i + 1] < bottom - 0.02f) trunk = std::max(trunk, std::hypot(pos[i], pos[i + 2]));
    f.base = foot;
    f.bottom = bottom;
    f.top = top;
    f.radius = wide;
    f.trunk = trunk;
    f.shape = rims && rim / float(rims) < bottom + 0.25f * (top - bottom) ? Foliage::kCone : Foliage::kEllipsoid;
    return f;
}

Packed pack(const TileData& t, const Vec3& origin) {
    Packed out;
    out.lo = {1e9f, 1e9f, 1e9f};
    out.hi = {-1e9f, -1e9f, -1e9f};
    auto grow = [&](float x, float y, float z) {
        const float v[3] = {x, y, z};
        for (int k = 0; k < 3; ++k) { out.lo[k] = std::min(out.lo[k], v[k]); out.hi[k] = std::max(out.hi[k], v[k]); }
    };
    for (const Triangle& tr : t.triangles)
        for (const auto& v : tr.p) grow(v[0], v[1], v[2]);
    for (const Foliage& f : t.foliage) {
        grow(f.x - f.radius, f.y - f.radius, std::min(f.base, f.bottom));
        grow(f.x + f.radius, f.y + f.radius, f.top);
    }
    float step[3];
    for (int k = 0; k < 3; ++k) {
        out.lo[k] -= 0.01f;
        out.hi[k] += 0.01f;
        step[k] = (out.hi[k] - out.lo[k]) / 65535.f;
    }
    auto q = [&](float v, int k) { return uint16_t(std::clamp(std::lround((v - out.lo[k]) / step[k]), 0L, 65535L)); };

    std::vector<uint16_t> verts;
    std::vector<uint32_t> idx;
    std::vector<std::array<uint16_t, 6>> bounds;
    std::vector<uint32_t> kept;
    std::unordered_map<uint64_t, uint32_t> at;
    for (uint32_t i = 0; i < t.triangles.size(); ++i) {
        uint32_t v[3];
        std::array<uint16_t, 6> b{65535, 65535, 65535, 0, 0, 0};
        for (int c = 0; c < 3; ++c) {
            uint16_t p[3];
            for (int k = 0; k < 3; ++k) {
                p[k] = q(t.triangles[i].p[c][k], k);
                b[k] = std::min(b[k], p[k]);
                b[k + 3] = std::max(b[k + 3], p[k]);
            }
            const auto [it, fresh] = at.try_emplace(uint64_t(p[0]) << 32 | uint64_t(p[1]) << 16 | p[2], uint32_t(verts.size() / 3));
            if (fresh) verts.insert(verts.end(), p, p + 3);
            v[c] = it->second;
        }
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
        idx.insert(idx.end(), v, v + 3);
        bounds.push_back(b);
        kept.push_back(i);
    }
    std::vector<uint32_t> order, treeOrder;
    const std::vector<Node> nodes = buildTree(bounds, order);
    std::vector<std::array<uint16_t, 6>> treeBounds;
    for (const Foliage& f : t.foliage) {
        auto lo = [&](float v, int k) { return uint16_t(std::max(0, int(q(v, k)) - 1)); };
        auto hi = [&](float v, int k) { return uint16_t(std::min(65535, int(q(v, k)) + 1)); };
        treeBounds.push_back({lo(f.x - f.radius, 0), lo(f.y - f.radius, 1), lo(std::min(f.base, f.bottom), 2), hi(f.x + f.radius, 0), hi(f.y + f.radius, 1), hi(f.top, 2)});
    }
    const std::vector<Node> treeNodes = buildTree(treeBounds, treeOrder);

    std::vector<uint8_t> raw;
    auto put = [&](const void* p, size_t n) {
        const size_t o = raw.size();
        raw.resize(o + (n + 7) / 8 * 8, 0);  // every block starts at a multiple of 8 bytes
        if (n) std::memcpy(raw.data() + o, p, n);
    };
    const uint32_t nv = uint32_t(verts.size() / 3);
    const uint32_t head[10] = {uint32_t(kQueryVersion), nv, uint32_t(kept.size()), uint32_t(nodes.size()), uint32_t(t.foliage.size()), uint32_t(treeNodes.size()),
                               uint32_t(t.names.size()), t.classes.empty() ? 0u : uint32_t(kClassGrid), nv > 65535 ? 4u : 2u, 0u};
    put(head, sizeof head);
    put(origin.data(), 24);
    const float box[6] = {out.lo[0], out.lo[1], out.lo[2], step[0], step[1], step[2]};
    put(box, sizeof box);
    put(verts.data(), verts.size() * 2);
    std::vector<uint32_t> sorted;
    std::vector<uint8_t> surf;
    std::vector<uint16_t> obj;
    for (uint32_t i : order) {
        sorted.insert(sorted.end(), &idx[3 * i], &idx[3 * i] + 3);
        surf.push_back(t.triangles[kept[i]].surface);
        obj.push_back(t.triangles[kept[i]].object);
    }
    if (nv > 65535) put(sorted.data(), sorted.size() * 4);
    else {
        const std::vector<uint16_t> s(sorted.begin(), sorted.end());
        put(s.data(), s.size() * 2);
    }
    put(surf.data(), surf.size());
    put(obj.data(), obj.size() * 2);
    put(nodes.data(), nodes.size() * sizeof(Node));
    std::vector<Foliage> fol;
    for (uint32_t i : treeOrder) fol.push_back(t.foliage[i]);
    put(fol.data(), fol.size() * sizeof(Foliage));
    put(treeNodes.data(), treeNodes.size() * sizeof(Node));
    put(t.classes.data(), t.classes.size());
    std::string names;
    for (const std::string& n : t.names) { names += n; names += '\0'; }
    put(names.data(), names.size());

    size_t size = 0;
    void* z = CPLZLibDeflate(raw.data(), raw.size(), 7, nullptr, 0, &size);
    if (!z) throw std::runtime_error("query: compression failed");
    const uint32_t n = uint32_t(raw.size());
    out.bytes = {'I', 'R', 'Q', '1', uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)};
    out.bytes.insert(out.bytes.end(), static_cast<uint8_t*>(z), static_cast<uint8_t*>(z) + size);
    VSIFree(z);
    return out;
}

}  // namespace query

namespace {

using namespace query;
using Mat = std::array<double, 16>;  // column-major

Mat mul(const Mat& a, const Mat& b) {
    Mat o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    return o;
}
Vec3 moved(const Mat& m, double x, double y, double z) {
    return {m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[2] * x + m[6] * y + m[10] * z + m[14]};
}
constexpr Mat kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr Mat kUpZ{1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1};  // glTF (y up) -> 3D Tiles (z up)

Mat trs(const std::array<double, 3>& t, const std::array<double, 4>& q, const std::array<double, 3>& s) {
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    return {(1 - 2 * (y * y + z * z)) * s[0], 2 * (x * y + z * w) * s[0], 2 * (x * z - y * w) * s[0], 0,
            2 * (x * y - z * w) * s[1], (1 - 2 * (x * x + z * z)) * s[1], 2 * (y * z + x * w) * s[1], 0,
            2 * (x * z + y * w) * s[2], 2 * (y * z - x * w) * s[2], (1 - 2 * (x * x + y * y)) * s[2], 0,
            t[0], t[1], t[2], 1};
}
Mat nodeMatrix(const json& n) {
    if (n.contains("matrix")) return n["matrix"].get<Mat>();
    return trs(n.value("translation", std::array<double, 3>{0, 0, 0}), n.value("rotation", std::array<double, 4>{0, 0, 0, 1}),
               n.value("scale", std::array<double, 3>{1, 1, 1}));
}

// A GLB of the tileset with everything its views need: external buffers and EXT_meshopt_compression.
class Glb {
public:
    explicit Glb(const fs::path& p) : file_(GlbFile::read(p)), dir_(p.parent_path()) {}
    const json& doc() const { return file_.doc; }

    // The bytes of a buffer view, decoded.
    const std::vector<uint8_t>& view(int i) {
        auto [it, fresh] = views_.try_emplace(i);
        if (!fresh) return it->second;
        const json& v = doc().at("bufferViews").at(i);
        const json* src = &v;
        if (v.contains("extensions") && v["extensions"].contains("EXT_meshopt_compression")) src = &v["extensions"]["EXT_meshopt_compression"];
        const std::vector<uint8_t>& b = buffer(src->value("buffer", 0));
        const size_t off = src->value("byteOffset", size_t(0)), len = src->at("byteLength");
        if (off + len > b.size()) throw std::runtime_error("a buffer view passes the end of its buffer");
        if (src == &v) return it->second = std::vector<uint8_t>(b.begin() + off, b.begin() + off + len);
        const size_t count = src->at("count"), stride = src->at("byteStride");
        const std::string mode = src->at("mode"), filter = src->value("filter", "NONE");
        std::vector<uint8_t> out(count * stride);
        const int rc = mode == "ATTRIBUTES" ? meshopt_decodeVertexBuffer(out.data(), count, stride, b.data() + off, len)
                       : mode == "TRIANGLES" ? meshopt_decodeIndexBuffer(out.data(), count, stride, b.data() + off, len)
                                             : meshopt_decodeIndexSequence(out.data(), count, stride, b.data() + off, len);
        if (rc) throw std::runtime_error("EXT_meshopt_compression: a view cannot be decoded");
        if (filter == "EXPONENTIAL") meshopt_decodeFilterExp(out.data(), count, stride);
        else if (filter == "OCTAHEDRAL") meshopt_decodeFilterOct(out.data(), count, stride);
        else if (filter == "QUATERNION") meshopt_decodeFilterQuat(out.data(), count, stride);
        return it->second = std::move(out);
    }

    // Any accessor as numbers (normalised integers as fractions).
    std::vector<double> numbers(int accessor, int components) {
        const json& a = doc().at("accessors").at(accessor);
        const size_t n = a.at("count");
        std::vector<double> out(n * components, 0.0);
        if (!a.contains("bufferView")) return out;
        const std::vector<uint8_t>& d = view(a["bufferView"]);
        const int ct = a.at("componentType");
        const size_t size = ct == gl::FLOAT || ct == gl::UNSIGNED_INT ? 4 : ct == gl::SHORT || ct == gl::UNSIGNED_SHORT ? 2 : 1;
        const json& v = doc()["bufferViews"][a["bufferView"].get<int>()];
        const size_t stride = v.value("byteStride", size * components), start = a.value("byteOffset", size_t(0));
        if (n && start + (n - 1) * stride + size * components > d.size()) throw std::runtime_error("an accessor passes the end of its view");
        const bool norm = a.value("normalized", false);
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < components; ++c) {
                const uint8_t* p = d.data() + start + i * stride + c * size;
                auto get = [&]<class T>(T) { T x; std::memcpy(&x, p, sizeof x); return x; };
                double x = 0;
                switch (ct) {
                    case gl::FLOAT: x = get(0.f); break;
                    case gl::UNSIGNED_INT: x = get(uint32_t(0)); break;
                    case gl::UNSIGNED_SHORT: x = get(uint16_t(0)) / (norm ? 65535.0 : 1.0); break;
                    case gl::SHORT: x = get(int16_t(0)); if (norm) x = std::max(x / 32767.0, -1.0); break;
                    case gl::UNSIGNED_BYTE: x = get(uint8_t(0)) / (norm ? 255.0 : 1.0); break;
                    default: x = get(int8_t(0)); if (norm) x = std::max(x / 127.0, -1.0);
                }
                out[i * components + c] = x;
            }
        return out;
    }

    // The strings of a property of a property table.
    std::vector<std::string> strings(int table, const std::string& property) {
        std::vector<std::string> out;
        const json meta = doc().value("extensions", json::object()).value("EXT_structural_metadata", json::object());
        const json tables = meta.value("propertyTables", json::array());
        if (table < 0 || table >= int(tables.size())) return out;
        const json& t = tables[table];
        if (!t.contains("properties") || !t["properties"].contains(property)) return out;
        const json& p = t["properties"][property];
        if (!p.contains("stringOffsets")) return out;
        const std::vector<uint8_t> values = view(p.at("values")), offsets = view(p["stringOffsets"]);
        const std::string type = p.value("stringOffsetType", "UINT32");
        const size_t w = type == "UINT8" ? 1 : type == "UINT16" ? 2 : type == "UINT64" ? 8 : 4, n = t.at("count");
        auto at = [&](size_t i) { uint64_t v = 0; if ((i + 1) * w <= offsets.size()) std::memcpy(&v, offsets.data() + i * w, w); return std::min<uint64_t>(v, values.size()); };
        for (size_t i = 0; i < n; ++i) out.emplace_back(values.begin() + at(i), values.begin() + std::max(at(i), at(i + 1)));
        return out;
    }

private:
    GlbFile file_;
    fs::path dir_;
    std::map<int, std::vector<uint8_t>> views_, buffers_;
    const std::vector<uint8_t>& buffer(int i) {
        const json& b = doc().at("buffers").at(i);
        if (!b.contains("uri")) return file_.bin;
        auto [it, fresh] = buffers_.try_emplace(i);
        if (fresh) {
            std::ifstream f(dir_ / b["uri"].get<std::string>(), std::ios::binary);
            if (!f) throw std::runtime_error("no buffer " + b["uri"].get<std::string>());
            it->second.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        return it->second;
    }
};

enum Role { kMesh, kCrowns, kDistrictTrees };
struct Source {
    fs::path file;
    Mat to;          // content (z up) -> ECEF
    Region region;
    Role role = kMesh;
    Class cls = kGround;
    float error = 0.02f;
    std::string ref;  // the property that names a building
    bool terrain = false;
    bool ledges = false; // has balconies and the like
};

Region regionOf(const json& bv, const Mat& m) {
    if (bv.contains("region")) return Region::fromJson(bv);
    Region r;
    auto add = [&](const Vec3& p) {
        const Vec3 g = ecefToGeodetic(moved(m, p[0], p[1], p[2]));
        r.addRect({g[0], g[1], g[0], g[1]});
        r.addHeight(g[2]);
    };
    if (bv.contains("box")) {
        const auto b = bv["box"].get<std::array<double, 12>>();
        for (int i = 0; i < 8; ++i) {
            Vec3 p{b[0], b[1], b[2]};
            for (int k = 0; k < 3; ++k)
                for (int c = 0; c < 3; ++c) p[c] += (i >> k & 1 ? 1 : -1) * b[3 + 3 * k + c];
            add(p);
        }
    } else {
        const auto s = bv.at("sphere").get<std::array<double, 4>>();
        for (int i = 0; i < 8; ++i) add({s[0] + (i & 1 ? s[3] : -s[3]), s[1] + (i & 2 ? s[3] : -s[3]), s[2] + (i & 4 ? s[3] : -s[3])});
    }
    return r;
}

struct Layer {
    std::string name;
    Class cls;
    float error;
};
// The layers that answer, from the list of layers (layers.json: query).
std::vector<Layer> answeringLayers() {
    static const std::map<std::string, Class> kinds{{"ground", kGround}, {"water", kWater}, {"building", kBuilding}, {"object", kObject}, {"tree", kTree}};
    std::vector<Layer> out;
    for (const LayerInfo& l : layerList())
        if (!l.queryKind.empty()) out.push_back({l.name, kinds.at(l.queryKind), float(l.queryError)});
    return out;
}

// The contents of a layer that stand for it here.
class Collector {
public:
    Collector(const Layer& l, std::vector<Source>& out) : layer_(l), out_(out) {}

    void tileset(const fs::path& file, const Mat& up) {
        const json t = readJsonFile(file);
        if (is("trees")) {  // the level of the plain models holds every tree once
            const json extras = t["asset"].value("extras", json::object());
            for (const json& l : extras.value("lod", json::array()))
                if (l.value("query", false) || (l.value("models", "") == "low-poly proxies" && l.value("share", 0.0) >= 1.0))  // (older tilesets)
                    treeLevel_ = std::to_string(l.value("level", 0)) + "/";
        }
        node(t.at("root"), file.parent_path(), up, "REPLACE");
    }

private:
    const Layer& layer_;
    std::vector<Source>& out_;
    std::string treeLevel_ = "15/";
    bool is(const char* n) const { return layer_.name == n; }

    static std::string uriOf(const json& n) {
        if (!n.contains("content")) return "";
        const json& c = n["content"];
        return c.contains("uri") ? c["uri"].get<std::string>() : c.value("url", "");
    }
    static bool drawsBelow(const json& n) {
        for (const json& c : n.value("children", json::array()))
            if (!uriOf(c).empty() || drawsBelow(c)) return true;
        return false;
    }

    void node(const json& n, const fs::path& dir, const Mat& up, const std::string& inherited) {
        const Mat m = n.contains("transform") ? mul(up, n["transform"].get<Mat>()) : up;
        const std::string refine = n.value("refine", inherited), uri = uriOf(n);
        bool below = true;
        if (uri.ends_with(".json")) {
            tileset(dir / uri, m);
        } else if (!uri.empty()) {
            const std::string name = fs::path(uri).filename().string();
            Source s{dir / uri, mul(m, kUpZ), regionOf(n.at("boundingVolume"), m), kMesh, layer_.cls, layer_.error, "", is("terrain")};
            bool take = refine == "ADD" || !drawsBelow(n);
            if (is("district")) {
                if (name.starts_with("buildings")) {
                    // the level before the finest: it has all that stands on a roof, but not every moulding
                    below = false;
                    for (const json& c : n.value("children", json::array())) below = below || !c.value("children", json::array()).empty();
                    take = !below;
                    s.cls = kBuilding; s.error = 0.08f; s.ref = "ref"; s.ledges = true;
                }
                else if (name.starts_with("trees")) { take = true; below = false; s.cls = kTree; s.role = kDistrictTrees; }
                else if (name.starts_with("street")) { take = below = false; }
            } else if (is("trees")) {
                take = uri.starts_with(treeLevel_) || uri.find("../" + treeLevel_) != std::string::npos;
                s.role = kCrowns;
            } else if (is("crops")) {
                take = uri.find("plants/15/") != std::string::npos;  // every plant once
                s.role = kCrowns;
            } else if (is("buildings")) {
                s.ref = "osm_id";
                if (name.ends_with("_details.glb")) take = false;
            }
            if (take) out_.push_back(std::move(s));
        }
        if (below)
            for (const json& c : n.value("children", json::array())) node(c, dir, m, refine);
    }
};

// The table of surfaces, shared by all tiles.
class Surfaces {
public:
    uint8_t add(const std::string& material, Class cls, const std::array<double, 3>& color) {
        std::lock_guard lk(m_);
        auto [it, fresh] = at_.try_emplace({material, cls}, uint8_t(rows_.size()));
        if (fresh) {
            if (rows_.size() >= 255) throw std::runtime_error("query: too many surfaces");
            rows_.push_back({{"material", material}, {"class", int(cls)}, {"color", color}});
        }
        return it->second;
    }
    json rows() const { return rows_; }

private:
    std::map<std::pair<std::string, int>, uint8_t> at_;
    json rows_ = json::array();
    std::mutex m_;
};

// What a primitive is made of.
std::pair<std::string, std::array<double, 3>> materialOf(const json& doc, const json& primitive, Class cls) {
    const json mat = primitive.contains("material") ? doc["materials"][primitive["material"].get<int>()] : json::object();
    const auto color = mat.value("pbrMetallicRoughness", json::object()).value("baseColorFactor", std::vector<double>{1, 1, 1, 1});
    return {mat.value("extras", json::object()).value("surface_material", cls == kWater ? "water" : "generic"), {color[0], color[1], color[2]}};
}

// Only the description of a .glb, without its data.
json glbDescription(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::array<uint32_t, 5> head{};
    in.read(reinterpret_cast<char*>(head.data()), sizeof head);
    if (!in || head[0] != 0x46546C67u) throw std::runtime_error(file.string() + " is not a .glb");
    std::string text(head[3], ' ');
    in.read(text.data(), std::streamsize(text.size()));
    if (!in) throw std::runtime_error(file.string() + " is cut short");
    return json::parse(text);
}

// Numbers the surfaces of all sources in the order of the sources, before the tiles are made in parallel: the numbers, and so
// the files, are the same in every run.
void numberSurfaces(const std::vector<Source>& sources, unsigned threads, Surfaces& surfaces) {
    std::vector<std::vector<std::pair<std::string, std::array<double, 3>>>> found(sources.size());
    parallelFor(sources.size(), threads, [&](size_t i, unsigned) {
        const Source& s = sources[i];
        if (s.role == kCrowns) return;
        const json doc = glbDescription(s.file);
        for (const json& m : doc.value("meshes", json::array()))
            for (const json& p : m["primitives"]) {
                auto made = materialOf(doc, p, s.cls);
                if (p.value("mode", 4) != 4 || (s.role == kDistrictTrees && made.first == "vegetation")) continue;
                if (std::none_of(found[i].begin(), found[i].end(), [&](const auto& f) { return f.first == made.first; })) found[i].push_back(std::move(made));
            }
    });
    for (size_t i = 0; i < sources.size(); ++i)
        for (const auto& [material, color] : found[i]) surfaces.add(material, sources[i].cls, color);
}

struct TileFrame {
    TileId id;
    GeoRect rect;
    Enu enu;
    Vec3 local(const Vec3& ecef) const {
        const Vec3 d = ecef - enu.origin;
        return {dot(d, enu.east), dot(d, enu.north), dot(d, enu.up)};
    }
    // whether a point (in this frame) lies over the tile: every triangle belongs to one tile
    bool owns(const Vec3& p) const {
        const Vec3 g = ecefToGeodetic(enu.origin + enu.east * p[0] + enu.north * p[1] + enu.up * p[2]);
        return rect.contains(g[0], g[1]);
    }
};

// The land-cover picture of a terrain tile, put into the grid of the query tile.
void addClasses(Glb& g, const TileFrame& f, std::vector<uint8_t>& grid) {
    const json ex = g.doc().value("extras", json::object());
    if (!ex.contains("tile") || !ex.contains("class_texture")) return;
    const auto t = ex["tile"].get<std::array<int, 3>>();
    const GeoRect r = tileRect({t[0], t[1], t[2]});
    const json& tex = g.doc()["textures"][ex["class_texture"].get<int>()];
    if (!tex.contains("source")) return;
    const json& img = g.doc()["images"][tex["source"].get<int>()];
    if (!img.contains("bufferView")) return;
    std::vector<uint8_t> png = g.view(img["bufferView"]);
    const std::string mem = "/vsimem/query_" + f.id.key() + "_" + std::to_string(t[1]) + "_" + std::to_string(t[2]) + ".png";
    VSIFCloseL(VSIFileFromMemBuffer(mem.c_str(), png.data(), png.size(), FALSE));
    GDALDataset* d = GDALDataset::FromHandle(GDALOpen(mem.c_str(), GA_ReadOnly));
    if (d) {
        const int w = d->GetRasterXSize(), h = d->GetRasterYSize();
        std::vector<uint8_t> px(size_t(w) * h);
        if (d->GetRasterBand(1)->RasterIO(GF_Read, 0, 0, w, h, px.data(), w, h, GDT_Byte, 0, 0) == CE_None) {
            if (grid.empty()) grid.assign(size_t(kClassGrid) * kClassGrid, 0);
            for (int y = 0; y < kClassGrid; ++y)
                for (int x = 0; x < kClassGrid; ++x) {
                    const double lon = f.rect.west + (x + 0.5) / kClassGrid * f.rect.width(), lat = f.rect.north - (y + 0.5) / kClassGrid * f.rect.height();
                    if (!r.contains(lon, lat)) continue;
                    const int c = std::min(w - 1, int((lon - r.west) / r.width() * w)), l = std::min(h - 1, int((r.north - lat) / r.height() * h));
                    grid[size_t(y) * kClassGrid + x] = px[size_t(l) * w + c];
                }
        }
        GDALClose(d);
    }
    VSIUnlink(mem.c_str());
}

// Puts what a source has over the tile into `out`.
void read(const Source& s, const TileFrame& f, Surfaces& surfaces, TileData& out) {
    Glb g(s.file);
    const json& doc = g.doc();
    if (s.terrain) addClasses(g, f, out.classes);
    std::vector<Triangle> tris;
    std::map<std::string, uint16_t> names;
    for (size_t i = 0; i < out.names.size(); ++i) names[out.names[i]] = uint16_t(i);
    auto nameOf = [&](const std::string& n) {
        if (n.empty()) return uint16_t(0xFFFF);
        const auto [it, fresh] = names.try_emplace(n, uint16_t(out.names.size()));
        if (fresh) {
            if (out.names.size() >= 0xFFFF) throw std::runtime_error("query: too many buildings in one tile");
            out.names.push_back(n);
        }
        return it->second;
    };
    std::map<std::pair<int, int>, std::array<float, 2>> columns;  // leaves of merged trees, 1 m squares: lowest, highest

    // content -> the tile's frame, once: the vertices of a mesh are floats from its node
    const Vec3 o = f.local({s.to[12], s.to[13], s.to[14]});
    Mat toLocal = kIdentity;
    for (int c = 0; c < 3; ++c) {
        const Vec3 a{s.to[4 * c], s.to[4 * c + 1], s.to[4 * c + 2]};
        toLocal[4 * c] = dot(a, f.enu.east); toLocal[4 * c + 1] = dot(a, f.enu.north); toLocal[4 * c + 2] = dot(a, f.enu.up);
        toLocal[12 + c] = o[c];
    }

    std::function<void(int, const Mat&)> visit = [&](int ni, const Mat& up) {
        const json& n = doc["nodes"][ni];
        const Mat m = mul(up, nodeMatrix(n));
        for (const json& c : n.value("children", json::array())) visit(c.get<int>(), m);
        if (!n.contains("mesh")) return;
        const json& mesh = doc["meshes"][n["mesh"].get<int>()];
        std::vector<Mat> at{m};
        const bool instanced = n.contains("extensions") && n["extensions"].contains("EXT_mesh_gpu_instancing");
        if (instanced) {
            if (s.role == kMesh) return;  // street furniture, windows, repeated parts: as in the client's own ray data
            const json& a = n["extensions"]["EXT_mesh_gpu_instancing"]["attributes"];
            const std::vector<double> t = g.numbers(a.at("TRANSLATION"), 3);
            const std::vector<double> r = a.contains("ROTATION") ? g.numbers(a["ROTATION"], 4) : std::vector<double>();
            const std::vector<double> k = a.contains("SCALE") ? g.numbers(a["SCALE"], 3) : std::vector<double>();
            at.clear();
            for (size_t i = 0; i < t.size() / 3; ++i)
                at.push_back(mul(m, trs({t[3 * i], t[3 * i + 1], t[3 * i + 2]}, r.empty() ? std::array<double, 4>{0, 0, 0, 1} : std::array<double, 4>{r[4 * i], r[4 * i + 1], r[4 * i + 2], r[4 * i + 3]},
                                        k.empty() ? std::array<double, 3>{1, 1, 1} : std::array<double, 3>{k[3 * i], k[3 * i + 1], k[3 * i + 2]})));
        }
        if (s.role == kCrowns && mesh.value("extras", json::object()).contains("foliage")) {  // the model says what it is (tiler crops)
            for (const json& e : mesh["extras"]["foliage"]) {
                const auto v = e.get<std::array<double, 8>>();
                for (const Mat& i : at) {
                    const Vec3 p = moved(i, v[0], 0, v[1]);
                    if (!f.owns(p)) continue;
                    const float k = float(norm(Vec3{i[4], i[5], i[6]})), w = float(norm(Vec3{i[8], i[9], i[10]}));
                    Foliage c;
                    c.x = float(p[0]); c.y = float(p[1]);
                    c.base = float(p[2] + v[2] * k); c.bottom = float(p[2] + v[3] * k); c.top = float(p[2] + v[4] * k);
                    c.radius = float(v[5]) * w; c.trunk = float(v[6]) * w; c.shape = uint32_t(v[7]);
                    if (c.top - c.base < 3.f) c.shape |= Foliage::kBush;
                    out.foliage.push_back(c);
                }
            }
            return;
        }
        if (s.role == kCrowns) {
            std::vector<float> all;
            for (const json& p : mesh["primitives"])
                for (double v : g.numbers(p["attributes"]["POSITION"], 3)) all.push_back(float(v));
            const Foliage crown = crownOf(all);
            for (const Mat& i : at) {
                const Vec3 p = moved(i, 0, 0, 0);
                if (!f.owns(p)) continue;
                const float k = float(norm(Vec3{i[4], i[5], i[6]})), w = float(norm(Vec3{i[0], i[1], i[2]}));
                Foliage c = crown;
                c.x = float(p[0]); c.y = float(p[1]);
                c.base = float(p[2]) + crown.base * k; c.bottom = float(p[2]) + crown.bottom * k; c.top = float(p[2]) + crown.top * k;
                c.radius *= w; c.trunk *= w;
                if (c.top - c.base < 3.f) c.shape |= Foliage::kBush;
                out.foliage.push_back(c);
            }
            return;
        }
        for (const json& p : mesh["primitives"]) {
            if (p.value("mode", 4) != 4) continue;
            const std::vector<double> pos = g.numbers(p["attributes"].at("POSITION"), 3);
            std::vector<double> idx;
            if (p.contains("indices")) idx = g.numbers(p["indices"], 1);
            else { idx.resize(pos.size() / 3); std::iota(idx.begin(), idx.end(), 0.0); }
            const auto [material, color] = materialOf(doc, p, s.cls);
            const bool leaves = s.role == kDistrictTrees && material == "vegetation";
            const uint8_t surface = leaves ? 0 : surfaces.add(material, s.cls, color);
            // the building of every vertex
            std::vector<uint16_t> named;
            std::vector<double> fid;
            if (!s.ref.empty() && p.contains("extensions") && p["extensions"].contains("EXT_mesh_features")) {
                const json& id = p["extensions"]["EXT_mesh_features"]["featureIds"][0];
                const std::string attribute = "_FEATURE_ID_" + std::to_string(id.value("attribute", 0));
                if (id.contains("attribute") && p["attributes"].contains(attribute)) {
                    fid = g.numbers(p["attributes"][attribute], 1);
                    for (const std::string& r : g.strings(id.value("propertyTable", -1), s.ref)) named.push_back(nameOf(r));
                }
            }
            for (const Mat& i : at) {
                std::vector<Vec3> v(pos.size() / 3);
                for (size_t k = 0; k < v.size(); ++k) v[k] = moved(i, pos[3 * k], pos[3 * k + 1], pos[3 * k + 2]);
                for (size_t k = 0; k + 2 < idx.size(); k += 3) {
                    const size_t c[3] = {size_t(idx[k]), size_t(idx[k + 1]), size_t(idx[k + 2])};
                    if (c[0] >= v.size() || c[1] >= v.size() || c[2] >= v.size()) throw std::runtime_error("an index passes the end of the vertices");
                    const Vec3 mid = (v[c[0]] + v[c[1]] + v[c[2]]) * (1.0 / 3);
                    if (!f.owns(mid)) continue;
                    if (leaves) {
                        for (const Vec3& q : {mid, v[c[0]], v[c[1]], v[c[2]]}) {
                            auto [it, fresh] = columns.try_emplace({int(std::floor(q[0])), int(std::floor(q[1]))}, std::array<float, 2>{float(q[2]), float(q[2])});
                            it->second = {std::min(it->second[0], float(q[2])), std::max(it->second[1], float(q[2]))};
                        }
                        continue;
                    }
                    Triangle t;
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b) t.p[a][b] = float(v[c[a]][b]);
                    t.surface = surface;
                    if (!fid.empty() && size_t(fid[c[0]]) < named.size()) t.object = named[size_t(fid[c[0]])];
                    tris.push_back(t);
                }
            }
        }
    };
    for (const json& r : doc["scenes"][doc.value("scene", 0)]["nodes"]) visit(r.get<int>(), toLocal);
    if (s.ledges) dropLedges(tris);
    if (s.role != kCrowns) simplify(tris, s.error);
    out.triangles.insert(out.triangles.end(), tris.begin(), tris.end());
    for (const auto& [c, z] : columns) {
        if (z[1] - z[0] < 0.3f) continue;  // a single leaf
        Foliage l;
        l.x = float(c.first) + 0.5f; l.y = float(c.second) + 0.5f;
        l.base = l.bottom = z[0]; l.top = z[1];
        l.radius = 0.5f;
        l.shape = Foliage::kColumn;
        out.foliage.push_back(l);
    }
}

}  // namespace

int runQuery(const QueryOptions& o) {
    Timer timer;
    const fs::path in = fs::absolute(o.in.empty() ? o.out : o.in), out = fs::absolute(o.out) / "query";
    fs::remove_all(out);
    std::vector<Source> sources;
    const std::vector<Layer> layers = answeringLayers();  // (the collectors point into it)
    for (const Layer& l : layers)
        if (fs::exists(in / l.name / "tileset.json")) Collector(l, sources).tileset(in / l.name / "tileset.json", kIdentity);
    if (sources.empty()) throw std::runtime_error("no layers to read in " + in.string());

    std::map<TileId, std::vector<size_t>> over;
    for (size_t i = 0; i < sources.size(); ++i) {
        const Region& r = sources[i].region;
        for (const TileId& t : tilesCovering(kLevel, {r.w / kDeg, r.s / kDeg, r.e / kDeg, r.n / kDeg})) over[t].push_back(i);
    }
    const std::vector<std::pair<TileId, std::vector<size_t>>> tiles(over.begin(), over.end());
    const unsigned threads = o.threads ? o.threads : defaultThreads();
    Surfaces surfaces;
    numberSurfaces(sources, threads, surfaces);
    json rows = json::array();
    std::mutex m;
    std::string error;
    size_t bytes = 0, triangles = 0, foliage = 0;
    Progress prog("query tiles", tiles.size());
    parallelFor(tiles.size(), threads, [&](size_t i, unsigned) {
        try {
            const auto& [id, list] = tiles[i];
            TileFrame f{id, tileRect(id), {}};
            // the frame lies at the lowest height of what is in it, rounded
            double h = 1e9;
            for (size_t s : list) h = std::min(h, sources[s].region.lo);
            const Vec3 origin{(f.rect.west + f.rect.east) / 2, (f.rect.south + f.rect.north) / 2, std::floor(h)};
            f.enu = enuFrame(origin[0], origin[1], origin[2]);
            TileData t;
            for (size_t s : list) {
                try {
                    read(sources[s], f, surfaces, t);
                } catch (const std::exception& e) {
                    throw std::runtime_error(sources[s].file.string() + ": " + e.what());
                }
            }
            if (!t.triangles.empty() || !t.foliage.empty()) {
                const Packed p = pack(t, origin);
                writeFile(out / (id.path() + ".bin"), p.bytes);
                std::lock_guard lk(m);
                rows.push_back({id.x, id.y, origin[2], p.lo[0], p.lo[1], p.lo[2], p.hi[0], p.hi[1], p.hi[2], p.bytes.size()});
                bytes += p.bytes.size();
                triangles += t.triangles.size();
                foliage += t.foliage.size();
            }
        } catch (const std::exception& e) {
            std::lock_guard lk(m);
            error = e.what();
        }
        prog.tick();
    });
    if (!error.empty()) throw std::runtime_error("query: " + error);
    std::sort(rows.begin(), rows.end());
    json index = {{"format", "terrain-query"}, {"version", kQueryVersion}, {"level", kLevel}, {"surfaces", surfaces.rows()}, {"tiles", rows}};
    if (fs::exists(in / "landcover_classes.json")) {
        const json doc = readJsonFile(in / "landcover_classes.json");
        for (const json& c : doc.value("classes", json::array()))
            index["landcover"].push_back({{"id", c.at("id")}, {"name", c.at("name")}, {"material", c.value("material", materials::idForLandcoverClass(c.at("name")))}});
    }
    writeJson(out / "index.json", index);
    std::printf("query: %zu tiles, %zu triangles, %zu pieces of foliage, %.1f MB, %.1fs\n", rows.size(), triangles, foliage, bytes / 1e6, timer.seconds());
    return 0;
}

}  // namespace st
