#include <set>
// Detailed districts: reading the packages, and which of them are in use.
#include <gtest/gtest.h>
#include <meshoptimizer.h>

#include <filesystem>
#include <fstream>

#include "district.hpp"
#include "gltf.hpp"
#include "landmarks.hpp"
#include "workspace.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct Names {  // --detail for the length of a test
    explicit Names(std::vector<std::string> n) { st::Detail::names = std::move(n); }
    ~Names() { st::Detail::names.clear(); }
};

st::Workspace workspaceWith(const json& district) {
    st::Workspace ws;
    ws.root = fs::temp_directory_path() / (std::string("tiler_test_district_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    ws.crs = "EPSG:25830";
    fs::remove_all(ws.root);
    fs::create_directories(ws.root / "detail" / "latina");
    std::ofstream(ws.root / "detail" / "latina" / "district.json") << district.dump();
    return ws;
}

const json kLatina = {{"contract", 2}, {"name", "latina"}, {"crs", "EPSG:25830"}, {"replaces", {"w1", "w2"}},
                      {"footprints", {{{439758, 4473700}, {439950, 4473700}, {439950, 4473898}, {439758, 4473898}}}}};

}  // namespace

TEST(District, OnlyInUseWhenAskedFor) {
    const st::Workspace ws = workspaceWith(kLatina);
    EXPECT_TRUE(st::loadDistricts(ws).empty());
    EXPECT_TRUE(st::districtAreas(ws).polys.empty());
    EXPECT_TRUE(st::LandmarkFootprints::load(ws, "roads").empty());
    const Names all({"all"});
    ASSERT_EQ(st::loadDistricts(ws).size(), 1u);
    EXPECT_EQ(st::loadDistricts(ws)[0].replaces.size(), 2u);
    const st::MultiPolygon area = st::districtAreas(ws);
    EXPECT_TRUE(area.contains(-3.70895, 40.41265));
    EXPECT_FALSE(area.contains(-3.7120, 40.41265));
    const auto roads = st::LandmarkFootprints::load(ws, "roads");
    EXPECT_TRUE(roads.covers({439850, 4473800}));
    EXPECT_FALSE(roads.covers({439700, 4473800}));
}

TEST(District, RefusesWhatItCannotRead) {
    const st::Workspace ws = workspaceWith(kLatina);
    {
        const Names other({"sol"});
        EXPECT_THROW(st::loadDistricts(ws), std::runtime_error);  // asked for, not there
    }
    const Names all({"all"});
    json newer = kLatina;
    newer["contract"] = 3;
    EXPECT_THROW(st::loadDistricts(workspaceWith(newer)), std::runtime_error);
    json elsewhere = kLatina;
    elsewhere["crs"] = "EPSG:25829";
    EXPECT_THROW(st::loadDistricts(workspaceWith(elsewhere)), std::runtime_error);
}

TEST(District, GlbComesBackAsWritten) {
    st::GltfBuilder g;
    const std::vector<float> pos{0, 0, 0, 1, 0, 0, 0, 1, 0};
    const int p = g.addVec3(pos, true), i = g.addIndices({0, 1, 2}, 3);
    const auto bytes = g.toGlb();
    const fs::path file = fs::temp_directory_path() / "tiler_test_district.glb";
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    const st::GlbFile f = st::GlbFile::read(file);
    EXPECT_EQ(f.floats(p, 3), pos);
    EXPECT_EQ(f.indices(i), (std::vector<uint32_t>{0, 1, 2}));
    EXPECT_THROW(f.floats(p, 2), std::runtime_error);
}

TEST(District, PackedMeshKeepsItsShape) {
    // a square of two triangles that do not share vertices, a little off the grid of the rounding
    const std::vector<float> pos{0.0001f, 0, 0, 10, 0, 0, 10, 0, 10, 0, 0, 0.0001f, 10, 0, 10, 0, 0, 10};
    const std::vector<float> nrm{0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0}, uv(12, 0.25f);
    const st::PackedMesh m = st::packMesh(pos, nrm, uv, {0, 1, 2, 3, 4, 5}, -11);
    EXPECT_EQ(m.pos.count, 4u);  // the corners that became equal are joined
    EXPECT_EQ(m.idx.count, 6u);
    std::vector<float> back(12);
    ASSERT_EQ(meshopt_decodeVertexBuffer(back.data(), m.pos.count, 12, m.pos.bytes.data(), m.pos.bytes.size()), 0);
    meshopt_decodeFilterExp(back.data(), m.pos.count, 12);
    std::vector<uint16_t> idx(6);
    ASSERT_EQ(meshopt_decodeIndexBuffer(idx.data(), 6, m.idx.bytes.data(), m.idx.bytes.size()), 0);
    double area = 0;
    for (int t = 0; t < 2; ++t) {
        const float *a = &back[3 * idx[3 * t]], *b = &back[3 * idx[3 * t + 1]], *c = &back[3 * idx[3 * t + 2]];
        area += ((b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])) / 2;
    }
    EXPECT_NEAR(area, 100, 0.01);  // same size, same winding
    EXPECT_EQ(m.pos.max, json({10, 0, 10}));

    // in a file: every view finds its data, inside or in a shared file
    st::GltfBuilder g;
    g.addPacked(m.pos);
    g.addPacked(m.idx, g.addExternalBuffer("shared.bin", 500), 100);
    const auto bytes = g.toGlb();
    const fs::path file = fs::temp_directory_path() / "tiler_test_packed.glb";
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    const st::GlbFile f = st::GlbFile::read(file);
    const json &a = f.doc["bufferViews"][0], &b = f.doc["bufferViews"][1];
    ASSERT_EQ(f.doc["buffers"].size(), 3u);
    EXPECT_EQ(a["buffer"], 2);
    EXPECT_EQ(b["buffer"], 2);
    EXPECT_EQ(b["extensions"]["EXT_meshopt_compression"]["buffer"], 1);
    EXPECT_EQ(b["extensions"]["EXT_meshopt_compression"]["byteOffset"], 100);
    const size_t at = a["extensions"]["EXT_meshopt_compression"]["byteOffset"];
    EXPECT_TRUE(std::equal(m.pos.bytes.begin(), m.pos.bytes.end(), f.bin.begin() + long(at)));
}

TEST(District, PackedMeshKeepsBuildingsApart) {
    // two triangles with a common edge that belong to two buildings: the corners stay double, each with its number
    const std::vector<float> pos{0, 0, 0, 10, 0, 0, 10, 0, 10, 0, 0, 0, 10, 0, 10, 0, 0, 10};
    const std::vector<float> nrm{0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
    const st::PackedMesh m = st::packMesh(pos, nrm, {}, {0, 1, 2, 3, 4, 5}, -11, {0, 0, 0, 7, 7, 7});
    ASSERT_EQ(m.fid.count, 6u);
    EXPECT_EQ(m.fid.type, "SCALAR");
    std::vector<float> id(6);
    ASSERT_EQ(meshopt_decodeVertexBuffer(id.data(), 6, 4, m.fid.bytes.data(), m.fid.bytes.size()), 0);
    meshopt_decodeFilterExp(id.data(), 6, 4);
    std::vector<uint16_t> idx(6);
    ASSERT_EQ(meshopt_decodeIndexBuffer(idx.data(), 6, m.idx.bytes.data(), m.idx.bytes.size()), 0);
    std::multiset<float> seen;
    for (int t = 0; t < 2; ++t) {
        EXPECT_EQ(id[idx[3 * t]], id[idx[3 * t + 1]]);
        EXPECT_EQ(id[idx[3 * t]], id[idx[3 * t + 2]]);
        seen.insert(id[idx[3 * t]]);
    }
    EXPECT_EQ(seen, (std::multiset<float>{0, 7}));
}

TEST(District, MatrixToTranslationRotationScale) {
    std::array<float, 3> t, s;
    std::array<float, 4> r;
    // a quarter turn about y, scaled by 2, 3, 4, moved to 5, 6, 7
    ASSERT_TRUE(st::decomposeTrs({0, 0, -2, 0, 0, 3, 0, 0, 4, 0, 0, 0, 5, 6, 7, 1}, t, r, s));
    EXPECT_EQ(t, (std::array<float, 3>{5, 6, 7}));
    EXPECT_NEAR(s[0], 2, 1e-5); EXPECT_NEAR(s[1], 3, 1e-5); EXPECT_NEAR(s[2], 4, 1e-5);
    EXPECT_NEAR(r[1], std::sqrt(0.5), 1e-5); EXPECT_NEAR(r[3], std::sqrt(0.5), 1e-5);
    EXPECT_FALSE(st::decomposeTrs({-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, t, r, s));  // mirrored
}

TEST(District, MaterialOfAPieceForShadowsOnly) {
    const json leaves = {{"name", "Foliage"}, {"alphaMode", "MASK"}, {"doubleSided", true}, {"normalTexture", {{"index", 1}}},
                         {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}, {"baseColorFactor", {1, 0.5, 1, 1}}}}};
    json m = st::shadowMaterial(leaves);
    EXPECT_EQ(m["extras"]["shadow_only"], true);
    EXPECT_EQ(m["alphaMode"], "BLEND");
    EXPECT_EQ(m["pbrMetallicRoughness"]["baseColorFactor"], json({1, 1, 1, 0}));  // nothing to see in other viewers
    EXPECT_EQ(m["pbrMetallicRoughness"]["baseColorTexture"]["index"], 0);
    EXPECT_EQ(m["doubleSided"], true);
    EXPECT_FALSE(m.contains("normalTexture"));
    json bark = leaves;
    bark["alphaMode"] = "OPAQUE";
    EXPECT_FALSE(st::shadowMaterial(bark)["pbrMetallicRoughness"].contains("baseColorTexture"));  // a solid shadow needs no picture
}
