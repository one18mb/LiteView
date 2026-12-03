#pragma once

#include <cstdint>
#include <vector>

// WIC 解码结果：32bpp 预乘 Alpha 的 BGRA，自上而下，行距等于 width。
struct DecodedImage {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
};

// 通过 WIC 解码系统支持的任意格式，EXIF 方向已应用。
bool DecodeImage(const wchar_t* path, DecodedImage* out);
