#pragma once
#include "graphics_capture_api.h"
#include "picture_reader.h"

namespace video {
// Reads a window's own picture, whatever is on top of it.
class WindowReader : public PictureReader {
  public:
    WindowReader();
    ~WindowReader() override;
    // Null, or why it failed.
    const char* open(HWND window);
    // A minimised or hidden window has no new pictures.
    Status read(QImage& image, Timing& timing, const char*& error) override;

  private:
    class ArrivedHandler;
    struct Runtime {
        Runtime();
        ~Runtime();
        const HRESULT result;
    };
    // A new capture always begins with a picture.
    const char* start(wgc::Size size);
    void stop();
    void configureSession();

    Runtime runtime_;
    HWND window_ = nullptr;
    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> context_;
    Com<wgc::IDirect3DDevice> runtimeDevice_;
    Com<wgc::IFramePoolStatics2> pools_;
    Com<wgc::IItem> item_;
    Com<wgc::IFramePool> pool_;
    Com<wgc::IGraphicsCaptureSession> session_;
    Com<ArrivedHandler> arrived_;
    GpuScale scaler_;
    Readback readback_;
    wgc::Size size_{};
};
} // namespace video
