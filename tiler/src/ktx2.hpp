// KTX2 / Basis Universal textures (glTF KHR_texture_basisu): GPU-compressed images that stay compressed in video
// memory (about 4-8x smaller than decoded JPEG / PNG), with a full mip chain.
#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace st {

// pixels: w x h x channels (3 or 4), row-major, top row first. ETC1S (small files, for colour imagery) or UASTC + zstd
// (higher quality, for normal maps); srgb marks colour data.
std::vector<uint8_t> encodeKtx2(const std::vector<uint8_t>& pixels, int w, int h, int channels, bool srgb, bool uastc,
                                int quality = 128, float alphaCutoff = 0);
// (alphaCutoff: for leaves cut out by their alpha. The smaller pictures of the mip chain keep the share of the picture that
// passes the cutoff; averaged alpha alone would let the crowns of far trees dissolve.)

// A JPEG of a texture set as KTX2 (GDAL decodes it): colour as ETC1S (sRGB), normal maps as UASTC (linear).
std::vector<uint8_t> jpegToKtx2(const std::filesystem::path& jpg, bool normalMap);
// A PNG with transparency.
std::vector<uint8_t> rgbaToKtx2(const std::filesystem::path& png, float alphaCutoff = 0);
// A JPEG of three colours and a grey one of the same size as its alpha, as KTX2 or as a PNG.
std::vector<uint8_t> jointToKtx2(const std::filesystem::path& rgb, const std::filesystem::path& alpha, bool srgb, float alphaCutoff = 0);
void jointToPng(const std::filesystem::path& rgb, const std::filesystem::path& alpha, const std::filesystem::path& to);

}  // namespace st
