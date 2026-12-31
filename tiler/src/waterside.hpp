// What stands in rivers and lakes: reeds along their shores, rocks in their beds; and how the tiles tell a client where the
// current of a river meets something (the property `in_water`).
#pragma once
#include <string>
#include <vector>

#include "workspace.hpp"

namespace st::waterside {

// Something round that stands in the water: the middle of it and its radius (workspace CRS, metres).
struct Standing { double x = 0, y = 0, r = 0; };

// "longitude latitude height radius", with a ";" after each (clients may get the features of a tile as one text): degrees, and metres (the height of the water there, above the
// ellipsoid). Only what stands in inland water with a known level (Workspace::water).
std::string inWater(const std::vector<Standing>& things, DemCache& dem, const Projector& proj);
extern const char* const kInWaterMeaning;  // for the schema

// Wet banks: darkens a tile's photo (px x px, RGB) where the ground is at most half a metre above a river or lake, and on their
// beds near the shore. Tiles without inland water, and those whose texels are wider than such a bank, stay as they are.
void wetBanks(Sampler& sampler, const Projector& proj, const GeoRect& r, int px, std::vector<uint8_t>& rgb);

}  // namespace st::waterside
