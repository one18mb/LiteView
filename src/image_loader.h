#pragma once

#include <windows.h>

// 通过 WIC（Windows Imaging Component）解码任意系统支持格式的图片。
// 成功时返回一个 32bpp 顶朝下的 DIB Section，可直接用于 GDI 绘制。
bool LoadImageFromFile(const wchar_t* path,
                       HBITMAP* outBitmap,
                       int* outWidth,
                       int* outHeight,
                       bool* outHasAlpha);
