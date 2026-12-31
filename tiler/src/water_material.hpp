// The glTF material of every water surface: what a client knows it by (water.cpp).
#pragma once
#include <string>

#include <nlohmann/json.hpp>

namespace st {

nlohmann::json waterMaterial(bool flowing, double offset, const std::string& crs);

}  // namespace st
