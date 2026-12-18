#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "image_loader.h"
#include "resample.h"
#include "viewer.h"

// 缩放上限 256 倍：1x1 图在最小窗口（256px）下刚好铺满
static const double kMinScale = 0.10;
static const double kMaxScale = 256.0;
static const double kLadder[] = { 0.125, 0.25, 0.5, 1.0, 2.0, 3.0, 4.0, 8.0, 16.0,
                                  32.0, 64.0, 128.0, 256.0 };
static const int kLadderCount = static_cast<int>(sizeof(kLadder) / sizeof(kLadder[0]));
static const int kMinClientPx = 256;

Viewer g;
D3DRenderer g_renderer;

static double ClampD(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void ChromeSize(int* cw, int* ch)
{
    RECT r = { 0, 0, 100, 100 };
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    if (cw) *cw = (r.right - r.left) - 100;
    if (ch) *ch = (r.bottom - r.top) - 100;
}

int MinClientPx()
{
    HDC dc = GetDC(nullptr);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    if (dpi <= 0) dpi = 96;
    return static_cast<int>(kMinClientPx * (static_cast<double>(dpi) / 96.0));
}

// 旋转 90°/270° 时显示宽高互换
static int DispW()
{
    return (g.rot & 1) ? g.h : g.w;
}

static int DispH()
{
    return (g.rot & 1) ? g.w : g.h;
}

std::wstring CurrentPath()
{
    if (g.index < 0 || g.index >= static_cast<int>(g.files.size())) return std::wstring();
    return g.dir + L"\\" + g.files[g.index];
}

static bool IsImageFile(const wchar_t* name)
{
    static const wchar_t* exts[] = {
        L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff",
        L".webp", L".ico", L".jxl", L".heic", L".heif", L".avif", L".wdp", L".jxr"
    };
    const wchar_t* dot = wcsrchr(name, L'.');
    if (!dot) return false;
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); ++i) {
        if (_wcsicmp(dot, exts[i]) == 0) return true;
    }
    return false;
}

// ---------- 布局与缩放 ----------

static void CenterOffsets()
{
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    int dw = static_cast<int>(lround(DispW() * g.scale));
    int dh = static_cast<int>(lround(DispH() * g.scale));
    g.offX = (rc.right - dw) / 2;
    g.offY = (rc.bottom - dh) / 2;
}

void ClampOffsets()
{
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    int cw = rc.right, ch = rc.bottom;
    int dw = static_cast<int>(lround(DispW() * g.scale));
    int dh = static_cast<int>(lround(DispH() * g.scale));

    if (dw <= cw) {
        g.offX = (cw - dw) / 2;
    } else {
        if (g.offX > 0) g.offX = 0;
        if (g.offX < cw - dw) g.offX = cw - dw;
    }
    if (dh <= ch) {
        g.offY = (ch - dh) / 2;
    } else {
        if (g.offY > 0) g.offY = 0;
        if (g.offY < ch - dh) g.offY = ch - dh;
    }
}

void RecalcFit()
{
    if (DispW() <= 0 || DispH() <= 0) return;
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    double s = std::min(static_cast<double>(rc.right) / DispW(),
                        static_cast<double>(rc.bottom) / DispH());
    g.scale = std::min(s, kMaxScale);
    g.fit = true;
    CenterOffsets();
}

void SetScale(double scale, POINT anchor)
{
    if (g.w <= 0 || g.h <= 0) return;
    scale = ClampD(scale, kMinScale, kMaxScale);
    if (g.scale <= 0) return;

    double ix = (anchor.x - g.offX) / g.scale;
    double iy = (anchor.y - g.offY) / g.scale;

    g.scale = scale;
    g.fit = false;
    g.offX = static_cast<int>(lround(anchor.x - ix * g.scale));
    g.offY = static_cast<int>(lround(anchor.y - iy * g.scale));

    ClampOffsets();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void LadderStep(int dir, POINT anchor)
{
    if (g.w <= 0 || g.h <= 0) return;
    double cur = g.scale;
    double target = cur;
    const double eps = 1e-6;

    if (dir > 0) {
        for (int i = 0; i < kLadderCount; ++i) {
            if (kLadder[i] > cur + eps) { target = kLadder[i]; break; }
        }
    } else {
        for (int i = kLadderCount - 1; i >= 0; --i) {
            if (kLadder[i] < cur - eps) { target = kLadder[i]; break; }
        }
    }
    if (target != cur) SetScale(target, anchor);
}

void FitWindowToImage()
{
    if (DispW() <= 0 || DispH() <= 0) return;

    if (g.fullscreen) {
        RecalcFit();
        InvalidateRect(g.hwnd, nullptr, FALSE);
        return;
    }

    int chw = 0, chh = 0;
    ChromeSize(&chw, &chh);

    MONITORINFO mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);

    int maxCW = (mi.rcWork.right - mi.rcWork.left) - chw;
    int maxCH = (mi.rcWork.bottom - mi.rcWork.top) - chh;
    int minC = MinClientPx();

    const int iw = DispW();
    const int ih = DispH();
    int cw = 0, ch = 0;
    if (iw > maxCW || ih > maxCH) {
        // 有一边超出屏幕：两边按同一比例缩小，窗口跟着图走，避免窗口与图像比例不一致
        double s = std::min(static_cast<double>(maxCW) / iw,
                            static_cast<double>(maxCH) / ih);
        cw = static_cast<int>(lround(iw * s));
        ch = static_cast<int>(lround(ih * s));
        if (cw < minC) cw = minC;
        if (ch < minC) ch = minC;
    } else {
        cw = iw < minC ? minC : iw;
        ch = ih < minC ? minC : ih;
    }

    int outerW = cw + chw;
    int outerH = ch + chh;
    int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - outerW) / 2;
    int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - outerH) / 2;

    // 最大化时先还原，否则 SetWindowPos 不会退出最大化，标题栏仍显示“还原窗口”图标
    if (IsZoomed(g.hwnd)) ShowWindow(g.hwnd, SW_RESTORE);

    SetWindowPos(g.hwnd, nullptr, x, y, outerW, outerH,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RecalcFit();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// 仅旋转当前显示，不改文件；切图后由 LoadImage 复位
void RotateImage(int dir)
{
    if (g.w <= 0 || g.h <= 0) return;
    g.rot = (g.rot + (dir > 0 ? 1 : 3)) & 3;
    if (g.fit) {
        RecalcFit();
    } else {
        CenterOffsets();
        ClampOffsets();
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
    UpdateWindow(g.hwnd);
}

void OnClientSizeChanged(int width, int height)
{
    if (g.w > 0) {
        if (g.fit) RecalcFit();
        else ClampOffsets();
    }
    if (width > 0 && height > 0 && g_renderer.IsReady()) {
        g_renderer.Resize(width, height);
    }
}

// ---------- 标题 ----------

static void UpdateTitle()
{
    if (!g.hwnd) return;
    if (g.w <= 0 || g.files.empty()) {
        SetWindowTextW(g.hwnd, L"看图");
        return;
    }
    std::wstring name = g.files[g.index];
    std::wstring title = name + L" \u00B7 " +
        std::to_wstring(g.index + 1) + L"/" + std::to_wstring(g.files.size()) +
        L" \u00B7 " + std::to_wstring(g.w) + L"\u00D7" + std::to_wstring(g.h);
    SetWindowTextW(g.hwnd, title.c_str());
}

// ---------- 载入与导航 ----------

static void ListImages(const std::wstring& dir, std::vector<std::wstring>* out)
{
    out->clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!IsImageFile(fd.cFileName)) continue;
            out->push_back(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(out->begin(), out->end(),
              [](const std::wstring& a, const std::wstring& b) {
                  return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
              });
}

static void BuildList(const std::wstring& fullPath)
{
    WCHAR buf[MAX_PATH] = {};
    wcsncpy(buf, fullPath.c_str(), MAX_PATH - 1);
    PathRemoveFileSpecW(buf);

    g.dir = buf;
    ListImages(g.dir, &g.files);

    g.index = 0;
    const wchar_t* name = PathFindFileNameW(fullPath.c_str());
    for (size_t i = 0; i < g.files.size(); ++i) {
        if (_wcsicmp(g.files[i].c_str(), name) == 0) {
            g.index = static_cast<int>(i);
            break;
        }
    }
}

static bool LoadImage(const std::wstring& path, bool refit = true,
                      bool resetRotation = true)
{
    DecodedImage img;
    if (!DecodeImage(path.c_str(), &img)) return false;

    // 设备可能在解码期间已建好；这里同时拿到纹理尺寸上限
    g_renderer.WaitReady();
    const int maxDim = g_renderer.MaxImageDimension();
    if (maxDim > 0 && (img.w > maxDim || img.h > maxDim)) {
        WCHAR msg[160];
        _snwprintf(msg, 160,
                   L"图片尺寸 %d × %d 超出显卡纹理上限（单边最大 %d 像素），无法显示。",
                   img.w, img.h, maxDim);
        MessageBoxW(g.hwnd, msg, L"看图", MB_OK | MB_ICONWARNING);
        return false;
    }

    MipChain mips;
    if (!mips.Build(std::move(img.px), img.w, img.h)) return false;

    if (resetRotation) g.rot = 0;
    g.w = img.w;
    g.h = img.h;
    g_renderer.SetImage(mips);

    if (refit) RecalcFit();
    UpdateTitle();
    InvalidateRect(g.hwnd, nullptr, FALSE);
    return true;
}

static void ReloadAfterDeviceLoss()
{
    if (g.w <= 0) return;
    std::wstring path = CurrentPath();
    if (!path.empty()) LoadImage(path, false, false);
}

void OpenPath(const std::wstring& path)
{
    std::wstring target = path;
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        std::vector<std::wstring> names;
        ListImages(path, &names);
        if (names.empty()) return;
        target = path + L"\\" + names.front();
    }
    BuildList(target);
    if (LoadImage(target)) FitWindowToImage();
}

void Step(int delta)
{
    if (g.files.empty()) return;
    int next = g.index + delta;
    if (next < 0 || next >= static_cast<int>(g.files.size())) return;
    g.index = next;
    if (!LoadImage(CurrentPath())) g.index -= delta; // 坏文件：静默回退
}

void RenderFrame()
{
    ViewState v;
    RECT rc = {};
    GetClientRect(g.hwnd, &rc);
    v.clientW = rc.right;
    v.clientH = rc.bottom;
    v.imageW = DispW();
    v.imageH = DispH();
    v.scale = g.scale;
    v.offX = g.offX;
    v.offY = g.offY;
    v.rotation = g.rot;
    v.sharpen = g.sharpen;
    if (!g_renderer.Draw(v)) {
        ReloadAfterDeviceLoss();
    }
}
