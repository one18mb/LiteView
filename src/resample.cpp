#include "resample.h"

#include <algorithm>
#include <utility>

namespace {

// 预乘 BGRA 直接四通道平均：颜色与 alpha 都保持预乘语义
inline uint32_t Avg4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    const uint32_t bl = ((a & 0xFF) + (b & 0xFF) + (c & 0xFF) + (d & 0xFF) + 2) >> 2;
    const uint32_t gr = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF) +
                         ((c >> 8) & 0xFF) + ((d >> 8) & 0xFF) + 2) >> 2;
    const uint32_t rd = (((a >> 16) & 0xFF) + ((b >> 16) & 0xFF) +
                         ((c >> 16) & 0xFF) + ((d >> 16) & 0xFF) + 2) >> 2;
    const uint32_t al = (((a >> 24) & 0xFF) + ((b >> 24) & 0xFF) +
                         ((c >> 24) & 0xFF) + ((d >> 24) & 0xFF) + 2) >> 2;
    return bl | (gr << 8) | (rd << 16) | (al << 24);
}

} // namespace

void MipChain::Clear()
{
    levels_.clear();
    alpha_ = false;
}

bool MipChain::Build(std::vector<uint32_t>&& bgra, int width, int height)
{
    Clear();
    if (width <= 0 || height <= 0 ||
        bgra.size() < static_cast<size_t>(width) * height) {
        return false;
    }

    try {
        levels_.push_back(MipLevel{ std::move(bgra), width, height });

        // D3D 的 mip 尺寸是逐级向下取整，这里保持一致
        while (levels_.size() < 4 &&
               (levels_.back().w > 8 || levels_.back().h > 8)) {
            const MipLevel& src = levels_.back();
            const int nw = std::max(1, src.w / 2);
            const int nh = std::max(1, src.h / 2);
            MipLevel lv;
            lv.w = nw;
            lv.h = nh;
            lv.px.resize(static_cast<size_t>(nw) * nh);

            for (int y = 0; y < nh; ++y) {
                const int y0 = y * 2;
                const int y1 = std::min(y0 + 1, src.h - 1);
                const uint32_t* row0 = src.px.data() + static_cast<size_t>(y0) * src.w;
                const uint32_t* row1 = src.px.data() + static_cast<size_t>(y1) * src.w;
                uint32_t* dst = lv.px.data() + static_cast<size_t>(y) * nw;
                for (int x = 0; x < nw; ++x) {
                    const int x0 = x * 2;
                    const int x1 = std::min(x0 + 1, src.w - 1);
                    const uint32_t p00 = row0[x0];
                    const uint32_t p01 = row0[x1];
                    const uint32_t p10 = row1[x0];
                    const uint32_t p11 = row1[x1];
                    dst[x] = Avg4(p00, p01, p10, p11);
                    // 这一层正好读到全部源像素，顺手判掉不透明图（省一次整幅遍历）
                    if (!alpha_ &&
                        ((p00 | p01 | p10 | p11) & 0xFF000000u) != 0xFF000000u) {
                        alpha_ = true;
                    }
                }
            }

            levels_.push_back(std::move(lv));
        }

        // 太小、没生成 mip 的图：直接扫 level 0
        if (levels_.size() == 1) {
            const MipLevel& base = levels_[0];
            for (int y = 0; y < base.h && !alpha_; ++y) {
                const uint32_t* row = base.px.data() + static_cast<size_t>(y) * base.w;
                for (int x = 0; x < base.w; ++x) {
                    if ((row[x] & 0xFF000000u) != 0xFF000000u) {
                        alpha_ = true;
                        break;
                    }
                }
            }
        }
    } catch (...) {
        Clear();
        return false;
    }
    return true;
}

bool MipChain::GetLevel(int level, const uint32_t** outPixels, int* outWidth, int* outHeight,
                        int* outStridePx) const
{
    if (level < 0 || level >= LevelCount()) return false;

    const MipLevel& lv = levels_[level];
    *outPixels = lv.px.data();
    *outWidth = lv.w;
    *outHeight = lv.h;
    *outStridePx = lv.w;
    return true;
}
