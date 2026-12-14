#include "video.h"

#include <cstring>
#include <propvarutil.h>

namespace {

// mfreadwrite.h 里这几个 GUID 只有 EXTERN_GUID 声明（mfuuid.lib 未导出），必须自行定义
const GUID kSrcReaderD3DManager = {0xec822da2, 0xe1e9, 0x4b29, {0xa0, 0xd8, 0x56, 0x3c, 0x71, 0x9f, 0x52, 0x69}};
const GUID kSrcReaderEnableVideoProc = {0xfb394f3d, 0xccf1, 0x42ee, {0xbb, 0xb3, 0xf9, 0xb8, 0x45, 0xd5, 0x68, 0x1d}};
const GUID kReadWriteHWTransforms = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}};

constexpr size_t kCacheCapacity = 3;

}  // namespace

void VideoFrame::Reset()
{
    sample.Reset();
    srv = nullptr;
    ts = 0;
}

HRESULT VideoSource::Open(GfxDevice& gfx, const std::wstring& path_)
{
    Close();
    ctxRef = gfx.ctx.Get();
    path = path_;
    Log(L"[video] open '%s' videoSupport=%d", path.c_str(), gfx.videoSupport ? 1 : 0);

    if (SwitchMode(gfx, Mode::Hardware)) {
        Log(L"[video] opened (hardware): %u x %u rotation=%u matrix=%u", srcW, srcH, rotation, yuvMatrix);
        return S_OK;
    }
    if (SwitchMode(gfx, Mode::Software)) {
        Log(L"[video] opened (software): %u x %u rotation=%u", srcW, srcH, rotation);
        return S_OK;
    }

    Close();
    return MF_E_INVALIDMEDIATYPE;
}

void VideoSource::Close()
{
    // 顺序很重要：先释放引用解码纹理的视图与处理器，最后才释放读取器，
    // 否则解码器纹理先被销毁、视图仍引用它，驱动会访问已释放资源（实测崩在 nvwgf2umx.dll）
    inViewCache.clear();
    vpOutView.Reset();
    vp.Reset();
    vpEnum.Reset();
    vpOutSrv.Reset();
    vpOutTex.Reset();
    vpInW = 0;
    vpInH = 0;
    uploadSrv.Reset();
    uploadTex.Reset();
    // D3D11 是延迟销毁的：先让 GPU 跑完挂起的命令，再放掉解码器，
    // 避免新解码器复用的显存上还挂着旧纹理的引用
    if (ctxRef) {
        ctxRef->Flush();
        ctxRef = nullptr;
    }
    reader.Reset();
    // 这些接口都绑定到具体的 D3D 设备/设备管理器，换设备后必须重新获取
    videoDevice.Reset();
    videoContext.Reset();
    devMgr.Reset();
    resetToken = 0;
    // 设备管理器与解码器一一对应：随旧读取器一起释放，避免新一代解码器复用时驱动状态错乱
    devMgr.Reset();
    resetToken = 0;
    mode = Mode::Hardware;
    loggedFail = false;
    loggedRgbInfo = false;
    srcW = 0;
    srcH = 0;
    rotation = 0;
    parN = 1.0f;
    parD = 1.0f;
    yuvMatrix = 0;
    fpsN = 30;
    fpsD = 1;
    stride = 0;
}

bool VideoSource::SwitchMode(GfxDevice& gfx, Mode newMode)
{
    // 同样先释放引用解码纹理的视图，再释放读取器
    inViewCache.clear();
    vpOutView.Reset();
    vp.Reset();
    vpEnum.Reset();
    vpOutSrv.Reset();
    vpOutTex.Reset();
    vpInW = 0;
    vpInH = 0;
    uploadSrv.Reset();
    uploadTex.Reset();
    if (ctxRef) ctxRef->Flush();
    reader.Reset();
    devMgr.Reset();
    resetToken = 0;
    loggedFail = false;
    loggedRgbInfo = false;
    mode = newMode;

    HRESULT hr = CreateReader(gfx, newMode == Mode::Hardware);
    if (FAILED(hr)) {
        Log(L"[video] CreateSourceReader(mode=%d) failed hr=0x%08X", (int)newMode, (unsigned)hr);
        return false;
    }
    hr = NegotiateType();
    if (FAILED(hr)) {
        Log(L"[video] SetCurrentMediaType(mode=%d) failed hr=0x%08X", (int)newMode, (unsigned)hr);
        return false;
    }
    return true;
}

HRESULT VideoSource::CreateReader(GfxDevice& gfx, bool withD3D)
{
    ComPtr<IMFAttributes> attrs;
    HRESULT hr = MFCreateAttributes(attrs.ReleaseAndGetAddressOf(), 4);
    if (FAILED(hr)) return hr;

    bool useD3D = withD3D && gfx.videoSupport;
    if (useD3D) {
        if (!devMgr) {
            hr = MFCreateDXGIDeviceManager(&resetToken, devMgr.ReleaseAndGetAddressOf());
            if (FAILED(hr)) {
                Log(L"[video] MFCreateDXGIDeviceManager failed hr=0x%08X", (unsigned)hr);
                return hr;
            }
            // 绑定同一个默认适配器设备，解码器与渲染走同一张显卡
            hr = devMgr->ResetDevice(gfx.device.Get(), resetToken);
            if (FAILED(hr)) {
                Log(L"[video] ResetDevice failed hr=0x%08X", (unsigned)hr);
                return hr;
            }
        }
        // 硬件解码：只需设备管理器（与其它读取器属性同时设置时 MF 会返回 E_INVALIDARG）
        attrs->SetUnknown(kSrcReaderD3DManager, devMgr.Get());
    } else {
        // 软件解码：允许 MF 插入色彩转换并优先使用硬件转换器
        attrs->SetUINT32(kSrcReaderEnableVideoProc, TRUE);
        attrs->SetUINT32(kReadWriteHWTransforms, TRUE);
    }

    hr = MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), reader.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        Log(L"[video] MFCreateSourceReaderFromURL failed hr=0x%08X", (unsigned)hr);
        if (useD3D) {
            attrs->DeleteItem(kSrcReaderD3DManager);
            attrs->SetUINT32(kSrcReaderEnableVideoProc, TRUE);
            attrs->SetUINT32(kReadWriteHWTransforms, TRUE);
            hr = MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), reader.ReleaseAndGetAddressOf());
            Log(L"[video] retry without device manager hr=0x%08X", (unsigned)hr);
        }
    }
    if (FAILED(hr)) return hr;

    // 只选视频流：不创建任何音频对象，壁纸静音
    reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    if (FAILED(hr)) Log(L"[video] SetStreamSelection failed hr=0x%08X", (unsigned)hr);
    return hr;
}

HRESULT VideoSource::NegotiateType()
{
    ComPtr<IMFMediaType> type;
    HRESULT hr = MFCreateMediaType(type.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return hr;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, (mode == Mode::Hardware) ? MFVideoFormat_NV12 : MFVideoFormat_RGB32);
    // 不设置 MF_MT_FRAME_SIZE：保持原始分辨率，裁剪交给着色器
    hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get());
    if (FAILED(hr)) return hr;
    ReadTypeInfo();
    return S_OK;
}

void VideoSource::ReadTypeInfo()
{
    ComPtr<IMFMediaType> cur;
    if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, cur.ReleaseAndGetAddressOf())))
        return;

    UINT64 frameSize = 0;
    if (SUCCEEDED(cur->GetUINT64(MF_MT_FRAME_SIZE, &frameSize))) {
        srcW = (UINT32)(frameSize >> 32);
        srcH = (UINT32)(frameSize & 0xFFFFFFFF);
    }

    UINT32 strideValue = 0;
    if (SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideValue))) stride = (INT32)strideValue;

    UINT64 par = 0;
    if (SUCCEEDED(cur->GetUINT64(MF_MT_PIXEL_ASPECT_RATIO, &par))) {
        UINT32 n = (UINT32)(par >> 32);
        UINT32 d = (UINT32)(par & 0xFFFFFFFF);
        if (n > 0 && d > 0) {
            parN = (float)n;
            parD = (float)d;
        }
    }

    UINT64 rate = 0;
    if (SUCCEEDED(cur->GetUINT64(MF_MT_FRAME_RATE, &rate))) {
        UINT32 n = (UINT32)(rate >> 32);
        UINT32 d = (UINT32)(rate & 0xFFFFFFFF);
        if (n > 0 && d > 0) {
            fpsN = n;
            fpsD = d;
        }
    }

    UINT32 rot = 0;
    if (SUCCEEDED(cur->GetUINT32(MF_MT_VIDEO_ROTATION, &rot))) rotation = rot % 360;

    UINT32 matrix = 0;
    if (SUCCEEDED(cur->GetUINT32(MF_MT_YUV_MATRIX, &matrix))) yuvMatrix = matrix;
}

HRESULT VideoSource::ReadNext(VideoFrame& out, GfxDevice& gfx)
{
    out.Reset();
    if (!reader) return E_FAIL;

    for (;;) {
        DWORD streamIndex = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> sample;
        HRESULT hr = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &ts,
                                        sample.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return MF_E_END_OF_STREAM;
        if ((flags & MF_SOURCE_READERF_STREAMTICK) || !sample) return S_FALSE;

        if (mode == Mode::Hardware) {
            if (BlitHardware(sample.Get(), out, gfx)) {
                out.sample = sample;
                out.ts = ts;
                return S_OK;
            }
            Log(L"[video] hardware path unavailable, falling back to software decode");
            if (!SwitchMode(gfx, Mode::Software)) return E_FAIL;
            continue;
        }

        if (UploadRgb32(sample.Get(), out, gfx)) {
            out.sample = sample;
            out.ts = ts;
            return S_OK;
        }
        return E_FAIL;
    }
}

void VideoSource::SeekToStart()
{
    if (!reader) return;
    PROPVARIANT var;
    PropVariantInit(&var);
    var.vt = VT_I8;
    var.hVal.QuadPart = 0;
    reader->SetCurrentPosition(GUID_NULL, var);
    PropVariantClear(&var);
}

bool VideoSource::EnsureProcessor(GfxDevice& gfx, UINT texW, UINT texH)
{
    if (vp && vpOutTex && vpInW == texW && vpInH == texH) return true;

    inViewCache.clear();
    vpOutView.Reset();
    vp.Reset();
    vpEnum.Reset();
    vpOutTex.Reset();
    vpOutSrv.Reset();
    vpInW = 0;
    vpInH = 0;

    if (!videoDevice && FAILED(gfx.device.As(&videoDevice))) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] ID3D11VideoDevice unavailable");
        }
        return false;
    }
    if (!videoContext && FAILED(gfx.ctx.As(&videoContext))) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] ID3D11VideoContext unavailable");
        }
        return false;
    }

    D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd = {};
    cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    cd.InputFrameRate.Numerator = fpsN;
    cd.InputFrameRate.Denominator = fpsD ? fpsD : 1;
    cd.OutputFrameRate = cd.InputFrameRate;
    cd.InputWidth = texW;
    cd.InputHeight = texH;
    cd.OutputWidth = srcW;
    cd.OutputHeight = srcH;
    cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

    HRESULT hr = videoDevice->CreateVideoProcessorEnumerator(&cd, vpEnum.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateVideoProcessorEnumerator failed hr=0x%08X (%ux%u -> %ux%u)", (unsigned)hr, texW, texH,
                srcW, srcH);
        }
        return false;
    }

    UINT support = 0;
    if (FAILED(vpEnum->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &support)) ||
        !(support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] NV12 not supported as video processor input");
        }
        return false;
    }
    if (FAILED(vpEnum->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &support)) ||
        !(support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] BGRA not supported as video processor output");
        }
        return false;
    }

    hr = videoDevice->CreateVideoProcessor(vpEnum.Get(), 0, vp.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateVideoProcessor failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = srcW;
    td.Height = srcH;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    hr = gfx.device->CreateTexture2D(&td, nullptr, vpOutTex.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateTexture2D(vp output) failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }
    hr = gfx.device->CreateShaderResourceView(vpOutTex.Get(), nullptr, vpOutSrv.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateShaderResourceView(vp output) failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd = {};
    ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    ovd.Texture2D.MipSlice = 0;
    hr = videoDevice->CreateVideoProcessorOutputView(vpOutTex.Get(), vpEnum.Get(), &ovd,
                                                     vpOutView.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateVideoProcessorOutputView failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    // 解码纹理可能带填充（例如 3830x1900 -> 3840x1904），用源矩形裁掉
    RECT srcRect = {0, 0, (LONG)srcW, (LONG)srcH};
    RECT dstRect = {0, 0, (LONG)srcW, (LONG)srcH};
    videoContext->VideoProcessorSetStreamSourceRect(vp.Get(), 0, TRUE, &srcRect);
    videoContext->VideoProcessorSetStreamDestRect(vp.Get(), 0, TRUE, &dstRect);

    // 输入为限幅 YUV，输出为全范围 RGB；矩阵按视频元数据选择（缺省按高度判断）
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE inSpace = {};
    inSpace.Usage = 0;
    inSpace.RGB_Range = 0;
    inSpace.YCbCr_Matrix = (yuvMatrix == 1 || (yuvMatrix == 0 && srcH >= 720)) ? 1 : 0;
    inSpace.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    videoContext->VideoProcessorSetStreamColorSpace(vp.Get(), 0, &inSpace);

    D3D11_VIDEO_PROCESSOR_COLOR_SPACE outSpace = {};
    outSpace.Usage = 0;
    outSpace.RGB_Range = 0;
    videoContext->VideoProcessorSetOutputColorSpace(vp.Get(), &outSpace);

    vpInW = texW;
    vpInH = texH;
    Log(L"[video] processor ready: %ux%u -> %ux%u", texW, texH, srcW, srcH);
    return true;
}

ID3D11VideoProcessorInputView* VideoSource::GetInputView(GfxDevice& gfx, ID3D11Texture2D* tex, UINT slice)
{
    for (const InViewEntry& e : inViewCache) {
        if (e.tex.Get() == tex && e.slice == slice) return e.view.Get();
    }

    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd = {};
    ivd.FourCC = 0;
    ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    ivd.Texture2D.MipSlice = 0;
    ivd.Texture2D.ArraySlice = slice;

    InViewEntry entry;
    entry.tex = tex;
    entry.slice = slice;
    HRESULT hr = videoDevice->CreateVideoProcessorInputView(tex, vpEnum.Get(), &ivd,
                                                            entry.view.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] CreateVideoProcessorInputView failed hr=0x%08X", (unsigned)hr);
        }
        return nullptr;
    }

    if (inViewCache.size() >= kCacheCapacity) inViewCache.erase(inViewCache.begin());
    inViewCache.push_back(entry);
    return inViewCache.back().view.Get();
}

bool VideoSource::BlitHardware(IMFSample* sample, VideoFrame& out, GfxDevice& gfx)
{
    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = sample->GetBufferByIndex(0, buffer.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] GetBufferByIndex failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    ComPtr<IMFDXGIBuffer> dxgiBuffer;
    if (FAILED(buffer.As(&dxgiBuffer))) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] sample buffer is not IMFDXGIBuffer");
        }
        return false;
    }

    ComPtr<ID3D11Texture2D> tex;
    hr = dxgiBuffer->GetResource(__uuidof(ID3D11Texture2D), (void**)tex.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] IMFDXGIBuffer::GetResource failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    UINT subresource = 0;
    hr = dxgiBuffer->GetSubresourceIndex(&subresource);
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] GetSubresourceIndex failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    if (td.Format != DXGI_FORMAT_NV12) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] unexpected decoder texture format %d", (int)td.Format);
        }
        return false;
    }

    UINT slice = subresource / (td.MipLevels ? td.MipLevels : 1);
    if (!EnsureProcessor(gfx, td.Width, td.Height)) return false;

    ID3D11VideoProcessorInputView* inView = GetInputView(gfx, tex.Get(), slice);
    if (!inView) return false;

    D3D11_VIDEO_PROCESSOR_STREAM stream = {};
    stream.Enable = TRUE;
    stream.OutputIndex = 0;
    stream.InputFrameOrField = 0;
    stream.PastFrames = 0;
    stream.FutureFrames = 0;
    stream.pInputSurface = inView;

    hr = videoContext->VideoProcessorBlt(vp.Get(), vpOutView.Get(), 0, 1, &stream);
    if (FAILED(hr)) {
        if (!loggedFail) {
            loggedFail = true;
            Log(L"[video] VideoProcessorBlt failed hr=0x%08X", (unsigned)hr);
        }
        return false;
    }

    out.srv = vpOutSrv.Get();
    return true;
}

bool VideoSource::UploadRgb32(IMFSample* sample, VideoFrame& out, GfxDevice& gfx)
{
    if (srcW == 0 || srcH == 0) return false;

    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->GetBufferByIndex(0, buffer.ReleaseAndGetAddressOf()))) return false;

    // 优先用 2D 缓冲接口拿真实行距（视频处理器的输出行距可能大于 MF_MT_DEFAULT_STRIDE）
    BYTE* data = nullptr;
    LONG pitch = 0;
    ComPtr<IMF2DBuffer> buffer2D;
    ComPtr<IMF2DBuffer2> buffer2D2;
    int locked2D = 0;  // 0 = 未锁定 2D；1 = IMF2DBuffer；2 = IMF2DBuffer2
    if (SUCCEEDED(buffer.As(&buffer2D)) && SUCCEEDED(buffer2D->Lock2D(&data, &pitch))) {
        locked2D = 1;
    } else if (SUCCEEDED(buffer.As(&buffer2D2)) &&
               SUCCEEDED(buffer2D2->Lock2DSize(MF2DBuffer_LockFlags_Read, &data, &pitch, nullptr, nullptr))) {
        locked2D = 2;
    }
    if (locked2D == 0) {
        DWORD maxLen = 0;
        DWORD curLen = 0;
        if (FAILED(buffer->Lock(&data, &maxLen, &curLen))) return false;
        pitch = (stride != 0) ? stride : (LONG)(srcW * 4);
    }

    if (!loggedRgbInfo) {
        loggedRgbInfo = true;
        Log(L"[video] RGB32 upload: %ux%u stride=%d pitch=%d locked2D=%d", srcW, srcH, (int)stride, (int)pitch,
            locked2D);
    }

    bool ok = false;
    if (data) {
        if (!uploadTex) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = srcW;
            td.Height = srcH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;  // MFVideoFormat_RGB32 内存序为 B,G,R,X
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DYNAMIC;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (SUCCEEDED(gfx.device->CreateTexture2D(&td, nullptr, uploadTex.ReleaseAndGetAddressOf())))
                gfx.device->CreateShaderResourceView(uploadTex.Get(), nullptr, uploadSrv.ReleaseAndGetAddressOf());
        }

        if (uploadTex && uploadSrv) {
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (SUCCEEDED(gfx.ctx->Map(uploadTex.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                const size_t rowBytes = (size_t)srcW * 4;
                for (UINT y = 0; y < srcH; ++y) {
                    const BYTE* srcRow;
                    if (locked2D != 0) {
                        // 2D 接口返回的是图像顶行，pitch 为负表示自下而上
                        srcRow = data + (ptrdiff_t)y * (ptrdiff_t)pitch;
                    } else {
                        srcRow = (pitch > 0) ? data + (size_t)y * (size_t)pitch
                                             : data + (size_t)(srcH - 1 - y) * (size_t)(-pitch);
                    }
                    memcpy((BYTE*)mapped.pData + (size_t)y * mapped.RowPitch, srcRow, rowBytes);
                }
                gfx.ctx->Unmap(uploadTex.Get(), 0);
                out.srv = uploadSrv.Get();
                ok = true;
            }
        }
    }

    if (locked2D == 1)
        buffer2D->Unlock2D();
    else if (locked2D == 2)
        buffer2D2->Unlock2D();
    else
        buffer->Unlock();
    return ok;
}
