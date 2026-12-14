#include "gfx.h"

#include <cstring>

namespace {

// 全屏三角形（SV_VertexID 生成，无需顶点缓冲与输入布局）
const char kVertexShader[] = R"(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2(float((id << 1) & 2), float(id & 2));
    o.pos = float4(o.uv.x * 2.0f - 1.0f, 1.0f - o.uv.y * 2.0f, 0.0f, 1.0f);
    return o;
}
)";

// cover 裁剪 + 采样（纹理已是 BGRA，采样结果即 RGBA 顺序）
const char kPixelShader[] = R"(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

cbuffer Params : register(b0)
{
    float4 gUvM;
    float4 gUvT;
};

Texture2D gTex : register(t0);
SamplerState gSamp : register(s0);

float4 PSMain(VSOut i) : SV_Target
{
    float2 uv = float2(dot(gUvM.xy, i.uv), dot(gUvM.zw, i.uv)) + gUvT.xy;
    return float4(gTex.SampleLevel(gSamp, uv, 0.0f).rgb, 1.0f);
}
)";

bool CompileShader(const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& out)
{
    ComPtr<ID3DBlob> err;
    HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, entry, target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out.ReleaseAndGetAddressOf(),
                            err.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (err) Log(L"[gfx] shader compile failed: %S", (const char*)err->GetBufferPointer());
        return false;
    }
    return true;
}

}  // namespace

bool GfxDevice::Init()
{
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

    // 默认适配器：pAdapter 传 nullptr，由 Windows「图形首选项」决定使用核显还是独显
    UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, _countof(levels),
                                   D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), &got,
                                   ctx.ReleaseAndGetAddressOf());
    if (hr == E_INVALIDARG) {
        // 驱动不支持 video support：去掉该标志重试，MF 会退回软件解码
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, _countof(levels),
                               D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), &got,
                               ctx.ReleaseAndGetAddressOf());
    }
    if (FAILED(hr)) {
        Log(L"[gfx] D3D11CreateDevice failed hr=0x%08X", (unsigned)hr);
        return false;
    }
    videoSupport = (flags & D3D11_CREATE_DEVICE_VIDEO_SUPPORT) != 0;

    // MF 硬件解码会通过 ID3D11VideoContext 复用同一个立即上下文
    ComPtr<ID3D11Multithread> mt;
    if (SUCCEEDED(ctx.As(&mt))) mt->SetMultithreadProtected(TRUE);

    // 工厂跟随设备（不是自己枚举适配器）
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device.As(&dxgiDevice)) ||
        FAILED(dxgiDevice->GetAdapter(adapter.ReleaseAndGetAddressOf())) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf())))) {
        Log(L"[gfx] failed to obtain IDXGIFactory2");
        return false;
    }

    DXGI_ADAPTER_DESC adapterDesc = {};
    if (SUCCEEDED(adapter->GetDesc(&adapterDesc))) {
        Log(L"[gfx] default adapter: %s (vendor=0x%04X device=0x%04X)", adapterDesc.Description,
            adapterDesc.VendorId, adapterDesc.DeviceId);
    }
    ComPtr<ID3D11VideoDevice> videoDevice;
    Log(L"[gfx] videoSupport=%d ID3D11VideoDevice=%d", videoSupport ? 1 : 0,
        SUCCEEDED(device.As(&videoDevice)) ? 1 : 0);

    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    if (!CompileShader(kVertexShader, "VSMain", "vs_4_0", vsBlob) ||
        !CompileShader(kPixelShader, "PSMain", "ps_4_0", psBlob))
        return false;

    if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
                                          vs.ReleaseAndGetAddressOf())) ||
        FAILED(device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
                                         ps.ReleaseAndGetAddressOf())))
        return false;

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = sizeof(ShaderParams);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&bd, nullptr, cb.ReleaseAndGetAddressOf()))) return false;

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sd, sampler.ReleaseAndGetAddressOf()))) return false;

    return true;
}

void GfxDevice::Shutdown()
{
    sampler.Reset();
    cb.Reset();
    ps.Reset();
    vs.Reset();
    factory.Reset();
    ctx.Reset();
    device.Reset();
}

bool SwapChainTarget::Create(GfxDevice& gfx, HWND hwnd_)
{
    if (swap || rtv) {
        rtv.Reset();
        swap.Reset();
    }
    // 同一 HWND 上重建 flip 交换链前，先强制完成旧对象的延迟销毁
    if (gfx.ctx) gfx.ctx->Flush();

    hwnd = nullptr;
    w = 0;
    h = 0;
    occluded = false;

    if (!hwnd_ || !IsWindow(hwnd_)) return false;
    RECT rc = {};
    GetClientRect(hwnd_, &rc);
    UINT cw = (UINT)(rc.right - rc.left);
    UINT ch = (UINT)(rc.bottom - rc.top);
    if (cw == 0 || ch == 0) return false;

    hwnd = hwnd_;
    w = cw;
    h = ch;
    if (!CreateSwapChain(gfx) || !CreateRtv(gfx)) {
        Destroy();
        return false;
    }
    return true;
}

void SwapChainTarget::Destroy()
{
    rtv.Reset();
    swap.Reset();
    hwnd = nullptr;
    w = 0;
    h = 0;
    occluded = false;
}

bool SwapChainTarget::CreateSwapChain(GfxDevice& gfx)
{
    DXGI_SWAP_CHAIN_DESC1 d = {};
    d.Width = w;
    d.Height = h;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    HRESULT hr = gfx.factory->CreateSwapChainForHwnd(gfx.device.Get(), hwnd, &d, nullptr, nullptr,
                                                     swap.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        // 少数环境下子窗口不能用 flip model，回退到 bitblt
        d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        d.BufferCount = 1;
        hr = gfx.factory->CreateSwapChainForHwnd(gfx.device.Get(), hwnd, &d, nullptr, nullptr,
                                                 swap.ReleaseAndGetAddressOf());
    }
    if (FAILED(hr)) Log(L"[gfx] CreateSwapChainForHwnd failed hr=0x%08X", (unsigned)hr);
    return SUCCEEDED(hr);
}

bool SwapChainTarget::CreateRtv(GfxDevice& gfx)
{
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(back.ReleaseAndGetAddressOf())))) return false;
    return SUCCEEDED(gfx.device->CreateRenderTargetView(back.Get(), nullptr, rtv.ReleaseAndGetAddressOf()));
}

void SwapChainTarget::Draw(GfxDevice& gfx, const FrameView& fv, const ShaderParams& p)
{
    ID3D11DeviceContext* ctx = gfx.ctx.Get();

    ID3D11ShaderResourceView* srv = fv.srv;
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);

    D3D11_VIEWPORT vp = {0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f};
    ctx->RSSetViewports(1, &vp);

    ctx->UpdateSubresource(gfx.cb.Get(), 0, nullptr, &p, 0, 0);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(gfx.vs.Get(), nullptr, 0);
    ctx->PSSetShader(gfx.ps.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &srv);
    ctx->PSSetConstantBuffers(0, 1, gfx.cb.GetAddressOf());
    ctx->PSSetSamplers(0, 1, gfx.sampler.GetAddressOf());
    ctx->Draw(3, 0);

    // 解绑纹理，避免解码器后续把这些纹理当作渲染目标时产生冲突
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx->PSSetShaderResources(0, 1, &nullSrv);
}

HRESULT SwapChainTarget::Present()
{
    return swap->Present(1, 0);
}

CoverResult ComputeCover(UINT srcW, UINT srcH, float parN, float parD, UINT rotation, UINT dstW, UINT dstH)
{
    CoverResult r = {};

    // 旋转后的显示尺寸（已考虑像素宽高比）
    float dispW;
    float dispH;
    if (rotation == 90 || rotation == 270) {
        dispW = (float)srcH;
        dispH = (float)srcW * parN / parD;
    } else {
        dispW = (float)srcW * parN / parD;
        dispH = (float)srcH;
    }
    if (dispW <= 0.0f) dispW = 1.0f;
    if (dispH <= 0.0f) dispH = 1.0f;

    float srcAspect = dispW / dispH;
    float dstAspect = (dstH > 0) ? (float)dstW / (float)dstH : srcAspect;

    // cover：按比例铺满目标，溢出部分裁掉
    float sx = 1.0f;
    float sy = 1.0f;
    if (srcAspect > dstAspect)
        sx = dstAspect / srcAspect;
    else
        sy = srcAspect / dstAspect;
    float ox = (1.0f - sx) * 0.5f;
    float oy = (1.0f - sy) * 0.5f;

    // 显示 uv -> 源纹理 uv 的旋转
    float r00 = 1.0f, r01 = 0.0f, r10 = 0.0f, r11 = 1.0f, t0 = 0.0f, t1 = 0.0f;
    switch (rotation % 360) {
    case 90:
        r00 = 0.0f; r01 = 1.0f; r10 = -1.0f; r11 = 0.0f; t0 = 0.0f; t1 = 1.0f;
        break;
    case 180:
        r00 = -1.0f; r01 = 0.0f; r10 = 0.0f; r11 = -1.0f; t0 = 1.0f; t1 = 1.0f;
        break;
    case 270:
        r00 = 0.0f; r01 = -1.0f; r10 = 1.0f; r11 = 0.0f; t0 = 1.0f; t1 = 0.0f;
        break;
    default:
        break;
    }

    // uv_src = R * (uv_dst * S + O) + T
    r.m[0] = r00 * sx;
    r.m[1] = r01 * sy;
    r.m[2] = r10 * sx;
    r.m[3] = r11 * sy;
    r.t[0] = r00 * ox + r01 * oy + t0;
    r.t[1] = r10 * ox + r11 * oy + t1;
    return r;
}

ShaderParams MakeParams(UINT srcW, UINT srcH, float parN, float parD, UINT rotation, UINT dstW, UINT dstH)
{
    ShaderParams p = {};
    CoverResult c = ComputeCover(srcW, srcH, parN, parD, rotation, dstW, dstH);
    p.uvM[0] = c.m[0];
    p.uvM[1] = c.m[1];
    p.uvM[2] = c.m[2];
    p.uvM[3] = c.m[3];
    p.uvT[0] = c.t[0];
    p.uvT[1] = c.t[1];
    return p;
}
