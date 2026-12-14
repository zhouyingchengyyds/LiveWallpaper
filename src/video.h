#pragma once

#include "common.h"
#include "gfx.h"

// 一帧解码结果。持有 sample 以保证底层纹理在 Present 之前有效。
struct VideoFrame {
    ComPtr<IMFSample> sample;
    ID3D11ShaderResourceView* srv = nullptr;  // 由 VideoSource 持有，Present 之前有效
    LONGLONG ts = 0;                          // 100ns

    void Reset();
};

// IMFSourceReader 封装。解码路径按顺序降级：
//   1. 硬件解码 + 视频处理器在 GPU 上转成 BGRA（解码纹理本身不可采样）
//   2. 软件解码 + CPU 上传 RGB32
class VideoSource {
public:
    HRESULT Open(GfxDevice& gfx, const std::wstring& path);
    void Close();
    bool IsOpen() const { return reader != nullptr; }

    // S_OK：拿到一帧；S_FALSE：本轮无帧（STREAMTICK）；MF_E_END_OF_STREAM：播完
    HRESULT ReadNext(VideoFrame& out, GfxDevice& gfx);
    void SeekToStart();

    const std::wstring& Path() const { return path; }
    UINT SrcWidth() const { return srcW; }
    UINT SrcHeight() const { return srcH; }
    UINT Rotation() const { return rotation; }
    float ParN() const { return parN; }
    float ParD() const { return parD; }
    bool IsHardware() const { return mode == Mode::Hardware; }

private:
    enum class Mode { Hardware, Software };

    struct InViewEntry {
        ComPtr<ID3D11Texture2D> tex;  // 强引用：避免指针复用导致命中错误纹理
        UINT slice = 0;
        ComPtr<ID3D11VideoProcessorInputView> view;
    };

    HRESULT CreateReader(GfxDevice& gfx, bool withD3D);
    HRESULT NegotiateType();
    void ReadTypeInfo();
    bool SwitchMode(GfxDevice& gfx, Mode newMode);

    bool BlitHardware(IMFSample* sample, VideoFrame& out, GfxDevice& gfx);
    bool EnsureProcessor(GfxDevice& gfx, UINT texW, UINT texH);
    ID3D11VideoProcessorInputView* GetInputView(GfxDevice& gfx, ID3D11Texture2D* tex, UINT slice);
    bool UploadRgb32(IMFSample* sample, VideoFrame& out, GfxDevice& gfx);

    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFDXGIDeviceManager> devMgr;
    UINT resetToken = 0;
    std::wstring path;
    Mode mode = Mode::Hardware;
    ID3D11DeviceContext* ctxRef = nullptr;  // 仅借用，用于释放资源前清空 GPU 队列

    bool loggedFail = false;
    bool loggedRgbInfo = false;
    UINT srcW = 0;
    UINT srcH = 0;
    UINT rotation = 0;
    float parN = 1.0f;
    float parD = 1.0f;
    UINT yuvMatrix = 0;
    UINT fpsN = 30;
    UINT fpsD = 1;
    INT32 stride = 0;

    // 硬件路径：NV12 -> BGRA
    ComPtr<ID3D11VideoDevice> videoDevice;
    ComPtr<ID3D11VideoContext> videoContext;
    ComPtr<ID3D11VideoProcessorEnumerator> vpEnum;
    ComPtr<ID3D11VideoProcessor> vp;
    ComPtr<ID3D11VideoProcessorOutputView> vpOutView;
    ComPtr<ID3D11Texture2D> vpOutTex;
    ComPtr<ID3D11ShaderResourceView> vpOutSrv;
    UINT vpInW = 0;
    UINT vpInH = 0;
    std::vector<InViewEntry> inViewCache;  // 容量 2~3，不能占满解码器输出缓冲池

    // 软件路径：复用一张动态纹理
    ComPtr<ID3D11Texture2D> uploadTex;
    ComPtr<ID3D11ShaderResourceView> uploadSrv;
};
