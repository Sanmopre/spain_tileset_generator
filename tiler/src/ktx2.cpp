#include "ktx2.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include <gdal_priv.h>
#include <ktx.h>

namespace st {

namespace {
// VkFormat values (vulkan_core.h) for the formats used here.
constexpr ktx_uint32_t kR8G8B8Unorm = 23, kR8G8B8Srgb = 29, kR8G8B8A8Unorm = 37, kR8G8B8A8Srgb = 43;

void check(KTX_error_code e, const char* what) {
    if (e != KTX_SUCCESS) throw std::runtime_error(std::string("ktx2: ") + what + ": " + ktxErrorString(e));
}
}  // namespace

std::vector<uint8_t> encodeKtx2(const std::vector<uint8_t>& pixels, int w, int h, int channels, bool srgb, bool uastc,
                                int quality, float alphaCutoff) {
    if (channels != 3 && channels != 4) throw std::runtime_error("ktx2: 3 or 4 channels");
    // mip chain, 2x2 box filter
    std::vector<std::vector<uint8_t>> levels = {pixels};
    std::vector<std::pair<int, int>> sizes = {{w, h}};
    while (sizes.back().first > 1 || sizes.back().second > 1) {
        const auto [pw, ph] = sizes.back();
        const int nw = std::max(1, pw / 2), nh = std::max(1, ph / 2);
        const auto& src = levels.back();
        std::vector<uint8_t> dst(size_t(nw) * nh * channels);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int c = 0; c < channels; ++c) {
                    int sum = 0, n = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx) {
                            const int sx = std::min(pw - 1, 2 * x + dx), sy = std::min(ph - 1, 2 * y + dy);
                            sum += src[(size_t(sy) * pw + sx) * channels + c];
                            ++n;
                        }
                    dst[(size_t(y) * nw + x) * channels + c] = uint8_t((sum + n / 2) / n);
                }
        levels.push_back(std::move(dst));
        sizes.push_back({nw, nh});
    }
    if (channels == 4 && alphaCutoff > 0) {
        const float cut = alphaCutoff * 255;
        auto share = [&](const std::vector<uint8_t>& px, float gain) {
            size_t n = 0;
            for (size_t i = 3; i < px.size(); i += 4) n += px[i] * gain >= cut;
            return double(n) / double(px.size() / 4);
        };
        const double want = share(levels[0], 1);
        for (size_t l = 1; l < levels.size(); ++l) {
            float lo = 0.25f, hi = 16.f;
            for (int k = 0; k < 14; ++k) {
                const float mid = std::sqrt(lo * hi);
                (share(levels[l], mid) < want ? lo : hi) = mid;
            }
            for (size_t i = 3; i < levels[l].size(); i += 4) levels[l][i] = uint8_t(std::min(255.f, levels[l][i] * hi + 0.5f));
        }
    }

    ktxTextureCreateInfo ci{};
    ci.vkFormat = channels == 4 ? (srgb ? kR8G8B8A8Srgb : kR8G8B8A8Unorm) : (srgb ? kR8G8B8Srgb : kR8G8B8Unorm);
    ci.baseWidth = ktx_uint32_t(w);
    ci.baseHeight = ktx_uint32_t(h);
    ci.baseDepth = 1;
    ci.numDimensions = 2;
    ci.numLevels = ktx_uint32_t(levels.size());
    ci.numLayers = 1;
    ci.numFaces = 1;
    ci.isArray = KTX_FALSE;
    ci.generateMipmaps = KTX_FALSE;
    ktxTexture2* tex = nullptr;
    check(ktxTexture2_Create(&ci, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &tex), "create");
    struct Guard {
        ktxTexture2* t;
        ~Guard() { ktxTexture_Destroy(ktxTexture(t)); }
    } guard{tex};
    for (size_t l = 0; l < levels.size(); ++l)
        check(ktxTexture_SetImageFromMemory(ktxTexture(tex), ktx_uint32_t(l), 0, 0, levels[l].data(), levels[l].size()),
              "set image");

    ktxBasisParams p{};
    p.structSize = sizeof(p);
    p.threadCount = 1;  // tiles are encoded in parallel already
    p.uastc = uastc ? KTX_TRUE : KTX_FALSE;
    if (uastc) {
        p.uastcFlags = KTX_PACK_UASTC_LEVEL_FASTER;
    } else {
        p.compressionLevel = 2;
        p.qualityLevel = ktx_uint32_t(std::clamp(quality, 1, 255));
    }
    check(ktxTexture2_CompressBasisEx(tex, &p), "compress");
    if (uastc) check(ktxTexture2_DeflateZstd(tex, 18), "zstd");

    ktx_uint8_t* bytes = nullptr;
    ktx_size_t len = 0;
    check(ktxTexture_WriteToMemory(ktxTexture(tex), &bytes, &len), "write");
    std::vector<uint8_t> out(bytes, bytes + len);
    free(bytes);
    return out;
}

// A JPEG of the texture set as KTX2 (GDAL decodes it).
std::vector<uint8_t> jpegToKtx2(const std::filesystem::path& jpg, bool normalMap) {
    GDALDataset* d = GDALDataset::FromHandle(GDALOpen(jpg.string().c_str(), GA_ReadOnly));
    if (!d || d->GetRasterCount() < 3) {
        if (d) GDALClose(d);
        throw std::runtime_error("cannot read RGB image " + jpg.string());
    }
    const int w = d->GetRasterXSize(), h = d->GetRasterYSize();
    std::vector<uint8_t> px(size_t(w) * h * 3);
    int bands[3] = {1, 2, 3};
    const CPLErr err = d->RasterIO(GF_Read, 0, 0, w, h, px.data(), w, h, GDT_Byte, 3, bands, 3, 3 * w, 1, nullptr);
    GDALClose(d);
    if (err != CE_None) throw std::runtime_error("cannot read " + jpg.string());
    return encodeKtx2(px, w, h, 3, !normalMap, normalMap);
}

std::vector<uint8_t> rgbaToKtx2(const std::filesystem::path& png, float cutoff) {
    GDALDataset* d = GDALDataset::FromHandle(GDALOpen(png.string().c_str(), GA_ReadOnly));
    if (!d || d->GetRasterCount() != 4) {
        if (d) GDALClose(d);
        throw std::runtime_error("cannot read RGBA image " + png.string());
    }
    const int w = d->GetRasterXSize(), h = d->GetRasterYSize();
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    int bands[4] = {1, 2, 3, 4};
    const CPLErr err = d->RasterIO(GF_Read, 0, 0, w, h, px.data(), w, h, GDT_Byte, 4, bands, 4, 4 * w, 1, nullptr);
    GDALClose(d);
    if (err != CE_None) throw std::runtime_error("cannot read " + png.string());
    return encodeKtx2(px, w, h, 4, true, true, 128, cutoff);
}

// --- a colour picture and a grey one, as red, green, blue and alpha ---------------------------------------------------
namespace {
std::vector<uint8_t> joint(const std::filesystem::path& rgb, const std::filesystem::path& alpha, int& w, int& h) {
    const auto open = [](const std::filesystem::path& p, int bands) {
        GDALDatasetUniquePtr d(GDALDataset::FromHandle(GDALOpen(p.string().c_str(), GA_ReadOnly)));
        if (!d || d->GetRasterCount() != bands) throw std::runtime_error("cannot read image " + p.string() + " of " + std::to_string(bands) + " band(s)");
        return d;
    };
    const auto a = open(rgb, 3), b = open(alpha, 1);
    w = a->GetRasterXSize();
    h = a->GetRasterYSize();
    if (b->GetRasterXSize() != w || b->GetRasterYSize() != h) throw std::runtime_error(alpha.string() + " is not as large as " + rgb.string());
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    int three[3] = {1, 2, 3}, one[1] = {1};
    if (a->RasterIO(GF_Read, 0, 0, w, h, px.data(), w, h, GDT_Byte, 3, three, 4, 4 * w, 1, nullptr) != CE_None ||
        b->RasterIO(GF_Read, 0, 0, w, h, px.data() + 3, w, h, GDT_Byte, 1, one, 4, 4 * w, 1, nullptr) != CE_None)
        throw std::runtime_error("cannot read " + rgb.string());
    return px;
}
}  // namespace

std::vector<uint8_t> jointToKtx2(const std::filesystem::path& rgb, const std::filesystem::path& alpha, bool srgb, float cutoff) {
    int w = 0, h = 0;
    const std::vector<uint8_t> px = joint(rgb, alpha, w, h);
    return encodeKtx2(px, w, h, 4, srgb, true, 128, cutoff);
}

void jointToPng(const std::filesystem::path& rgb, const std::filesystem::path& alpha, const std::filesystem::path& to) {
    int w = 0, h = 0;
    std::vector<uint8_t> px = joint(rgb, alpha, w, h);
    GDALDatasetUniquePtr mem(GetGDALDriverManager()->GetDriverByName("MEM")->Create("", w, h, 4, GDT_Byte, nullptr));
    int bands[4] = {1, 2, 3, 4};
    if (!mem || mem->RasterIO(GF_Write, 0, 0, w, h, px.data(), w, h, GDT_Byte, 4, bands, 4, 4 * w, 1, nullptr) != CE_None) throw std::runtime_error("cannot write " + to.string());
    mem->GetRasterBand(4)->SetColorInterpretation(GCI_AlphaBand);
    CPLStringList options;
    options.AddNameValue("ZLEVEL", "6");
    GDALDatasetUniquePtr out(GetGDALDriverManager()->GetDriverByName("PNG")->CreateCopy(to.string().c_str(), mem.get(), FALSE, options.List(), nullptr, nullptr));
    if (!out) throw std::runtime_error("cannot write " + to.string());
}

}  // namespace st
