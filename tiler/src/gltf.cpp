#include "gltf.hpp"

#include "common.hpp"
#include "materials.hpp"

#include <charconv>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include <meshoptimizer.h>

namespace st {

GltfBuilder::GltfBuilder() {
    doc_ = {{"asset", {{"version", "2.0"}, {"generator", generatorName()}}},
            {"scene", 0},
            {"scenes", json::array({json{{"nodes", json::array()}}})}};
}

double brief(float v) {
    char s[32];
    const auto r = std::to_chars(s, s + sizeof s - 1, v);
    *r.ptr = 0;
    return std::strtod(s, nullptr);
}

int GltfBuilder::push(const char* array, const json& j) {
    if (!doc_.contains(array)) doc_[array] = json::array();
    doc_[array].push_back(j);
    return int(doc_[array].size()) - 1;
}

int GltfBuilder::addBufferView(const void* data, size_t bytes, std::optional<int> target,
                               std::optional<int> byteStride) {
    // 8-byte alignment satisfies glTF accessors and EXT_structural_metadata buffer views
    while (bin_.size() % 8) bin_.push_back(0);
    const size_t off = bin_.size();
    bin_.resize(off + bytes);
    if (bytes) std::memcpy(bin_.data() + off, data, bytes);
    json bv = {{"buffer", 0}, {"byteOffset", off}, {"byteLength", bytes}};
    if (target) bv["target"] = *target;
    if (byteStride) bv["byteStride"] = *byteStride;
    return push("bufferViews", bv);
}

int GltfBuilder::addAccessor(int bufferView, int componentType, size_t count, const std::string& type,
                             const json& min, const json& max, bool normalized) {
    json a = {{"bufferView", bufferView}, {"componentType", componentType}, {"count", count}, {"type", type}};
    if (!min.is_null()) a["min"] = min;
    if (!max.is_null()) a["max"] = max;
    if (normalized) a["normalized"] = true;
    return push("accessors", a);
}

int GltfBuilder::addColor(const std::vector<float>& rgb) {
    std::vector<uint8_t> c;
    c.reserve(rgb.size() / 3 * 4);
    for (size_t i = 0; i + 2 < rgb.size(); i += 3) {
        for (size_t k = 0; k < 3; ++k) c.push_back(uint8_t(std::lround(std::clamp(rgb[i + k], 0.0f, 1.0f) * 255)));
        c.push_back(255);
    }
    return addAccessor(addBufferView(c.data(), c.size(), gl::ARRAY_BUFFER), gl::UNSIGNED_BYTE, c.size() / 4, "VEC4", nullptr, nullptr, true);
}

namespace {
// Fewer digits than anyone can see, where the views are packed: then they pack to a third.
std::vector<float> rounded(const std::vector<float>& v, float parts) {
    if (!Compression::meshopt) return v;
    std::vector<float> o(v.size());
    for (size_t i = 0; i < v.size(); ++i) o[i] = std::abs(v[i]) < 8192 ? std::round(v[i] * parts) / parts + 0.0f : v[i];
    return o;
}
}  // namespace

int GltfBuilder::addVec3(const std::vector<float>& given, bool withBounds, std::optional<int> target) {
    const std::vector<float> xyz = rounded(given, withBounds ? 2048.f : 512.f);  // positions (m) or directions
    const size_t n = xyz.size() / 3;
    json mn = nullptr, mx = nullptr;
    if (withBounds && n) {
        std::array<float, 3> lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                std::numeric_limits<float>::max()};
        std::array<float, 3> hi{-lo[0], -lo[1], -lo[2]};
        for (size_t i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], xyz[3 * i + k]);
                hi[k] = std::max(hi[k], xyz[3 * i + k]);
            }
        mn = {brief(lo[0]), brief(lo[1]), brief(lo[2])};
        mx = {brief(hi[0]), brief(hi[1]), brief(hi[2])};
    }
    return addAccessor(addBufferView(xyz.data(), xyz.size() * 4, target), gl::FLOAT, n, "VEC3", mn, mx);
}

std::vector<float> computeTangents(const std::vector<float>& pos, const std::vector<float>& nrm,
                                   const std::vector<float>& uv, const std::vector<uint32_t>& idx) {
    const size_t n = pos.size() / 3;
    std::vector<double> t(3 * n, 0.0), b(3 * n, 0.0);
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const uint32_t v[3] = {idx[i], idx[i + 1], idx[i + 2]};
        double e1[3], e2[3];
        for (int k = 0; k < 3; ++k) {
            e1[k] = double(pos[3 * v[1] + k]) - pos[3 * v[0] + k];
            e2[k] = double(pos[3 * v[2] + k]) - pos[3 * v[0] + k];
        }
        const double du1 = double(uv[2 * v[1]]) - uv[2 * v[0]], dv1 = double(uv[2 * v[1] + 1]) - uv[2 * v[0] + 1];
        const double du2 = double(uv[2 * v[2]]) - uv[2 * v[0]], dv2 = double(uv[2 * v[2] + 1]) - uv[2 * v[0] + 1];
        const double det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-12) continue;
        const double r = 1.0 / det;  // area weighting comes with the unnormalised edges
        for (int k = 0; k < 3; ++k) {
            const double tk = (e1[k] * dv2 - e2[k] * dv1) * r, bk = (e2[k] * du1 - e1[k] * du2) * r;
            for (uint32_t vi : v) {
                t[3 * vi + k] += tk;
                b[3 * vi + k] += bk;
            }
        }
    }
    std::vector<float> out(4 * n);
    for (size_t i = 0; i < n; ++i) {
        const double N[3] = {nrm[3 * i], nrm[3 * i + 1], nrm[3 * i + 2]};
        double T[3] = {t[3 * i], t[3 * i + 1], t[3 * i + 2]};
        const double nt = N[0] * T[0] + N[1] * T[1] + N[2] * T[2];
        for (int k = 0; k < 3; ++k) T[k] -= N[k] * nt;  // Gram-Schmidt
        double len = std::sqrt(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]);
        if (len < 1e-9) {  // degenerate UVs: any vector perpendicular to the normal
            const double a[3] = {std::abs(N[0]) < 0.9 ? 1.0 : 0.0, std::abs(N[0]) < 0.9 ? 0.0 : 1.0, 0.0};
            const double d = a[0] * N[0] + a[1] * N[1];
            for (int k = 0; k < 3; ++k) T[k] = a[k] - N[k] * d;
            len = std::sqrt(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]);
        }
        for (int k = 0; k < 3; ++k) T[k] /= len;
        const double C[3] = {N[1] * T[2] - N[2] * T[1], N[2] * T[0] - N[0] * T[2], N[0] * T[1] - N[1] * T[0]};
        // b runs along +v (image down); the normal map's +y is image up
        const double up = -(C[0] * b[3 * i] + C[1] * b[3 * i + 1] + C[2] * b[3 * i + 2]);
        out[4 * i] = float(T[0]);
        out[4 * i + 1] = float(T[1]);
        out[4 * i + 2] = float(T[2]);
        out[4 * i + 3] = up < 0 ? -1.f : 1.f;
    }
    return out;
}

int GltfBuilder::addVec2(const std::vector<float>& given) {
    const std::vector<float> xy = rounded(given, 8192.f);
    return addAccessor(addBufferView(xy.data(), xy.size() * 4, gl::ARRAY_BUFFER), gl::FLOAT, xy.size() / 2, "VEC2");
}
int GltfBuilder::addVec4(const std::vector<float>& given) {
    const std::vector<float> v = rounded(given, 512.f);
    return addAccessor(addBufferView(v.data(), v.size() * 4, gl::ARRAY_BUFFER), gl::FLOAT, v.size() / 4, "VEC4");
}
int GltfBuilder::addScalarF(const std::vector<float>& v) {
    return addAccessor(addBufferView(v.data(), v.size() * 4, gl::ARRAY_BUFFER), gl::FLOAT, v.size(), "SCALAR");
}

int GltfBuilder::addIndices(const std::vector<uint32_t>& idx, uint32_t vertexCount) {
    if (vertexCount <= 65535) {
        std::vector<uint16_t> s(idx.begin(), idx.end());
        return addAccessor(addBufferView(s.data(), s.size() * 2, gl::ELEMENT_ARRAY_BUFFER), gl::UNSIGNED_SHORT,
                           s.size(), "SCALAR");
    }
    return addAccessor(addBufferView(idx.data(), idx.size() * 4, gl::ELEMENT_ARRAY_BUFFER), gl::UNSIGNED_INT,
                       idx.size(), "SCALAR");
}

int GltfBuilder::addImage(const std::vector<uint8_t>& bytes, const std::string& mime) {
    return push("images", {{"bufferView", addBufferView(bytes.data(), bytes.size())}, {"mimeType", mime}});
}
int GltfBuilder::addExternalBuffer(const std::string& uri, size_t byteLength) {
    external_.push_back({{"uri", uri}, {"byteLength", byteLength}});
    return int(external_.size());  // buffer 0 is the GLB BIN chunk
}
int GltfBuilder::addExternalBufferView(int buffer, size_t byteOffset, size_t byteLength, std::optional<int> target, size_t stride) {
    json bv = {{"buffer", buffer}, {"byteOffset", byteOffset}, {"byteLength", byteLength}};
    if (target) bv["target"] = *target;
    if (stride) bv["byteStride"] = stride;
    return push("bufferViews", bv);
}
int GltfBuilder::addPackedView(const PackedView& v, int buffer, size_t byteOffset) {
    json ext = {{"buffer", buffer}, {"byteOffset", byteOffset}, {"byteLength", v.bytes.size()}, {"byteStride", v.stride}, {"count", v.count}, {"mode", v.mode}};
    if (!v.filter.empty()) ext["filter"] = v.filter;
    fallbackBytes_ += (8 - fallbackBytes_ % 8) % 8;
    const size_t raw = v.count * size_t(v.stride);
    json bv = {{"buffer", -1}, {"byteOffset", fallbackBytes_}, {"byteLength", raw}, {"extensions", {{"EXT_meshopt_compression", ext}}},
               {"target", v.mode == "ATTRIBUTES" ? gl::ARRAY_BUFFER : gl::ELEMENT_ARRAY_BUFFER}};
    if (v.mode == "ATTRIBUTES") bv["byteStride"] = v.stride;
    fallbackBytes_ += raw;
    useExtension("EXT_meshopt_compression", true);
    return push("bufferViews", bv);
}
int GltfBuilder::addPacked(const PackedView& v) {
    const int view = addPackedView(v, 0, 0);  // (placed in toGlb)
    packed_.emplace_back(view, v.bytes);
    return addAccessor(view, v.componentType, v.count, v.type, v.min, v.max);
}
int GltfBuilder::addPacked(const PackedView& v, int externalBuffer, size_t byteOffset) {
    return addAccessor(addPackedView(v, externalBuffer, byteOffset), v.componentType, v.count, v.type, v.min, v.max);
}
int GltfBuilder::addImageUri(const std::string& uri) { return push("images", {{"uri", uri}}); }
int GltfBuilder::addSampler(int mag, int min, int wrapS, int wrapT) {
    return push("samplers", {{"magFilter", mag}, {"minFilter", min}, {"wrapS", wrapS}, {"wrapT", wrapT}});
}
int GltfBuilder::addTexture(int image, int sampler) { return push("textures", {{"source", image}, {"sampler", sampler}}); }
int GltfBuilder::addTextureBasisu(int image, int sampler) {
    useExtension("KHR_texture_basisu", true);
    return push("textures", {{"sampler", sampler}, {"extensions", {{"KHR_texture_basisu", {{"source", image}}}}}});
}
int GltfBuilder::addMaterial(const json& m) { return push("materials", m); }
int GltfBuilder::addMesh(const json& m) { return push("meshes", m); }
int GltfBuilder::addNode(const json& n) {
    const int i = push("nodes", n);
    doc_["scenes"][0]["nodes"].push_back(i);
    return i;
}

void GltfBuilder::useExtension(const std::string& name, bool required) {
    auto add = [&](const char* key) {
        if (!doc_.contains(key)) doc_[key] = json::array();
        if (std::find(doc_[key].begin(), doc_[key].end(), name) == doc_[key].end()) doc_[key].push_back(name);
    };
    add("extensionsUsed");
    if (required) add("extensionsRequired");
}

json GltfBuilder::stringColumn(const std::vector<std::string>& values) {
    std::vector<uint8_t> bytes;
    std::vector<uint32_t> offsets{0};
    for (auto& s : values) {
        bytes.insert(bytes.end(), s.begin(), s.end());
        offsets.push_back(uint32_t(bytes.size()));
    }
    // all strings empty: glTF forbids a 0-byte buffer view and EXT_structural_metadata a values view longer than the
    // last offset, so there is no valid column; null drops the property from its table in toGlb (none is required)
    if (bytes.empty()) return nullptr;
    const int v = addBufferView(bytes.data(), bytes.size());
    const int o = addBufferView(offsets.data(), offsets.size() * 4);
    return {{"values", v}, {"stringOffsets", o}};
}
json GltfBuilder::floatColumn(const std::vector<float>& values) {
    return {{"values", addBufferView(values.data(), values.size() * 4)}};
}
json GltfBuilder::uint8Column(const std::vector<uint8_t>& values) {
    return {{"values", addBufferView(values.data(), values.size())}};
}
json GltfBuilder::int64Column(const std::vector<int64_t>& values) {
    return {{"values", addBufferView(values.data(), values.size() * 8)}};
}
json GltfBuilder::boolColumn(const std::vector<bool>& values) {
    std::vector<uint8_t> bits((values.size() + 7) / 8, 0);
    for (size_t i = 0; i < values.size(); ++i)
        if (values[i]) bits[i / 8] |= uint8_t(1u << (i % 8));
    return {{"values", addBufferView(bits.data(), bits.size())}};
}

PackedMesh packMesh(const std::vector<float>& pos, const std::vector<float>& nrm, const std::vector<float>& uv,
                    const std::vector<uint32_t>& idx, int positionExp, const std::vector<float>& fid) {
    // EXPONENTIAL filter: 8 bits of exponent, 24 of mantissa. With one exponent for all, neighbours differ in few bits.
    auto rounded = [](const std::vector<float>& v, int exp) {
        std::vector<int32_t> o(v.size());
        for (size_t i = 0; i < v.size(); ++i) {
            const long m = std::clamp(std::lround(std::ldexp(double(v[i]), -exp)), -8388608L, 8388607L);
            o[i] = int32_t((uint32_t(exp) << 24) | (uint32_t(m) & 0xFFFFFFu));
        }
        return o;
    };
    const size_t n = pos.size() / 3;
    std::vector<int32_t> p = rounded(pos, positionExp), q = rounded(nrm, -7), t = rounded(uv, -12), f = rounded(fid, 0);
    std::vector<meshopt_Stream> streams{{p.data(), 12, 12}, {q.data(), 12, 12}};
    if (!t.empty()) streams.push_back({t.data(), 8, 8});
    if (!f.empty()) streams.push_back({f.data(), 4, 4});
    std::vector<unsigned> remap(n);
    size_t unique = meshopt_generateVertexRemapMulti(remap.data(), idx.data(), idx.size(), n, streams.data(), streams.size());
    std::vector<uint32_t> order(idx.size());
    meshopt_remapIndexBuffer(order.data(), idx.data(), idx.size(), remap.data());
    auto moved = [&](std::vector<int32_t>& v, size_t stride, size_t from, size_t to) {
        if (v.empty()) return;
        std::vector<int32_t> o(to * stride / 4);
        meshopt_remapVertexBuffer(o.data(), v.data(), from, stride, remap.data());
        v = std::move(o);
    };
    moved(p, 12, n, unique); moved(q, 12, n, unique); moved(t, 8, n, unique); moved(f, 4, n, unique);
    meshopt_optimizeVertexCacheStrip(order.data(), order.data(), order.size(), unique);  // (strips pack best)
    remap.resize(unique);
    meshopt_optimizeVertexFetchRemap(remap.data(), order.data(), order.size(), unique);
    meshopt_remapIndexBuffer(order.data(), order.data(), order.size(), remap.data());
    moved(p, 12, unique, unique); moved(q, 12, unique, unique); moved(t, 8, unique, unique); moved(f, 4, unique, unique);

    meshopt_encodeVertexVersion(0);
    meshopt_encodeIndexVersion(1);
    PackedMesh out;
    auto attribute = [&](PackedView& v, const std::vector<int32_t>& data, int components) {
        v.mode = "ATTRIBUTES";
        v.filter = "EXPONENTIAL";
        v.stride = 4 * components;
        v.count = data.size() / components;
        v.componentType = gl::FLOAT;
        v.type = components == 3 ? "VEC3" : components == 2 ? "VEC2" : "SCALAR";
        v.bytes.resize(meshopt_encodeVertexBufferBound(v.count, v.stride));
        v.bytes.resize(meshopt_encodeVertexBuffer(v.bytes.data(), v.bytes.size(), data.data(), v.count, v.stride));
    };
    attribute(out.pos, p, 3);
    attribute(out.nrm, q, 3);
    if (!t.empty()) attribute(out.uv, t, 2);
    if (!f.empty()) attribute(out.fid, f, 1);
    std::array<int32_t, 3> lo{8388607, 8388607, 8388607}, hi{-8388608, -8388608, -8388608};
    for (size_t i = 0; i < p.size(); ++i) {
        const int32_t m = int32_t(uint32_t(p[i]) << 8) >> 8;
        lo[i % 3] = std::min(lo[i % 3], m);
        hi[i % 3] = std::max(hi[i % 3], m);
    }
    if (!p.empty()) {
        out.pos.min = json::array(); out.pos.max = json::array();
        for (int k = 0; k < 3; ++k) { out.pos.min.push_back(float(std::ldexp(lo[k], positionExp))); out.pos.max.push_back(float(std::ldexp(hi[k], positionExp))); }
    }
    PackedView& v = out.idx;
    v.mode = "TRIANGLES";
    v.stride = unique <= 65535 ? 2 : 4;
    v.count = order.size();
    v.componentType = v.stride == 2 ? gl::UNSIGNED_SHORT : gl::UNSIGNED_INT;
    v.type = "SCALAR";
    v.bytes.resize(meshopt_encodeIndexBufferBound(order.size(), unique));
    v.bytes.resize(meshopt_encodeIndexBuffer(v.bytes.data(), v.bytes.size(), order.data(), order.size()));
    return out;
}

// EXT_meshopt_compression: every vertex attribute view (element size a multiple of 4) and every index view is
// encoded into the BIN chunk; the views themselves move to a data-less fallback buffer. Lossless.
void GltfBuilder::compressMeshopt() {
    if (!doc_.contains("bufferViews") || !doc_.contains("accessors")) return;
    static const bool init = [] { meshopt_encodeVertexVersion(0); meshopt_encodeIndexVersion(1); return true; }();
    (void)init;
    auto& views = doc_["bufferViews"];
    struct Use { int stride = 0; size_t count = 0; int users = 0; bool indices = false, triangles = true; };
    std::vector<Use> use(views.size());
    auto compSize = [](int ct) { return ct == gl::FLOAT || ct == gl::UNSIGNED_INT ? 4 : ct == gl::SHORT || ct == gl::UNSIGNED_SHORT ? 2 : 1; };
    auto compCount = [](const std::string& t) { return t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : t == "MAT4" ? 16 : 0; };
    for (const auto& a : doc_["accessors"]) {
        if (!a.contains("bufferView") || a.value("byteOffset", 0) != 0) continue;
        Use& u = use[a["bufferView"].get<int>()];
        ++u.users;
        u.stride = compSize(a["componentType"].get<int>()) * compCount(a["type"].get<std::string>());
        u.count = a["count"].get<size_t>();
    }
    if (doc_.contains("meshes"))
        for (const auto& m : doc_["meshes"])
            for (const auto& p : m["primitives"])
                if (p.contains("indices")) {
                    const auto& a = doc_["accessors"][p["indices"].get<int>()];
                    if (!a.contains("bufferView")) continue;
                    Use& u = use[a["bufferView"].get<int>()];
                    u.indices = true;
                    if (p.value("mode", 4) != 4 || u.count % 3) u.triangles = false;
                }
    std::vector<uint8_t> bin;
    std::vector<uint8_t> fallback(fallbackBytes_);
    bool any = false;
    for (size_t i = 0; i < views.size(); ++i) {
        json& bv = views[i];
        if (bv["buffer"].get<int>() != 0) continue;
        const size_t off = bv["byteOffset"].get<size_t>(), len = bv["byteLength"].get<size_t>();
        const uint8_t* src = bin_.data() + off;
        const Use& u = use[i];
        const int target = bv.value("target", 0);
        std::vector<uint8_t> enc;
        std::string mode;
        if (u.users == 1 && u.count > 0 && !bv.contains("byteStride")) {
            if (target == gl::ELEMENT_ARRAY_BUFFER && u.indices && (u.stride == 2 || u.stride == 4) &&
                len == u.count * size_t(u.stride)) {
                std::vector<uint32_t> idx(u.count);
                uint32_t maxV = 0;
                for (size_t k = 0; k < u.count; ++k) {
                    if (u.stride == 2) { uint16_t v; std::memcpy(&v, src + 2 * k, 2); idx[k] = v; }
                    else std::memcpy(&idx[k], src + 4 * k, 4);
                    maxV = std::max(maxV, idx[k]);
                }
                if (u.triangles) {
                    enc.resize(meshopt_encodeIndexBufferBound(u.count, size_t(maxV) + 1));
                    enc.resize(meshopt_encodeIndexBuffer(enc.data(), enc.size(), idx.data(), u.count));
                    mode = "TRIANGLES";
                } else {
                    enc.resize(meshopt_encodeIndexSequenceBound(u.count, size_t(maxV) + 1));
                    enc.resize(meshopt_encodeIndexSequence(enc.data(), enc.size(), idx.data(), u.count));
                    mode = "INDICES";
                }
            } else if (target == gl::ARRAY_BUFFER && u.stride > 0 && u.stride % 4 == 0 && u.stride <= 256 &&
                       len == u.count * size_t(u.stride)) {
                enc.resize(meshopt_encodeVertexBufferBound(u.count, size_t(u.stride)));
                enc.resize(meshopt_encodeVertexBuffer(enc.data(), enc.size(), src, u.count, size_t(u.stride)));
                mode = "ATTRIBUTES";
            }
        }
        if (!mode.empty() && !enc.empty() && enc.size() < len) {
            while (bin.size() % 4) bin.push_back(0);
            while (fallback.size() % 8) fallback.push_back(0);
            json ext = {{"buffer", 0}, {"byteOffset", bin.size()}, {"byteLength", enc.size()},
                        {"byteStride", u.stride}, {"count", u.count}, {"mode", mode}};
            bin.insert(bin.end(), enc.begin(), enc.end());
            bv["buffer"] = -1;  // the fallback buffer, numbered below
            bv["byteOffset"] = fallback.size();
            fallback.resize(fallback.size() + len);
            bv["extensions"]["EXT_meshopt_compression"] = ext;
            any = true;
        } else {
            while (bin.size() % 8) bin.push_back(0);
            bv["byteOffset"] = bin.size();
            bin.insert(bin.end(), src, src + len);
        }
    }
    bin_ = std::move(bin);  // the views' offsets now point into it
    if (!any) return;
    fallbackBytes_ = fallback.size();
    useExtension("EXT_meshopt_compression", true);
}

std::vector<uint8_t> GltfBuilder::toGlb() {
    if (Compression::meshopt) compressMeshopt();
    for (auto& [view, bytes] : packed_) {
        while (bin_.size() % 4) bin_.push_back(0);
        doc_["bufferViews"][view]["extensions"]["EXT_meshopt_compression"]["byteOffset"] = bin_.size();
        bin_.insert(bin_.end(), bytes.begin(), bytes.end());
    }
    packed_.clear();
    // Buffer 0 is the BIN chunk; it must exist (and be non-empty) when external buffers follow it.
    if (bin_.empty() && !external_.empty()) bin_.assign(4, 0);
    while (bin_.size() % 4) bin_.push_back(0);
    if (fallbackBytes_)  // the views without data of their own point to the last buffer
        for (auto& bv : doc_["bufferViews"])
            if (bv["buffer"].get<int>() == -1) bv["buffer"] = 1 + int(external_.size());
    materials::annotate(doc_);  // every material says what it is made of (materials.hpp)
    // properties left without a column (stringColumn of only empty strings) are omitted from their tables
    if (doc_.contains("extensions") && doc_["extensions"].contains("EXT_structural_metadata")) {
        auto& meta = doc_["extensions"]["EXT_structural_metadata"];
        if (meta.contains("propertyTables"))
            for (auto& t : meta["propertyTables"]) {
                if (!t.contains("properties")) continue;
                auto& props = t["properties"];
                for (auto it = props.begin(); it != props.end();)
                    it = it->is_null() ? props.erase(it) : std::next(it);
            }
    }
    doc_["buffers"] = json::array();
    if (!bin_.empty()) doc_["buffers"].push_back({{"byteLength", bin_.size()}});
    for (auto& b : external_) doc_["buffers"].push_back(b);
    if (fallbackBytes_)
        doc_["buffers"].push_back({{"byteLength", fallbackBytes_}, {"extensions", {{"EXT_meshopt_compression", {{"fallback", true}}}}}});
    if (doc_["buffers"].empty()) doc_.erase("buffers");
    std::string js = doc_.dump();
    while (js.size() % 4) js.push_back(' ');
    const uint32_t total = 12 + 8 + uint32_t(js.size()) + (bin_.empty() ? 0 : 8 + uint32_t(bin_.size()));
    std::vector<uint8_t> out;
    out.reserve(total);
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i))); };
    u32(0x46546C67);  // "glTF"
    u32(2);
    u32(total);
    u32(uint32_t(js.size()));
    u32(0x4E4F534A);  // "JSON"
    out.insert(out.end(), js.begin(), js.end());
    if (!bin_.empty()) {
        u32(uint32_t(bin_.size()));
        u32(0x004E4942);  // "BIN\0"
        out.insert(out.end(), bin_.begin(), bin_.end());
    }
    return out;
}

}  // namespace st
