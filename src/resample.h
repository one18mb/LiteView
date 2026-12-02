#pragma once

#include <windows.h>
#include <cstdint>
#include <vector>

// 缩小用的 mip 链：level 0 直接指向解码后的 32bpp 自上而下 DIB，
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

    // 按显示倍率选层：优先让生效倍率落在 [0.5, 1]，把 Lanczos 的采样半径限制住。
    void Select(double displayScale, const uint32_t** outPixels, int* outWidth,
                int* outHeight) const;

private:
    const uint32_t* pixels = nullptr;
    int w = 0;
    int h = 0;
    int stridePx = 0;
    std::vector<MipLevel> levels;
};

// 把图像矩形重采样到 hdc，只处理 clip 内的像素。
// 缩小走 Lanczos3，放大走 Catmull-Rom 双三次。
void DrawImageSmooth(HDC hdc, const MipChain& mips, int dstX, int dstY, int dstW,
                     int dstH, const RECT& clip);
