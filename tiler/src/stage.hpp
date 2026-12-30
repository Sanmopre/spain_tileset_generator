// Builds a layer beside the finished one and puts it in its place at the end: a missing input, a failed tile or a full disk
// leaves the last good layer as it was.
//
//   <out>/.building/<layer>/   the layer while it is being made (terrain keeps it when it stops, for --resume)
//   <out>/.built/<layer>.json  what the layer was made from, also for one that has nothing to draw: tools/pipeline.py compares
//                              it with the workspace to tell which layers are out of date
#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace st {

struct StageRequest {
    std::string layer;                 // its folder in the tileset, and its name in layers.json (query: not in the list)
    std::filesystem::path ws, out;     // workspace ("" for query) and tileset
    bool resume = false;               // go on with what an earlier run left in .building
    bool keep = false;                 // leave it there when this run fails
    std::vector<std::string> options;  // the command line, for the note about what it was made from
};

// `run` writes <folder>/<layer>/ (nothing, or no tileset, when there is nothing to draw) and maybe files that belong to the
// whole tileset (<folder>/*.json), and returns its exit code. Throws when an input that the workspace lists is missing.
int buildStaged(const StageRequest& r, const std::function<int(const std::filesystem::path& folder)>& run);

// The options that decide how a layer looks: without folders of input and output, threads and --resume.
std::vector<std::string> lookOptions(int argc, const char* const* argv);

// 64 bit FNV-1a of a file, as 16 hex digits (tools/pipeline.py computes the same).
std::string fileHash(const std::filesystem::path& p);

}  // namespace st
