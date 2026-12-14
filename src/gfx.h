#pragma once

#include "common.h"

// 与着色器常量缓冲一一对应（2 个 float4）
struct ShaderParams {
    float uvM[4];  // 显示 uv -> 源纹理 uv 的线性部分
    float uvT[4];  // tx, ty, 0, 0
};

// 一帧可绑定的着色器资源（视频处理器输出或上传纹理，均为 B8G8R8A8）
struct FrameView {
    ID3D11ShaderResourceView* srv = nullptr;
};

struct GfxDevice {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> sampler;
    bool videoSupport = false;

    // 走默认适配器流程：pAdapter = nullptr，不枚举、不指定显卡
    bool Init();
    void Shutdown();
};

// 一个 HWND 对应一个交换链（壁纸窗口或预览子窗口）
class SwapChainTarget {
public:
    bool Create(GfxDevice& gfx, HWND hwnd);
    void Destroy();
    void Draw(GfxDevice& gfx, const FrameView& fv, const ShaderParams& p);
    HRESULT Present();

    HWND Hwnd() const { return hwnd; }
    UINT Width() const { return w; }
    UINT Height() const { return h; }

    bool occluded = false;

private:
    bool CreateSwapChain(GfxDevice& gfx);
    bool CreateRtv(GfxDevice& gfx);

    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11RenderTargetView> rtv;
    HWND hwnd = nullptr;
    UINT w = 0;
    UINT h = 0;
};

// cover 裁剪 + 旋转，折叠成一次仿射变换：uv_src = M * uv_dst + T
struct CoverResult {
    float m[4];
    float t[2];
};

CoverResult ComputeCover(UINT srcW, UINT srcH, float parN, float parD, UINT rotation, UINT dstW, UINT dstH);

ShaderParams MakeParams(UINT srcW, UINT srcH, float parN, float parD, UINT rotation, UINT dstW, UINT dstH);
