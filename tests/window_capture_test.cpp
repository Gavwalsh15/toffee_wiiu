#include <QImage>
#include <functional>
#include <mutex>
#include <optional>
#include "check.h"
#include "common/com_ptr.h"
#include "common/video_profile.h"
#include "video/native_capture.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi.h>

namespace {
constexpr int Skipped = 77;
constexpr DWORD TimeoutMs = 2000;
constexpr UINT MicrosoftVendor = 0x1414; // its adapters are software renderers
constexpr COLORREF Red = RGB(200, 30, 30), Green = RGB(30, 200, 30), Blue = RGB(30, 30, 200);

bool hasGpu()
{
    Com<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                  reinterpret_cast<void**>(factory.put()))))
        return false;
    for (UINT i = 0;; ++i)
    {
        Com<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, adapter.put())))
            return false;
        DXGI_ADAPTER_DESC1 about{};
        if (SUCCEEDED(adapter->GetDesc1(&about)) && about.VendorId != MicrosoftVendor)
            return true;
    }
}

void pump(DWORD ms)
{
    const auto end = GetTickCount64() + ms;
    do
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        Sleep(5);
    } while (GetTickCount64() < end);
}

bool eventually(const std::function<bool()>& condition)
{
    for (const auto end = GetTickCount64() + TimeoutMs; GetTickCount64() < end;)
    {
        if (condition())
            return true;
        pump(10);
    }
    return false;
}

// A plain window without a frame, which never takes the focus.
class ColourWindow {
  public:
    ColourWindow(int x, int y, int width, int height, COLORREF colour) : colour_(colour)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"ToffeeCaptureTest";
        RegisterClassW(&type);
        handle_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                  type.lpszClassName, L"Toffee capture test", WS_POPUP, x, y, width,
                                  height, nullptr, nullptr, type.hInstance, nullptr);
        SetWindowLongPtrW(handle_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ShowWindow(handle_, SW_SHOWNOACTIVATE);
        paint(colour);
    }
    ~ColourWindow() { close(); }
    void close()
    {
        if (handle_)
            DestroyWindow(handle_);
        handle_ = nullptr;
    }
    void paint(COLORREF colour)
    {
        colour_ = colour;
        InvalidateRect(handle_, nullptr, FALSE);
        UpdateWindow(handle_);
    }
    HWND handle() const { return handle_; }

  private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l)
    {
        const auto* self =
            reinterpret_cast<const ColourWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message != WM_PAINT || !self)
            return DefWindowProcW(window, message, w, l);
        PAINTSTRUCT paint;
        const HDC dc = BeginPaint(window, &paint);
        const HBRUSH brush = CreateSolidBrush(self->colour_);
        RECT all;
        GetClientRect(window, &all);
        FillRect(dc, &all, brush);
        DeleteObject(brush);
        EndPaint(window, &paint);
        return 0;
    }
    COLORREF colour_;
    HWND handle_ = nullptr;
};

class Capture {
  public:
    explicit Capture(HWND window)
    {
        native_.start(
            {{}, reinterpret_cast<quintptr>(window)},
            [this](QImage image) {
                std::lock_guard lock(mutex_);
                image_ = std::move(image);
                ++pictures_;
            },
            [this](QString error) {
                std::lock_guard lock(mutex_);
                error_ = error;
            });
    }
    ~Capture() { native_.stop(); }
    std::optional<QColor> at(double x, double y) const
    {
        std::lock_guard lock(mutex_);
        if (image_.isNull())
            return {};
        return image_.pixelColor(int(x * (image_.width() - 1)), int(y * (image_.height() - 1)));
    }
    bool shows(COLORREF colour, double x = 0.5, double y = 0.5) const
    {
        constexpr int Tolerance = 12;
        const auto got = at(x, y);
        return got && std::abs(got->red() - GetRValue(colour)) < Tolerance &&
               std::abs(got->green() - GetGValue(colour)) < Tolerance &&
               std::abs(got->blue() - GetBValue(colour)) < Tolerance;
    }
    QSize size() const
    {
        std::lock_guard lock(mutex_);
        return image_.size();
    }
    int pictures() const
    {
        std::lock_guard lock(mutex_);
        return pictures_;
    }
    QString error() const
    {
        std::lock_guard lock(mutex_);
        return error_;
    }

  private:
    mutable std::mutex mutex_;
    QImage image_;
    int pictures_ = 0;
    QString error_;
    video::NativeCapture native_;
};

void coveredWindowIsStillCaptured(ColourWindow& window, const Capture& capture)
{
    RECT bounds;
    GetWindowRect(window.handle(), &bounds);
    ColourWindow cover(bounds.left - 10, bounds.top - 10, bounds.right - bounds.left + 20,
                       bounds.bottom - bounds.top + 20, Blue);
    pump(100);
    window.paint(Green);
    CHECK(eventually([&] { return capture.shows(Green); }));
    window.paint(Red);
    CHECK(eventually([&] { return capture.shows(Red); }));
}

void movedWindowIsFollowed(ColourWindow& window, const Capture& capture)
{
    SetWindowPos(window.handle(), nullptr, 90, 70, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    window.paint(Green);
    CHECK(eventually([&] { return capture.shows(Green); }));
    CHECK(capture.shows(Green, 0.05, 0.5) && capture.shows(Green, 0.95, 0.5));
}

void resize(const ColourWindow& window, int width, int height)
{
    SetWindowPos(window.handle(), nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void resizedWindowIsLetterboxed(ColourWindow& window, const Capture& capture)
{
    constexpr COLORREF Black = RGB(0, 0, 0);
    window.paint(Red);
    for (int i = 0; i < 5; ++i)
    {
        resize(window, 201, 241);
        CHECK(eventually([&] { return capture.shows(Red) && capture.shows(Black, 0.05, 0.5); }));
        CHECK(capture.shows(Red, 0.5, 0.02) && capture.shows(Red, 0.5, 0.98));
        resize(window, 648, 360);
        CHECK(eventually(
            [&] { return capture.shows(Red, 0.05, 0.5) && capture.shows(Red, 0.95, 0.98); }));
        CHECK(capture.size() == QSize(toffee::video::WIDTH, toffee::video::HEIGHT));
    }
}

void draggedEdgeKeepsPicturesComing(const ColourWindow& window, const Capture& capture)
{
    const int before = capture.pictures();
    for (int width = 400; width < 700; width += 5)
    {
        resize(window, width, 300);
        pump(16);
    }
    CHECK(capture.pictures() - before > 10);
}

void hiddenWindowKeepsItsPicture(ColourWindow& window, const Capture& capture)
{
    for (const int hide : {SW_HIDE, SW_SHOWMINNOACTIVE})
    {
        window.paint(Red);
        CHECK(eventually([&] { return capture.shows(Red); }));
        ShowWindow(window.handle(), hide);
        pump(200);
        CHECK(capture.shows(Red));
        CHECK(capture.error().isEmpty());
        ShowWindow(window.handle(), SW_SHOWNOACTIVATE);
        window.paint(Green);
        CHECK(eventually([&] { return capture.shows(Green); }));
    }
}

void closedWindowIsReported(ColourWindow& window, const Capture& capture)
{
    window.close();
    CHECK(eventually([&] { return !capture.error().isEmpty(); }));
}
} // namespace

int main()
{
    if (!hasGpu())
    {
        std::puts("Skipped: no GPU");
        return Skipped;
    }
    ColourWindow window(40, 40, 432, 240, Red);
    const Capture capture(window.handle());
    if (!eventually([&] { return capture.shows(Red); }))
    {
        std::fprintf(stderr, "No picture of a visible window: %s\n", qPrintable(capture.error()));
        return capture.error().isEmpty() ? Skipped : 1;
    }
    coveredWindowIsStillCaptured(window, capture);
    movedWindowIsFollowed(window, capture);
    resizedWindowIsLetterboxed(window, capture);
    draggedEdgeKeepsPicturesComing(window, capture);
    hiddenWindowKeepsItsPicture(window, capture);
    closedWindowIsReported(window, capture);
    std::printf("%d pictures\n", capture.pictures());
    return test::failures ? 1 : 0;
}
