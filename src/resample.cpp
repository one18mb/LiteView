#include "resample.h"

#include <algorithm>

namespace {

inline uint32_t Avg4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    const uint32_t bl = ((a & 0xFF) + (b & 0xFF) + (c & 0xFF) + (d & 0xFF) + 2) >> 2;
    const uint32_t gr = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF) +
                         ((c >> 8) & 0xFF) + ((d >> 8) & 0xFF) + 2) >> 2;
    const uint32_t rd = (((a >> 16) & 0xFF) + ((b >> 16) & 0xFF) +
                         ((c >> 16) & 0xFF) + ((d >> 16) & 0xFF) + 2) >> 2;
    return bl | (gr << 8) | (rd << 16) | 0xFF000000u;
}

} // namespace

void MipChain::Clear()
{
    pixels = nullptr;
    w = h = 0;
    stridePx = 0;
    alpha = false;
    levels.clear();
}

bool MipChain::Build(const void* bgra, int width, int height, int strideBytes)
{
    Clear();
    if (!bgra || width <= 0 || height <= 0 || strideBytes < width * 4) return false;

    pixels = static_cast<const uint32_t*>(bgra);
    w = width;
    h = height;
    stridePx = strideBytes / 4;

    int cw = width;
    int ch = height;
    const uint32_t* src = pixels;
    int srcStride = stridePx;

    // D3D 的 mip 尺寸是逐级向下取整，这里保持一致
    while (levels.size() < 4 && (cw > 8 || ch > 8)) {
        const int nw = std::max(1, cw / 2);
        const int nh = std::max(1, ch / 2);
        MipLevel lv;
        lv.w = nw;
        lv.h = nh;
        lv.px.resize(static_cast<size_t>(nw) * nh);

        for (int y = 0; y < nh; ++y) {
            const int y0 = y * 2;
            const int y1 = std::min(y0 + 1, ch - 1);
            const uint32_t* row0 = src + static_cast<size_t>(y0) * srcStride;
            const uint32_t* row1 = src + static_cast<size_t>(y1) * srcStride;
            uint32_t* dst = lv.px.data() + static_cast<size_t>(y) * nw;
            for (int x = 0; x < nw; ++x) {
                const int x0 = x * 2;
                const int x1 = std::min(x0 + 1, cw - 1);
                const uint32_t p00 = row0[x0];
                const uint32_t p01 = row0[x1];
                const uint32_t p10 = row1[x0];
                const uint32_t p11 = row1[x1];
                dst[x] = Avg4(p00, p01, p10, p11);
                // 这一层正好读到全部源像素，顺手判掉不透明图（省一次整幅遍历）
                if (!alpha && ((p00 | p01 | p10 | p11) & 0xFF000000u) != 0xFF000000u) {
                    alpha = true;
                }
            }
        }

        levels.push_back(std::move(lv));
        cw = nw;
        ch = nh;
        src = levels.back().px.data();
        srcStride = nw;
    }

    // 太小、没生成 mip 的图：直接扫 level 0
    if (levels.empty()) {
        for (int y = 0; y < h && !alpha; ++y) {
            const uint32_t* row = pixels + static_cast<size_t>(y) * stridePx;
            for (int x = 0; x < w; ++x) {
                if ((row[x] & 0xFF000000u) != 0xFF000000u) {
                    alpha = true;
                    break;
                }
            }
        }
    }
    return true;
}

bool MipChain::GetLevel(int level, const uint32_t** outPixels, int* outWidth, int* outHeight,
                        int* outStridePx) const
{
    if (!Valid() || level < 0 || level >= LevelCount()) return false;

    if (level == 0) {
        *outPixels = pixels;
        *outWidth = w;
        *outHeight = h;
        *outStridePx = stridePx;
    } else {
        const MipLevel& lv = levels[level - 1];
        *outPixels = lv.px.data();
        *outWidth = lv.w;
        *outHeight = lv.h;
        *outStridePx = lv.w;
    }
    return true;
}
