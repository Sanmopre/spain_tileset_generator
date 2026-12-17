#include <gtest/gtest.h>

#include <cstring>

#include "gltf.hpp"

using namespace st;

static uint32_t u32(const std::vector<uint8_t>& b, size_t o) {
    uint32_t v;
    std::memcpy(&v, b.data() + o, 4);
    return v;
}

TEST(Gltf, GlbLayout) {
    GltfBuilder g;
    const int p = g.addVec3({0, 0, 0, 1, 0, 0, 0, 1, 0}, true);
    const int i = g.addIndices({0, 1, 2}, 3);
    const int m = g.addMesh({{"primitives", json::array({{{"attributes", {{"POSITION", p}}}, {"indices", i}}})}});
    g.addNode({{"mesh", m}});
    const auto glb = g.toGlb();
    ASSERT_GE(glb.size(), 20u);
    EXPECT_EQ(u32(glb, 0), 0x46546C67u);
    EXPECT_EQ(u32(glb, 4), 2u);
    EXPECT_EQ(u32(glb, 8), glb.size());
    const uint32_t jsonLen = u32(glb, 12);
    EXPECT_EQ(jsonLen % 4, 0u);
    EXPECT_EQ(u32(glb, 16), 0x4E4F534Au);
    const json doc = json::parse(std::string(glb.begin() + 20, glb.begin() + 20 + jsonLen));
    EXPECT_EQ(doc["accessors"][0]["max"][0], 1.0);
    EXPECT_EQ(doc["accessors"][1]["componentType"], gl::UNSIGNED_SHORT);
    const uint32_t binLen = u32(glb, 20 + jsonLen);
    EXPECT_EQ(u32(glb, 24 + jsonLen), 0x004E4942u);
    EXPECT_EQ(doc["buffers"][0]["byteLength"], binLen);
    for (auto& bv : doc["bufferViews"]) EXPECT_EQ(bv["byteOffset"].get<size_t>() % 8, 0u);
}

TEST(Gltf, PropertyTableColumns) {
    GltfBuilder g;
    const json s = g.stringColumn({"a", "bc", ""});
    const json b = g.boolColumn({true, false, true});
    EXPECT_TRUE(s.contains("stringOffsets"));
    EXPECT_TRUE(b.contains("values"));
    EXPECT_EQ(g.doc()["bufferViews"][s["stringOffsets"].get<int>()]["byteLength"], 16);  // 4 x uint32
    EXPECT_EQ(g.doc()["bufferViews"][b["values"].get<int>()]["byteLength"], 1);
}

TEST(Gltf, TangentsFollowUAndImageUp) {
    // Flat quad facing +Y: u runs along +X, v along +Z. Image up (-v) is -Z = cross(+Y, +X): handedness +1.
    const std::vector<float> pos = {0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1};
    const std::vector<float> nrm = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
    std::vector<float> uv = {0, 0, 1, 0, 1, 1, 0, 1};
    const std::vector<uint32_t> idx = {0, 2, 1, 0, 3, 2};
    auto t = computeTangents(pos, nrm, uv, idx);
    ASSERT_EQ(t.size(), 16u);
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(t[4 * i], 1.f, 1e-5);
        EXPECT_NEAR(t[4 * i + 1], 0.f, 1e-5);
        EXPECT_NEAR(t[4 * i + 2], 0.f, 1e-5);
        EXPECT_EQ(t[4 * i + 3], 1.f);
    }
    // v running the other way (along -Z) mirrors the basis
    uv = {0, 1, 1, 1, 1, 0, 0, 0};
    t = computeTangents(pos, nrm, uv, idx);
    for (int i = 0; i < 4; ++i) EXPECT_EQ(t[4 * i + 3], -1.f);
}
