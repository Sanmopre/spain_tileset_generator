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

// Process-wide output switches (set once from the command line, before any tile is written).
// meshopt: vertex and index buffer views are written with EXT_meshopt_compression (lossless, required extension).
// ktx2: layers that bake their own imagery write it as KTX2 / Basis Universal (KHR_texture_basisu, required).
struct Compression {
    static inline bool meshopt = false;
    static inline bool ktx2 = false;
};

// Per-vertex TANGENT (xyzw) for a normal-mapped triangle list: xyz along +u, w the handedness that makes
// cross(normal, tangent) * w point to image up (-v), the glTF / MikkTSpace convention for OpenGL-style normal maps.
std::vector<float> computeTangents(const std::vector<float>& pos, const std::vector<float>& nrm,
                                   const std::vector<float>& uv, const std::vector<uint32_t>& idx);

// A vertex attribute or index list encoded for EXT_meshopt_compression.
struct PackedView {
    std::vector<uint8_t> bytes;
    std::string mode;    // ATTRIBUTES or TRIANGLES
    std::string filter;  // empty, or EXPONENTIAL: floats rounded to a power of two
    int stride = 0;
    size_t count = 0;
    int componentType = 0;
    std::string type;
    json min = nullptr, max = nullptr;
};
struct PackedMesh {
    PackedView pos, nrm, uv, idx, fid;  // uv, fid: count 0 without texture coordinates or feature ids
    size_t bytes() const { return pos.bytes.size() + nrm.bytes.size() + uv.bytes.size() + idx.bytes.size() + fid.bytes.size(); }
};
// Rounds positions to 2^positionExp metres (normals to 1/128, texture coordinates to 1/4096), joins the vertices that
// have become equal and orders them for the GPU. The accessors stay plain floats for whoever reads them.
// fid: a feature id per vertex (EXT_mesh_features), kept as it is; vertices of two features are never joined.
PackedMesh packMesh(const std::vector<float>& pos, const std::vector<float>& nrm, const std::vector<float>& uv,
                    const std::vector<uint32_t>& idx, int positionExp, const std::vector<float>& fid = {});

// A float as the shortest number that reads back as the same float: 2.3974671 instead of 2.3974671363830566.
double brief(float v);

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
    // Linear colours, 0 to 1, as four bytes.
    int addColor(const std::vector<float>& rgb);
    int addVec3(const std::vector<float>& xyz, bool withBounds, std::optional<int> target = gl::ARRAY_BUFFER);
    int addVec2(const std::vector<float>& xy);
    int addVec4(const std::vector<float>& xyzw);
    int addScalarF(const std::vector<float>& v);
    int addIndices(const std::vector<uint32_t>& idx, uint32_t vertexCount);

    int addImage(const std::vector<uint8_t>& bytes, const std::string& mime);

    // External resources, shared between tiles (resolved relative to the .glb, like any glTF URI).
    int addExternalBuffer(const std::string& uri, size_t byteLength);  // returns the buffer index (>= 1)
    int addExternalBufferView(int buffer, size_t byteOffset, size_t byteLength, std::optional<int> target = std::nullopt, size_t stride = 0);
    // The accessor of a part of an external view that others share.
    void offset(int accessor, size_t byteOffset) { doc_["accessors"][accessor]["byteOffset"] = byteOffset; }
    int addPacked(const PackedView& v);                                      // -> accessor; the data goes into this file
    int addPacked(const PackedView& v, int externalBuffer, size_t byteOffset);  // the data lies in an external buffer
    int addImageUri(const std::string& uri);
    int addSampler(int mag, int min, int wrapS = gl::CLAMP_TO_EDGE, int wrapT = gl::CLAMP_TO_EDGE);
    int addTexture(int image, int sampler);
    int addTextureBasisu(int ktx2Image, int sampler);  // KHR_texture_basisu (marks the extension required)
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
    std::vector<std::pair<int, std::vector<uint8_t>>> packed_;  // view -> encoded data that goes into the BIN chunk
    int addPackedView(const PackedView& v, int buffer, size_t byteOffset);
    size_t fallbackBytes_ = 0;       // EXT_meshopt_compression fallback buffer (last buffer, no data)
    int push(const char* array, const json& j);
    void compressMeshopt();
};

}  // namespace st
