// Minimal glTF 2.0 / GLB writer with helpers for EXT_mesh_features + EXT_structural_metadata.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace st {

using json = nlohmann::json;

namespace gl {
constexpr int BYTE = 5120, UNSIGNED_BYTE = 5121, SHORT = 5122, UNSIGNED_SHORT = 5123, UNSIGNED_INT = 5125,
              FLOAT = 5126;
constexpr int ARRAY_BUFFER = 34962, ELEMENT_ARRAY_BUFFER = 34963;
constexpr int NEAREST = 9728, LINEAR = 9729, LINEAR_MIPMAP_LINEAR = 9987, CLAMP_TO_EDGE = 33071;
}  // namespace gl

class GltfBuilder {
public:
    GltfBuilder();

    json& doc() { return doc_; }

    int addBufferView(const void* data, size_t bytes, std::optional<int> target = std::nullopt,
                      std::optional<int> byteStride = std::nullopt);
    template <class T>
    int addBufferView(const std::vector<T>& v, std::optional<int> target = std::nullopt) {
        return addBufferView(v.data(), v.size() * sizeof(T), target);
    }
    int addAccessor(int bufferView, int componentType, size_t count, const std::string& type,
                    const json& min = nullptr, const json& max = nullptr, bool normalized = false);

    // Convenience: float VEC3 accessor with min/max (required for POSITION).
    int addVec3(const std::vector<float>& xyz, bool withBounds, std::optional<int> target = gl::ARRAY_BUFFER);
    int addVec2(const std::vector<float>& xy);
    int addVec4(const std::vector<float>& xyzw);
    int addScalarF(const std::vector<float>& v);
    int addIndices(const std::vector<uint32_t>& idx, uint32_t vertexCount);

    int addImage(const std::vector<uint8_t>& bytes, const std::string& mime);

    // External resources, shared between tiles (resolved relative to the .glb, like any glTF URI).
    int addExternalBuffer(const std::string& uri, size_t byteLength);  // returns the buffer index (>= 1)
    int addExternalBufferView(int buffer, size_t byteOffset, size_t byteLength, std::optional<int> target = std::nullopt);
    int addImageUri(const std::string& uri);
    int addSampler(int mag, int min, int wrapS = gl::CLAMP_TO_EDGE, int wrapT = gl::CLAMP_TO_EDGE);
    int addTexture(int image, int sampler);
    int addMaterial(const json& m);
    int addMesh(const json& m);
    int addNode(const json& n);

    void useExtension(const std::string& name, bool required = false);

    // ---- EXT_structural_metadata property table columns -------------------------------
    json stringColumn(const std::vector<std::string>& values);
    json floatColumn(const std::vector<float>& values);
    json uint8Column(const std::vector<uint8_t>& values);
    json int64Column(const std::vector<int64_t>& values);
    json boolColumn(const std::vector<bool>& values);

    std::vector<uint8_t> toGlb();

private:
    json doc_;
    std::vector<uint8_t> bin_;
    json external_ = json::array();  // buffers after the GLB BIN chunk
    int push(const char* array, const json& j);
};

}  // namespace st
