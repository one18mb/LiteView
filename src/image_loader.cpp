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

bool DecodeImage(const wchar_t* path, DecodedImage* out)
{
    if (out) {
        out->px.clear();
        out->w = 0;
        out->h = 0;
    }
    if (!path || !*path || !out) return false;

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IWICImagingFactory,
                                reinterpret_cast<void**>(&factory))) ||
        !factory) {
        return false;
    }

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapFlipRotator* rotator = nullptr;
    IWICBitmapSource* source = nullptr;
    IWICFormatConverter* converter = nullptr;
    UINT w = 0, h = 0;
    UINT orient = 1;
    WICBitmapTransformOptions opt = WICBitmapTransformRotate0;
    bool ok = false;

    do {
        if (FAILED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnDemand,
                                                      &decoder)) ||
            !decoder) {
            break;
        }
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame) break;

        source = frame;

        // 应用 EXIF 方向，避免手机竖拍照片显示为横躺
        orient = ReadOrientation(frame);
        if (orient == 2)      opt = WICBitmapTransformFlipHorizontal;
        else if (orient == 3) opt = WICBitmapTransformRotate180;
        else if (orient == 4) opt = WICBitmapTransformFlipVertical;
        else if (orient == 6) opt = WICBitmapTransformRotate90;
        else if (orient == 8) opt = WICBitmapTransformRotate270;

        if (opt != WICBitmapTransformRotate0) {
            if (FAILED(factory->CreateBitmapFlipRotator(&rotator)) || !rotator) break;
            if (FAILED(rotator->Initialize(frame, opt))) break;
            source = rotator;
        }

        if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) break;
        // 统一转成预乘 Alpha 的 32bpp
        if (FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom))) {
            break;
        }

        if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) break;
        // 解码上限：32767 边长 / 2.68 亿像素，避免内存与整数溢出
        if (w > 32767 || h > 32767) break;
        if (static_cast<unsigned long long>(w) * h > 268435456ull) break;

        try {
            out->px.resize(static_cast<size_t>(w) * h);
        } catch (...) {
            break;
        }
        if (FAILED(converter->CopyPixels(nullptr, w * 4, w * h * 4,
                                         reinterpret_cast<BYTE*>(out->px.data())))) {
            break;
        }

        out->w = static_cast<int>(w);
        out->h = static_cast<int>(h);
        ok = true;
    } while (false);

    if (!ok) {
        out->px.clear();
        out->px.shrink_to_fit();
    }
    SafeRelease(converter);
    SafeRelease(rotator);
    SafeRelease(frame);
    SafeRelease(decoder);
    SafeRelease(factory);
    return ok;
}
