#pragma once

#include <cstdint>
#include <vector>

// 缩小用的 mip 链：level 0 指向解码后的 32bpp 自上而下 DIB，
// level 1..N 是本对象持有的逐级 1/2 盒式平均结果。
struct MipLevel {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
};

class MipChain {
public:
    void Clear();
    bool Build(const void* bgra, int width, int height, int strideBytes);
    bool Valid() const { return pixels != nullptr && w > 0 && h > 0; }

    int Width() const { return w; }
    int Height() const { return h; }
    int LevelCount() const { return 1 + static_cast<int>(levels.size()); }
    // 源图是否有非 255 的 alpha；用于跳过不透明图的混合与清屏
    bool HasAlpha() const { return alpha; }

    bool GetLevel(int level, const uint32_t** outPixels, int* outWidth, int* outHeight,
                  int* outStridePx) const;

private:
    const uint32_t* pixels = nullptr;
    int w = 0;
    int h = 0;
    int stridePx = 0;
    bool alpha = false;
    std::vector<MipLevel> levels;
};
