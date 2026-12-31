#include "native_capture.h"
#include <QThread>
#include <QElapsedTimer>
#include <atomic>
#include "common/pacing_trace.h"
#include "common/monotonic_clock.h"
#include "picture_reader.h"
#include "window_reader.h"
#include <dxgi1_2.h>
#include <dxgi1_5.h>

namespace video {
namespace {
struct Target {
    Com<IDXGIAdapter1> adapter;
    Com<IDXGIOutput1> output;
    QSize size;
};

const char* findTarget(const QString& device, Target& target)
{
    Com<IDXGIFactory1> factory;
    if (FAILED(
            CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.put()))))
        return "DXGI factory creation failed";
    unsigned matches = 0;
    for (unsigned ai = 0;; ++ai)
    {
        Com<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(ai, adapter.put()) == DXGI_ERROR_NOT_FOUND)
            break;
        if (!adapter.p)
            continue;
        for (unsigned oi = 0;; ++oi)
        {
            Com<IDXGIOutput> output;
            if (adapter->EnumOutputs(oi, output.put()) == DXGI_ERROR_NOT_FOUND)
                break;
            if (!output.p)
                continue;
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop)
                continue;
            // The device name is unique, unlike a display's size.
            if (QString::fromWCharArray(desc.DeviceName) != device)
                continue;
            target.size = QSize(desc.DesktopCoordinates.right - desc.DesktopCoordinates.left,
                                desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top);
            ++matches;
            if (FAILED(output->QueryInterface(__uuidof(IDXGIOutput1),
                                              reinterpret_cast<void**>(target.output.put()))))
                continue;
            *target.adapter.put() = adapter.p;
            adapter.p->AddRef();
        }
    }
    if (matches != 1 || !target.output.p || !target.adapter.p)
        return "Native capture could not find this display";
    return nullptr;
}

class DisplayReader : public PictureReader {
  public:
    const char* open(const Target& target)
    {
        size_ = target.size;
        D3D_FEATURE_LEVEL level;
        if (FAILED(D3D11CreateDevice(target.adapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                     D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                     D3D11_SDK_VERSION, device_.put(), &level, context_.put())))
            return "D3D capture device creation failed";
        // With Windows HDR on, plain duplication hands over 16-bit float frames. Asking for 8-bit
        // frames only makes Windows convert the picture to SDR for us.
        Com<IDXGIOutput5> output5;
        const DXGI_FORMAT sdr = DXGI_FORMAT_B8G8R8A8_UNORM;
        const bool sdrDuplication =
            SUCCEEDED(target.output->QueryInterface(__uuidof(IDXGIOutput5),
                                                    reinterpret_cast<void**>(output5.put()))) &&
            SUCCEEDED(output5->DuplicateOutput1(device_.p, 0, 1, &sdr, duplication_.put()));
        if (!sdrDuplication && FAILED(target.output->DuplicateOutput(device_.p, duplication_.put())))
            return "Desktop duplication failed";
        DXGI_OUTDUPL_DESC outputSpec{};
        duplication_->GetDesc(&outputSpec);
        if (outputSpec.Rotation != DXGI_MODE_ROTATION_IDENTITY)
            return "Native capture currently requires an unrotated display";
        gpuScale_ = scaler_.init(device_.p, context_.p, size_);
        if (!readback_.init(device_.p, gpuScale_ ? scaler_.size : size_))
            return "Capture readback allocation failed";
        return nullptr;
    }

    Status read(QImage& image, Timing& timing, const char*& error) override
    {
        timing.acquireAt = pacing::nowUs();
        DXGI_OUTDUPL_FRAME_INFO info{};
        Com<IDXGIResource> resource;
        const auto result = duplication_->AcquireNextFrame(16, &info, resource.put());
        if (result == DXGI_ERROR_WAIT_TIMEOUT)
            return Status::NoChange;
        if (FAILED(result))
            return failed(error, "Desktop capture was lost; reselect the capture source");
        timing.acquired = pacing::nowUs();
        timing.accumulatedFrames = info.AccumulatedFrames;

        Com<ID3D11Texture2D> texture;
        if (FAILED(resource->QueryInterface(__uuidof(ID3D11Texture2D),
                                            reinterpret_cast<void**>(texture.put()))))
        {
            duplication_->ReleaseFrame();
            return failed(error, "Desktop texture is unavailable");
        }
        D3D11_TEXTURE2D_DESC spec{};
        texture->GetDesc(&spec);
        if (spec.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
        {
            duplication_->ReleaseFrame();
            return failed(error, "The display is sending HDR frames, which Toffee cannot stream. "
                                 "Turn off HDR for this display in Windows (Settings, System, "
                                 "Display), then reselect the source");
        }
        if (int(spec.Width) != size_.width() || int(spec.Height) != size_.height())
        {
            duplication_->ReleaseFrame();
            return failed(error, "Native desktop format changed; reselect the source");
        }
        if (gpuScale_)
            context_->CopyResource(scaler_.input.p, texture.p);
        else
            readback_.copy(context_.p, texture.p);
        if (FAILED(duplication_->ReleaseFrame()))
            return failed(error, "Desktop frame release failed");
        timing.released = pacing::nowUs();

        if (gpuScale_)
        {
            if (!scaler_.blit())
                return failed(error, "GPU capture scaling failed");
            readback_.copy(context_.p, scaler_.output.p);
        }
        timing.scaled = pacing::nowUs();

        if (const char* why = readback_.read(context_.p, image, timing.mappedAt))
            return failed(error, why);
        return Status::Picture;
    }

  private:
    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> context_;
    Com<IDXGIOutputDuplication> duplication_;
    GpuScale scaler_;
    Readback readback_;
    bool gpuScale_ = false;
    QSize size_;
};
} // namespace

struct NativeCapture::Impl : QThread {
    std::atomic_bool stopping{false};
    Source source;
    std::function<void(QImage)> publish;
    std::function<void(QString)> failure;
    void fail(const char* text)
    {
        if (!stopping.load())
            failure(QString::fromLatin1(text));
    }
    // Null, or why it failed.
    const char* open(std::unique_ptr<PictureReader>& reader) const
    {
        if (source.window)
        {
            auto window = std::make_unique<WindowReader>();
            const char* why = window->open(reinterpret_cast<HWND>(source.window));
            reader = std::move(window);
            return why;
        }
        Target target;
        if (const char* why = findTarget(source.display, target))
            return why;
        auto display = std::make_unique<DisplayReader>();
        const char* why = display->open(target);
        reader = std::move(display);
        return why;
    }
    void run() override
    {
        std::unique_ptr<PictureReader> reader;
        if (const char* why = open(reader))
            return fail(why);

        QElapsedTimer clock;
        clock.start();
        pacing::Trace trace("capture");
        qint64 next = 0;
        while (!stopping.load())
        {
            const auto wait = next - clock.nsecsElapsed() / 1000;
            if (wait > 0)
                QThread::usleep(static_cast<unsigned long>(wait));
            if (stopping.load())
                break;
            const auto start = clock.nsecsElapsed() / 1000;
            const auto late = next ? std::max<qint64>(0, start - next) : 0;
            next = pacing::advanceFrameDeadline(next, start);
            QImage image;
            PictureReader::Timing timing;
            const char* error = nullptr;
            const auto status = reader->read(image, timing, error);
            if (status == PictureReader::Status::NoChange)
                continue;
            if (status == PictureReader::Status::Failed)
            {
                fail(error);
                break;
            }
            if (!stopping.load())
                publish(std::move(image));
            if (trace.enabled())
                trace.add(QString("event=capture at_us=%1 acquired_us=%2 acquire_us=%3 "
                                  "release_us=%4 scale_us=%5 map_us=%6 copy_us=%7 wake_late_us=%8 "
                                  "accumulated=%9")
                              .arg(pacing::nowUs())
                              .arg(timing.acquired)
                              .arg(timing.acquired - timing.acquireAt)
                              .arg(timing.released - timing.acquired)
                              .arg(timing.scaled - timing.released)
                              .arg(timing.mappedAt - timing.scaled)
                              .arg(pacing::nowUs() - timing.mappedAt)
                              .arg(late)
                              .arg(timing.accumulatedFrames)
                              .toUtf8());
        }
    }
};

NativeCapture::NativeCapture() : impl_(std::make_unique<Impl>()) {}
NativeCapture::~NativeCapture() { stop(); }
void NativeCapture::stop()
{
    impl_->stopping.store(true);
    impl_->wait();
}
void NativeCapture::start(Source source, std::function<void(QImage)> frame,
                          std::function<void(QString)> error)
{
    stop();
    impl_->source = std::move(source);
    impl_->publish = std::move(frame);
    impl_->failure = std::move(error);
    impl_->stopping.store(false);
    impl_->start();
}
} // namespace video
