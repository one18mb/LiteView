#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "image_loader.h"
#include "assoc.h"
#include "resample.h"
#include "render_d3d.h"

static const wchar_t* kClass = L"LiteViewWindow";

// 缩放上限 256 倍：1x1 图在最小窗口（256px）下刚好铺满
static const double kMinScale = 0.10;
static const double kMaxScale = 256.0;
static const double kLadder[] = { 0.125, 0.25, 0.5, 1.0, 2.0, 3.0, 4.0, 8.0, 16.0,
                                  32.0, 64.0, 128.0, 256.0 };
static const int kLadderCount = static_cast<int>(sizeof(kLadder) / sizeof(kLadder[0]));
static const int kMinClientPx = 256;

static const UINT kIdTopmost = 1;
static const UINT kIdPrev = 2;
static const UINT kIdNext = 3;
static const UINT kIdFit = 4;
static const UINT kIdActual = 5;
static const UINT kIdInfo = 6;
static const UINT kIdAssoc = 8;
static const UINT kIdFullscreen = 7;
static const UINT kIdSharp = 9;
static const UINT kIdDefaultSize = 10;
static const UINT kIdRotateCW = 11;
static const UINT kIdRotateCCW = 12;

static const int IDD_INFO = 101;
static const int IDC_INFO_TEXT = 1001;

struct Viewer {
    HBITMAP bmp = nullptr;
    int w = 0, h = 0;
    double scale = 1.0;
    bool fit = true;
    int offX = 0, offY = 0;
    bool drag = false;
    POINT dragPt = {};
    bool topmost = false;
    bool fullscreen = false;
    bool sharpen = false;
    int rot = 0;   // 0/1/2/3 = 0°/90°/180°/270°，仅当前图有效
    MipChain mips;
    LONG savedStyle = 0;
    RECT savedRect = {};
    std::wstring dir;
    std::vector<std::wstring> files;
    int index = -1;
    HWND hwnd = nullptr;
};

static Viewer g;
static D3DRenderer g_renderer;
static HINSTANCE g_inst = nullptr;
static std::wstring g_infoText;

// ---------- 基础工具 ----------

static double ClampD(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void ChromeSize(int* cw, int* ch)
{
    RECT r = { 0, 0, 100, 100 };
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    if (cw) *cw = (r.right - r.left) - 100;
    if (ch) *ch = (r.bottom - r.top) - 100;
}

static int MinClientPx()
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

static void ApplyDarkTitleBar(HWND hwnd)
{
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark,
                                     sizeof(dark)))) {
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));  // 1809~1909
    }

    // Win11 才能按颜色覆盖；旧系统设置失败不影响深色标题栏
    const COLORREF caption = RGB(kCanvasR, kCanvasG, kCanvasB);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    const COLORREF text = RGB(238, 238, 242);
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &caption, sizeof(caption));
}

static std::wstring CurrentPath()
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

static void ClampOffsets()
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

static void RecalcFit()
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

static void SetScale(double scale, POINT anchor)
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

static void LadderStep(int dir, POINT anchor)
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

// ---------- 窗口尺寸 ----------

static void FitWindowToImage()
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

    SetWindowPos(g.hwnd, nullptr, x, y, outerW, outerH,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RecalcFit();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// 仅旋转当前显示，不改文件；切图后由 LoadImage 复位
static void RotateImage(int dir)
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

// ---------- 标题与信息 ----------

static void UpdateTitle()
{
    if (!g.hwnd) return;
    if (g.w <= 0 || g.files.empty()) {
        SetWindowTextW(g.hwnd, L"LiteView");
        return;
    }
    std::wstring name = g.files[g.index];
    std::wstring title = name + L" \u00B7 " +
        std::to_wstring(g.index + 1) + L"/" + std::to_wstring(g.files.size()) +
        L" \u00B7 " + std::to_wstring(g.w) + L"\u00D7" + std::to_wstring(g.h);
    SetWindowTextW(g.hwnd, title.c_str());
}

static WNDPROC g_infoEditProc = nullptr;

static LRESULT CALLBACK InfoEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        PostMessageW(GetParent(h), WM_CLOSE, 0, 0);
        return 0;
    }
    return CallWindowProcW(g_infoEditProc, h, msg, wp, lp);
}

static INT_PTR CALLBACK InfoDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM)
{
    switch (msg) {
    case WM_INITDIALOG: {
        HWND edit = GetDlgItem(dlg, IDC_INFO_TEXT);
        SetWindowTextW(edit, g_infoText.c_str());

        // 按文本实际尺寸定窗口，避免空荡的大框
        HFONT font = (HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0);
        HDC dc = GetDC(dlg);
        HGDIOBJ oldFont = SelectObject(dc, font);
        TEXTMETRICW tm = {};
        GetTextMetricsW(dc, &tm);
        const int lineH = tm.tmHeight + tm.tmExternalLeading;
        int textW = 0;
        int lines = 0;
        for (size_t pos = 0;;) {
            size_t end = g_infoText.find(L'\n', pos);
            if (end == std::wstring::npos) end = g_infoText.size();
            size_t len = end - pos;
            if (len && g_infoText[pos + len - 1] == L'\r') --len;
            SIZE sz = {};
            GetTextExtentPoint32W(dc, g_infoText.c_str() + pos, static_cast<int>(len), &sz);
            if (sz.cx > textW) textW = sz.cx;
            ++lines;
            if (end >= g_infoText.size()) break;
            pos = end + 1;
        }
        SelectObject(dc, oldFont);
        ReleaseDC(dlg, dc);

        const int padX = 12, padY = 10;
        int clientW = textW + padX * 2 + 20;
        int clientH = lines * lineH + padY * 2 + 8;

        HMONITOR mon = MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        int limitW = (mi.rcWork.right - mi.rcWork.left) * 9 / 10;
        int limitH = (mi.rcWork.bottom - mi.rcWork.top) * 9 / 10;

        bool scrollX = false, scrollY = false;
        if (clientW > limitW) { clientW = limitW; scrollX = true; }
        if (clientH > limitH) { clientH = limitH; scrollY = true; }

        // 先按客户区推算窗口尺寸，再用实际客户区校正一次
        RECT rc = { 0, 0, clientW, clientH };
        AdjustWindowRectEx(&rc, WS_CAPTION | WS_SYSMENU, FALSE, 0);
        int winW = rc.right - rc.left;
        int winH = rc.bottom - rc.top;

        int cx = (mi.rcWork.left + mi.rcWork.right) / 2;
        int cy = (mi.rcWork.top + mi.rcWork.bottom) / 2;
        SetWindowPos(dlg, nullptr, cx - winW / 2, cy - winH / 2, winW, winH,
                     SWP_NOZORDER | SWP_NOACTIVATE);

        RECT cr = {};
        GetClientRect(dlg, &cr);
        if (cr.right != clientW || cr.bottom != clientH) {
            RECT wr = {};
            GetWindowRect(dlg, &wr);
            winW += clientW - cr.right;
            winH += clientH - cr.bottom;
            SetWindowPos(dlg, nullptr, cx - winW / 2, cy - winH / 2, winW, winH,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (scrollX || scrollY) {
            LONG_PTR st = GetWindowLongPtrW(edit, GWL_STYLE);
            if (scrollX) st |= WS_HSCROLL | ES_AUTOHSCROLL;
            if (scrollY) st |= WS_VSCROLL | ES_AUTOVSCROLL;
            SetWindowLongPtrW(edit, GWL_STYLE, st);
        }
        MoveWindow(edit, padX, padY, clientW - padX * 2, clientH - padY * 2, TRUE);
#ifdef LV_TEST_INFO
        {
            RECT er = {};
            GetWindowRect(edit, &er);
            WCHAR dbg[256];
            _snwprintf(dbg, 256,
                       L"textW=%d lines=%d lineH=%d client=%dx%d edit=%dx%d lineCount=%d",
                       textW, lines, lineH, clientW, clientH,
                       er.right - er.left, er.bottom - er.top,
                       (int)SendMessageW(edit, EM_GETLINECOUNT, 0, 0));
            FILE* fp = _wfopen(L"Z:\\tmp\\lv_dbg.txt", L"wb");
            if (fp) { fputws(dbg, fp); fclose(fp); }
        }
#endif
        g_infoEditProc = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)InfoEditProc);
        SetFocus(dlg);                          // 光标落在对话框上，文本框不抢焦点
        SendMessageW(edit, EM_SETSEL, 0, 0);    // 打开时不默认全选
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
        PostMessageW(dlg, WM_APP + 7, 0, 0);    // 建立后再清一次（控件可能在激活时自选全选）
        return TRUE;
    }
    case WM_APP + 7: {
        HWND edit = GetDlgItem(dlg, IDC_INFO_TEXT);
        if (GetFocus() == edit) SetFocus(dlg);
        SendMessageW(edit, EM_SETSEL, 0, 0);
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
        return TRUE;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            EndDialog(dlg, 0);
            return TRUE;
        }
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDCLOSE) {
            EndDialog(dlg, 0);
            return TRUE;
        }
        return FALSE;
    case WM_CLOSE:
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

static void ShowImageInfo()
{
    std::wstring path = CurrentPath();
    if (path.empty() || g.w <= 0) return;

    LARGE_INTEGER size;
    size.QuadPart = 0;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        GetFileSizeEx(f, &size);
        CloseHandle(f);
    }

    std::wstring ext = PathFindExtensionW(path.c_str());
    std::wstring fmt = ext.size() > 1 ? ext.substr(1) : L"?";
    for (auto& c : fmt) c = static_cast<wchar_t>(towupper(c));

    double mb = static_cast<double>(size.QuadPart) / (1024.0 * 1024.0);
    WCHAR text[512];
    _snwprintf(text, 512,
               L"%s\r\n\r\n尺寸：%d × %d\r\n格式：%s\r\n大小：%.2f MB",
               path.c_str(), g.w, g.h, fmt.c_str(), mb);

    g_infoText = text;
    DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_INFO), g.hwnd, InfoDlgProc, 0);
}

// ---------- 载入 ----------

static void BuildList(const std::wstring& fullPath)
{
    WCHAR buf[MAX_PATH] = {};
    wcsncpy(buf, fullPath.c_str(), MAX_PATH - 1);
    PathRemoveFileSpecW(buf);

    g.dir = buf;
    g.files.clear();

    std::wstring pattern = g.dir + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!IsImageFile(fd.cFileName)) continue;
            g.files.push_back(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    std::sort(g.files.begin(), g.files.end(),
              [](const std::wstring& a, const std::wstring& b) {
                  return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
              });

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
    HBITMAP bmp = nullptr;
    int w = 0, h = 0;
    if (!LoadImageFromFile(path.c_str(), &bmp, &w, &h, nullptr)) return false;

    // 设备可能在解码期间已建好；这里同时拿到纹理尺寸上限
    g_renderer.WaitReady();
    const int maxDim = g_renderer.MaxImageDimension();
    if (maxDim > 0 && (w > maxDim || h > maxDim)) {
        DeleteObject(bmp);
        WCHAR msg[160];
        _snwprintf(msg, 160,
                   L"图片尺寸 %d × %d 超出显卡纹理上限（单边最大 %d 像素），无法显示。",
                   w, h, maxDim);
        MessageBoxW(g.hwnd, msg, L"LiteView", MB_OK | MB_ICONWARNING);
        return false;
    }

    if (g.bmp) DeleteObject(g.bmp);
    g.mips.Clear();
    if (resetRotation) g.rot = 0;
    g.bmp = bmp;
    g.w = w;
    g.h = h;

    // 直接引用 DIB 像素建 mip 链，上传后即可释放 CPU 副本
    DIBSECTION ds = {};
    if (GetObjectW(bmp, static_cast<int>(sizeof(ds)), &ds) == static_cast<int>(sizeof(ds)) &&
        ds.dsBm.bmBits) {
        g.mips.Build(ds.dsBm.bmBits, w, h, ds.dsBm.bmWidthBytes);
    }
    if (g_renderer.SetImage(g.mips)) {
        g.mips.Clear();
        DeleteObject(g.bmp);
        g.bmp = nullptr;
    }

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

static void OpenPath(const std::wstring& path)
{
    std::wstring target = path;
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        std::vector<std::wstring> names;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (IsImageFile(fd.cFileName)) names.push_back(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (names.empty()) return;
        std::sort(names.begin(), names.end(),
                  [](const std::wstring& a, const std::wstring& b) {
                      return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
                  });
        target = path + L"\\" + names.front();
    }
    BuildList(target);
    if (LoadImage(target)) FitWindowToImage();
}

static void Step(int delta)
{
    if (g.files.empty()) return;
    int next = g.index + delta;
    if (next < 0 || next >= static_cast<int>(g.files.size())) return;
    g.index = next;
    if (!LoadImage(CurrentPath())) g.index -= delta; // 坏文件：静默回退
}

// ---------- 窗口行为 ----------

static void ToggleTopmost()
{
    g.topmost = !g.topmost;
    SetWindowPos(g.hwnd, g.topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void ToggleFullscreen()
{
    if (!g.fullscreen) {
        GetWindowRect(g.hwnd, &g.savedRect);
        g.savedStyle = GetWindowLongW(g.hwnd, GWL_STYLE);

        MONITORINFO mi;
        ZeroMemory(&mi, sizeof(mi));
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);

        SetWindowLongW(g.hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g.hwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE);
        g.fullscreen = true;
    } else {
        SetWindowLongW(g.hwnd, GWL_STYLE, g.savedStyle);
        SetWindowPos(g.hwnd, nullptr,
                     g.savedRect.left, g.savedRect.top,
                     g.savedRect.right - g.savedRect.left,
                     g.savedRect.bottom - g.savedRect.top,
                     SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
        g.fullscreen = false;
    }
    RecalcFit();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// ---------- 绘制 ----------

static void RenderFrame()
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

// ---------- 右键菜单 ----------

static void ShowContextMenu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (g.topmost ? MF_CHECKED : 0), kIdTopmost, L"置顶(F12)");
    AppendMenuW(menu, MF_STRING | (g.fullscreen ? MF_CHECKED : 0), kIdFullscreen, L"全屏(F11)");
    AppendMenuW(menu, MF_STRING | (g.sharpen ? MF_CHECKED : 0), kIdSharp, L"锐化");
    AppendMenuW(menu, MF_STRING, kIdPrev, L"上一张(←)");
    AppendMenuW(menu, MF_STRING, kIdNext, L"下一张(→)");
    AppendMenuW(menu, MF_STRING, kIdRotateCW, L"顺时转(↑)");
    AppendMenuW(menu, MF_STRING, kIdRotateCCW, L"逆时转(↓)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kIdFit, L"适应窗口");
    AppendMenuW(menu, MF_STRING, kIdActual, L"原始大小");
    AppendMenuW(menu, MF_STRING, kIdDefaultSize, L"默认大小(空格)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kIdInfo, L"图片信息");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kIdAssoc,
                AssocIsRegistered() ? L"还原注册表" : L"设为默认看图程序");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);

    UINT cmd = static_cast<UINT>(TrackPopupMenu(menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, hwnd, nullptr));
    DestroyMenu(menu);

    switch (cmd) {
    case kIdTopmost: ToggleTopmost(); break;
    case kIdFullscreen: ToggleFullscreen(); break;
    case kIdSharp:
        g.sharpen = !g.sharpen;
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case kIdPrev:    Step(-1); break;
    case kIdNext:    Step(1); break;
    case kIdRotateCW:  RotateImage(1); break;
    case kIdRotateCCW: RotateImage(-1); break;
    case kIdFit:
        // 只改图：把图像适配到当前窗口，不动窗口
        RecalcFit();
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case kIdActual: {
        POINT center;
        RECT rc;
        GetClientRect(hwnd, &rc);
        center.x = rc.right / 2;
        center.y = rc.bottom / 2;
        SetScale(1.0, center);
        break;
    }
    case kIdDefaultSize: FitWindowToImage(); break;
    case kIdInfo:    ShowImageInfo(); break;
    case kIdAssoc:
        if (AssocIsRegistered()) {
            AssocUnregister();
        } else if (AssocRegister()) {
            AssocOpenDefaultAppsUI();
        }
        break;
    default: break;
    }
}

// ---------- 窗口过程 ----------

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        g.hwnd = hwnd;
        ApplyDarkTitleBar(hwnd);
        DragAcceptFiles(hwnd, TRUE);
        return 0;

    case WM_ERASEBKGND:
        // 用窗口类背景刷（黑色）擦除，避免露出系统默认白底
        return DefWindowProcW(hwnd, msg, wp, lp);

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        RenderFrame();
        return 0;
    }

    case WM_SIZE:
        if (g.w > 0) {
            if (g.fit) RecalcFit();
            else ClampOffsets();
        }
        if (g_renderer.IsReady()) {
            g_renderer.Resize(LOWORD(lp), HIWORD(lp));
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_DISPLAYCHANGE:
        // 覆盖层或显示器切换分辨率/刷新率后，重算布局并重建后台缓冲
        if (g.w > 0) {
            if (g.fit) RecalcFit();
            else ClampOffsets();
            if (g_renderer.IsReady()) {
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                g_renderer.Resize(rc.right, rc.bottom);
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_ACTIVATEAPP:
        // 覆盖层关闭/窗口重新激活后强制补一帧，避免停留在旧画面
        if (wp) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        int chw = 0, chh = 0;
        ChromeSize(&chw, &chh);
        int mc = MinClientPx();
        mmi->ptMinTrackSize.x = mc + chw;
        mmi->ptMinTrackSize.y = mc + chh;
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (g.w <= 0) return 0;
        POINT pt;
        pt.x = GET_X_LPARAM(lp);
        pt.y = GET_Y_LPARAM(lp);
        ScreenToClient(hwnd, &pt);

        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

        if (shift) {
            LadderStep(delta > 0 ? 1 : -1, pt);
        } else {
            double factor = pow(1.25, static_cast<double>(delta) / 120.0);
            SetScale(g.scale * factor, pt);
        }
        return 0;
    }

    case WM_LBUTTONDOWN:
        if (g.w <= 0) return 0;
        SetCapture(hwnd);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        g.drag = true;
        g.dragPt.x = GET_X_LPARAM(lp);
        g.dragPt.y = GET_Y_LPARAM(lp);
        return 0;

    case WM_MOUSEMOVE:
        if (g.drag && (wp & MK_LBUTTON)) {
            POINT pt;
            pt.x = GET_X_LPARAM(lp);
            pt.y = GET_Y_LPARAM(lp);
            g.offX += pt.x - g.dragPt.x;
            g.offY += pt.y - g.dragPt.y;
            g.dragPt = pt;
            ClampOffsets();
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
        }
        return 0;

    case WM_LBUTTONUP:
        if (g.drag) {
            g.drag = false;
            ReleaseCapture();
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
        return 0;

    case WM_CAPTURECHANGED:
        // 比如被 Alt+Tab 抢走捕获：别让拖动状态和光标卡住
        if (g.drag) {
            g.drag = false;
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, g.drag ? IDC_SIZEALL : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_RBUTTONUP:
        ShowContextMenu(hwnd);
        return 0;

    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wp);
        WCHAR path[MAX_PATH] = {};
        if (DragQueryFileW(drop, 0, path, MAX_PATH)) OpenPath(path);
        DragFinish(drop);
        return 0;
    }

    case WM_KEYDOWN:
        switch (wp) {
        case VK_LEFT:  Step(-1); return 0;
        case VK_RIGHT: Step(1); return 0;
        case VK_UP:    RotateImage(1); return 0;
        case VK_DOWN:  RotateImage(-1); return 0;
        case VK_SPACE: FitWindowToImage(); return 0;
        case VK_F11:   ToggleFullscreen(); return 0;
        case VK_F12:   ToggleTopmost(); return 0;
        case VK_ESCAPE:
            if (g.fullscreen) ToggleFullscreen();
            else PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);

    case WM_DESTROY:
        if (g.bmp) {
            DeleteObject(g.bmp);
            g.bmp = nullptr;
        }
        g_renderer.Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 帧时间基准（仅测试用，由环境变量开启） ----------

static void WriteBenchReport(const std::vector<BenchSample>& samples)
{
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LITEVIEW_BENCH_OUT", path, MAX_PATH);
    std::wstring out;
    if (n > 0 && n < MAX_PATH) {
        out = path;
    } else {
        wchar_t tmp[MAX_PATH] = {};
        DWORD m = GetTempPathW(MAX_PATH, tmp);
        if (m == 0 || m >= MAX_PATH) return;
        out = std::wstring(tmp, m) + L"liteview_bench.json";
    }

    FILE* f = _wfopen(out.c_str(), L"wb");
    if (!f) return;
    std::fprintf(f, "{\n  \"image\": [%d, %d],\n  \"samples\": [\n", g.w, g.h);
    for (size_t i = 0; i < samples.size(); ++i) {
        std::fprintf(f, "    {\"client\": [%d, %d], \"mode\": \"%s\", \"ms\": %.3f}%s\n",
                     samples[i].clientW, samples[i].clientH,
                     samples[i].sharpen ? "sharp" : "smooth", samples[i].ms,
                     i + 1 < samples.size() ? "," : "");
    }
    std::fprintf(f, "  ]\n}\n");
    std::fclose(f);
}

// 返回 true 表示基准已完成且要求直接退出
static bool MaybeRunBench()
{
    wchar_t on[8] = {};
    if (GetEnvironmentVariableW(L"LITEVIEW_BENCH", on, 8) == 0 || on[0] == L'0') {
        return false;
    }
    if (g.w <= 0) return false;

    std::vector<BenchSample> samples;
    if (!g_renderer.Bench(g.w, g.h, 24, &samples) || samples.empty()) return false;
    WriteBenchReport(samples);

    wchar_t quit[8] = {};
    return GetEnvironmentVariableW(L"LITEVIEW_BENCH_EXIT", quit, 8) > 0 &&
           quit[0] != L'0';
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int)
{
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_inst = hInst;

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    // 显式按系统大/小图标尺寸取图，避免 LoadIcon 取 32px 再缩小导致小图标发糊
    wc.hIcon = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
        LR_DEFAULTCOLOR | LR_SHARED));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR | LR_SHARED));
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);

    int mc = MinClientPx();
    int chw = 0, chh = 0;
    ChromeSize(&chw, &chh);

    POINT cursor;
    GetCursorPos(&cursor);
    MONITORINFO mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);

    int outerW = mc + chw;
    int outerH = mc + chh;
    int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - outerW) / 2;
    int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - outerH) / 2;

    // 先隐藏创建：等图片载入并算好最终窗口尺寸后再一次性显示，避免“小窗→大窗”闪两下
    HWND hwnd = CreateWindowExW(
        0, kClass, L"LiteView", WS_OVERLAPPEDWINDOW,
        x, y, outerW, outerH,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    // 设备创建与图片解码并行，隐藏 GPU 初始化时间
    if (!g_renderer.InitAsync(hwnd)) {
        MessageBoxW(nullptr, L"无法初始化 Direct3D 11 渲染器。", L"LiteView", MB_ICONERROR);
        DestroyWindow(hwnd);
        return 1;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc > 1) OpenPath(argv[1]);
        LocalFree(argv);
    }

    if (!g_renderer.WaitReady()) {
        MessageBoxW(nullptr, L"无法初始化 Direct3D 11 渲染器。", L"LiteView", MB_ICONERROR);
        DestroyWindow(hwnd);
        return 1;
    }

    const bool benchQuit = MaybeRunBench();
    if (benchQuit) {
        DestroyWindow(hwnd);
        if (SUCCEEDED(co)) CoUninitialize();
        return 0;
    }

    // 首帧在窗口可见但裁到 1px 时呈现，避免先露出白底再画第二遍
    ApplyDarkTitleBar(hwnd);
    HRGN rgn = CreateRectRgn(0, 0, 1, 1);
    const bool clipped = rgn && SetWindowRgn(hwnd, rgn, FALSE);
    ShowWindow(hwnd, SW_SHOWNORMAL);
    RenderFrame();
    if (clipped) {
        SetWindowRgn(hwnd, nullptr, FALSE);
    } else if (rgn) {
        DeleteObject(rgn);
    }
    ValidateRect(hwnd, nullptr);

#ifdef LV_TEST_INFO
    ShowImageInfo();
#endif

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (SUCCEEDED(co)) CoUninitialize();
    return static_cast<int>(msg.wParam);
}
