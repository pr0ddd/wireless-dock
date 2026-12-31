// SPDX-License-Identifier: GPL-3.0-only
// Decoder setup follows Moonlight's streaming/video/ffmpeg.cpp. No Session singleton.
#include "display_flags.hpp"
#include "presenter.hpp"

#include <QBackingStore>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#ifdef Q_OS_WIN
#include <QPlatformSurfaceEvent>
#include <windows.h>
#include "../../../../shared/windows_display.hpp"
#include <objbase.h>
#include <shobjidl.h>
#include <wrl/client.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace wd::render {
namespace {
using Frame = std::shared_ptr<AVFrame>;
Frame newFrame() {
    return Frame(av_frame_alloc(), [](AVFrame* f) { av_frame_free(&f); });
}

QString avError(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return QString::fromUtf8(text);
}

struct Unit {
    QByteArray data;
    qint64 pts;
    bool key;
    std::chrono::steady_clock::time_point arrival = std::chrono::steady_clock::now();
};

// Headless diagnostics only. Production presentation never downloads hardware frames.
QByteArray sample(AVFrame& image, bool hardware, QString& error) {
    AVFrame* f = &image;
    Frame local;
    if (hardware) {
        local = newFrame();
        int result = local ? av_hwframe_transfer_data(local.get(), f, 0) : AVERROR(ENOMEM);
        if (result < 0) {
            error = QStringLiteral("Cannot sample hardware output: ") + avError(result);
            return {};
        }
        f = local.get();
    }
    const auto* fmt = av_pix_fmt_desc_get(AVPixelFormat(f->format));
    if (!fmt || !f->data[0] || !fmt->nb_components || fmt->comp[0].plane != 0 ||
        fmt->comp[0].depth != 8 || f->width < image.width || f->height < image.height) {
        error = QStringLiteral("Expected an 8-bit luma plane in decoded sample");
        return {};
    }
    QByteArray values;
    values.reserve(64 * 64);
    for (int y = 0; y < 64; ++y) {
        const auto* row = f->data[0] + (y * image.height / 64) * f->linesize[0];
        for (int x = 0; x < 64; ++x) {
            values += char(row[(x * image.width / 64) * fmt->comp[0].step + fmt->comp[0].offset]);
        }
    }
    return QCryptographicHash::hash(values, QCryptographicHash::Sha256).toHex();
}

class SoftwarePresenter final : public Presenter {
    std::unique_ptr<QBackingStore> store;
    SwsContext* scaler = nullptr;
    QImage rgb;
    const int degrees;
public:
    explicit SoftwarePresenter(int rotation) : degrees(rotation) {}
    ~SoftwarePresenter() override { sws_freeContext(scaler); }
    void detachWindow() override { store.reset(); }
    Present present(QWindow& window, AVFrame& frame, QString& error) override {
        const QSize src(frame.width, frame.height);
        if (!store) store = std::make_unique<QBackingStore>(&window);
        if (rgb.size() != src) rgb = QImage(src, QImage::Format_RGB32);
        scaler = sws_getCachedContext(scaler, frame.width, frame.height, AVPixelFormat(frame.format),
                                     frame.width, frame.height, AV_PIX_FMT_BGRA, SWS_BILINEAR,
                                     nullptr, nullptr, nullptr);
        if (!scaler || rgb.isNull()) {
            error = QStringLiteral("Could not allocate RGB output");
            return Present::Error;
        }
        auto matrix = sws_getCoefficients(frame.colorspace == AVCOL_SPC_SMPTE170M ? SWS_CS_ITU601 : SWS_CS_ITU709);
        sws_setColorspaceDetails(scaler, matrix, frame.color_range == AVCOL_RANGE_JPEG,
                                 matrix, 1, 0, 1 << 16, 1 << 16);
        uint8_t* dst[] = {rgb.bits(), nullptr, nullptr, nullptr};
        int stride[] = {int(rgb.bytesPerLine()), 0, 0, 0};
        if (sws_scale(scaler, frame.data, frame.linesize, 0, frame.height, dst, stride) != frame.height) {
            error = QStringLiteral("RGB conversion failed");
            return Present::Error;
        }
        const QRect rect(QPoint(0, 0), window.size());
        const QRect target = presentationRect(src, window.size(), degrees);
        store->resize(window.size());
        store->beginPaint(rect);
        QPainter painter(store->paintDevice());
        painter.fillRect(rect, Qt::black);
        painter.translate(QRectF(target).center());
        painter.rotate(degrees);
        QSize drawn = target.size();
        if (degrees == 90 || degrees == 270) drawn.transpose();
        painter.drawImage(QRectF(-drawn.width() / 2., -drawn.height() / 2., drawn.width(), drawn.height()), rgb);
        painter.end();
        store->endPaint();
        store->flush(rect);
        return Present::Done;
    }
};

class DisplayWindow final : public QWindow {
    QPointer<QScreen> selected;
    const QStringList identity;
    QMetaObject::Connection geometryConnection;
    static QStringList outputIdentity(QScreen* screen) {
        return {screen->name(), screen->manufacturer(), screen->model(), screen->serialNumber()};
    }

    void bindGeometry(QScreen* screen) {
        selected = screen;
        geometryConnection = connect(screen, &QScreen::geometryChanged, this, [this](QRect rect) {
            setGeometry(rect);
#ifdef Q_OS_WIN
            scheduleFullscreen();
#endif
        });
    }

#ifdef Q_OS_WIN
    Microsoft::WRL::ComPtr<ITaskbarList2> taskbar;
    HWND markedWindow = nullptr;
    bool ownsCom = false;
    bool raised = false;
    bool updateQueued = false;
    bool managed = false;
    bool viewOnly = false;
    QTimer checkCoverage;
    bool waitingForOutput = false;
    static constexpr UINT keepGeometry = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;

    void clearFullscreen() {
        checkCoverage.stop();
        waitingForOutput = false;
        HWND hwnd = markedWindow;
        if (!hwnd) return;
        markedWindow = nullptr;
        if (raised) {
            raised = false;
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, keepGeometry);
        }
        if (taskbar) taskbar->MarkFullscreenWindow(hwnd, FALSE);
    }

    bool streamingForeground() const {
        const auto* focus = dynamic_cast<DisplayWindow*>(QGuiApplication::focusWindow());
        return QGuiApplication::applicationState() == Qt::ApplicationActive &&
               focus && focus->managed && focus->visibility() == QWindow::FullScreen &&
               focus->handle() && reinterpret_cast<HWND>(focus->winId()) == GetForegroundWindow();
    }

    bool presenting() const {
        // A view-only stream is controlled by the Mac and may never have
        // Windows focus. Ctrl+Alt+F12 hides it and releases its z-order.
        return viewOnly ? isVisible() && visibility() != QWindow::Minimized
                        : visibility() == QWindow::FullScreen && streamingForeground();
    }

    bool placeOnSelectedOutput(HWND hwnd) {
        const auto target = display::resolve(selected).bounds;
        RECT r{};
        if (target.isEmpty() || !GetWindowRect(hwnd, &r)) return false;
        if (target == QRect(r.left, r.top, r.right - r.left, r.bottom - r.top)) return true;
        return SetWindowPos(hwnd, nullptr, target.x(), target.y(), target.width(), target.height(),
                            SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }

    void checkViewOnlyWindow() {
        const auto hwnd = markedWindow;
        if (!hwnd || !presenting()) return clearFullscreen();
        if (waitingForOutput) return scheduleFullscreen();
        if (!viewOnly || !placeOnSelectedOutput(hwnd)) return;
        CURSORINFO cursorInfo{sizeof(CURSORINFO)};
        if (GetCursorInfo(&cursorInfo) && (cursorInfo.flags & CURSOR_SHOWING) &&
            WindowFromPoint(cursorInfo.ptScreenPos) == hwnd)
            SetCursor(nullptr);
        // Explorer can reorder the taskbar without a Qt focus change. Only
        // reassert our own placement if a taskbar actually covers this window.
        RECT r{};
        if (!GetWindowRect(hwnd, &r)) return;
        const LONG x = r.left + (r.right - r.left) / 2;
        const LONG y = r.top + (r.bottom - r.top) / 2;
        const POINT samples[] = {{x,r.bottom-12}, {x,r.top+12}, {r.left+12,y}, {r.right-12,y}};
        for (auto point : samples) {
            const auto top = GetAncestor(WindowFromPoint(point), GA_ROOT);
            wchar_t name[48]{};
            if (!top || top == hwnd || !GetClassNameW(top, name, 48)) continue;
            if (!lstrcmpW(name,L"Shell_TrayWnd") || !lstrcmpW(name,L"Shell_SecondaryTrayWnd")) {
                if (SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, keepGeometry)) raised = true;
                break;
            }
        }
    }

    void updateFullscreen() {
        if (!managed || !handle() || !presenting())
            return clearFullscreen();
        const auto hwnd = reinterpret_cast<HWND>(winId());
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return clearFullscreen();
        if (markedWindow && markedWindow != hwnd) clearFullscreen();
        markedWindow = hwnd;

        // Windows may migrate our HWND on wake. The assigned screen remains
        // the authority even if the misplaced window covers another output.
        waitingForOutput = !placeOnSelectedOutput(hwnd);
        if (waitingForOutput) {
            checkCoverage.start();
            return;
        }

        // Explorer honors the fullscreen hint for the active HWND. Elevate
        // every other output for the explicit presentation interval.
        // Never activate a sibling or change the taskbar window itself.
        if (markedWindow != hwnd || !presenting()) return clearFullscreen();
        const bool sibling = viewOnly || hwnd != GetForegroundWindow();
        if (sibling != raised) {
            if (SetWindowPos(hwnd, sibling ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, keepGeometry))
                raised = sibling;
        }
        if (taskbar) taskbar->MarkFullscreenWindow(hwnd, TRUE);
        if (viewOnly) {
            checkCoverage.start();
            checkViewOnlyWindow();
        } else checkCoverage.stop();
    }

    void scheduleFullscreen() {
        if (!managed) return;
        if (!presenting()) clearFullscreen();
        if (updateQueued) return;
        updateQueued = true;
        QTimer::singleShot(0, this, [this] {
            updateQueued = false;
            updateFullscreen();
        });
    }

    void manageFullscreen() {
        managed = true;
        checkCoverage.setInterval(750);
        connect(&checkCoverage, &QTimer::timeout, this, &DisplayWindow::checkViewOnlyWindow);
        const auto result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ownsCom = SUCCEEDED(result);
        if ((ownsCom || result == RPC_E_CHANGED_MODE) &&
            SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(taskbar.GetAddressOf()))) &&
            FAILED(taskbar->HrInit())) taskbar.Reset();
        connect(this, &QWindow::visibilityChanged, this, &DisplayWindow::scheduleFullscreen);
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &DisplayWindow::scheduleFullscreen);
        connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &DisplayWindow::scheduleFullscreen);
    }

    bool event(QEvent* e) override {
        if (e->type() == QEvent::Hide ||
            (e->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType()
                 == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed))
            clearFullscreen();
        return QWindow::event(e);
    }

    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override {
        if (managed && type == "windows_generic_MSG") {
            const auto& msg = *static_cast<const MSG*>(message);
            static const auto button = RegisterWindowMessageW(L"TaskbarButtonCreated");
            if (viewOnly && presenting()) {
                if (msg.message == WM_NCHITTEST && visibility() == QWindow::FullScreen &&
                    handle() && msg.hwnd == reinterpret_cast<HWND>(winId())) {
                    POINT point{static_cast<short>(LOWORD(msg.lParam)), static_cast<short>(HIWORD(msg.lParam))};
                    RECT bounds{};
                    if (ScreenToClient(msg.hwnd, &point) && GetClientRect(msg.hwnd, &bounds) &&
                        PtInRect(&bounds, point)) {
                        *result = HTCLIENT;
                        return true;
                    }
                }
                if (msg.message == WM_SETCURSOR && reinterpret_cast<HWND>(msg.wParam) == msg.hwnd) {
                    SetCursor(nullptr);
                    *result = TRUE;
                    return true;
                }
                // The following WM_MOUSEMOVE normally makes Qt reapply
                // the window cursor on entry. Consume it before Qt can
                // display a second pointer over a passive video surface.
                if (msg.message == WM_MOUSEMOVE || msg.message == WM_NCMOUSEMOVE) {
                    POINT p{};
                    if (GetCursorPos(&p) && WindowFromPoint(p) == msg.hwnd) {
                        SetCursor(nullptr);
                        *result = 0;
                        return true;
                    }
                }
            }
            if (msg.message == WM_ACTIVATEAPP && !msg.wParam && !viewOnly) clearFullscreen();
            if ((button && msg.message == button) || msg.message == WM_DISPLAYCHANGE ||
                msg.message == WM_DPICHANGED || msg.message == WM_SHOWWINDOW)
                scheduleFullscreen();
        }
        return QWindow::nativeEvent(type, message, result);
    }
#endif
public:
    void detachOutput() {
        disconnect(geometryConnection);
        selected = nullptr;
        hide();
    }

    bool rebindOutput(QScreen* screen) {
        if (!screen || selected || screen->geometry().isEmpty() ||
            identity != outputIdentity(screen) || !QGuiApplication::screens().contains(screen)) return false;
        bindGeometry(screen);
        setGeometry(screen->geometry());
#ifdef Q_OS_WIN
        if (managed && handle() && !placeOnSelectedOutput(reinterpret_cast<HWND>(winId()))) {
            detachOutput();
            return false;
        }
#endif
        return selected != nullptr;
    }

    void showStream(bool passive) {
#ifdef Q_OS_WIN
        if (managed) {
            viewOnly = passive;
            showFullScreen();
            scheduleFullscreen();
            return;
        }
#else
        Q_UNUSED(passive);
#endif
        show();
    }

    DisplayWindow(QScreen* screen, bool fullscreen) : QWindow(screen), selected(screen), identity(outputIdentity(screen)) {
        setTitle(QStringLiteral("Wireless Dock · ") + screen->name());
        setFlags(wd::displayFlags(fullscreen));
        setGeometry(screen->geometry());
        setCursor(Qt::BlankCursor);
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen* removed) {
            if (removed == selected && closeSession) closeSession(QStringLiteral("Display removed"));
        });
        if (fullscreen) {
            bindGeometry(screen);
#ifdef Q_OS_WIN
            if (QGuiApplication::platformName() == QStringLiteral("windows")) {
                manageFullscreen();
            }
#endif
        }
    }
#ifdef Q_OS_WIN
    ~DisplayWindow() override {
        managed = false;
        clearFullscreen();
        taskbar.Reset();
        if (ownsCom) CoUninitialize();
    }
#endif
    std::function<void()> redraw;
    std::function<void(QString)> closeSession;
protected:
    void exposeEvent(QExposeEvent*) override {
        if (isExposed() && redraw) redraw();
    }
    void closeEvent(QCloseEvent* event) override {
        event->ignore();
        if (closeSession) closeSession(QStringLiteral("Display closed"));
    }
};

class Decoder {
    AVCodecContext* ctx = nullptr;
#ifdef Q_OS_WIN
    AVBufferRef* device = nullptr;
#endif
    AVPacket* packet = nullptr;
    AVPixelFormat required = AV_PIX_FMT_NONE;
    bool formatRejected = false;

    static AVPixelFormat choose(AVCodecContext* context, const AVPixelFormat* choices) {
        auto& self = *static_cast<Decoder*>(context->opaque);
        for (; *choices != AV_PIX_FMT_NONE; ++choices) {
            if (self.required != AV_PIX_FMT_NONE) {
                if (*choices == self.required) return *choices;
            } else {
                auto* fmt = av_pix_fmt_desc_get(*choices);
                if (fmt && !(fmt->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *choices;
            }
        }
        self.formatRejected = true;
        return AV_PIX_FMT_NONE;
    }

    bool initHardware(const AVCodec* codec, int number, QString& backend, QString& error) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#ifdef Q_OS_WIN
        constexpr auto type = AV_HWDEVICE_TYPE_D3D11VA;
        required = AV_PIX_FMT_D3D11;
#else
        constexpr auto type = AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
        required = AV_PIX_FMT_VIDEOTOOLBOX;
#endif
        bool supported = false;
        for (int i = 0; const auto* hw = avcodec_get_hw_config(codec, i); ++i) {
            if ((hw->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) &&
                hw->device_type == type && hw->pix_fmt == required) {
                supported = true;
                break;
            }
        }
        if (!supported) {
            error = QStringLiteral("FFmpeg lacks %1 hardware acceleration for %2")
                        .arg(QString::fromLatin1(av_hwdevice_get_type_name(type)), QString::fromLatin1(codec->name));
            return false;
        }
        AVDictionary* options = nullptr;
#ifdef Q_OS_WIN
        av_dict_set(&options, "vendor_id", "0x10de", 0);
#endif
        const int result = av_hwdevice_ctx_create(&ctx->hw_device_ctx, type, nullptr, options, 0);
        av_dict_free(&options);
        if (result < 0) {
            error = QStringLiteral("Cannot initialize hardware decoder: ") + avError(result);
            return false;
        }
        if (!checkDevice(ctx->hw_device_ctx, number, backend, error)) return false;
#ifdef Q_OS_WIN
        device = av_buffer_ref(ctx->hw_device_ctx);
        if (!device) {
            error = QStringLiteral("Cannot retain hardware decoder device");
            return false;
        }
#endif
        return true;
#else
        Q_UNUSED(codec)
        Q_UNUSED(number)
        Q_UNUSED(backend)
        error = QStringLiteral("Hardware decode requires Windows/NVIDIA or macOS");
        return false;
#endif
    }

public:
    ~Decoder() {
        av_packet_free(&packet);
        avcodec_free_context(&ctx);
#ifdef Q_OS_WIN
        av_buffer_unref(&device);
#endif
    }
    bool resetSurface(Presenter& presenter) const {
#ifdef Q_OS_WIN
        if (device) return resetOutput(device, presenter);
#endif
        presenter.detachWindow();
        return true;
    }

    bool open(VideoConfig config, QString& backend, QString& error) {
        const char* name = config.codec == 1 ? "h264" : config.codec == 2 ? "hevc" :
                           config.software ? "libdav1d" : "av1";
        const auto* codec = avcodec_find_decoder_by_name(name);
        if (!codec) {
            error = QStringLiteral("Missing FFmpeg decoder: ") + QString::fromLatin1(name);
            return false;
        }
        ctx = avcodec_alloc_context3(codec);
        packet = av_packet_alloc();
        if (!ctx || !packet) {
            error = QStringLiteral("Cannot allocate decoder");
            return false;
        }
        // Keep one decoding thread and avoid frame-thread delay. Strict format
        // selection disallows silent CPU fallback if a driver rejects the SPS.
        ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        ctx->err_recognition = AV_EF_EXPLODE;
        ctx->thread_count = 1;
        ctx->width = config.width;
        ctx->height = config.height;
        ctx->max_pixels = int64_t((config.width + 127) & ~127) * ((config.height + 127) & ~127);
        ctx->pkt_timebase = {1, 1000000};
        ctx->framerate = {config.fps, 1};
        ctx->opaque = this;
        ctx->get_format = choose;
        ctx->extra_hw_frames = 4;
        if (config.software) backend = QStringLiteral("Software (test) · ") + QString::fromLatin1(name);
        else if (!initHardware(codec, config.codec, backend, error)) return false;
        const int result = avcodec_open2(ctx, codec, nullptr);
        if (result < 0) {
            error = QStringLiteral("Could not open %1: %2").arg(backend, avError(result));
            return false;
        }
        return true;
    }

    int send(const Unit& unit) {
        av_packet_unref(packet);
        int result = av_new_packet(packet, int(unit.data.size()));
        if (result < 0) return result;
        std::memcpy(packet->data, unit.data.constData(), size_t(unit.data.size()));
        packet->pts = packet->dts = unit.pts;
        if (unit.key) packet->flags |= AV_PKT_FLAG_KEY;
        return avcodec_send_packet(ctx, packet);
    }
    int receive(AVFrame* frame) { return avcodec_receive_frame(ctx, frame); }
    bool rejected() const { return formatRejected; }
    void flush() { avcodec_flush_buffers(ctx); }
    bool isHardware(const AVFrame& frame) const {
        return required != AV_PIX_FMT_NONE && frame.format == required && frame.hw_frames_ctx;
    }
};
} // namespace

struct Video::State : std::enable_shared_from_this<Video::State> {
    Video* owner;
    VideoConfig config;
    Decoder decoder;
    std::unique_ptr<DisplayWindow> window;
    std::unique_ptr<Presenter> presenter;
    Frame last;
    bool presented = false;
    bool retryPending = false;
    std::atomic_bool failed{false};
    bool detached = false;
    quint64 outputRevision = 0;

    std::thread worker;
    std::mutex mutex;
    std::condition_variable ready;
    bool stopping = false, waitingForKey = true;
    std::deque<Unit> queue;
    using Clock = std::chrono::steady_clock;
    Clock::time_point lastRequest{}, startupUntil{};
    bool requestPending = false;
    Frame latest;
    Stats totals;
    Peaks peaks;

    State(Video* owner, VideoConfig config) : owner(owner), config(config) {}

    template<class F>
    void post(F fn) {
        // Old stream callbacks cannot outlive or overwrite a restarted track.
        QMetaObject::invokeMethod(owner, [weak = weak_from_this(), fn = std::move(fn)] {
            if (auto state = weak.lock(); state && !state->failed && !state->stopping)
                fn(*state);
        }, Qt::QueuedConnection);
    }

    void fail(QString text) {
        if (failed.exchange(true)) return;
        QMetaObject::invokeMethod(owner, [weak = weak_from_this(), text = std::move(text)] {
            if (auto state = weak.lock(); state && !state->stopping)
                Q_EMIT state->owner->error(text);
        }, Qt::QueuedConnection);
    }

    void issueKeyRequest() {
        {
            std::lock_guard lock(mutex);
            if (stopping || failed || detached || !waitingForKey) {
                requestPending = false;
                return;
            }
            const auto now = Clock::now();
            // Host::forceIdr ignores requests within 120 ms of a refresh.
            // Leave room for normal LAN jitter even on a static desktop.
            const auto due = lastRequest + std::chrono::milliseconds(135);
            if (lastRequest != Clock::time_point{} && now < due) {
                // A static desktop may send nothing else after a burst. Keep
                // one trailing request; discard it if an IDR arrives first.
                const auto delay = std::chrono::ceil<std::chrono::milliseconds>(due - now);
                QTimer::singleShot(int(delay.count()), Qt::PreciseTimer, owner, [weak = weak_from_this()] {
                    if (auto state = weak.lock()) state->issueKeyRequest();
                });
                return;
            }
            lastRequest = now;
            requestPending = false;
            ++totals.idrRequests;
        }
        Q_EMIT owner->requestIdr();
    }

    void askForKeyLocked() {
        if (requestPending) return;
        requestPending = true;
        post([](State& s) { s.issueKeyRequest(); });
    }

    bool fullLocked(qsizetype incoming) const {
        if (queue.size() < 3) return false;
        // Only absorb the first decoder/swap-chain initialization burst.
        // Never delay dequeue to fill the queue or extend the window on IDR.
        if (Clock::now() >= startupUntil) return true;
        const auto cap = size_t(std::clamp((config.fps + 9) / 10, 3, 12));
        if (queue.size() >= cap) return true;
        // Extra startup slots share a byte budget below the normal worst case.
        for (const auto& pending : queue) incoming += pending.data.size();
        return incoming > 16 * 1024 * 1024;
    }

    void enqueue(Unit unit) {
        if (failed || detached) return;
        std::lock_guard lock(mutex);
        ++totals.received;
        totals.bytes += unit.data.size();
        const bool invalid = unit.data.isEmpty() || unit.data.size() > 16 * 1024 * 1024;
        if (invalid || fullLocked(unit.data.size())) {
            totals.queueDrops += queue.size();
            totals.dropped += queue.size();
            queue.clear();
            waitingForKey = true;
        }
        if (invalid || (waitingForKey && !unit.key)) {
            if (invalid) ++totals.queueDrops;
            else ++totals.waitDrops;
            ++totals.dropped;
            askForKeyLocked();
            return;
        }
        if (startupUntil == Clock::time_point{})
            startupUntil = Clock::now() + std::chrono::milliseconds(250);
        waitingForKey = false;
        queue.push_back(std::move(unit));
        peaks.queued = std::max(peaks.queued, unsigned(queue.size()));
        ready.notify_one();
    }

    void recover() {
        decoder.flush();
        std::lock_guard lock(mutex);
        ++totals.recoveries;
        ++totals.dropped;
        while (!queue.empty() && !queue.front().key) {
            queue.pop_front();
            ++totals.queueDrops;
            ++totals.dropped;
        }
        waitingForKey = queue.empty();
        if (waitingForKey) askForKeyLocked();
    }

    void consume(Frame frame, double duration, quint64 revision) {
        const bool hw = decoder.isHardware(*frame);
        auto format=AVPixelFormat(frame->format);
        if(hw && frame->hw_frames_ctx){
            const auto context=reinterpret_cast<const AVHWFramesContext*>(frame->hw_frames_ctx->data);
            format=context->sw_format;
        }
        const auto descriptor=av_pix_fmt_desc_get(format);
        const bool fullChroma=descriptor && descriptor->nb_components>=3 &&
                              !descriptor->log2_chroma_w && !descriptor->log2_chroma_h;
        if(config.require444 && !fullChroma)
            return fail(QStringLiteral("4:4:4 was not preserved by the hardware decoder"));
        QString error;
        QByteArray hash;
        if (config.headless) {
            hash = sample(*frame, hw, error);
            if (!error.isEmpty()) return fail(error);
        }
        const auto pts = frame->pts;
        {
            std::lock_guard lock(mutex);
            if (revision != outputRevision) return;
            ++totals.decoded;
            totals.decodeMs = duration;
            peaks.decodeMs = std::max(peaks.decodeMs, duration);
            totals.hardware = hw;
            if(totals.pixelFormat.isEmpty() && descriptor) totals.pixelFormat=QString::fromLatin1(descriptor->name);
            totals.fullChroma=fullChroma;
            totals.sampleHash = hash;
            if (!config.headless) {
                // A single, replaceable decoded surface per screen. Never skip
                // inter-frame data unless an IDR is explicitly requested.
                const bool queued = bool(latest);
                latest = std::move(frame);
                if (queued) {
                    ++totals.beforeGui;
                    ++totals.replaced;
                    ++totals.dropped;
                    return;
                }
            }
        }
        post([pts, revision, enqueued=Clock::now()](State& s) {
            if (revision != s.outputRevision) return;
            if (s.config.headless) {
                Q_EMIT s.owner->decoded(pts);
            } else {
                {
                    std::lock_guard lock(s.mutex);
                    s.peaks.guiMs = std::max(s.peaks.guiMs, std::chrono::duration<double,std::milli>(Clock::now()-enqueued).count());
                    if (s.last && !s.presented) {
                        ++s.totals.beforePresent;
                        ++s.totals.replaced;
                        ++s.totals.dropped;
                    }
                    s.last = std::move(s.latest);
                    s.presented = false;
                }
                const auto decodedPts = s.last->pts;
                s.paint();
                if (revision == s.outputRevision) Q_EMIT s.owner->decoded(decodedPts);
            }
        });
    }

    void paint() {
        if (!last || detached || !window || !window->isExposed() || window->size().isEmpty() || failed || stopping) return;
        QElapsedTimer clock;
        clock.start();
        QString message;
        const auto frame = last;
        const auto revision = outputRevision;
        const auto result = presenter->present(*window, *frame, message);
        if (revision != outputRevision || stopping) return;
        const auto elapsed = clock.nsecsElapsed() / 1e6;
        {
            std::lock_guard lock(mutex);
            peaks.renderMs = std::max(peaks.renderMs,elapsed);
        }
        if (result == Present::Error) return fail(message);
        if (result == Present::Occluded) return;
        if (result == Present::Busy) {
            {
                std::lock_guard lock(mutex);
                ++totals.busy;
            }
            if (!retryPending) {
                retryPending = true;
                QTimer::singleShot(2, owner, [weak = weak_from_this(), revision = outputRevision] {
                    if (auto s = weak.lock(); s && revision == s->outputRevision && s->retryPending) {
                        s->retryPending = false;
                        s->paint();
                    }
                });
            }
            return;
        }
        retryPending = false;
        if (presented) return; // Expose events can repaint an already presented frame.
        presented = true;
        std::lock_guard lock(mutex);
        ++totals.rendered;
        totals.renderMs = elapsed;
    }

    void run() {
        int consecutiveFailures = 0;
        quint64 decoderRevision = 0;
        for (;;) {
            Unit unit;
            quint64 revision;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [this] { return stopping || !queue.empty(); });
                if (stopping) return;
                revision = outputRevision;
                unit = std::move(queue.front());
                queue.pop_front();
                peaks.queueMs = std::max(peaks.queueMs, std::chrono::duration<double,std::milli>(Clock::now()-unit.arrival).count());
            }
            if (decoderRevision != revision) {
                decoder.flush();
                decoderRevision = revision;
                consecutiveFailures = 0;
            }
            QElapsedTimer clock;
            clock.start();
            int result = decoder.send(unit);
            // receive is always drained to EAGAIN for each prior access unit.
            if (result == AVERROR(EAGAIN))
                return fail(QStringLiteral("Decoder did not consume access unit"));
            while (result == 0) {
                auto frame = newFrame();
                if (!frame) return fail(QStringLiteral("Could not allocate video frame"));
                result = decoder.receive(frame.get());
                if (result < 0) break;
                if (decoder.isHardware(*frame) == config.software)
                    return fail(QStringLiteral("Decoder used unexpected memory type"));
                if (frame->width != config.width || frame->height != config.height)
                    return fail(QStringLiteral("Stream dimensions differ from negotiated mode"));
                if (frame->flags & AV_FRAME_FLAG_CORRUPT || frame->decode_error_flags) {
                    result = AVERROR_INVALIDDATA;
                    break;
                }
                consecutiveFailures = 0;
                consume(std::move(frame), clock.nsecsElapsed() / 1e6, revision);
            }
            if (decoder.rejected()) return fail(QStringLiteral("Decoder rejected requested pixel format"));
            if (result != AVERROR(EAGAIN)) {
                if (++consecutiveFailures >= 3)
                    return fail(QStringLiteral("Decode failed: ") + avError(result));
                recover();
            }
        }
    }
};

Video::Video(QObject* parent) : QObject(parent) {}
Video::~Video() { stop(); }

bool Video::start(VideoConfig config, QScreen* screen, QString& error, Video* previous) {
    stop();
    error.clear();
    if (config.clockwiseDegrees < 0 || config.clockwiseDegrees >= 360 || config.clockwiseDegrees % 90) {
        error = QStringLiteral("Rotation must be 0, 90, 180 or 270 degrees clockwise");
        return false;
    }
    if (config.width < 16 || config.height < 16 || config.width > 8192 || config.height > 8192 ||
        config.fps < 1 || config.fps > 480 || config.codec < 1 || config.codec > 3 ||
        (!config.headless && !screen)) {
        error = QStringLiteral("Invalid video configuration or missing screen");
        return false;
    }
    auto s = std::make_shared<State>(this, config);
    if (!s->decoder.open(config, s->totals.backend, error)) return false;
    if (!config.headless) {
        if (config.software) {
            s->presenter = std::make_unique<SoftwarePresenter>(config.clockwiseDegrees);
        } else {
#if defined(Q_OS_WIN)
            s->presenter = nativePresenter(config.fps, config.clockwiseDegrees);
#elif defined(Q_OS_MACOS)
            if (config.clockwiseDegrees) {
                error = QStringLiteral("Hardware rotation requires the Windows D3D11 renderer");
                return false;
            }
            s->presenter = nativePresenter(config.fps);
#endif
        }
        if (!s->presenter) {
            error = QStringLiteral("Renderer unavailable");
            return false;
        }
        const bool keepWindow = previous && previous->window() && previous->window()->screen() == screen &&
                                previous->d->config.previewGeometry == config.previewGeometry;
        if (keepWindow) {
            s->window = std::move(previous->d->window);
            previous->stop();
        } else {
            s->window = std::make_unique<DisplayWindow>(screen, config.previewGeometry.isEmpty());
        }
        s->window->redraw = [weak = s->weak_from_this()] {
            if (auto state = weak.lock()) state->paint();
        };
        s->window->closeSession = [weak = s->weak_from_this()](QString detail) {
            if (auto state = weak.lock()) state->fail(std::move(detail));
        };
        if (!keepWindow) {
#ifdef Q_OS_WIN
            if (config.previewGeometry.isEmpty()) s->window->showFullScreen();
            else
#endif
            {
                if (!config.previewGeometry.isEmpty()) s->window->setGeometry(config.previewGeometry);
                s->window->show();
            }
        }
    }
    d = std::move(s);
    d->worker = std::thread([state = d.get()] { state->run(); });
    return true;
}

void Video::stop() {
    auto state = std::move(d);
    if (!state) return;
    {
        std::lock_guard lock(state->mutex);
        state->stopping = true;
    }
    state->ready.notify_one();
    state->worker.join();
    if (state->window) state->window->hide();
    else if (state->presenter) state->presenter->detachWindow();
}

void Video::detachOutput() {
    const auto state = d;
    if (!state || !state->window || state->detached) return;
    state->detached = true;
    state->retryPending = false;
    state->last.reset();
    {
        std::lock_guard lock(state->mutex);
        ++state->outputRevision;
        state->queue.clear();
        state->latest.reset();
        state->waitingForKey = true;
        state->startupUntil = {};
    }
    state->window->detachOutput();
}

bool Video::rebindOutput(QScreen* screen) {
    const auto state = d;
    if (!screen || !state || !state->detached || state->failed || state->stopping ||
        !state->window || !state->presenter || !state->config.previewGeometry.isEmpty()) return false;
    if (!state->decoder.resetSurface(*state->presenter) || !state->window->rebindOutput(screen) ||
        state->failed || state->stopping) return false;
    state->detached = false;
    return true;
}

void Video::submit(QByteArray data, qint64 ptsUs, bool key) {
    if (d) d->enqueue({std::move(data), ptsUs, key});
}

QWindow* Video::window() const { return d ? d->window.get() : nullptr; }

void Video::showStream(bool viewOnly) {
    if (d && d->window && !d->detached && !d->failed) d->window->showStream(viewOnly);
}

Stats Video::stats() const {
    if (!d) return {};
    std::lock_guard lock(d->mutex);
    return d->totals;
}
Stats Video::takeStats(Peaks& peaks) {
    peaks = {};
    if (!d) return {};
    std::lock_guard lock(d->mutex);
    peaks = d->peaks;
    d->peaks = {};
    return d->totals;
}
} // namespace wd::render
