// 解码自检工具：验证 WIC 图片解码链路是否正常（可在 Wine 下直接跑）
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <psapi.h>

#include "image_loader.h"

int main(int argc, char** argv)
{
    if (argc < 2) {
        printf("usage: LiteViewSelfTest <image-path>\n");
        return 2;
    }

    // --mem <image> [rounds]：反复解码并回收，观察工作集是否有累积增长
    if (strcmp(argv[1], "--mem") == 0 && argc >= 3) {
        int rounds = argc >= 4 ? atoi(argv[3]) : 30;
        wchar_t wp[MAX_PATH] = {};
        MultiByteToWideChar(CP_ACP, 0, argv[2], -1, wp, MAX_PATH);
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        for (int i = 0; i < rounds; ++i) {
            HBITMAP bmp = nullptr;
            int w = 0, h = 0;
            bool alpha = false;
            LoadImageFromFile(wp, &bmp, &w, &h, &alpha);
            if (bmp) DeleteObject(bmp);
            if (i % 5 == 4) {
                PROCESS_MEMORY_COUNTERS pmc = {};
                GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc));
                printf("round %d: workSet=%lu KB\n", i + 1,
                       (unsigned long)(pmc.WorkingSetSize / 1024));
                fflush(stdout);
            }
        }
        CoUninitialize();
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    wchar_t wpath[MAX_PATH] = {};
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, wpath, MAX_PATH);

    HBITMAP bmp = nullptr;
    int w = 0, h = 0;
    bool alpha = false;
    bool ok = LoadImageFromFile(wpath, &bmp, &w, &h, &alpha);

    printf("decode %s: %s  %dx%d  alpha=%d\n",
           argv[1], ok ? "OK" : "FAILED", w, h, alpha ? 1 : 0);

    if (bmp) DeleteObject(bmp);
    CoUninitialize();
    return ok ? 0 : 1;
}
