#pragma once
// The parts of Windows.Graphics.Capture that MinGW's headers lack.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <eventtoken.h>
#include <inspectable.h>
#include <windows.foundation.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.directx.direct3d11.h>

namespace video::wgc {
using ABI::Windows::Foundation::IClosable;
using ABI::Windows::Foundation::TimeSpan; // in units of 100 ns
using ABI::Windows::Graphics::Capture::IGraphicsCaptureSession;
using ABI::Windows::Graphics::DirectX::DirectXPixelFormat;
using ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized;
using ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;

inline constexpr wchar_t ItemClass[] = L"Windows.Graphics.Capture.GraphicsCaptureItem";
inline constexpr wchar_t PoolClass[] = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool";

struct Size {
    INT32 width, height;
    bool operator==(const Size& o) const { return width == o.width && height == o.height; }
};

struct IItem : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(Size* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_Closed(IUnknown* handler,
                                                 EventRegistrationToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_Closed(EventRegistrationToken token) = 0;
};
struct IItemInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND window, REFIID iid, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR monitor, REFIID iid,
                                                       void** result) = 0;
};
struct IFrame : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(TimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(Size* value) = 0;
};
struct IFramePool : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Recreate(IDirect3DDevice* device, DirectXPixelFormat format,
                                               INT32 buffers, Size size) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IFrame** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(IUnknown* handler,
                                                       EventRegistrationToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(EventRegistrationToken token) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IItem* item,
                                                           IGraphicsCaptureSession** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectable** value) = 0;
};
struct IFramePoolStatics2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IDirect3DDevice* device,
                                                         DirectXPixelFormat format, INT32 buffers,
                                                         Size size, IFramePool** result) = 0;
};
struct IFrameArrivedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(IFramePool* sender, IInspectable* arguments) = 0;
};
// Windows 10 2004.
struct ISession2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(boolean* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(boolean value) = 0;
};
// Windows 11.
struct ISession3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(boolean* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(boolean value) = 0;
};
// Windows 11 24H2.
struct ISession5 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(TimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(TimeSpan value) = 0;
};
struct IDxgiInterfaceAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** result) = 0;
};
} // namespace video::wgc

extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(struct IDXGIDevice* device,
                                                               IInspectable** result);

__CRT_UUID_DECL(video::wgc::IItem, 0x79c3f95b, 0x31f7, 0x4ec2, 0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3,
                0x07, 0x60)
__CRT_UUID_DECL(video::wgc::IItemInterop, 0x3628e81b, 0x3cac, 0x4c60, 0xb7, 0xf4, 0x23, 0xce, 0x0e,
                0x0c, 0x33, 0x56)
__CRT_UUID_DECL(video::wgc::IFramePoolStatics2, 0x589b103f, 0x6bbc, 0x5df5, 0xa9, 0x91, 0x02, 0xe2,
                0x8b, 0x3b, 0x66, 0xd5)
__CRT_UUID_DECL(video::wgc::IFrameArrivedHandler, 0x51a947f7, 0x79cf, 0x5a3e, 0xa3, 0xa5, 0x12,
                0x89, 0xcf, 0xa6, 0xdf, 0xe8)
__CRT_UUID_DECL(video::wgc::ISession2, 0x2c39ae40, 0x7d2e, 0x5044, 0x80, 0x4e, 0x8b, 0x67, 0x99,
                0xd4, 0xcf, 0x9e)
__CRT_UUID_DECL(video::wgc::ISession3, 0xf2cdd966, 0x22ae, 0x5ea1, 0x95, 0x96, 0x3a, 0x28, 0x93,
                0x44, 0xc3, 0xbe)
__CRT_UUID_DECL(video::wgc::ISession5, 0x67c0ea62, 0x1f85, 0x5061, 0x92, 0x5a, 0x23, 0x9b, 0xe0,
                0xac, 0x09, 0xcb)
__CRT_UUID_DECL(video::wgc::IDxgiInterfaceAccess, 0xa9b3d012, 0x3df2, 0x4ee3, 0xb8, 0xd1, 0x86,
                0x95, 0xf4, 0x57, 0xd3, 0xc1)
