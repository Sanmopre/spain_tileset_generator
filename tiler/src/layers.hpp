// The layers of the tileset, from tiler/layers.json: the same list tools/pipeline.py and the atlas app read. It is built
// into the program.
#pragma once
#include <string>
#include <vector>

namespace st {

struct LayerInfo {
    std::string name, title;
    std::string material;            // the material family a client draws it with
    bool isWater = false;
    std::vector<std::string> reads;  // build steps of the workspace whose results it draws
    std::string queryKind;           // ground, water, building, object, tree; "": gives no answers to queries
    double queryError = 0;           // simplification for the queries, m
};

const std::vector<LayerInfo>& layerList();         // in the order they are drawn and built
const LayerInfo& layerInfo(const std::string& name);  // throws for a name that is not in the list

std::string viewerPage();  // tiler/viewer/index.html

}  // namespace st
