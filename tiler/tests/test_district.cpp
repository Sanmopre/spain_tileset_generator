// Detailed districts: reading the packages, and which of them are in use.
#include <gtest/gtest.h>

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
    ws.root = fs::temp_directory_path() / "tiler_test_district";
    ws.crs = "EPSG:25830";
    fs::remove_all(ws.root);
    fs::create_directories(ws.root / "detail" / "latina");
    std::ofstream(ws.root / "detail" / "latina" / "district.json") << district.dump();
    return ws;
}

const json kLatina = {{"contract", 1}, {"name", "latina"}, {"crs", "EPSG:25830"}, {"replaces", {"w1", "w2"}},
                      {"footprint", {{439758, 4473700}, {439950, 4473700}, {439950, 4473898}, {439758, 4473898}}}};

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
    newer["contract"] = 2;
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
