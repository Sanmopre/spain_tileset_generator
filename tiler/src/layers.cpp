#include "layers.hpp"

#include <stdexcept>
#include <string_view>

#include <nlohmann/json.hpp>

namespace st {

namespace embedded {  // written by embed.cmake
extern const std::string_view layers_json, viewer_html;
}

const std::vector<LayerInfo>& layerList() {
    static const std::vector<LayerInfo> list = [] {
        std::vector<LayerInfo> out;
        const nlohmann::json doc = nlohmann::json::parse(embedded::layers_json);
        for (const nlohmann::json& s : doc.at("steps")) {
            if (s.at("kind").get<std::string>() != "layer") continue;
            LayerInfo l;
            l.name = s.at("name");
            l.title = s.at("title");
            l.material = s.at("material");
            l.isWater = s.value("water", false);
            l.reads = s.at("reads").get<std::vector<std::string>>();
            if (s.contains("query")) {
                l.queryKind = s["query"].at("kind");
                l.queryError = s["query"].at("error");
            }
            out.push_back(std::move(l));
        }
        return out;
    }();
    return list;
}

const LayerInfo& layerInfo(const std::string& name) {
    for (const LayerInfo& l : layerList())
        if (l.name == name) return l;
    throw std::runtime_error("no layer \"" + name + "\" in layers.json");
}

std::string viewerPage() { return std::string(embedded::viewer_html); }

}  // namespace st
