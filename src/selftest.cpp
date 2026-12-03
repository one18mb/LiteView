// 解码自检工具：验证 WIC 解码与 mip 构建链路（可在 Wine 下直接跑）
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <psapi.h>

#include <utility>

#include "image_loader.h"
#include "resample.h"

static bool DecodeAndMip(const wchar_t* path, int* w, int* h, bool* alpha)
{
    DecodedImage img;
    if (!DecodeImage(path, &img)) return false;

    MipChain mips;
    if (!mips.Build(std::move(img.px), img.w, img.h)) return false;

    *w = mips.Width();
    *h = mips.Height();
    *alpha = mips.HasAlpha();
    return true;
}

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
            int w = 0, h = 0;
            bool alpha = false;
            DecodeAndMip(wp, &w, &h, &alpha);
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

    int w = 0, h = 0;
    bool alpha = false;
    bool ok = DecodeAndMip(wpath, &w, &h, &alpha);

    printf("decode %s: %s  %dx%d  alpha=%d\n",
           argv[1], ok ? "OK" : "FAILED", w, h, alpha ? 1 : 0);

    CoUninitialize();
    return ok ? 0 : 1;
}
