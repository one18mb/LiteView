#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winreg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <string>

#include "assoc.h"

// 用户可见名称统一用「看图」；注册表键、ProgID 与 exe 文件名用英文名 LiteView。
static const wchar_t* kDisplayName = L"看图";
static const wchar_t* kRegName = L"LiteView";   // RegisteredApplications 值名，不显示
static const wchar_t* kProgId = L"LiteView.Image";
static const wchar_t* kRegApps = L"Software\\RegisteredApplications";

// 只登记 WIC 基础组件自带的格式。webp / heic / avif / jxl 依赖系统扩展包，
// 设成默认却解不开反而更糟，因此不进入默认关联（仍然可以在程序内浏览）。
static const wchar_t* kExts[] = {
    L".jpg", L".jpeg", L".png", L".bmp", L".gif",
    L".tif", L".tiff", L".ico", L".wdp", L".jxr"
};
static const size_t kExtCount = sizeof(kExts) / sizeof(kExts[0]);

static std::wstring ExePath()
{
    WCHAR buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
    return buf;
}

static bool SetStr(HKEY root, const std::wstring& sub, const wchar_t* name, const wchar_t* val)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr)
        != ERROR_SUCCESS) {
        return false;
    }
    LONG r = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val),
                            static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

static bool GetStr(HKEY root, const std::wstring& sub, const wchar_t* name, std::wstring* out)
{
    WCHAR buf[1024] = {};
    DWORD size = sizeof(buf);
    DWORD type = 0;
    if (RegGetValueW(root, sub.c_str(), name, RRF_RT_REG_SZ, &type, buf, &size) != ERROR_SUCCESS)
        return false;
    if (out) *out = buf;
    return true;
}

static bool DelVal(HKEY root, const std::wstring& sub, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(key, name);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool AssocIsRegistered()
{
    std::wstring reg;
    if (!GetStr(HKEY_CURRENT_USER, kRegApps, kRegName, &reg)) return false;

    std::wstring inst;
    if (!GetStr(HKEY_CURRENT_USER, L"Software\\LiteView", L"InstallPath", &inst)) return false;
    return _wcsicmp(inst.c_str(), ExePath().c_str()) == 0;
}

bool AssocRegister()
{
    const std::wstring exe = ExePath();
    const std::wstring quoted = L"\"" + exe + L"\" \"%1\"";

    // ProgID：右键“打开方式”与默认程序都靠它找到命令行
    std::wstring prog = L"Software\\Classes\\";
    prog += kProgId;
    bool ok = SetStr(HKEY_CURRENT_USER, prog, nullptr, kDisplayName);
    ok = SetStr(HKEY_CURRENT_USER, prog, L"FriendlyTypeName", kDisplayName) && ok;
    ok = SetStr(HKEY_CURRENT_USER, prog + L"\\DefaultIcon", nullptr, (exe + L",0").c_str()) && ok;
    ok = SetStr(HKEY_CURRENT_USER, prog + L"\\shell\\open\\command", nullptr, quoted.c_str()) && ok;

    // OpenWithProgids：让“打开方式”里出现看图，但不改动现有默认值
    for (size_t i = 0; i < kExtCount; ++i) {
        std::wstring key = L"Software\\Classes\\";
        key += kExts[i];
        key += L"\\OpenWithProgids";
        ok = SetStr(HKEY_CURRENT_USER, key, kProgId, L"") && ok;
    }

    // Capabilities + RegisteredApplications：缺少这两个，系统的“默认应用”里不会列出本程序
    std::wstring cap = L"Software\\LiteView\\Capabilities";
    ok = SetStr(HKEY_CURRENT_USER, L"Software\\LiteView", L"InstallPath", exe.c_str()) && ok;
    ok = SetStr(HKEY_CURRENT_USER, cap, L"ApplicationName", kDisplayName) && ok;
    ok = SetStr(HKEY_CURRENT_USER, cap, L"ApplicationDescription", L"极简 Windows 看图器") && ok;
    ok = SetStr(HKEY_CURRENT_USER, cap, L"ApplicationIcon", (exe + L",0").c_str()) && ok;
    for (size_t i = 0; i < kExtCount; ++i) {
        ok = SetStr(HKEY_CURRENT_USER, cap + L"\\FileAssociations", kExts[i], kProgId) && ok;
    }
    ok = SetStr(HKEY_CURRENT_USER, kRegApps, kRegName, L"Software\\LiteView\\Capabilities") && ok;

    // Applications 项：让“打开方式”列表显示中文名而不是 exe 文件名
    std::wstring app = L"Software\\Classes\\Applications\\LiteView.exe";
    ok = SetStr(HKEY_CURRENT_USER, app, L"FriendlyName", kDisplayName) && ok;
    ok = SetStr(HKEY_CURRENT_USER, app + L"\\shell\\open\\command", nullptr, quoted.c_str()) && ok;
    for (size_t i = 0; i < kExtCount; ++i) {
        ok = SetStr(HKEY_CURRENT_USER, app + L"\\SupportedTypes", kExts[i], L"") && ok;
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

bool AssocUnregister()
{
    DelVal(HKEY_CURRENT_USER, kRegApps, kRegName);
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\LiteView");
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\LiteView.Image");
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LiteView.exe");

    for (size_t i = 0; i < kExtCount; ++i) {
        std::wstring key = L"Software\\Classes\\";
        key += kExts[i];
        key += L"\\OpenWithProgids";
        DelVal(HKEY_CURRENT_USER, key, kProgId);
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return !AssocIsRegistered();
}

bool AssocOpenDefaultAppsUI()
{
    // Win10/11 用 URI 打开“默认应用”页；Win7 退回控制面板的旧入口
    HINSTANCE r = ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps",
                               nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) > 32) return true;

    r = ShellExecuteW(nullptr, L"open", L"control.exe",
                      L"/name Microsoft.DefaultPrograms /page pageDefaultProgram",
                      nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(r) > 32;
}
