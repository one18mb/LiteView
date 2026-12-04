#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <cmath>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>
#include <winver.h>

#include "assoc.h"
#include "bench.h"
#include "image_loader.h"
#include "render_d3d.h"
#include "viewer.h"

static const wchar_t* kClass = L"LiteViewWindow";

static const UINT kIdTopmost = 1;
static const UINT kIdPrev = 2;
static const UINT kIdNext = 3;
static const UINT kIdFit = 4;
static const UINT kIdActual = 5;
static const UINT kIdInfo = 6;
static const UINT kIdFullscreen = 7;
static const UINT kIdAssoc = 8;
static const UINT kIdSharp = 9;
static const UINT kIdDefaultSize = 10;
static const UINT kIdRotateCW = 11;
static const UINT kIdRotateCCW = 12;
static const UINT kIdAbout = 13;

static const int IDD_INFO = 101;
static const int IDC_INFO_TEXT = 1001;
static const int IDD_ABOUT = 102;
static const int IDC_ABOUT_QR = 1002;
static const int IDC_ABOUT_LINK = 1003;
static const int IDC_ABOUT_VERSION = 1004;
static const int IDC_ABOUT_COPYRIGHT = 1005;
static const int IDC_ABOUT_AUTHOR = 1006;
static const int IDB_DONATE = 201;

static const wchar_t kProjectUrl[] = L"https://github.com/one18mb/LiteView";
static const wchar_t kCopyrightText[] = L"Copyright © 2026 one18mb. MIT License.";

static HINSTANCE g_inst = nullptr;
static std::wstring g_infoText;

// ---------- 窗口外观 ----------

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

// ---------- 图片信息对话框 ----------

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

// ---------- 关于对话框 ----------

static HBITMAP g_aboutBmp = nullptr;

static std::wstring AppVersionText()
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);

    DWORD handle = 0;
    DWORD size = GetFileVersionInfoSizeW(path, &handle);
    if (!size) return L"未知";
    std::vector<BYTE> buf(size);
    if (!GetFileVersionInfoW(path, 0, size, buf.data())) return L"未知";

    VS_FIXEDFILEINFO* info = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) {
        return L"未知";
    }

    wchar_t text[64];
    _snwprintf(text, 64, L"%u.%u.%u",
               HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
               HIWORD(info->dwFileVersionLS));
    return text;
}

static void LayoutAboutDialog(HWND dlg)
{
    HWND qr = GetDlgItem(dlg, IDC_ABOUT_QR);
    HWND version = GetDlgItem(dlg, IDC_ABOUT_VERSION);
    HWND author = GetDlgItem(dlg, IDC_ABOUT_AUTHOR);
    HWND link = GetDlgItem(dlg, IDC_ABOUT_LINK);
    HWND copy = GetDlgItem(dlg, IDC_ABOUT_COPYRIGHT);
    if (!qr || !version || !author || !link || !copy || !g_aboutBmp) return;

    BITMAP bm = {};
    if (GetObjectW(g_aboutBmp, sizeof(bm), &bm) != sizeof(bm)) return;
    if (bm.bmWidth <= 0 || bm.bmHeight <= 0) return;

    RECT unit = { 0, 0, 12, 12 };
    MapDialogRect(dlg, &unit);
    const int marginX = unit.right;

    // 用对话框字体量出标签列、链接与版权的实际宽度
    HDC dc = GetDC(dlg);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(version, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;

    SIZE labelSize = {};
    GetTextExtentPoint32W(dc, L"版本：", 3, &labelSize);
    SIZE linkSize = {};
    GetTextExtentPoint32W(dc, kProjectUrl, lstrlenW(kProjectUrl), &linkSize);
    SIZE copySize = {};
    GetTextExtentPoint32W(dc, kCopyrightText, lstrlenW(kCopyrightText), &copySize);

    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(dlg, dc);

    // 三行 k:v 共用同一列起点，值一律左对齐
    const int valueX = marginX + labelSize.cx + 6;
    const int valueW = linkSize.cx + 2;
    HWND values[] = { version, author, link };
    for (HWND wnd : values) {
        RECT r = {};
        GetWindowRect(wnd, &r);
        MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&r), 2);
        SetWindowPos(wnd, nullptr, valueX, r.top, valueW, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    RECT rq = {};
    GetWindowRect(qr, &rq);
    MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rq), 2);

    // 二维码左边缘与文字对齐，控件贴合位图实际像素
    SetWindowPos(qr, nullptr, marginX, rq.top, bm.bmWidth, bm.bmHeight,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    RECT rc = {};
    GetWindowRect(copy, &rc);
    MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
    const int copyTop = rq.top + bm.bmHeight + 8;
    SetWindowPos(copy, nullptr, rc.left, copyTop, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    // 宽度取最宽的一行，左右边距相同；高度按内容收紧
    int contentRight = marginX + bm.bmWidth;
    if (valueX + valueW > contentRight) contentRight = valueX + valueW;
    if (rc.left + copySize.cx > contentRight) contentRight = rc.left + copySize.cx;

    RECT client = {};
    GetClientRect(dlg, &client);
    RECT wnd = {};
    GetWindowRect(dlg, &wnd);
    const int ncWidth = (wnd.right - wnd.left) - client.right;
    const int ncHeight = (wnd.bottom - wnd.top) - client.bottom;
    const int width = contentRight + marginX + ncWidth;
    const int height = copyTop + (rc.bottom - rc.top) + 10 + ncHeight;

    HWND owner = GetParent(dlg);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(owner ? owner : dlg, MONITOR_DEFAULTTONEAREST), &mi);
    const int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    const int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    SetWindowPos(dlg, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

static INT_PTR CALLBACK AboutDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG: {
        SetDlgItemTextW(dlg, IDC_ABOUT_VERSION, AppVersionText().c_str());

        HRSRC res = FindResourceW(g_inst, MAKEINTRESOURCEW(IDB_DONATE), RT_RCDATA);
        if (res) {
            HGLOBAL mem = LoadResource(g_inst, res);
            const void* data = mem ? LockResource(mem) : nullptr;
            DWORD size = SizeofResource(g_inst, res);
            if (data && size) {
                g_aboutBmp = LoadPngFromMemory(data, size, 2);
            }
        }
        if (g_aboutBmp) {
            SendDlgItemMessageW(dlg, IDC_ABOUT_QR, STM_SETIMAGE, IMAGE_BITMAP,
                                reinterpret_cast<LPARAM>(g_aboutBmp));
            LayoutAboutDialog(dlg);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_ABOUT_LINK:
            if (HIWORD(wp) == STN_CLICKED) {
                ShellExecuteW(nullptr, L"open", kProjectUrl, nullptr, nullptr,
                              SW_SHOWNORMAL);
                return TRUE;
            }
            break;
        case IDCANCEL:
        case IDOK:
            EndDialog(dlg, 0);
            return TRUE;
        default:
            break;
        }
        return FALSE;
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lp) == GetDlgItem(dlg, IDC_ABOUT_LINK)) {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, RGB(0, 102, 204));
            SetBkMode(dc, TRANSPARENT);
            return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_BTNFACE));
        }
        break;
    case WM_CLOSE:
        EndDialog(dlg, 0);
        return TRUE;
    case WM_DESTROY:
        if (g_aboutBmp) {
            DeleteObject(g_aboutBmp);
            g_aboutBmp = nullptr;
        }
        return TRUE;
    }
    return FALSE;
}

static void ShowAbout()
{
    DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_ABOUT), g.hwnd, AboutDlgProc, 0);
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
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kIdAbout, L"关于");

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
    case kIdAbout: ShowAbout(); break;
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

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        RenderFrame();
        return 0;
    }

    case WM_SIZE:
        OnClientSizeChanged(LOWORD(lp), HIWORD(lp));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_DISPLAYCHANGE: {
        // 覆盖层或显示器切换分辨率/刷新率后，重算布局
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        OnClientSizeChanged(rc.right, rc.bottom);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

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
        g_renderer.Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 启动 ----------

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
        0, kClass, L"看图", WS_OVERLAPPEDWINDOW,
        x, y, outerW, outerH,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    // 设备创建与图片解码并行，隐藏 GPU 初始化时间
    if (!g_renderer.InitAsync(hwnd)) {
        MessageBoxW(nullptr, L"无法初始化 Direct3D 11 渲染器。", L"看图", MB_ICONERROR);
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
        MessageBoxW(nullptr, L"无法初始化 Direct3D 11 渲染器。", L"看图", MB_ICONERROR);
        DestroyWindow(hwnd);
        return 1;
    }

    // flip 交换链会保留隐藏窗口的最后一帧：先呈现首帧，显示时直接是图片
    RenderFrame();

    if (RunBench(g_renderer, g.w, g.h)) {
        DestroyWindow(hwnd);
        if (SUCCEEDED(co)) CoUninitialize();
        return 0;
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (SUCCEEDED(co)) CoUninitialize();
    return static_cast<int>(msg.wParam);
}
