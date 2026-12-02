#pragma once

#include <windows.h>

#include "resample.h"

struct ViewState {
    int clientW = 0;
    int clientH = 0;
    int imageW = 0;
    int imageH = 0;
    double scale = 1.0;
    int offX = 0;
    int offY = 0;
    bool sharpen = false;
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

    bool Resize(int width, int height);
    bool SetImage(const MipChain& mips);
    void Draw(const ViewState& view);

private:
    struct Impl;
    Impl* impl_ = nullptr;

    void Recover();
};
