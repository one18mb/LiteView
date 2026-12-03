#pragma once

#include <cstdint>
#include <vector>

// 缩小用的 mip 链：level 0 是解码得到的 32bpp 预乘 BGRA（自上而下），
// 由本对象持有；level 1..N 为逐级 1/2 盒式平均结果。
struct MipLevel {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
};

class MipChain {
public:
    void Clear();
    // 接管解码像素（32bpp 预乘 BGRA），生成最多 4 层 mip
    bool Build(std::vector<uint32_t>&& bgra, int width, int height);
    bool Valid() const { return !levels_.empty(); }

    int Width() const { return levels_.empty() ? 0 : levels_[0].w; }
    int Height() const { return levels_.empty() ? 0 : levels_[0].h; }
    int LevelCount() const { return static_cast<int>(levels_.size()); }
    // 源图是否有非 255 的 alpha；用于跳过不透明图的混合与清屏
    bool HasAlpha() const { return alpha_; }

    bool GetLevel(int level, const uint32_t** outPixels, int* outWidth, int* outHeight,
                  int* outStridePx) const;

private:
    std::vector<MipLevel> levels_;
    bool alpha_ = false;
};
