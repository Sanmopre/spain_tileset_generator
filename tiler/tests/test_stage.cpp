// Layers are made beside the finished ones (stage.hpp), and the list of layers (layers.json) fits the program.
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

#include "commands.hpp"
#include "common.hpp"
#include "invented.hpp"
#include "layers.hpp"
#include "stage.hpp"

using namespace st;

namespace {

class Stage : public testing::Test {
protected:
    // (one folder per test: they run at the same time)
    fs::path root = fs::temp_directory_path() / (std::string("tiler_test_stage_") + testing::UnitTest::GetInstance()->current_test_info()->name()), ws = root / "ws", out = root / "out";
    void SetUp() override {
        GDALAllRegister();
        fs::remove_all(root);
        invented::makeWorkspace(ws, out);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    int build(const std::string& tile, int code = 0, bool drawn = true) {
        return buildStaged({"rail", ws, out, false, false, {"rail"}}, [&](const fs::path& folder) {
            writeText(folder / "rail" / tile, tile);
            if (drawn) writeJson(folder / "rail" / "tileset.json", {{"made", tile}});
            else fs::remove_all(folder / "rail");
            return code;
        });
    }
    std::string made() const { return fs::exists(out / "rail" / "tileset.json") ? readJsonFile(out / "rail" / "tileset.json")["made"].get<std::string>() : ""; }
    json note() const { return readJsonFile(out / ".built" / "rail.json"); }
    void noteBuild(const std::string& step, json report) {
        json m = readJsonFile(ws / "manifest.json");
        m["build"][step] = std::move(report);
        writeJson(ws / "manifest.json", m);
    }
};

}  // namespace

TEST_F(Stage, ACompleteLayerReplacesTheOldOneWhole) {
    noteBuild("osm", {{"built_at", "monday"}});
    ASSERT_EQ(build("a.glb"), 0);
    ASSERT_EQ(build("b.glb"), 0);
    EXPECT_EQ(made(), "b.glb");
    EXPECT_FALSE(fs::exists(out / "rail" / "a.glb"));
    EXPECT_FALSE(fs::exists(out / ".building"));
    EXPECT_EQ(note()["drawn"], true);
    EXPECT_EQ(note()["build"]["osm"], "monday");
}

TEST_F(Stage, AFailureKeepsTheLastGoodLayer) {
    ASSERT_EQ(build("a.glb"), 0);
    EXPECT_EQ(build("b.glb", 3), 3);
    EXPECT_EQ(made(), "a.glb");
    EXPECT_THROW(buildStaged({"rail", ws, out, false, false, {}},
                             [&](const fs::path& folder) -> int {
                                 writeText(folder / "rail" / "c.glb", "c");
                                 throw std::runtime_error("disk full");
                             }),
                 std::runtime_error);
    EXPECT_EQ(made(), "a.glb");
    EXPECT_FALSE(fs::exists(out / ".building"));
}

TEST_F(Stage, ALayerWithNothingToDrawGoes) {
    ASSERT_EQ(build("a.glb"), 0);
    ASSERT_EQ(build("b.glb", 0, false), 0);
    EXPECT_FALSE(fs::exists(out / "rail"));
    EXPECT_EQ(note()["drawn"], false);
}

TEST_F(Stage, AnimalsStayWithoutTiles) {
    ASSERT_EQ(build("a.glb"), 0);
    ASSERT_EQ(buildStaged({"rail", ws, out, false, false, {"rail"}}, [&](const fs::path& folder) {
        writeText(folder / "rail" / "animals.json", "birds");
        return 0;
    }), 0);
    EXPECT_TRUE(fs::exists(out / "rail" / "animals.json"));
    EXPECT_FALSE(fs::exists(out / "rail" / "tileset.json"));
    EXPECT_EQ(note()["drawn"], false);
}

TEST_F(Stage, AStopBetweenTheTwoMovesLosesNothing) {
    ASSERT_EQ(build("a.glb"), 0);
    fs::create_directories(out / ".building");
    fs::rename(out / "rail", out / ".building" / "rail.old");
    EXPECT_EQ(build("b.glb", 1), 1);
    EXPECT_EQ(made(), "a.glb");
}

TEST_F(Stage, AMissingInputIsAnError) {
    ASSERT_EQ(build("a.glb"), 0);
    noteBuild("osm", {{"outputs", {"db/gone.gpkg#osm_railways"}}});
    EXPECT_THROW(build("b.glb"), std::runtime_error);
    EXPECT_EQ(made(), "a.glb");
}

TEST_F(Stage, ARasterThatCannotBeReadIsAnError) {
    std::ofstream(ws / "norm" / "ortho.tif", std::ios::binary) << "not a picture";
    const Workspace w = Workspace::load(ws);
    EXPECT_THROW(Sampler{w}, std::runtime_error);
}

TEST_F(Stage, AStoppedLayerGoesOn) {
    auto run = [&](bool resume, bool fail) {
        return buildStaged({"terrain", ws, out, resume, true, {}}, [&](const fs::path& folder) {
            const bool first = !fs::exists(folder / "terrain" / "a.glb");
            writeText(folder / "terrain" / "a.glb", "a");
            if (fail) throw std::runtime_error("stopped");
            writeJson(folder / "terrain" / "tileset.json", {{"made", first ? "again" : "went on"}});
            writeJson(folder / "landcover_classes.json", {1});
            return 0;
        });
    };
    EXPECT_THROW(run(false, true), std::runtime_error);
    ASSERT_EQ(run(true, false), 0);
    EXPECT_EQ(readJsonFile(out / "terrain" / "tileset.json")["made"], "went on");
    EXPECT_TRUE(fs::exists(out / "landcover_classes.json"));
    EXPECT_THROW(run(false, true), std::runtime_error);
    ASSERT_EQ(run(false, false), 0);
    EXPECT_EQ(readJsonFile(out / "terrain" / "tileset.json")["made"], "again");
}

TEST_F(Stage, NotesOnlyWhatChangesTheLook) {
    const char* argv[] = {"tiler", "--meshopt", "--detail", "all", "terrain", "--ws", "w", "--out", "o", "--threads", "3", "--resume", "--tex", "256"};
    EXPECT_EQ(lookOptions(int(std::size(argv)), argv), (std::vector<std::string>{"--meshopt", "--detail", "all", "terrain", "--tex", "256"}));
    writeText(root / "a", "a");
    EXPECT_EQ(fileHash(root / "a"), "af63dc4c8601ec8c");
}

TEST(Layers, EveryLayerHasACommandAndAKnownKind) {
    std::set<std::string> names;
    for (const LayerInfo& l : layerList()) {
        EXPECT_TRUE(names.insert(l.name).second) << l.name << " twice";
        EXPECT_FALSE(l.title.empty()) << l.name;
        EXPECT_FALSE(l.material.empty()) << l.name;
        EXPECT_TRUE((std::set<std::string>{"", "ground", "water", "building", "object", "tree"}.count(l.queryKind))) << l.name;
#ifdef _WIN32
        const std::string cmd = "\"\"" TILER_EXE "\" " + l.name + " --help > NUL 2>&1\"";
#else
        const std::string cmd = "'" TILER_EXE "' " + l.name + " --help > /dev/null 2>&1";
#endif
        EXPECT_EQ(std::system(cmd.c_str()), 0) << "tiler has no command " << l.name;
    }
    EXPECT_GE(names.size(), 20u);
    EXPECT_THROW(layerInfo("nothing"), std::runtime_error);
    EXPECT_NE(viewerPage().find("layers.json"), std::string::npos);
}
