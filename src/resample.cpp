#include "resample.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

const double kPi = 3.14159265358979323846;
const int kMaxTaps = 64;

// Catmull-Rom 双三次：放大用，4 抽头，比双线性锐利但不过冲。
double Cubic(double x)
{
    x = std::fabs(x);
    if (x < 1.0) return (1.5 * x - 2.5) * x * x + 1.0;
    if (x < 2.0) return ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0;
    return 0.0;
}

// Lanczos3：缩小用，行业常用的高质量低通核。
double Lanczos3(double x)
{
    x = std::fabs(x);
    if (x < 1e-8) return 1.0;
    if (x >= 3.0) return 0.0;
    const double px = kPi * x;
    return (std::sin(px) / px) * (std::sin(px / 3.0) / (px / 3.0));
}

struct Taps {
    int first = 0;
    int count = 0;
    double w[kMaxTaps] = {};
};

// center 是源像素中心坐标（源像素 i 的中心即 i），scale 是每个源像素占几个目标像素。
void MakeTaps(double center, double scale, int srcSize, Taps* taps)
{
    const bool down = scale < 1.0;
    const double radius = down ? 3.0 / scale : 2.0;

    int first = static_cast<int>(std::ceil(center - radius));
    int last = static_cast<int>(std::floor(center + radius));
    if (first < 0) first = 0;
    if (last > srcSize - 1) last = srcSize - 1;
    if (last - first + 1 > kMaxTaps) last = first + kMaxTaps - 1;

    taps->first = first;
    taps->count = last - first + 1;

    if (taps->count <= 0) {
        int i = static_cast<int>(std::lround(center));
        i = std::max(0, std::min(srcSize - 1, i));
        taps->first = i;
        taps->count = 1;
        taps->w[0] = 1.0;
        return;
    }

    double sum = 0.0;
    for (int k = 0; k < taps->count; ++k) {
        const double d = static_cast<double>(first + k) - center;
        const double w = down ? Lanczos3(d * scale) : Cubic(d);
        taps->w[k] = w;
        sum += w;
    }
    if (sum == 0.0) {
        int i = static_cast<int>(std::lround(center));
        i = std::max(0, std::min(srcSize - 1, i));
        taps->first = i;
        taps->count = 1;
        taps->w[0] = 1.0;
        return;
    }
    for (int k = 0; k < taps->count; ++k) taps->w[k] /= sum;
}

inline uint8_t ToByte(double v)
{
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return static_cast<uint8_t>(v + 0.5);
}

inline uint32_t Pack(double b, double g, double r)
{
    return static_cast<uint32_t>(ToByte(b)) |
           (static_cast<uint32_t>(ToByte(g)) << 8) |
           (static_cast<uint32_t>(ToByte(r)) << 16) | 0xFF000000u;
}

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

    while (levels.size() < 4 && (cw > 8 || ch > 8)) {
        const int nw = (cw + 1) / 2;
        const int nh = (ch + 1) / 2;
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
                dst[x] = Avg4(row0[x0], row0[x1], row1[x0], row1[x1]);
            }
        }

        levels.push_back(std::move(lv));
        cw = nw;
        ch = nh;
        src = levels.back().px.data();
        srcStride = nw;
    }
    return true;
}

void MipChain::Select(double displayScale, const uint32_t** outPixels, int* outWidth,
                      int* outHeight) const
{
    int level = 0;
    if (displayScale > 0.0 && displayScale < 1.0) {
        const double want = std::floor(std::log2(1.0 / displayScale));
        if (want > 0.0) level = static_cast<int>(want);
        if (level > static_cast<int>(levels.size())) level = static_cast<int>(levels.size());
        while (level < static_cast<int>(levels.size()) &&
               displayScale * (1 << level) < 0.5) {
            ++level;
        }
    }

    if (level == 0 || levels.empty()) {
        *outPixels = pixels;
        *outWidth = w;
        *outHeight = h;
    } else {
        const MipLevel& lv = levels[level - 1];
        *outPixels = lv.px.data();
        *outWidth = lv.w;
        *outHeight = lv.h;
    }
}

void DrawImageSmooth(HDC hdc, const MipChain& mips, int dstX, int dstY, int dstW,
                     int dstH, const RECT& clip)
{
    if (!mips.Valid() || dstW <= 0 || dstH <= 0) return;

    RECT img = { dstX, dstY, dstX + dstW, dstY + dstH };
    RECT vis;
    if (!IntersectRect(&vis, &img, &clip)) return;

    const int vw = vis.right - vis.left;
    const int vh = vis.bottom - vis.top;
    if (vw <= 0 || vh <= 0) return;

    const uint32_t* src = nullptr;
    int sw = 0;
    int sh = 0;
    mips.Select(static_cast<double>(dstW) / mips.Width(), &src, &sw, &sh);
    if (!src || sw <= 0 || sh <= 0) return;

    // 用选中层的实际像素尺寸算倍率，避免奇数尺寸取整带来的边缘错位
    const double scaleX = static_cast<double>(dstW) / sw;
    const double scaleY = static_cast<double>(dstH) / sh;
    if (scaleX <= 0.0 || scaleY <= 0.0) return;

    std::vector<Taps> xt(static_cast<size_t>(vw));
    std::vector<Taps> yt(static_cast<size_t>(vh));

    for (int i = 0; i < vw; ++i) {
        const double c = ((vis.left + i + 0.5) - dstX) / scaleX - 0.5;
        MakeTaps(c, scaleX, sw, &xt[i]);
    }
    for (int j = 0; j < vh; ++j) {
        const double c = ((vis.top + j + 0.5) - dstY) / scaleY - 0.5;
        MakeTaps(c, scaleY, sh, &yt[j]);
    }

    int minRow = sh;
    int maxRow = -1;
    for (const Taps& t : yt) {
        minRow = std::min(minRow, t.first);
        maxRow = std::max(maxRow, t.first + t.count - 1);
    }
    if (maxRow < minRow) return;

    const int rows = maxRow - minRow + 1;
    static std::vector<uint32_t> mid;
    mid.resize(static_cast<size_t>(vw) * rows);

    // 横向：每个被用到的源行 -> 可见宽度
    for (int r = 0; r < rows; ++r) {
        const uint32_t* srow = src + static_cast<size_t>(minRow + r) * sw;
        uint32_t* drow = mid.data() + static_cast<size_t>(r) * vw;
        for (int i = 0; i < vw; ++i) {
            const Taps& t = xt[i];
            double b = 0.0, g = 0.0, rr = 0.0;
            for (int k = 0; k < t.count; ++k) {
                const uint32_t p = srow[t.first + k];
                const double w = t.w[k];
                b += (p & 0xFF) * w;
                g += ((p >> 8) & 0xFF) * w;
                rr += ((p >> 16) & 0xFF) * w;
            }
            drow[i] = Pack(b, g, rr);
        }
    }

    static HDC outDC = nullptr;
    static HBITMAP outBmp = nullptr;
    static uint32_t* outBits = nullptr;
    static int outW = 0;
    static int outH = 0;

    if (!outDC) outDC = CreateCompatibleDC(hdc);
    if (!outDC) return;

    if (outW != vw || outH != vh || !outBits) {
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = vw;
        bmi.bmiHeader.biHeight = -vh;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP nb = CreateDIBSection(outDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!nb || !bits) {
            if (nb) DeleteObject(nb);
            return;
        }
        SelectObject(outDC, nb);
        if (outBmp) DeleteObject(outBmp);
        outBmp = nb;
        outBits = static_cast<uint32_t*>(bits);
        outW = vw;
        outH = vh;
    }

    // 纵向：源行 -> 可见高度
    for (int j = 0; j < vh; ++j) {
        const Taps& t = yt[j];
        uint32_t* drow = outBits + static_cast<size_t>(j) * vw;
        for (int i = 0; i < vw; ++i) {
            double b = 0.0, g = 0.0, rr = 0.0;
            for (int k = 0; k < t.count; ++k) {
                const uint32_t p =
                    mid[static_cast<size_t>(t.first + k - minRow) * vw + i];
                const double w = t.w[k];
                b += (p & 0xFF) * w;
                g += ((p >> 8) & 0xFF) * w;
                rr += ((p >> 16) & 0xFF) * w;
            }
            drow[i] = Pack(b, g, rr);
        }
    }

    BitBlt(hdc, vis.left, vis.top, vw, vh, outDC, 0, 0, SRCCOPY);
}
