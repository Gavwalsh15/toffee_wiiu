#include "window_reader.h"
#include <dxgi.h>
#include <roapi.h>
#include <winstring.h>
#include <algorithm>
#include <atomic>
#include <utility>
#include "common/monotonic_clock.h"

namespace video {
namespace {
constexpr DWORD WaitMs = 16;
constexpr INT32 PoolBuffers = 3;
constexpr wgc::TimeSpan MinUpdateInterval{80000}; // 8 ms
constexpr INT32 MinSide = 16;
constexpr auto PixelFormat = wgc::DirectXPixelFormat_B8G8R8A8UIntNormalized;

template <class T, size_t N> HRESULT factory(const wchar_t (&name)[N], Com<T>& result)
{
    HSTRING_HEADER header;
    HSTRING text;
    const auto created = WindowsCreateStringReference(name, UINT32(N - 1), &header, &text);
    if (FAILED(created))
        return created;
    return RoGetActivationFactory(text, __uuidof(T), reinterpret_cast<void**>(result.put()));
}

template <class T> bool query(IUnknown* from, Com<T>& result)
{
    return from &&
           SUCCEEDED(from->QueryInterface(__uuidof(T), reinterpret_cast<void**>(result.put())));
}

void close(IUnknown* object)
{
    Com<wgc::IClosable> closable;
    if (query(object, closable))
        closable->Close();
}

QSize evenSize(wgc::Size size) { return {size.width & ~1, size.height & ~1}; }
} // namespace

// Sets an event for each picture. Called on a thread of the system's.
class WindowReader::ArrivedHandler final : public wgc::IFrameArrivedHandler {
  public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override
    {
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IAgileObject) &&
            iid != __uuidof(wgc::IFrameArrivedHandler))
        {
            *result = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        *result = static_cast<wgc::IFrameArrivedHandler*>(this);
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --references_;
        if (!left)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Invoke(wgc::IFramePool*, IInspectable*) override
    {
        SetEvent(event_);
        return S_OK;
    }
    void wait() const { WaitForSingleObject(event_, WaitMs); }

  private:
    ~ArrivedHandler() { CloseHandle(event_); }
    std::atomic<ULONG> references_{1};
    const HANDLE event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
};

WindowReader::Runtime::Runtime() : result(RoInitialize(RO_INIT_MULTITHREADED)) {}
WindowReader::Runtime::~Runtime()
{
    if (SUCCEEDED(result))
        RoUninitialize();
}

WindowReader::WindowReader() = default;
WindowReader::~WindowReader() { stop(); }

const char* WindowReader::open(HWND window)
{
    window_ = window;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                 device_.put(), nullptr, context_.put())))
        return "D3D capture device creation failed";
    Com<IDXGIDevice> dxgi;
    Com<IInspectable> inspectable;
    Com<wgc::IItemInterop> items;
    if (!query(device_.p, dxgi) ||
        FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgi.p, inspectable.put())) ||
        !query(inspectable.p, runtimeDevice_) || FAILED(factory(wgc::ItemClass, items)) ||
        FAILED(factory(wgc::PoolClass, pools_)))
        return "Window capture needs Windows 10 version 1903 or later";

    wgc::Size size{};
    if (FAILED(items->CreateForWindow(window, __uuidof(wgc::IItem),
                                      reinterpret_cast<void**>(item_.put()))) ||
        FAILED(item_->get_Size(&size)))
        return "Windows cannot capture that window";
    arrived_.p = new ArrivedHandler;
    return start({std::max(size.width, MinSide), std::max(size.height, MinSide)});
}

const char* WindowReader::start(wgc::Size size)
{
    stop();
    size_ = size;
    if (!scaler_.init(device_.p, context_.p, evenSize(size), true) ||
        !readback_.init(device_.p, scaler_.size))
        return "Window capture needs GPU scaling, which is unavailable";
    EventRegistrationToken token{};
    if (FAILED(pools_->CreateFreeThreaded(runtimeDevice_.p, PixelFormat, PoolBuffers, size,
                                          pool_.put())) ||
        FAILED(pool_->add_FrameArrived(arrived_.p, &token)) ||
        FAILED(pool_->CreateCaptureSession(item_.p, session_.put())))
        return "Window capture could not start";
    configureSession();
    return FAILED(session_->StartCapture()) ? "Window capture could not start" : nullptr;
}

void WindowReader::stop()
{
    close(session_.p);
    close(pool_.p);
}

void WindowReader::configureSession()
{
    Com<wgc::ISession2> cursor;
    if (query(session_.p, cursor))
        cursor->put_IsCursorCaptureEnabled(FALSE);
    Com<wgc::ISession3> border;
    if (query(session_.p, border))
        border->put_IsBorderRequired(FALSE);
    Com<wgc::ISession5> interval;
    if (query(session_.p, interval))
        interval->put_MinUpdateInterval(MinUpdateInterval);
}

PictureReader::Status WindowReader::read(QImage& image, Timing& timing, const char*& error)
{
    timing.acquireAt = pacing::nowUs();
    if (!IsWindow(window_))
        return failed(error, "The captured window has closed; pick another source");
    arrived_->wait();
    Com<wgc::IFrame> frame;
    for (;;)
    {
        Com<wgc::IFrame> next;
        if (FAILED(pool_->TryGetNextFrame(next.put())))
            return failed(error, "Window capture was lost; reselect the capture source");
        if (!next.p)
            break;
        std::swap(frame.p, next.p);
        ++timing.accumulatedFrames;
    }
    if (!frame.p)
        return FAILED(device_->GetDeviceRemovedReason())
                   ? failed(error, "Window capture was lost; reselect the capture source")
                   : Status::NoChange;
    timing.acquired = pacing::nowUs();

    wgc::Size content{};
    if (FAILED(frame->get_ContentSize(&content)))
        return failed(error, "Window capture was lost; reselect the capture source");
    if (content.width < MinSide || content.height < MinSide)
        return Status::NoChange;
    if (!(content == size_))
    {
        const char* why = start(content);
        return why ? failed(error, why) : Status::NoChange;
    }

    Com<IInspectable> surface;
    Com<wgc::IDxgiInterfaceAccess> access;
    Com<ID3D11Texture2D> texture;
    if (FAILED(frame->get_Surface(surface.put())) || !query(surface.p, access) ||
        FAILED(access->GetInterface(__uuidof(ID3D11Texture2D),
                                    reinterpret_cast<void**>(texture.put()))))
        return failed(error, "Window texture is unavailable");
    const QSize even = evenSize(size_);
    const D3D11_BOX box{0, 0, 0, UINT(even.width()), UINT(even.height()), 1};
    context_->CopySubresourceRegion(scaler_.input.p, 0, 0, 0, 0, texture.p, 0, &box);
    timing.released = pacing::nowUs();
    if (!scaler_.blit())
        return failed(error, "GPU capture scaling failed");
    readback_.copy(context_.p, scaler_.output.p);
    timing.scaled = pacing::nowUs();
    if (const char* why = readback_.read(context_.p, image, timing.mappedAt))
        return failed(error, why);
    return Status::Picture;
}
} // namespace video
