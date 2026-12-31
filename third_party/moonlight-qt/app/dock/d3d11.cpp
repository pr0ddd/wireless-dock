// SPDX-License-Identifier: GPL-3.0-only
// One FFmpeg device, processor and flip-model swap chain per Wireless Dock track.
#include "presenter.hpp"

#include <dxgi1_4.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

namespace wd::render {
using Microsoft::WRL::ComPtr;

static bool checked(HRESULT result, const char* operation, QString& error) {
    if (SUCCEEDED(result)) return true;
    error = QString::fromLatin1(operation) + QStringLiteral(" failed (0x%1)").arg(quint32(result), 8, 16, QLatin1Char('0'));
    return false;
}

static bool findAdapter(ID3D11Device* gpu, ComPtr<IDXGIAdapter>& adapter, QString& error) {
    ComPtr<IDXGIDevice> device;
    return checked(gpu->QueryInterface(IID_PPV_ARGS(device.GetAddressOf())), "Query IDXGIDevice", error)
        && checked(device->GetAdapter(&adapter), "GetAdapter", error);
}

bool checkDevice(AVBufferRef* device, int, QString& backend, QString& error) {
    auto* context = reinterpret_cast<AVHWDeviceContext*>(device->data);
    auto* hw = static_cast<AVD3D11VADeviceContext*>(context->hwctx);
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if (!findAdapter(hw->device, adapter, error) ||
        !checked(adapter->GetDesc(&desc), "Adapter description", error)) return false;
    if (desc.VendorId != 0x10de || !hw->video_context || !hw->video_device) {
        error = QStringLiteral("NVIDIA D3D11 video device required");
        return false;
    }
    backend = QStringLiteral("D3D11VA · ") + QString::fromWCharArray(desc.Description);
    return true;
}

namespace {
struct DeviceLock {
    AVD3D11VADeviceContext& hw;
    explicit DeviceLock(AVD3D11VADeviceContext& context) : hw(context) { hw.lock(hw.lock_ctx); }
    ~DeviceLock() { hw.unlock(hw.lock_ctx); }
};

class D3DPresenter final : public Presenter {
    ComPtr<IDXGISwapChain1> chain;
    HWND boundWindow = nullptr;
    ComPtr<ID3D11VideoProcessorEnumerator> formats;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> output;
    ComPtr<ID3D11Texture2D> texture;
    std::array<ComPtr<ID3D11VideoProcessorInputView>, 128> inputs;
    QSize target;
    UINT frameRate;
    const int degrees;
    UINT serial = 0;

    void releaseViews() {
        output.Reset();
        processor.Reset();
        formats.Reset();
        texture.Reset();
        for (auto& input : inputs) input.Reset();
    }

    // DXGI calls stay on the owner thread. The worker only touches FFmpeg.
    // Present must never hold up the GUI while waiting for another refresh.
    bool configure(HWND hwnd, QSize size, AVFrame& frame, AVD3D11VADeviceContext& hw, QString& error) {
        if (chain && boundWindow != hwnd) {
            DeviceLock guard(hw);
            detachWindow();
        }
        if (chain && size == target) return true;
        constexpr DXGI_FORMAT rgb = DXGI_FORMAT_B8G8R8A8_UNORM;
        releaseViews();
        if (chain) {
            if (!checked(chain->ResizeBuffers(0, UINT(size.width()), UINT(size.height()), rgb, 0),
                         "ResizeBuffers", error)) return false;
        } else {
            ComPtr<IDXGIAdapter> adapter;
            ComPtr<IDXGIFactory2> factory;
            if (!findAdapter(hw.device, adapter, error) ||
                !checked(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf())), "Get DXGI factory", error))
                return false;
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = UINT(size.width());
            desc.Height = UINT(size.height());
            desc.Format = rgb;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            if (!checked(factory->CreateSwapChainForHwnd(hw.device, hwnd, &desc, nullptr, nullptr, &chain),
                         "CreateSwapChainForHwnd", error)) return false;
            boundWindow = hwnd;
            factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        }
        // The Windows SDR desktop is full-range sRGB. Set this once per
        // swap-chain size, never per frame, even when the display supports HDR.
        constexpr auto desktop = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        ComPtr<IDXGISwapChain3> swap;
        UINT flags = 0;
        if (!checked(chain.As(&swap), "Query IDXGISwapChain3", error) ||
            !checked(swap->CheckColorSpaceSupport(desktop, &flags), "Check SDR presentation", error))
            return false;
        if (!(flags & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
            error = QStringLiteral("DXGI cannot present full-range sRGB on this output");
            return false;
        }
        if (!checked(swap->SetColorSpace1(desktop), "Set SDR presentation", error)) return false;

        ComPtr<ID3D11Texture2D> back;
        if (!checked(chain->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf())), "Get back buffer", error)) return false;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth = UINT(frame.width);
        content.InputHeight = UINT(frame.height);
        content.InputFrameRate = {frameRate, 1};
        content.OutputWidth = UINT(size.width());
        content.OutputHeight = UINT(size.height());
        content.OutputFrameRate = content.InputFrameRate;
        content.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (!checked(hw.video_device->CreateVideoProcessorEnumerator(&content, &formats), "Processor formats", error) ||
            !checked(hw.video_device->CreateVideoProcessor(formats.Get(), 0, &processor), "Video processor", error) ||
            !checked(hw.video_device->CreateVideoProcessorOutputView(back.Get(), formats.Get(), &view, &output),
                     "Processor output", error)) return false;

        // WD desktop streams use studio-range BT.709. Honor explicit range
        // and matrix on other SDR input, including Moonlight's test frames.
        const bool full = frame.color_range == AVCOL_RANGE_JPEG;
        const bool sd = frame.colorspace == AVCOL_SPC_SMPTE170M || frame.colorspace == AVCOL_SPC_BT470BG;
        const auto source = sd
            ? (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601)
            : (full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
        ComPtr<ID3D11VideoProcessorEnumerator1> formats1;
        ComPtr<ID3D11VideoContext1> video;
        BOOL supported = FALSE;
        D3D11_TEXTURE2D_DESC inputDesc{};
        auto* decoded = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
        decoded->GetDesc(&inputDesc);
        if (!checked(formats.As(&formats1), "Query D3D11 SDR formats", error) ||
            !checked(hw.video_context->QueryInterface(IID_PPV_ARGS(video.GetAddressOf())), "Query ID3D11VideoContext1", error) ||
            !checked(formats1->CheckVideoProcessorFormatConversion(inputDesc.Format, source, rgb, desktop, &supported),
                     "Check SDR conversion", error)) return false;
        if (!supported) {
            error = QStringLiteral("D3D11 cannot convert this decoded surface to full-range sRGB");
            return false;
        }

        if (degrees) {
            D3D11_VIDEO_PROCESSOR_CAPS caps{};
            if (!checked(formats->GetVideoProcessorCaps(&caps), "Processor rotation capabilities", error))
                return false;
            if (!(caps.FeatureCaps & D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_ROTATION)) {
                error = QStringLiteral("D3D11 driver lacks video rotation for this display mode");
                return false;
            }
        }
        // Keep the decoded image in portrait coordinates. The destination
        // covers the landscape swap chain after a quarter turn.
        const QRect fit = presentationRect(QSize(frame.width, frame.height), size, degrees);
        const RECT src{0, 0, frame.width, frame.height};
        const RECT dst{fit.x(), fit.y(), fit.x() + fit.width(), fit.y() + fit.height()};
        D3D11_VIDEO_COLOR black{};
        black.RGBA.A = 1.f;
        DeviceLock guard(hw);
        // One hardware blit performs range expansion, matrix conversion and
        // optional rotation. No additional pass, LUT or CPU readback.
        video->VideoProcessorSetStreamAutoProcessingMode(processor.Get(), 0, FALSE);
        video->VideoProcessorSetStreamColorSpace1(processor.Get(), 0, source);
        video->VideoProcessorSetOutputColorSpace1(processor.Get(), desktop);
        video->VideoProcessorSetOutputBackgroundColor(processor.Get(), FALSE, &black);
        hw.video_context->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        if (degrees) {
            const auto rotation = degrees == 90 ? D3D11_VIDEO_PROCESSOR_ROTATION_90 :
                                  degrees == 180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180 :
                                                   D3D11_VIDEO_PROCESSOR_ROTATION_270;
            hw.video_context->VideoProcessorSetStreamRotation(processor.Get(), 0, TRUE, rotation);
        }
        hw.video_context->VideoProcessorSetStreamSourceRect(processor.Get(), 0, TRUE, &src);
        hw.video_context->VideoProcessorSetStreamDestRect(processor.Get(), 0, TRUE, &dst);
        target = size;
        return true;
    }

public:
    D3DPresenter(int fps, int rotation) : frameRate(UINT(fps)), degrees(rotation) {}

    void detachWindow() override {
        if (!chain) return;
        ComPtr<ID3D11Device> device;
        chain->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
        releaseViews();
        chain.Reset();
        boundWindow = nullptr;
        serial = 0;
        if (!device) return;
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        // DXGI allows one flip chain per HWND. Complete deferred destruction before reuse.
        context->ClearState();
        context->Flush();
    }

    Present present(QWindow& window, AVFrame& frame, QString& error) override {
        const auto hwnd = reinterpret_cast<HWND>(window.winId());
        RECT rect{};
        if (!GetClientRect(hwnd, &rect)) {
            error = QStringLiteral("No client rectangle for stream window");
            return Present::Error;
        }
        const QSize size(int(rect.right), int(rect.bottom));
        if (size.isEmpty()) return Present::Busy;
        auto* surfaces = reinterpret_cast<AVHWFramesContext*>(frame.hw_frames_ctx->data);
        auto& hw = *static_cast<AVD3D11VADeviceContext*>(surfaces->device_ctx->hwctx);
        auto* resource = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
        const auto index = reinterpret_cast<uintptr_t>(frame.data[1]);
        if (!resource || index >= inputs.size()) {
            error = QStringLiteral("Unexpected D3D11 decoder surface");
            return Present::Error;
        }
        if (!configure(hwnd, size, frame, hw, error)) return Present::Error;
        if (resource != texture.Get()) {
            for (auto& input : inputs) input.Reset();
            texture = resource;
        }
        if (!inputs[index]) {
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
            view.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            view.Texture2D.ArraySlice = UINT(index);
            if (!checked(hw.video_device->CreateVideoProcessorInputView(resource, formats.Get(), &view, &inputs[index]),
                         "Processor input", error)) return Present::Error;
        }
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = inputs[index].Get();
        {
            DeviceLock guard(hw);
            if (!checked(hw.video_context->VideoProcessorBlt(processor.Get(), output.Get(), serial++, 1, &stream),
                         "VideoProcessorBlt", error)) return Present::Error;
        }
        const auto result = chain->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        if (result == DXGI_ERROR_WAS_STILL_DRAWING) return Present::Busy;
        if (result == DXGI_STATUS_OCCLUDED) return Present::Occluded;
        return checked(result, "Present", error) ? Present::Done : Present::Error;
    }
};
} // namespace

bool resetOutput(AVBufferRef* device, Presenter& presenter) {
    auto* context = reinterpret_cast<AVHWDeviceContext*>(device->data);
    auto& hw = *static_cast<AVD3D11VADeviceContext*>(context->hwctx);
    DeviceLock guard(hw);
    if (FAILED(hw.device->GetDeviceRemovedReason())) return false;
    presenter.detachWindow();
    return true;
}

std::unique_ptr<Presenter> nativePresenter(int fps, int clockwiseDegrees) {
    return std::make_unique<D3DPresenter>(fps, clockwiseDegrees);
}
} // namespace wd::render
