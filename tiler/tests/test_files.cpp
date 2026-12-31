// Files and parallel work: a failure is always told, and never leaves half a file behind.
#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "commands.hpp"
#include "common.hpp"
#include "invented.hpp"
#include "materials.hpp"

#include <set>

using namespace st;

namespace {
struct Folder {
    fs::path path = fs::temp_directory_path() / (std::string("tiler_test_files_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    Folder() { fs::remove_all(path); fs::create_directories(path); }
    ~Folder() { std::error_code ec; fs::remove_all(path, ec); }
};
size_t filesIn(const fs::path& p) { return size_t(std::distance(fs::directory_iterator(p), fs::directory_iterator())); }
}

TEST(Files, WritesAndReplaces) {
    Folder dir;
    writeFile(dir.path / "a" / "tile.glb", {1, 2, 3});
    writeFile(dir.path / "a" / "tile.glb", {4, 5});
    EXPECT_EQ(fs::file_size(dir.path / "a" / "tile.glb"), 2u);
    writeJson(dir.path / "a" / "t.json", {{"x", 1}});
    EXPECT_EQ(readJsonFile(dir.path / "a" / "t.json")["x"], 1);
    EXPECT_EQ(filesIn(dir.path / "a"), 2u);  // no .part left
}

TEST(Files, AFailedWriteThrowsAndKeepsTheOldFile) {
    Folder dir;
    const fs::path file = dir.path / "tile.glb";
    writeFile(file, {1, 2, 3});
    fs::create_directories(dir.path / "tile.glb.part");  // the new bytes cannot be written there
    EXPECT_THROW(writeFile(file, {4}), std::runtime_error);
    EXPECT_EQ(fs::file_size(file), 3u);
    fs::create_directories(dir.path / "folder" / "inside");
    EXPECT_THROW(writeFile(dir.path / "folder", {4}), std::runtime_error);  // cannot take the name of a folder
    EXPECT_FALSE(fs::exists(dir.path / "folder.part"));
}

#ifdef __linux__
TEST(Files, AFullDiskThrows) {
    std::ofstream full("/dev/full");
    if (!full) GTEST_SKIP();
    Folder dir;
    fs::create_symlink("/dev/full", dir.path / "tile.glb.part");  // takes every byte and says "no space left"
    EXPECT_THROW(writeFile(dir.path / "tile.glb", std::vector<uint8_t>(10)), std::runtime_error);  // fails only on close
    fs::create_symlink("/dev/full", dir.path / "t.json.part");
    EXPECT_THROW(writeJson(dir.path / "t.json", {{"x", 1}}), std::runtime_error);
    EXPECT_FALSE(fs::exists(dir.path / "tile.glb"));
    EXPECT_FALSE(fs::exists(dir.path / "t.json"));
}
#endif

TEST(Parallel, DoesEverythingOnce) {
    std::vector<int> seen(1000);
    parallelFor(seen.size(), 8, [&](size_t i, unsigned) { ++seen[i]; });
    EXPECT_EQ(std::count(seen.begin(), seen.end(), 1), 1000);
    parallelFor(0, 8, [&](size_t, unsigned) { FAIL(); });
}

TEST(Parallel, AnErrorReachesTheCallerAndStopsTheRest) {
    std::atomic<size_t> calls{0};
    try {
        parallelFor(100000, 4, [&](size_t i, unsigned) {
            ++calls;
            if (i == 10) throw std::runtime_error("bad tile");
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        });
        FAIL() << "nothing was thrown";
    } catch (const std::runtime_error& e) {
        EXPECT_STREQ(e.what(), "bad tile");
    }
    EXPECT_LT(calls.load(), 50000u);
}

// One tile that cannot be written: the layer says so (it used to leave a hole and report success), keeps the finished
// tiles, and --resume makes the missing one.
TEST(Terrain, AFailedTileFailsTheLayerAndResumeMakesIt) {
    GDALAllRegister();
    Folder dir;
    const fs::path ws = dir.path / "ws", out = dir.path / "out";
    invented::makeWorkspace(ws, out);
    TerrainOptions o;
    o.ws = ws;
    o.out = out;
    o.leafLevel = 16;
    o.geomLevel = 14;
    o.tex = o.classTex = 64;
    o.threads = 2;
    ASSERT_EQ(runTerrain(o), 0);
    std::map<std::string, uintmax_t> good;
    for (auto& e : fs::recursive_directory_iterator(out / "terrain"))
        if (e.path().extension() == ".glb") good[fs::relative(e.path(), out / "terrain").generic_string()] = e.file_size();
    ASSERT_GT(good.size(), 3u);

    fs::remove_all(out);
    const fs::path blocked = out / "terrain" / good.rbegin()->first;
    fs::create_directories(blocked / "in_the_way");
    o.resume = true;  // (a fresh start would remove what is in the way)
    EXPECT_THROW(runTerrain(o), std::runtime_error);
    EXPECT_FALSE(fs::exists(out / "terrain" / "tileset.json"));
    EXPECT_TRUE(fs::exists(out / "terrain" / "unfinished.txt"));

    fs::remove_all(blocked);
    ASSERT_EQ(runTerrain(o), 0);
    EXPECT_FALSE(fs::exists(out / "terrain" / "unfinished.txt"));
    for (auto& [name, size] : good) EXPECT_EQ(fs::file_size(out / "terrain" / name), size) << name;
}


// The contract files that other programs read say what the code does.
TEST(Contract, TilesetFormatAndSurfaceMaterials) {
    const json format = readJsonFile(fs::path(CONTRACT_DIR) / "tileset.json");
    EXPECT_EQ(format.value("format", -1), kTilesetFormat) << "contract/tileset.json and kTilesetFormat differ";
    const json doc = tilesetDoc(json::object(), 1.0);
    EXPECT_EQ(doc["asset"]["extras"]["digital_twin"]["format"], kTilesetFormat);
    EXPECT_EQ(tilesetDoc(json::object(), 1.0, {{"digital_twin", {{"layer", "x"}}}})["asset"]["extras"]["digital_twin"]["layer"], "x");
    EXPECT_EQ(doc["asset"]["generator"].get<std::string>().rfind("tiler ", 0), 0u);

    const json surfaces = readJsonFile(fs::path(CONTRACT_DIR) / "surface_materials.json");
    std::set<std::string> listed, real;
    for (const auto& id : surfaces["materials"]) listed.insert(id.get<std::string>());
    for (const auto& [id, p] : st::materials::catalogue().items()) real.insert(id);
    EXPECT_EQ(listed, real) << "contract/surface_materials.json does not list the materials of materials.cpp";
    for (const auto& [cls, id] : surfaces["landcover"].items()) {
        EXPECT_EQ(st::materials::idForLandcoverClass(cls), id.get<std::string>()) << cls;
        EXPECT_TRUE(real.count(id.get<std::string>())) << id;
    }
}
