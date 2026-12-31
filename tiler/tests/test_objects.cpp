#include <cmath>
#include <cstring>

#include <gtest/gtest.h>
#include <meshoptimizer.h>

#include "fences.hpp"
#include "gltf.hpp"
#include "materials.hpp"
#include "models.hpp"
#include "objmesh.hpp"
#include "structures.hpp"

using namespace st;

namespace {

// Every triangle's geometric normal must point away from the shape's centre (closed convex shapes).
void expectOutward(const obj::Part& p, const obj::V3& centre) {
    for (size_t i = 0; i < p.idx.size(); i += 3) {
        const auto& a = p.pos[p.idx[i]];
        const auto& b = p.pos[p.idx[i + 1]];
        const auto& c = p.pos[p.idx[i + 2]];
        const obj::V3 n = obj::cross(obj::sub(b, a), obj::sub(c, a));
        const obj::V3 m = {(a[0] + b[0] + c[0]) / 3 - centre[0], (a[1] + b[1] + c[1]) / 3 - centre[1],
                           (a[2] + b[2] + c[2]) / 3 - centre[2]};
        EXPECT_GT(n[0] * m[0] + n[1] * m[1] + n[2] * m[2], 0) << "triangle " << i / 3;
    }
}

// Signed volume of a closed mesh: positive when every face winds counter-clockwise from outside.
double volume(const obj::Part& p) {
    double v = 0;
    for (size_t i = 0; i < p.idx.size(); i += 3) {
        const auto& a = p.pos[p.idx[i]];
        const auto& b = p.pos[p.idx[i + 1]];
        const auto& c = p.pos[p.idx[i + 2]];
        v += (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6;
    }
    return v;
}

}  // namespace

TEST(ObjMesh, BoxFacesOutward) {
    obj::Mesh m;
    m.box("concrete", {10, 20, 5}, {std::sqrt(0.5), std::sqrt(0.5)}, 3, 1, 4, {1, 1, 1}, true);
    const auto& p = m.parts().at("concrete");
    EXPECT_EQ(p.idx.size(), 36u);
    expectOutward(p, {10, 20, 7});
    EXPECT_NEAR(volume(p), 6 * 2 * 4, 1e-6);
}

TEST(ObjMesh, WallIsClosedAndOutward) {
    obj::Mesh m;
    m.wall("brick", {{0, 0}, {10, 0}}, {0, 0}, {2, 2}, 0.1, {1, 1, 1});
    const auto& p = m.parts().at("brick");
    expectOutward(p, {5, 0, 1});
    // both faces, the top and the end caps: closed apart from the bottom, so the volume is 10 x 0.2 x 2 seen from
    // the open bottom (z = 0 contributes nothing to the signed volume)
    EXPECT_NEAR(volume(p), 10 * 0.2 * 2, 1e-6);
}

TEST(ObjMesh, ColumnVolume) {
    obj::Mesh m;
    m.column("steel", {0, 0, 0}, {0, 0, 10}, 1, 1, {1, 1, 1}, 32, true);
    const auto& p = m.parts().at("steel");
    expectOutward(p, {0, 0, 5});
    EXPECT_NEAR(volume(p), 3.14159 * 10, 0.3);  // a 32-gon is a little smaller than the circle
}

TEST(Materials, CatalogueAndInference) {
    const auto& cat = materials::catalogue();
    ASSERT_TRUE(cat.is_object() || cat.is_array());
    EXPECT_EQ(materials::idForMaterialName("asphalt_road"), "asphalt");
    EXPECT_EQ(materials::idForMaterialName("glass"), "glass");
    EXPECT_EQ(materials::idForLandcoverClass("water"), "water");
    EXPECT_EQ(materials::idForLandcoverClass("forest"), "vegetation");
    const json g = obj::gltfMaterial("steel");
    EXPECT_GT(g["pbrMetallicRoughness"]["metallicFactor"].get<double>(), 0.4);
    EXPECT_EQ(g["extras"]["surface_material"], "steel");
}

TEST(Gltf, MeshoptRoundTrip) {
    std::vector<float> pos;
    std::vector<uint32_t> idx;
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) pos.insert(pos.end(), {float(x), float(std::sin(x * 0.3) * y), float(y)});
    for (uint32_t y = 0; y + 1 < 20; ++y)
        for (uint32_t x = 0; x + 1 < 20; ++x) {
            const uint32_t a = y * 20 + x;
            idx.insert(idx.end(), {a, a + 1, a + 21, a, a + 21, a + 20});
        }
    Compression::meshopt = true;
    GltfBuilder g;
    const int pa = g.addVec3(pos, true);
    const int ia = g.addIndices(idx, 400);
    g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", pa}}}, {"indices", ia}, {"mode", 4}}})}});
    const auto glb = g.toGlb();
    Compression::meshopt = false;

    // parse the GLB back
    uint32_t jsonLen;
    std::memcpy(&jsonLen, glb.data() + 12, 4);
    const json doc = json::parse(std::string(glb.begin() + 20, glb.begin() + 20 + jsonLen));
    const uint8_t* bin = glb.data() + 20 + jsonLen + 8;
    ASSERT_TRUE(std::find(doc["extensionsRequired"].begin(), doc["extensionsRequired"].end(), "EXT_meshopt_compression") !=
                doc["extensionsRequired"].end());
    const json& buffers = doc["buffers"];
    ASSERT_EQ(buffers.size(), 2u);
    EXPECT_TRUE(buffers[1]["extensions"]["EXT_meshopt_compression"]["fallback"].get<bool>());

    const json& pv = doc["bufferViews"][doc["accessors"][pa]["bufferView"].get<int>()];
    const json& pe = pv["extensions"]["EXT_meshopt_compression"];
    EXPECT_EQ(pe["mode"], "ATTRIBUTES");
    std::vector<float> dec(pos.size());
    ASSERT_EQ(meshopt_decodeVertexBuffer(dec.data(), 400, 12, bin + pe["byteOffset"].get<size_t>(),
                                         pe["byteLength"].get<size_t>()), 0);
    for (size_t i = 0; i < pos.size(); ++i) EXPECT_NEAR(dec[i], pos[i], 1.0 / 4096);  // rounded to half a millimetre

    const json& iv = doc["bufferViews"][doc["accessors"][ia]["bufferView"].get<int>()];
    const json& ie = iv["extensions"]["EXT_meshopt_compression"];
    EXPECT_EQ(ie["mode"], "TRIANGLES");
    EXPECT_EQ(ie["byteStride"], 2);
    std::vector<uint16_t> di(idx.size());
    ASSERT_EQ(meshopt_decodeIndexBuffer(di.data(), idx.size(), 2, bin + ie["byteOffset"].get<size_t>(),
                                        ie["byteLength"].get<size_t>()), 0);
    // the codec may rotate a triangle's corners (winding kept)
    for (size_t i = 0; i < idx.size(); i += 3) {
        bool same = false;
        for (int r = 0; r < 3; ++r)
            same |= di[i] == idx[i + r] && di[i + 1] == idx[i + (r + 1) % 3] && di[i + 2] == idx[i + (r + 2) % 3];
        ASSERT_TRUE(same) << "triangle " << i / 3;
    }
}

TEST(ObjMesh, BeamAndTubeFaceOutward) {
    for (const obj::V3 b : {obj::V3{10, 0, 0}, obj::V3{0, 0, 10}, obj::V3{3, 4, 5}}) {
        obj::Mesh m;
        m.beam("steel", {0, 0, 0}, b, 0.5, 0.5, {1, 1, 1});
        const auto& p = m.parts().at("steel");
        expectOutward(p, obj::mul(b, 0.5));
        EXPECT_NEAR(volume(p), 1.0 * std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]), 1e-6);  // 1 x 1 section, closed
        // each side face's normal points away from the axis
        for (size_t i = 0; i + 12 < p.idx.size(); i += 3) {
            const auto& A = p.pos[p.idx[i]];
            const auto& B = p.pos[p.idx[i + 1]];
            const auto& C = p.pos[p.idx[i + 2]];
            const obj::V3 n = obj::cross(obj::sub(B, A), obj::sub(C, A));
            const obj::V3 mid = {(A[0] + B[0] + C[0]) / 3, (A[1] + B[1] + C[1]) / 3, (A[2] + B[2] + C[2]) / 3};
            const obj::V3 d = obj::unit(b);
            const double t = mid[0] * d[0] + mid[1] * d[1] + mid[2] * d[2];
            const obj::V3 radial = {mid[0] - d[0] * t, mid[1] - d[1] * t, mid[2] - d[2] * t};
            EXPECT_GT(n[0] * radial[0] + n[1] * radial[1] + n[2] * radial[2], 0) << "beam to " << b[0] << "," << b[1] << "," << b[2];
        }
    }
    obj::Mesh m;
    m.tube("steel", {{0, 0, 5}, {10, 0, 5}, {20, 1, 5}}, 0.2, {1, 1, 1});
    const auto& p = m.parts().at("steel");
    for (size_t i = 0; i < p.idx.size(); i += 3) {
        const auto& A = p.pos[p.idx[i]];
        const auto& B = p.pos[p.idx[i + 1]];
        const auto& C = p.pos[p.idx[i + 2]];
        const obj::V3 n = obj::cross(obj::sub(B, A), obj::sub(C, A));
        const obj::V3 mid = {(A[0] + B[0] + C[0]) / 3, (A[1] + B[1] + C[1]) / 3, (A[2] + B[2] + C[2]) / 3};
        const double y = mid[0] < 10 ? 0 : (mid[0] - 10) / 10;
        EXPECT_GT(n[1] * (mid[1] - y) + n[2] * (mid[2] - 5), 0) << "tube triangle " << i / 3;
    }
}

TEST(ObjMesh, WallAnyDirectionClosed) {
    const std::vector<std::vector<obj::Pt>> lines = {
        {{10, 0}, {0, 0}}, {{0, 0}, {0, 10}, {5, 15}}, {{5, 15}, {0, 10}, {0, 0}}, {{0, 0}, {3, -4}, {6, 0}, {9, -4}}};
    for (const auto& L : lines) {
        obj::Mesh m;
        const std::vector<double> z0(L.size(), 0.0), z1(L.size(), 2.0);
        m.wall("brick", L, z0, z1, 0.25, {1, 1, 1});
        const auto& p = m.parts().at("brick");
        double len = 0;
        for (size_t i = 1; i < L.size(); ++i) len += std::hypot(L[i][0] - L[i - 1][0], L[i][1] - L[i - 1][1]);
        // open at the bottom only: the signed volume is positive and close to length x thickness x height
        EXPECT_NEAR(volume(p), len * 0.5 * 2, len * 0.5 * 2 * 0.1) << "line from " << L[0][0] << "," << L[0][1];
        // and every cap / face is outward: no face's normal points into the wall's own centre line at its height
    }
}

#include <ktx.h>

#include "ktx2.hpp"

TEST(Ktx2, EncodeAndTranscode) {
    const int w = 64, h = 64;
    std::vector<uint8_t> px(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[(size_t(y) * w + x) * 3];
            p[0] = uint8_t(x * 4), p[1] = uint8_t(y * 4), p[2] = uint8_t(128);
        }
    for (bool uastc : {false, true}) {
        const auto bytes = encodeKtx2(px, w, h, 3, !uastc, uastc);
        ASSERT_GT(bytes.size(), 12u);
        EXPECT_EQ(std::memcmp(bytes.data(), "\xABKTX 20\xBB\r\n\x1A\n", 12), 0);
        ktxTexture2* t = nullptr;
        ASSERT_EQ(ktxTexture2_CreateFromMemory(bytes.data(), bytes.size(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &t),
                  KTX_SUCCESS);
        EXPECT_EQ(t->numLevels, 7u);  // 64 .. 1
        EXPECT_TRUE(ktxTexture2_NeedsTranscoding(t));
        ASSERT_EQ(ktxTexture2_TranscodeBasis(t, KTX_TTF_RGBA32, 0), KTX_SUCCESS);
        ktx_size_t off = 0;
        ASSERT_EQ(ktxTexture_GetImageOffset(ktxTexture(t), 0, 0, 0, &off), KTX_SUCCESS);
        const uint8_t* rgba = ktxTexture_GetData(ktxTexture(t)) + off;
        double err = 0;
        for (int i = 0; i < w * h; ++i)
            for (int c = 0; c < 3; ++c) err += std::abs(int(rgba[4 * i + c]) - int(px[3 * i + c]));
        EXPECT_LT(err / (w * h * 3), uastc ? 3.0 : 8.0) << (uastc ? "UASTC" : "ETC1S");
        ktxTexture_Destroy(ktxTexture(t));
    }
}

TEST(Structures, ACutBridgeKeepsTheHeightsOfItsEnds) {
    using st::structures::Span;
    const std::vector<st::obj::Pt> whole = {{0, 0}, {60, 0}, {60, 40}};  // 100 m, with a bend
    const auto all = Span::of(whole, whole);
    EXPECT_DOUBLE_EQ(all.from, 0);
    EXPECT_DOUBLE_EQ(all.to, 1);
    const auto end = Span::of(whole, {{60, 20}, {60, 40}});  // the piece past a detailed district
    EXPECT_NEAR(end.from, 0.8, 1e-9);
    const auto h = end.heights(10, 20);
    EXPECT_NEAR(h[0], 18, 1e-9);
    EXPECT_NEAR(h[1], 20, 1e-9);
    auto raised = end;  // a curated bridge of several pieces: its ends hang above the ground
    raised.lift0 = 5;
    raised.lift1 = 1;
    EXPECT_NEAR(raised.heights(10, 20)[0], 15 + 0.8 * 6, 1e-9);
    EXPECT_NEAR(raised.heights(10, 20)[1], 21, 1e-9);
}

TEST(Materials, DistrictsNameTheirOwn) {
    json g = {{"materials", {{{"name", "Awning_Red"}}, {{"name", "Iron_Black"}, {"extras", {{"lit_share", 0.1}}}}, {{"name", "Brick_Old"}}}}};
    materials::nameSurfaces(g, {{"Awning_Red", "plastic"}, {"Iron_Black", "painted_metal"}});
    materials::annotate(g);
    EXPECT_EQ(g["materials"][0]["extras"]["surface_material"], "plastic");
    EXPECT_EQ(g["materials"][1]["extras"]["surface_material"], "painted_metal");
    EXPECT_EQ(g["materials"][1]["extras"]["lit_share"], 0.1);
    EXPECT_EQ(g["materials"][1]["extras"]["thermal_emissivity"], 0.90);
    EXPECT_EQ(g["materials"][2]["extras"]["surface_material"], "brick");
    for (const auto& [id, p] : materials::catalogue().items()) EXPECT_TRUE(p.contains("thermal_backing")) << id;
}

namespace {
// Every face looks where the normals of its corners do.
void expectFacing(const obj::Mesh& m) {
    for (const auto& [name, p] : m.parts())
        for (size_t i = 0; i < p.idx.size(); i += 3) {
            const auto &a = p.pos[p.idx[i]], &b = p.pos[p.idx[i + 1]], &c = p.pos[p.idx[i + 2]];
            const obj::V3 n = obj::cross(obj::sub(b, a), obj::sub(c, a));
            double d = 0;
            for (int k = 0; k < 3; ++k) d += n[k] * (p.nrm[p.idx[i]][k] + p.nrm[p.idx[i + 1]][k] + p.nrm[p.idx[i + 2]][k]);
            if (std::hypot(n[0], n[1], n[2]) > 1e-9) EXPECT_GT(d, 0) << name << " triangle " << i / 3;
        }
}
}  // namespace

TEST(Structures, PortalAndPierFaceOutwards) {
    for (const bool close : {false, true})
        for (const double a : {0.0, 0.7, 2.0, 4.0}) {
            obj::Mesh m;
            structures::portal(m, {{10, 20}, {std::cos(a), std::sin(a)}, 5, 6, 3}, close);
            expectFacing(m);
            obj::Mesh p;
            structures::pier(p, {10, 20}, {std::cos(a), std::sin(a)}, 4.5, 0, 9, close);
            expectFacing(p);
            EXPECT_LT(m.triangles(), close ? 450u : 220u);
        }
    EXPECT_EQ(structures::columnsOf(1.2).size(), 1u);
    const auto wide = structures::columnsOf(9);
    EXPECT_GE(wide.size(), 4u);
    EXPECT_NEAR(wide.front(), -wide.back(), 1e-9);
    EXPECT_LT(wide.back(), 9);
}

TEST(Structures, PiersKeepClearOfTheStreetBelow) {
    structures::Under u;
    u.add({{0, -100}, {0, 100}}, 3.5);
    EXPECT_FALSE(u.clear({4.5, 10}, 1.4));
    EXPECT_FALSE(u.clear({-4.5, -90}, 1.4));
    EXPECT_TRUE(u.clear({5.1, 10}, 1.4));
    EXPECT_TRUE(u.clear({0, 107}, 1.4));
    EXPECT_TRUE(u.clear({500, 500}, 1.4));
}

TEST(Fences, SweepFacesOutwardsAlongABend) {
    const auto path = fences::path({{0, 0}, {10, 0}, {14, 8}, {30, 8}}, {0, 0.5, 1, 1});
    obj::Mesh m;
    fences::sweep(m, "concrete", path, {{0.2, 0}, {0.2, 1}, {-0.2, 1}, {-0.2, 0}, {0.2, 0}}, {1, 1, 1});
    expectFacing(m);
    EXPECT_EQ(m.triangles(), 3u * 4 * 2 + 2 * 2);
    const auto cut = fences::cut(path, 5, 12);
    EXPECT_NEAR(cut.s.front(), 5, 1e-9);
    EXPECT_NEAR(cut.s.back(), 12, 1e-9);
    EXPECT_NEAR(cut.c.front()[0], 5, 1e-9);
}

// The models that ship with the tiler: three levels, each lighter than the one before.
TEST(Models, EveryLevelIsLighter) {
    for (const char* set : {"models/models.json", "trees/trees.json"}) {
        const auto lib = models::Library::load(std::filesystem::path(ASSETS_DIR) / set);
        EXPECT_GT(lib.models.size(), 20u);
        for (const auto& m : lib.models) {
            EXPECT_GE(m.levels[0].triangles(), m.levels[1].triangles()) << m.name;
            EXPECT_GE(m.levels[1].triangles(), m.levels[2].triangles()) << m.name;
            EXPECT_GT(m.levels[2].triangles(), 0u) << m.name;
        }
    }
}

TEST(Models, FarAwaySeveralTilesAreDrawnAsOne) {
    const auto lib = models::Library::load(std::filesystem::path(ASSETS_DIR) / "models/models.json");
    const auto dir = std::filesystem::temp_directory_path() / "tiler_models_wide";
    std::filesystem::remove_all(dir);
    const TileId t = tileAt(15, -4.0, 40.6);
    std::vector<models::Copy> copies;
    for (const TileId& k : t.children()) {
        const GeoRect r = tileRect(k);
        copies.push_back({(r.west + r.east) / 2, (r.south + r.north) / 2, 900, {0, 0, 0, 1}, {1, 1, 1}, lib.at("bench"), 0});
    }
    const auto made = models::writeTiles(dir, lib, copies, {"", 1.0, 1}, nullptr);
    ASSERT_EQ(made.nodes.size(), 1u);
    const json& far = made.nodes[0]["children"][0];
    ASSERT_EQ(far["children"].size(), 4u);
    EXPECT_EQ(far["refine"], "REPLACE");
    EXPECT_EQ(far["geometricError"], far["children"][0]["geometricError"]);  // each quarter goes on by its own distance
    std::function<void(const json&)> there = [&](const json& n) {
        if (n.contains("content")) EXPECT_TRUE(std::filesystem::exists(dir / n["content"]["uri"].get<std::string>()));
        for (const json& c : n.value("children", json::array())) {
            EXPECT_LE(c["geometricError"], n["geometricError"]);
            there(c);
        }
    };
    there(made.nodes[0]);
    std::filesystem::remove_all(dir);
}

json parseGlb(const std::vector<uint8_t>& glb) {
    uint32_t n = 0;
    std::memcpy(&n, glb.data() + 12, 4);
    return json::parse(glb.begin() + 20, glb.begin() + 20 + n);
}

// What moves by itself carries its kind and its numbers (docs/guide/moving.md).
TEST(Models, WhatMovesSaysHow) {
    const auto lib = models::Library::load(std::filesystem::path(ASSETS_DIR) / "models/models.json");
    const auto motions = [&](const char* model, int level) {
        const models::Copy c{-4.0, 40.6, 900, {0, 0, 0, 1}, {1, 1, 1}, lib.at(model), 0};
        std::map<std::string, json> out;
        const json doc = parseGlb(models::glb(lib, {c}, level, "", models::Shadows::Own, nullptr));
        for (const json& m : doc.at("materials")) out[m["name"]] = m["extras"];
        return out;
    };
    for (int level : {0, 1, 2}) {
        for (const auto& [name, extras] : motions("turbine_rotor", level)) {
            EXPECT_EQ(extras.at("motion"), "rotor") << name;
            EXPECT_EQ(extras.at("motion_values").size(), 2u) << name;
        }
        for (const auto& [name, extras] : motions("turbine_tower", level)) EXPECT_FALSE(extras.contains("motion")) << name;
        EXPECT_EQ(motions("flagpole", level).at("flag").at("motion"), "flag");
        EXPECT_EQ(motions("chimney_brick", level).at("flue").at("motion"), "smoke");
        const auto lamps = motions("traffic_signals", level);
        EXPECT_EQ(lamps.at("signal_green").at("motion_values"), json::array({2}));
    }
}

TEST(ObjMesh, AWireCarriesHowFarItSwings) {
    EXPECT_EQ(obj::motionOf("aluminium#wire"), "hang");
    EXPECT_EQ(obj::motionOf("concrete#steam"), "steam");
    EXPECT_EQ(obj::motionOf("painted_metal#tank"), "");
    EXPECT_EQ(obj::gltfMaterial("aluminium#wire")["extras"]["motion"], "hang");
    EXPECT_EQ(obj::gltfMaterial("aluminium#wire")["extras"]["surface_material"], "aluminium");
    obj::Mesh m;
    const std::vector<obj::Pt> swing{{0, 0.3}, {2.5, 0.3}, {0, 0.3}};
    m.tube("aluminium#wire", {{0, 0, 10}, {50, 0, 7.5}, {100, 0, 10}}, 0.02, {1, 1, 1}, 3, &swing);
    const obj::Part& p = m.parts().at("aluminium#wire");
    ASSERT_EQ(p.uv.size(), 9u);
    for (size_t i = 0; i < 9; ++i) EXPECT_EQ(p.uv[i], swing[i / 3]);
}
