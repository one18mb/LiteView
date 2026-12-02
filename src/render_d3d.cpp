#include "render_d3d.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_3.h>

#include "shaders_generated.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace {

struct Params {
    float rect[4];
    float viewport[4];
    float level[4];   // 选中 mip 的 w, h, lod, 0
};

void WaitGpuQuery(ID3D11DeviceContext* ctx, ID3D11Query* query)
{
    while (ctx->GetData(query, nullptr, 0, 0) == S_FALSE) {
    }
}

} // namespace

struct D3DRenderer::Impl {
    HWND hwnd = nullptr;
    HANDLE thread = nullptr;
    std::atomic<bool> ready{ false };
    bool ok = false;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain1* swap = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* psSmooth = nullptr;
    ID3D11PixelShader* psExact = nullptr;
    ID3D11PixelShader* psSharp = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;

    int width = 0;
    int height = 0;
    int texW = 0;
    int texH = 0;
    int mipCount = 0;
    int maxTexDim = 0;
    bool opaque = false;
    bool composed = false;   // 全屏时用 blt 交换链保持 DWM 合成
    std::vector<int> levelW;
    std::vector<int> levelH;

    void ReleaseImage()
    {
        if (srv) { srv->Release(); srv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }
        texW = texH = 0;
        mipCount = 0;
        opaque = false;
        levelW.clear();
        levelH.clear();
    }

    void ReleaseTarget()
    {
        if (rtv) { rtv->Release(); rtv = nullptr; }
    }

    void Destroy()
    {
        if (ctx) ctx->ClearState();
        ReleaseImage();
        ReleaseTarget();
        if (cb) { cb->Release(); cb = nullptr; }
        if (blend) { blend->Release(); blend = nullptr; }
        if (sampler) { sampler->Release(); sampler = nullptr; }
        if (psSharp) { psSharp->Release(); psSharp = nullptr; }
        if (psExact) { psExact->Release(); psExact = nullptr; }
        if (psSmooth) { psSmooth->Release(); psSmooth = nullptr; }
        if (vs) { vs->Release(); vs = nullptr; }
        if (swap) { swap->Release(); swap = nullptr; }
        if (ctx) { ctx->Release(); ctx = nullptr; }
        if (dev) { dev->Release(); dev = nullptr; }
        width = height = 0;
        maxTexDim = 0;
    }

    bool CreateDevice()
    {
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                       D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_DRIVER_TYPE type = D3D_DRIVER_TYPE_HARDWARE;

        // 测试钩子：强制 WARP，验证软件设备路径
        wchar_t force[8] = {};
        if (GetEnvironmentVariableW(L"LITEVIEW_FORCE_WARP", force, 8) > 0 &&
            force[0] != L'0') {
            type = D3D_DRIVER_TYPE_WARP;
        }

        HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, 3,
                                       D3D11_SDK_VERSION, &dev, &got, &ctx);
        if (FAILED(hr) && type == D3D_DRIVER_TYPE_HARDWARE) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                                   levels, 3, D3D11_SDK_VERSION, &dev, &got, &ctx);
        }
        if (FAILED(hr) || !dev || !ctx) return false;

        // FL11 单边上限 16384，FL10 为 8192
        maxTexDim = got >= D3D_FEATURE_LEVEL_11_0 ? 16384 : 8192;
        return true;
    }

    bool CreateSwapChain(bool useBlt)
    {
        IDXGIDevice* dxgiDev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;
        bool ok = false;

        if (SUCCEEDED(dev->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void**>(&dxgiDev))) &&
            SUCCEEDED(dxgiDev->GetAdapter(&adapter)) &&
            SUCCEEDED(adapter->GetParent(IID_IDXGIFactory2, reinterpret_cast<void**>(&factory)))) {
            DXGI_SWAP_CHAIN_DESC1 desc = {};
            desc.Width = 0;
            desc.Height = 0;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            if (useBlt) {
                // blt 模型不参与 DirectFlip/MPO/VRR，DWM 始终负责合成
                desc.BufferCount = 1;
                desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            } else {
                desc.BufferCount = 2;
                desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            }
            ok = SUCCEEDED(factory->CreateSwapChainForHwnd(dev, hwnd, &desc, nullptr,
                                                           nullptr, &swap));
        }

        if (factory) factory->Release();
        if (adapter) adapter->Release();
        if (dxgiDev) dxgiDev->Release();
        return ok;
    }

    bool CreateTarget()
    {
        ReleaseTarget();
        ID3D11Texture2D* back = nullptr;
        if (FAILED(swap->GetBuffer(0, IID_ID3D11Texture2D, reinterpret_cast<void**>(&back))) ||
            !back) {
            return false;
        }
        HRESULT hr = dev->CreateRenderTargetView(back, nullptr, &rtv);
        back->Release();
        if (FAILED(hr) || !rtv) return false;

        RECT rc = {};
        GetClientRect(hwnd, &rc);
        width = rc.right;
        height = rc.bottom;
        return width > 0 && height > 0;
    }

    bool CreateShaders()
    {
        if (FAILED(dev->CreateVertexShader(kShaderVS, kShaderVSSize, nullptr, &vs)) || !vs) {
            return false;
        }
        if (FAILED(dev->CreatePixelShader(kShaderSmooth, kShaderSmoothSize, nullptr,
                                          &psSmooth)) || !psSmooth) {
            return false;
        }
        if (FAILED(dev->CreatePixelShader(kShaderExact, kShaderExactSize, nullptr,
                                          &psExact)) || !psExact) {
            return false;
        }
        if (FAILED(dev->CreatePixelShader(kShaderSharp, kShaderSharpSize, nullptr,
                                          &psSharp)) || !psSharp) {
            return false;
        }
        return true;
    }

    bool CreateStates()
    {
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = FLT_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, &sampler)) || !sampler) return false;

        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bd, &blend)) || !blend) return false;

        D3D11_BUFFER_DESC cbd = {};
        cbd.ByteWidth = sizeof(Params);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, &cb)) || !cb) return false;
        return true;
    }

    bool CreateAll()
    {
        return CreateDevice() && CreateSwapChain(false) && CreateTarget() &&
               CreateShaders() && CreateStates();
    }

    bool RenderScene(const ViewState& view, ID3D11RenderTargetView* target, int cw, int ch)
    {
        if (!target || cw <= 0 || ch <= 0) return false;

        ctx->OMSetRenderTargets(1, &target, nullptr);
        D3D11_VIEWPORT vp = { 0.0f, 0.0f, static_cast<FLOAT>(cw),
                              static_cast<FLOAT>(ch), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);

        const bool hasImage = srv && view.imageW > 0 && view.imageH > 0 &&
                              view.scale > 0.0;
        const int dw = hasImage ? static_cast<int>(lround(view.imageW * view.scale)) : 0;
        const int dh = hasImage ? static_cast<int>(lround(view.imageH * view.scale)) : 0;
        const bool drawable = dw > 0 && dh > 0;

        // 不透明图铺满客户区时每个像素都会被重写，清屏可以省掉
        const bool fullCover = drawable && opaque && view.offX <= 0 && view.offY <= 0 &&
                               view.offX + dw >= cw && view.offY + dh >= ch;
        if (!fullCover) {
            const float clear[4] = { 0.11f, 0.11f, 0.12f, 1.0f };
            ctx->ClearRenderTargetView(target, clear);
        }
        if (!drawable) return false;

        // 层与层尺寸由 CPU 统一选，与 mip 链的实际尺寸一致
        int lod = 0;
        const double srcStep = std::max(static_cast<double>(texW) / dw,
                                        static_cast<double>(texH) / dh);
        if (srcStep > 1.0) {
            lod = static_cast<int>(std::floor(std::log2(srcStep)));
            if (lod > mipCount - 1) lod = mipCount - 1;
            if (lod < 0) lod = 0;
        }
        int lw = texW, lh = texH;
        if (lod < static_cast<int>(levelW.size()) &&
            lod < static_cast<int>(levelH.size())) {
            lw = levelW[lod];
            lh = levelH[lod];
        }

        // 100% 且目标尺寸等于源尺寸：双三次权重退化为原位取值
        const bool exact = !view.sharpen && view.scale == 1.0 &&
                           dw == texW && dh == texH;
        ID3D11PixelShader* ps = exact ? psExact : (view.sharpen ? psSharp : psSmooth);

        Params p = {};
        p.rect[0] = static_cast<float>(view.offX);
        p.rect[1] = static_cast<float>(view.offY);
        p.rect[2] = static_cast<float>(dw);
        p.rect[3] = static_cast<float>(dh);
        p.viewport[0] = static_cast<float>(cw);
        p.viewport[1] = static_cast<float>(ch);
        p.level[0] = static_cast<float>(lw);
        p.level[1] = static_cast<float>(lh);
        p.level[2] = static_cast<float>(lod);

        D3D11_MAPPED_SUBRESOURCE ms = {};
        if (SUCCEEDED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &p, sizeof(p));
            ctx->Unmap(cb, 0);
        }

        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->PSSetSamplers(0, 1, &sampler);
        ctx->OMSetBlendState(opaque ? nullptr : blend, nullptr, 0xFFFFFFFF);
        ctx->Draw(4, 0);
        return true;
    }

    static DWORD WINAPI ThreadProc(LPVOID param);
};

DWORD WINAPI D3DRenderer::Impl::ThreadProc(LPVOID param)
{
    Impl* d = static_cast<Impl*>(param);
    d->ok = d->CreateAll();
    d->ready.store(true);
    return 0;
}

D3DRenderer::~D3DRenderer()
{
    Shutdown();
}

bool D3DRenderer::Init(HWND hwnd)
{
    if (!impl_) impl_ = new Impl();
    impl_->hwnd = hwnd;
    impl_->ok = impl_->CreateAll();
    impl_->ready.store(true);
    return impl_->ok;
}

bool D3DRenderer::InitAsync(HWND hwnd)
{
    if (!impl_) impl_ = new Impl();
    impl_->hwnd = hwnd;
    impl_->ok = false;
    impl_->ready.store(false);
    impl_->thread = CreateThread(nullptr, 0, &Impl::ThreadProc, impl_, 0, nullptr);
    return impl_->thread != nullptr;
}

bool D3DRenderer::WaitReady()
{
    if (!impl_) return false;
    if (impl_->thread) {
        WaitForSingleObject(impl_->thread, INFINITE);
        CloseHandle(impl_->thread);
        impl_->thread = nullptr;
    }
    return impl_->ok;
}

bool D3DRenderer::IsReady() const
{
    return impl_ && impl_->ready.load();
}

void D3DRenderer::Shutdown()
{
    if (!impl_) return;
    if (impl_->thread) {
        WaitForSingleObject(impl_->thread, INFINITE);
        CloseHandle(impl_->thread);
        impl_->thread = nullptr;
    }
    impl_->Destroy();
    delete impl_;
    impl_ = nullptr;
}

bool D3DRenderer::Resize(int width, int height)
{
    if (!impl_ || !impl_->swap || width <= 0 || height <= 0) return false;
    Impl& d = *impl_;
    if (width == d.width && height == d.height && d.rtv) return true;

    d.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    d.ReleaseTarget();
    if (FAILED(d.swap->ResizeBuffers(0, static_cast<UINT>(width),
                                     static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
        return false;
    }
    d.width = width;
    d.height = height;
    return d.CreateTarget();
}

bool D3DRenderer::SetComposed(bool composed)
{
    if (!impl_ || !impl_->dev || !impl_->ctx || !impl_->swap) return false;
    Impl& d = *impl_;
    if (d.composed == composed) return true;

    d.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    d.ReleaseTarget();
    d.ctx->ClearState();
    d.ctx->Flush();
    d.swap->Release();
    d.swap = nullptr;

    if (d.CreateSwapChain(composed) && d.CreateTarget()) {
        d.composed = composed;
        return true;
    }

    // 切换失败：恢复原模式，保证窗口始终有可呈现的目标
    d.ReleaseTarget();
    if (d.swap) {
        d.swap->Release();
        d.swap = nullptr;
    }
    if (d.CreateSwapChain(d.composed)) {
        d.CreateTarget();
    }
    return false;
}

bool D3DRenderer::SetImage(const MipChain& mips)
{
    if (!impl_ || !impl_->dev) return false;
    Impl& d = *impl_;
    if (!mips.Valid()) return false;

    const int levels = mips.LevelCount();
    const UINT texW = static_cast<UINT>(mips.Width());
    const UINT texH = static_cast<UINT>(mips.Height());
    if (d.maxTexDim <= 0 || texW > static_cast<UINT>(d.maxTexDim) ||
        texH > static_cast<UINT>(d.maxTexDim)) {
        return false;
    }
    const bool reuse = d.tex && d.texW == static_cast<int>(texW) &&
                       d.texH == static_cast<int>(texH) && d.mipCount == levels;

    // 先解绑旧 SRV/RTV 再更新/释放，否则上下文持有的引用会让旧纹理留在驱动里
    d.ctx->ClearState();
    d.ctx->Flush();

    if (!reuse) {
        d.ReleaseImage();

        // 换尺寸后通知 DXGI 回收驱动里闲置的分配，避免每次换图都留在池中
        IDXGIDevice3* dxgi3 = nullptr;
        if (SUCCEEDED(d.dev->QueryInterface(IID_IDXGIDevice3,
                                            reinterpret_cast<void**>(&dxgi3))) && dxgi3) {
            dxgi3->Trim();
            dxgi3->Release();
        }

        D3D11_TEXTURE2D_DESC td = {};
        td.Width = texW;
        td.Height = texH;
        td.MipLevels = static_cast<UINT>(levels);
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(d.dev->CreateTexture2D(&td, nullptr, &d.tex)) || !d.tex) return false;

        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.Format = td.Format;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = static_cast<UINT>(levels);
        if (FAILED(d.dev->CreateShaderResourceView(d.tex, &sd, &d.srv)) || !d.srv) {
            d.ReleaseImage();
            return false;
        }

        d.texW = static_cast<int>(texW);
        d.texH = static_cast<int>(texH);
        d.mipCount = levels;
    }

    d.levelW.assign(levels, 0);
    d.levelH.assign(levels, 0);
    for (int i = 0; i < levels; ++i) {
        const uint32_t* px = nullptr;
        int lw = 0, lh = 0, stride = 0;
        if (!mips.GetLevel(i, &px, &lw, &lh, &stride)) break;
        d.levelW[i] = lw;
        d.levelH[i] = lh;
        d.ctx->UpdateSubresource(d.tex, static_cast<UINT>(i), nullptr, px,
                                 static_cast<UINT>(stride * 4), 0);
    }
    d.opaque = !mips.HasAlpha();
    return true;
}

int D3DRenderer::MaxImageDimension() const
{
    return impl_ ? impl_->maxTexDim : 0;
}

bool D3DRenderer::Draw(const ViewState& view)
{
    if (!impl_ || !impl_->ready.load() || !impl_->swap) return true;
    Impl& d = *impl_;

    if (view.clientW != d.width || view.clientH != d.height) {
        Resize(view.clientW, view.clientH);
    }
    if (!d.rtv || d.width <= 0 || d.height <= 0) return true;

    d.RenderScene(view, d.rtv, d.width, d.height);

    HRESULT hr = d.swap->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        Recover();
        return false;
    }
    return true;
}

bool D3DRenderer::Bench(int imageW, int imageH, int frames, std::vector<BenchSample>* out)
{
    if (!impl_ || !impl_->dev || !impl_->ctx || !impl_->ready.load() || !out ||
        frames <= 0 || imageW <= 0 || imageH <= 0) {
        return false;
    }
    Impl& d = *impl_;

    ID3D11Query* query = nullptr;
    D3D11_QUERY_DESC qd = {};
    qd.Query = D3D11_QUERY_EVENT;
    if (FAILED(d.dev->CreateQuery(&qd, &query)) || !query) return false;

    LARGE_INTEGER freq = {};
    QueryPerformanceFrequency(&freq);

    const int sizes[2][2] = { { 1920, 1080 }, { 3840, 2160 } };
    for (int s = 0; s < 2; ++s) {
        const int cw = sizes[s][0];
        const int ch = sizes[s][1];

        D3D11_TEXTURE2D_DESC td = {};
        td.Width = static_cast<UINT>(cw);
        td.Height = static_cast<UINT>(ch);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;

        ID3D11Texture2D* targetTex = nullptr;
        ID3D11RenderTargetView* target = nullptr;
        if (FAILED(d.dev->CreateTexture2D(&td, nullptr, &targetTex)) || !targetTex) {
            query->Release();
            return false;
        }
        if (FAILED(d.dev->CreateRenderTargetView(targetTex, nullptr, &target)) || !target) {
            targetTex->Release();
            query->Release();
            return false;
        }

        ViewState v;
        v.clientW = cw;
        v.clientH = ch;
        v.imageW = imageW;
        v.imageH = imageH;
        v.scale = std::min(static_cast<double>(cw) / imageW,
                           static_cast<double>(ch) / imageH);
        const int dw = static_cast<int>(lround(imageW * v.scale));
        const int dh = static_cast<int>(lround(imageH * v.scale));
        v.offX = (cw - dw) / 2;
        v.offY = (ch - dh) / 2;

        for (int mode = 0; mode < 2; ++mode) {
            v.sharpen = mode == 1;
            for (int i = 0; i < 2; ++i) d.RenderScene(v, target, cw, ch);
            d.ctx->End(query);
            d.ctx->Flush();
            WaitGpuQuery(d.ctx, query);

            LARGE_INTEGER t0 = {};
            LARGE_INTEGER t1 = {};
            QueryPerformanceCounter(&t0);
            for (int i = 0; i < frames; ++i) d.RenderScene(v, target, cw, ch);
            d.ctx->End(query);
            d.ctx->Flush();
            WaitGpuQuery(d.ctx, query);
            QueryPerformanceCounter(&t1);

            BenchSample sample;
            sample.clientW = cw;
            sample.clientH = ch;
            sample.sharpen = v.sharpen;
            sample.ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 /
                        static_cast<double>(freq.QuadPart) / frames;
            out->push_back(sample);
        }

        d.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        target->Release();
        targetTex->Release();
    }

    d.ctx->ClearState();
    query->Release();
    return true;
}

void D3DRenderer::Recover()
{
    if (!impl_) return;
    HWND hwnd = impl_->hwnd;

    Shutdown();
    Init(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}
