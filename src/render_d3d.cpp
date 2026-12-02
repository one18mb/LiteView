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
    float viewportTex[4];
    float misc[4];
};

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

    void ReleaseImage()
    {
        if (srv) { srv->Release(); srv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }
        texW = texH = 0;
        mipCount = 0;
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
        if (psSmooth) { psSmooth->Release(); psSmooth = nullptr; }
        if (vs) { vs->Release(); vs = nullptr; }
        if (swap) { swap->Release(); swap = nullptr; }
        if (ctx) { ctx->Release(); ctx = nullptr; }
        if (dev) { dev->Release(); dev = nullptr; }
        width = height = 0;
    }

    bool CreateDevice()
    {
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                       D3D_FEATURE_LEVEL_10_0 };
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_DRIVER_TYPE type = D3D_DRIVER_TYPE_HARDWARE;

        // 测试钩子：强制 WARP，验证软件设备路径
        wchar_t force[8] = {};
        if (GetEnvironmentVariableW(L"LITEVIEW_FORCE_WARP", force, 8) > 0 &&
            force[0] != L'0') {
            type = D3D_DRIVER_TYPE_WARP;
        }

        HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, 3,
                                       D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr) && type == D3D_DRIVER_TYPE_HARDWARE) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                                   levels, 3, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        }
        return SUCCEEDED(hr) && dev && ctx;
    }

    bool CreateSwapChain()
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
            desc.BufferCount = 2;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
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
        return CreateDevice() && CreateSwapChain() && CreateTarget() &&
               CreateShaders() && CreateStates();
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

bool D3DRenderer::SetImage(const MipChain& mips)
{
    if (!impl_ || !impl_->dev) return false;
    Impl& d = *impl_;
    if (!mips.Valid()) return false;

    const int levels = mips.LevelCount();
    const UINT texW = static_cast<UINT>(mips.Width());
    const UINT texH = static_cast<UINT>(mips.Height());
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

    for (int i = 0; i < levels; ++i) {
        const uint32_t* px = nullptr;
        int lw = 0, lh = 0, stride = 0;
        if (!mips.GetLevel(i, &px, &lw, &lh, &stride)) break;
        d.ctx->UpdateSubresource(d.tex, static_cast<UINT>(i), nullptr, px,
                                 static_cast<UINT>(stride * 4), 0);
    }
    return true;
}

bool D3DRenderer::Draw(const ViewState& view)
{
    if (!impl_ || !impl_->ready.load() || !impl_->swap) return true;
    Impl& d = *impl_;

    if (view.clientW != d.width || view.clientH != d.height) {
        Resize(view.clientW, view.clientH);
    }
    if (!d.rtv || d.width <= 0 || d.height <= 0) return true;

    ID3D11RenderTargetView* rtv = d.rtv;
    d.ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, static_cast<FLOAT>(d.width),
                          static_cast<FLOAT>(d.height), 0.0f, 1.0f };
    d.ctx->RSSetViewports(1, &vp);

    const float clear[4] = { 0.11f, 0.11f, 0.12f, 1.0f };
    d.ctx->ClearRenderTargetView(rtv, clear);

    if (d.srv && view.imageW > 0 && view.imageH > 0 && view.scale > 0.0) {
        const int dw = static_cast<int>(lround(view.imageW * view.scale));
        const int dh = static_cast<int>(lround(view.imageH * view.scale));

        Params p = {};
        p.rect[0] = static_cast<float>(view.offX);
        p.rect[1] = static_cast<float>(view.offY);
        p.rect[2] = static_cast<float>(dw);
        p.rect[3] = static_cast<float>(dh);
        p.viewportTex[0] = static_cast<float>(d.width);
        p.viewportTex[1] = static_cast<float>(d.height);
        p.viewportTex[2] = static_cast<float>(d.texW);
        p.viewportTex[3] = static_cast<float>(d.texH);
        p.misc[0] = static_cast<float>(d.mipCount);
        p.misc[1] = view.sharpen ? 1.0f : 0.0f;

        D3D11_MAPPED_SUBRESOURCE ms = {};
        if (SUCCEEDED(d.ctx->Map(d.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &p, sizeof(p));
            d.ctx->Unmap(d.cb, 0);
        }

        d.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        d.ctx->VSSetShader(d.vs, nullptr, 0);
        d.ctx->VSSetConstantBuffers(0, 1, &d.cb);
        d.ctx->PSSetShader(view.sharpen ? d.psSharp : d.psSmooth, nullptr, 0);
        d.ctx->PSSetConstantBuffers(0, 1, &d.cb);
        d.ctx->PSSetShaderResources(0, 1, &d.srv);
        d.ctx->PSSetSamplers(0, 1, &d.sampler);
        d.ctx->OMSetBlendState(d.blend, nullptr, 0xFFFFFFFF);
        d.ctx->Draw(4, 0);
    }

    HRESULT hr = d.swap->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        Recover();
        return false;
    }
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
