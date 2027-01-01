// Procedural object layers (power, rail, barriers, greenhouses, energy): meshes built in workspace coordinates
// (workspace CRS x, y and ellipsoidal height), one primitive per physical material (materials.hpp), vertex colours, a
// feature id per vertex and a property table per tile; content tiles at one level, each under a contentless parent
// whose geometric error sets the view distance, grouped by spatialTree.
#pragma once
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "common.hpp"
#include "gltf.hpp"
#include "lights.hpp"
#include "models.hpp"
#include "workspace.hpp"

namespace st::obj {

using Pt = std::array<double, 2>;
using V3 = std::array<double, 3>;
using Rgb = std::array<float, 3>;

inline V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline V3 mul(const V3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
inline V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3 unit(const V3& a);

// One material's geometry.
struct Part {
    std::vector<V3> pos, nrm;
    std::vector<Rgb> col;
    std::vector<float> fid;
    std::vector<uint32_t> idx;
    std::vector<Pt> uv;  // metres along the picture (v runs down it); written for materials with a texture
};

// A copy of one of LayerSpec::models: its place, rotation (quaternion x, y, z, w; axes east, north, up) and scale.
struct Placed {
    V3 p;
    std::array<double, 4> q;
    V3 scale;
    float fid;
};

// A copy of a model of LayerSpec::library: where its origin, right (x), up (y) and front (z) go (workspace axes, unit), its scale
// along those.
struct FromLibrary {
    std::string model;
    V3 p, x, y, z;
    std::array<float, 3> scale;
};

class Mesh {
public:
    float feature = 0;  // feature id given to the vertices added from now on
    Mesh* close = nullptr;  // where the smallest parts of a detail mesh go (LayerSpec::closeError); none: into the mesh itself
    bool farAway = false;   // the mesh of LayerSpec::farLevel: fine lines are drawn wider there, or they would vanish
    std::map<int, std::vector<Placed>> placed;  // model index (LayerSpec::models) -> copies

    std::vector<std::array<double, 3>>* columns = nullptr;  // where the columns of bridge piers go down: x, y, radius (structures::pier)
    std::vector<FromLibrary> library;  // models with levels of detail of their own (LayerSpec::library)
    // Upright, its front towards a horizontal direction.
    void model(const std::string& name, const V3& p, const Pt& front, const std::array<float, 3>& scale = {1, 1, 1});
    // Its up axis along `up`, its front as near to `front` as that allows.
    void modelAlong(const std::string& name, const V3& p, const V3& up, const V3& front, const std::array<float, 3>& scale = {1, 1, 1});

    Part& part(const std::string& material) { return parts_[material]; }
    const std::map<std::string, Part>& parts() const { return parts_; }
    bool empty() const;  // neither shapes nor copies in `placed`
    size_t triangles() const;

    // (texture coordinates: the position seen along the main axis of the normal)
    uint32_t vert(Part& p, const V3& x, const V3& n, const Rgb& c);
    uint32_t vert(Part& p, const V3& x, const V3& n, const Rgb& c, const Pt& uv);
    void tri(const std::string& mat, const V3& a, const V3& b, const V3& c, const Rgb& col);  // flat, CCW from outside
    void quad(const std::string& mat, const V3& a, const V3& b, const V3& c, const V3& d, const Rgb& col);  // flat
    // Square-section bar from a to b, half thickness ta at a and tb at b (sides only).
    void beam(const std::string& mat, const V3& a, const V3& b, double ta, double tb, const Rgb& c);
    // Tube with `sides` faces along a polyline, smooth normals.
    // `own`: texture coordinates of each point of the line, for a material that moves (materials "...#wire").
    void tube(const std::string& mat, const std::vector<V3>& line, double r, const Rgb& c, int sides = 3, const std::vector<Pt>* own = nullptr);
    // What smokes or steams (materials "...#smoke", "...#steam"): a small disc from which clients draw the plume, `radius` m wide where
    // it begins, `above` m over the disc (docs/guide/moving.md).
    void flue(const std::string& mat, const V3& p, double size, double radius, double above, const Rgb& c);
    // Tapered round column from a (radius ra) to b (radius rb), smooth sides, optional top cap.
    void column(const std::string& mat, const V3& a, const V3& b, double ra, double rb, const Rgb& c, int sides = 8,
                bool cap = true);
    // Box: bottom centre o, horizontal unit axis ax (length direction), half length hl, half width hw, height h.
    // Bottom face left out unless `bottom`.
    void box(const std::string& mat, const V3& o, const Pt& ax, double hl, double hw, double h, const Rgb& c,
             bool bottom = false);
    // Vertical wall strip along a polyline: bottom heights z0[i], top z1[i], half thickness t (both faces and the top).
    // `along`: metres along the line at its start, for pictures that run with it (NaN: as seen along the main axis).
    void wall(const std::string& mat, const std::vector<Pt>& line, const std::vector<double>& z0,
              const std::vector<double>& z1, double t, const Rgb& c, double along = NAN);

    // Adds the shapes of `m`, whose materials get `suffix` at the end of their names.
    void take(const Mesh& m, const std::string& suffix);

private:
    std::map<std::string, Part> parts_;
};

// glTF material for a catalogue id, or for a kind of it with pictures of its own ("painted_metal#tank"): vertex-coloured
// PBR (white base), with the id in extras.surface_material.
json gltfMaterial(const std::string& name);
std::string motionOf(const std::string& name);
// What floats on the sea and rises and falls with the tide: any material with this at the end of its name, its pictures as without it.
// "...#gangway": one end on land; TEXCOORD_0.x says how much of the tide each vertex follows.
inline const std::string kAfloat = "#afloat", kGangway = "#gangway";

// Tiling pictures of a material: files relative to LayerSpec::textureDir, metres covered by one copy.
struct Texture {
    std::string file, normalFile;
    double size = 2, roughness = 0.9;
};
// A small mesh that is repeated many times (EXT_mesh_gpu_instancing), around its own origin.
struct Model {
    std::string name, material;
    Part part;
};

// A layer: items (pieces of geometry, each in one tile by its anchor) grouped into property-table rows (features).
struct LayerSpec {
    std::string layer;   // folder and tileset extras.layer
    std::string schemaId, className, label;
    json classProps;     // EXT_structural_metadata class properties
    int contentLevel = 15;
    int farLevel = 0;    // beyond detailError the first meshes of all tiles in one of this level are drawn as one (0: tile by tile)
    double viewError = 80;
    unsigned threads = 0;
    size_t items = 0;
    std::function<Pt(size_t)> anchor;                 // item -> workspace CRS point that picks its tile
    std::function<int(size_t)> featureOf;             // item -> property table row key
    std::function<void(size_t, Mesh&)> emit;          // item -> geometry
    // Close up: a second mesh per tile, added to the first one when that one's error (detailError) becomes visible.
    std::function<void(size_t, Mesh&)> emitDetail;    // item -> geometry seen from nearby only (none: no such tiles)
    double detailError = 0;
    double closeError = 0;                            // with a detail mesh: what it puts into Mesh::close is added at this error (0: no such tiles)
    bool detailReplaces = false;                      // the second mesh stands in place of the first one, not beside it
    const models::Library* library = nullptr;         // what Mesh::model refers to
    fs::path textureDir;
    std::map<std::string, Texture> textures;          // material -> pictures (copied to <layer>/assets)
    std::map<std::string, json> materials;            // material -> its whole glTF material (lamps), in place of gltfMaterial's
    std::vector<Model> models;                        // what Mesh::placed refers to
    std::function<json(GltfBuilder&, const std::vector<int>& rows)> columns;  // row keys -> property table columns
    std::string motion;                               // how everything of the layer moves (extras.motion), or ""
    std::vector<lights::Lamp> lamps;                  // warning lights, in coarse tiles of their own (inside the AOI)
    json extras;                                      // tileset asset extras (layer, credits, counts)
};

struct LayerResult {
    size_t tiles = 0, triangles = 0;  // (with all copies of the library's models close up)
};
// Writes <out>/<layer>/{z}/{x}/{y}.glb and tileset.json (the folder is cleared first). No tiles: nothing written.
LayerResult writeLayer(const Workspace& ws, const fs::path& out, const LayerSpec& spec);

// Helpers for column building.
bool anyText(const std::vector<std::string>& v);

}  // namespace st::obj
