#pragma once

#include <windows.h>

#include <cstddef>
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

// 解码内存中的 PNG 为 32bpp DIB（用于内嵌二维码等小资源）。
// scale > 1 时用最近邻像素复制放大，保持二值图边缘锐利。
HBITMAP LoadPngFromMemory(const void* data, size_t size, int scale = 1);
