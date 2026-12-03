#pragma once

#include <windows.h>

#include <vector>

#include "resample.h"

// 客户区深色背景；标题栏颜色与它保持一致
constexpr int kCanvasR = 0;
constexpr int kCanvasG = 0;
constexpr int kCanvasB = 0;

struct ViewState {
    int clientW = 0;
    int clientH = 0;
    int imageW = 0;   // 已应用旋转后的显示宽
    int imageH = 0;
    double scale = 1.0;
    int offX = 0;
    int offY = 0;
    int rotation = 0; // 0/1/2/3 = 0°/90°/180°/270°（顺时针）
    bool sharpen = false;
};

struct BenchSample {
    int clientW = 0;
    int clientH = 0;
    bool sharpen = false;
    double ms = 0.0;   // 单帧 GPU 绘制时间，不含 Present
};

// 单一路径的 D3D11 渲染器：设备/交换链/纹理/mip 都由它持有。
class D3DRenderer {
public:
    ~D3DRenderer();

    bool Init(HWND hwnd);
    bool InitAsync(HWND hwnd);
    bool WaitReady();
    bool IsReady() const;
    void Shutdown();

    // 当前设备允许的单边纹理上限（FL11 为 16384，FL10 为 8192）
    int MaxImageDimension() const;

    bool Resize(int width, int height);
    bool SetImage(const MipChain& mips);
    // 返回 false 表示设备丢失且已重建，调用方需重新提供图像。
    bool Draw(const ViewState& view);

    // 离屏基准：同一图像在 1080p / 4K 下按适应窗口倍率各测平滑与锐化。
    bool Bench(int imageW, int imageH, int frames, std::vector<BenchSample>* out);

private:
    struct Impl;
    Impl* impl_ = nullptr;

    void Recover();
};
