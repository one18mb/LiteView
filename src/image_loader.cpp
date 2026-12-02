#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <wincodec.h>

#include "image_loader.h"

static void SafeRelease(IUnknown* p)
{
    if (p) p->Release();
}

// 手机拍照常见：orientation 1 正常、3 旋转 180、6 顺时针 90、8 逆时针 90
static UINT ReadOrientation(IWICBitmapFrameDecode* frame)
{
    IWICMetadataQueryReader* reader = nullptr;
    UINT orient = 1;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (FAILED(reader->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v)) ||
            v.vt != VT_UI2) {
            PropVariantClear(&v);
            PropVariantInit(&v);
            if (SUCCEEDED(reader->GetMetadataByName(L"/ifd/{ushort=274}", &v)) && v.vt == VT_UI2)
                orient = v.uiVal;
        } else {
            orient = v.uiVal;
        }
        PropVariantClear(&v);
        reader->Release();
    }
    return orient;
}

bool LoadImageFromFile(const wchar_t* path,
                       HBITMAP* outBitmap,
                       int* outWidth,
                       int* outHeight,
                       bool* outHasAlpha)
{
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    IWICBitmapSource* source = nullptr;
    IWICFormatConverter* converter = nullptr;
    HBITMAP dib = nullptr;
    void* bits = nullptr;
    BITMAPINFO bmi;
    UINT w = 0, h = 0;
    UINT orient = 1;
    WICBitmapTransformOptions opt = WICBitmapTransformRotate0;
    HRESULT hr = E_FAIL;
    bool ok = false;

    if (outBitmap) *outBitmap = nullptr;
    if (outWidth)  *outWidth = 0;
    if (outHeight) *outHeight = 0;
    if (outHasAlpha) *outHasAlpha = false;
    if (!path || !*path || !outBitmap) return false;

    ZeroMemory(&bmi, sizeof(bmi));

    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                          CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                          reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory) goto done;

    hr = factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) goto done;

    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) goto done;

    source = frame;

    // 应用 EXIF 方向，避免手机竖拍照片显示为横躺
    orient = ReadOrientation(frame);
    if (orient == 2)      opt = WICBitmapTransformFlipHorizontal;
    else if (orient == 3) opt = WICBitmapTransformRotate180;
    else if (orient == 4) opt = WICBitmapTransformFlipVertical;
    else if (orient == 6) opt = WICBitmapTransformRotate90;
    else if (orient == 8) opt = WICBitmapTransformRotate270;

    if (opt != WICBitmapTransformRotate0) {
        hr = factory->CreateBitmapFlipRotator(&rotator);
        if (SUCCEEDED(hr) && rotator) {
            hr = rotator->Initialize(frame, opt);
            if (SUCCEEDED(hr)) source = rotator;
        }
    }

    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) goto done;

    // 统一转成预乘 Alpha 的 32bpp
    hr = converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA,
                               WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) goto done;

    hr = converter->GetSize(&w, &h);
    if (FAILED(hr) || w == 0 || h == 0) goto done;
    // GDI 坐标与 DIB 尺寸的现实上限；超出直接拒绝，避免内存与整数溢出
    if (w > 32767 || h > 32767) goto done;
    if (static_cast<unsigned long long>(w) * h > 268435456ull) goto done;

    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(w);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(h);
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) goto done;

    hr = converter->CopyPixels(nullptr, w * 4, w * h * 4, static_cast<BYTE*>(bits));
    if (FAILED(hr)) goto done;

    if (outHasAlpha) {
        const BYTE* px = static_cast<const BYTE*>(bits);
        bool alpha = false;
        const UINT total = w * h;
        for (UINT i = 0; i < total; ++i) {
            if (px[i * 4 + 3] != 0xFF) { alpha = true; break; }
        }
        *outHasAlpha = alpha;
    }

    *outBitmap = dib;
    if (outWidth)  *outWidth = static_cast<int>(w);
    if (outHeight) *outHeight = static_cast<int>(h);
    dib = nullptr;
    ok = true;

done:
    if (dib) DeleteObject(dib);
    SafeRelease(converter);
    SafeRelease(rotator);
    SafeRelease(frame);
    SafeRelease(decoder);
    SafeRelease(factory);
    return ok;
}
