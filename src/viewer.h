#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "render_d3d.h"

// 视图状态：图像、缩放/平移、旋转、文件列表都在这里
struct Viewer {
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
    LONG savedStyle = 0;
    RECT savedRect = {};
    std::wstring dir;
    std::vector<std::wstring> files;
    int index = -1;
    HWND hwnd = nullptr;
};

extern Viewer g;
extern D3DRenderer g_renderer;

void ChromeSize(int* cw, int* ch);
int MinClientPx();

// 布局与缩放
void RecalcFit();
void ClampOffsets();
void SetScale(double scale, POINT anchor);
void LadderStep(int dir, POINT anchor);
void FitWindowToImage();
void RotateImage(int dir);
void OnClientSizeChanged(int width, int height);

// 载入与导航
std::wstring CurrentPath();
void OpenPath(const std::wstring& path);
void Step(int delta);
void RenderFrame();
