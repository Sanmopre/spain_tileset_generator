#include "gltf.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace st {

GltfBuilder::GltfBuilder() {
    doc_ = {{"asset", {{"version", "2.0"}, {"generator", "spain-tiler 0.1.0"}}},
            {"scene", 0},
            {"scenes", json::array({json{{"nodes", json::array()}}})}};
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

int GltfBuilder::addVec3(const std::vector<float>& xyz, bool withBounds, std::optional<int> target) {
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
        mn = lo;
        mx = hi;
    }
    return addAccessor(addBufferView(xyz.data(), xyz.size() * 4, target), gl::FLOAT, n, "VEC3", mn, mx);
}

int GltfBuilder::addVec2(const std::vector<float>& xy) {
    return addAccessor(addBufferView(xy.data(), xy.size() * 4, gl::ARRAY_BUFFER), gl::FLOAT, xy.size() / 2, "VEC2");
}
int GltfBuilder::addVec4(const std::vector<float>& v) {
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
int GltfBuilder::addExternalBufferView(int buffer, size_t byteOffset, size_t byteLength, std::optional<int> target) {
    json bv = {{"buffer", buffer}, {"byteOffset", byteOffset}, {"byteLength", byteLength}};
    if (target) bv["target"] = *target;
    return push("bufferViews", bv);
}
int GltfBuilder::addImageUri(const std::string& uri) { return push("images", {{"uri", uri}}); }
int GltfBuilder::addSampler(int mag, int min, int wrapS, int wrapT) {
    return push("samplers", {{"magFilter", mag}, {"minFilter", min}, {"wrapS", wrapS}, {"wrapT", wrapT}});
}
int GltfBuilder::addTexture(int image, int sampler) { return push("textures", {{"source", image}, {"sampler", sampler}}); }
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

std::vector<uint8_t> GltfBuilder::toGlb() {
    // Buffer 0 is the BIN chunk; it must exist (and be non-empty) when external buffers follow it.
    if (bin_.empty() && !external_.empty()) bin_.assign(4, 0);
    while (bin_.size() % 4) bin_.push_back(0);
    doc_["buffers"] = json::array();
    if (!bin_.empty()) doc_["buffers"].push_back({{"byteLength", bin_.size()}});
    for (auto& b : external_) doc_["buffers"].push_back(b);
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
