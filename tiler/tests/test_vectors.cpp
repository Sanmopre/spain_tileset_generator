// Reading vector data: missing files, tables and values, every kind of geometry; and the rings.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include <gdal_priv.h>

#include "vectors.hpp"

using namespace st;
namespace fs = std::filesystem;

namespace {
struct Vectors : testing::Test {
    fs::path dir = fs::temp_directory_path() / (std::string("tiler-vectors-") + testing::UnitTest::GetInstance()->current_test_info()->name());
    void SetUp() override { GDALAllRegister(); fs::create_directories(dir); }
    void TearDown() override { fs::remove_all(dir); }
    fs::path written() {
        const fs::path p = dir / "a.gpkg";
        GDALDataset* db = GetGDALDriverManager()->GetDriverByName("GPKG")->Create(p.string().c_str(), 0, 0, 0, GDT_Unknown, nullptr);
        OGRLayer* l = db->CreateLayer("things", nullptr, wkbUnknown, nullptr);
        OGRFieldDefn name("name", OFTString), size("size", OFTReal);
        l->CreateField(&name);
        l->CreateField(&size);
        for (const char* wkt : {"POLYGON((0 0,10 0,10 10,0 10,0 0),(2 2,2 4,4 4,4 2,2 2))", "MULTIPOLYGON(((0 0,1 0,1 1,0 0)),((5 5,6 5,6 6,5 5)))",
                                "GEOMETRYCOLLECTION(POINT(1 1),LINESTRING(0 0,1 1,2 0),POLYGON((0 0,1 0,1 1,0 0)))", "POLYGON EMPTY", ""}) {
            OGRFeature* f = OGRFeature::CreateFeature(l->GetLayerDefn());
            if (l->GetFeatureCount() == 0) f->SetField("name", "first"), f->SetField("size", 2.5);
            OGRGeometry* g = nullptr;
            if (*wkt) OGRGeometryFactory::createFromWkt(wkt, nullptr, &g);
            if (g) f->SetGeometryDirectly(g);
            EXPECT_EQ(l->CreateFeature(f), OGRERR_NONE);
            OGRFeature::DestroyFeature(f);
        }
        GDALClose(db);
        return p;
    }
};
}  // namespace

TEST_F(Vectors, MissingFileIsEmptyButABrokenOneIsAnError) {
    const VectorFile none(dir / "none.gpkg");
    EXPECT_FALSE(none);
    EXPECT_EQ(none.table("things"), nullptr);
    none.each("things", [](const OGRFeature*, const OGRGeometry*) { FAIL(); });
    std::ofstream(dir / "broken.gpkg") << "not a database";
    EXPECT_THROW(VectorFile(dir / "broken.gpkg"), std::runtime_error);
}

TEST_F(Vectors, ReadsEveryKindOfGeometry) {
    const VectorFile db(written());
    size_t rows = 0, polygons = 0, lines = 0;
    std::vector<std::vector<Ring2>> rings;
    db.each("things", [&](const OGRFeature* f, const OGRGeometry* g) {
        if (++rows == 1) {
            EXPECT_EQ(text(f, "name"), "first");
            EXPECT_EQ(number(f, "size"), 2.5);
        } else {
            EXPECT_EQ(text(f, "name"), "");             // NULL
            EXPECT_EQ(number(f, "size", 7), 7);         // NULL
            EXPECT_TRUE(std::isnan(number(f, "size")));
        }
        EXPECT_EQ(text(f, "other"), "");                // no such column
        EXPECT_EQ(number(f, "other", 3), 3);
        eachPolygon(g, [&](const OGRPolygon* p) { ++polygons; if (auto r = ringsOf(p); !r.empty()) rings.push_back(r); });
        eachLine(g, [&](const OGRLineString* l) { ++lines; EXPECT_EQ(pointsOf(l).size(), 3u); });
    });
    EXPECT_EQ(rows, 4u);  // the one without a geometry is left out
    EXPECT_EQ(lines, 1u);
    ASSERT_EQ(rings.size(), 4u);
    ASSERT_EQ(rings[0].size(), 2u);
    EXPECT_EQ(rings[0][0].size(), 4u);  // open
    EXPECT_TRUE(inRings(rings[0], 1, 1));
    EXPECT_FALSE(inRings(rings[0], 3, 3));  // in the hole
    EXPECT_FALSE(inRings(rings[0], 11, 1));
}

// A sliver of a few centimetres in the CRS of a workspace: the plain sum of products has no digits left for it.
TEST(Shapes, AreaOfATinyRingFarFromTheOrigin) {
    const double x = 439871.123, y = 4473210.456;
    const Ring2 r{{x, y}, {x + 0.02, y}, {x + 0.02, y + 0.001}};
    EXPECT_NEAR(ringArea(r), 1e-5, 2e-7);
    EXPECT_NEAR(ringArea({r[2], r[1], r[0]}), -1e-5, 2e-7);
    EXPECT_EQ(ringArea({}), 0);
}
