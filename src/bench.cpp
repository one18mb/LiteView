#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "bench.h"
#include "render_d3d.h"

static void WriteBenchReport(const std::vector<BenchSample>& samples, int imageW, int imageH)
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
    std::fprintf(f, "{\n  \"image\": [%d, %d],\n  \"samples\": [\n", imageW, imageH);
    for (size_t i = 0; i < samples.size(); ++i) {
        std::fprintf(f, "    {\"client\": [%d, %d], \"mode\": \"%s\", \"ms\": %.3f}%s\n",
                     samples[i].clientW, samples[i].clientH,
                     samples[i].sharpen ? "sharp" : "smooth", samples[i].ms,
                     i + 1 < samples.size() ? "," : "");
    }
    std::fprintf(f, "  ]\n}\n");
    std::fclose(f);
}

bool RunBench(D3DRenderer& renderer, int imageW, int imageH)
{
    wchar_t on[8] = {};
    if (GetEnvironmentVariableW(L"LITEVIEW_BENCH", on, 8) == 0 || on[0] == L'0') {
        return false;
    }
    if (imageW <= 0 || imageH <= 0) return false;

    std::vector<BenchSample> samples;
    if (!renderer.Bench(imageW, imageH, 24, &samples) || samples.empty()) return false;
    WriteBenchReport(samples, imageW, imageH);

    wchar_t quit[8] = {};
    return GetEnvironmentVariableW(L"LITEVIEW_BENCH_EXIT", quit, 8) > 0 &&
           quit[0] != L'0';
}
