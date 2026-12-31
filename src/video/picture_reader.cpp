#include "picture_reader.h"
#include <cstring>
#include "common/monotonic_clock.h"
#include "common/video_profile.h"

namespace video {
namespace profile = toffee::video;

bool GpuScale::init(ID3D11Device* d, ID3D11DeviceContext* c, QSize source, bool letterboxed)
{
    const QSize screen(profile::WIDTH, profile::HEIGHT);
    const auto scaled = source.scaled(screen, Qt::KeepAspectRatio);
    const QSize fitted(scaled.width() & ~1, scaled.height() & ~1);
    size = letterboxed ? screen : fitted;
    if (fitted.width() < 2 || fitted.height() < 2)
        return false;
    if (FAILED(d->QueryInterface(__uuidof(ID3D11VideoDevice),
                                 reinterpret_cast<void**>(device.put()))) ||
        FAILED(c->QueryInterface(__uuidof(ID3D11VideoContext),
                                 reinterpret_cast<void**>(context.put()))))
        return false;
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputFrameRate = {60, 1};
    content.OutputFrameRate = {60, 1};
    content.InputWidth = source.width();
    content.InputHeight = source.height();
    content.OutputWidth = size.width();
    content.OutputHeight = size.height();
    content.Usage = D3D11_VIDEO_USAGE_OPTIMAL_QUALITY;
    if (FAILED(device->CreateVideoProcessorEnumerator(&content, enumerator.put())) ||
        FAILED(device->CreateVideoProcessor(enumerator.p, 0, processor.put())))
    {
        content.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
        if (FAILED(device->CreateVideoProcessorEnumerator(&content, enumerator.put())) ||
            FAILED(device->CreateVideoProcessor(enumerator.p, 0, processor.put())))
            return false;
    }
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = source.width();
    texture.Height = source.height();
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(d->CreateTexture2D(&texture, nullptr, input.put())))
        return false;
    texture.Width = size.width();
    texture.Height = size.height();
    if (FAILED(d->CreateTexture2D(&texture, nullptr, output.put())))
        return false;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};
    in.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};
    out.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    if (FAILED(
            device->CreateVideoProcessorInputView(input.p, enumerator.p, &in, inputView.put())) ||
        FAILED(
            device->CreateVideoProcessorOutputView(output.p, enumerator.p, &out, outputView.put())))
        return false;
    const int x = ((size.width() - fitted.width()) / 2) & ~1;
    const int y = ((size.height() - fitted.height()) / 2) & ~1;
    const RECT from{0, 0, source.width(), source.height()};
    const RECT to{x, y, x + fitted.width(), y + fitted.height()};
    const RECT all{0, 0, size.width(), size.height()};
    context->VideoProcessorSetStreamFrameFormat(processor.p, 0,
                                                D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    context->VideoProcessorSetStreamSourceRect(processor.p, 0, TRUE, &from);
    context->VideoProcessorSetStreamDestRect(processor.p, 0, TRUE, &to);
    context->VideoProcessorSetOutputTargetRect(processor.p, TRUE, &all);
    D3D11_VIDEO_COLOR black{};
    black.RGBA.A = 1.0f;
    context->VideoProcessorSetOutputBackgroundColor(processor.p, FALSE, &black);
    context->VideoProcessorSetStreamAutoProcessingMode(processor.p, 0, FALSE);
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{};
    rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
    context->VideoProcessorSetStreamColorSpace(processor.p, 0, &rgb);
    context->VideoProcessorSetOutputColorSpace(processor.p, &rgb);
    return true;
}

bool GpuScale::blit()
{
    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = inputView.p;
    return SUCCEEDED(context->VideoProcessorBlt(processor.p, outputView.p, 0, 1, &stream));
}

bool Readback::init(ID3D11Device* device, QSize size)
{
    size_ = size;
    D3D11_TEXTURE2D_DESC spec{};
    spec.Width = size.width();
    spec.Height = size.height();
    spec.MipLevels = 1;
    spec.ArraySize = 1;
    spec.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    spec.SampleDesc.Count = 1;
    spec.Usage = D3D11_USAGE_STAGING;
    spec.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(device->CreateTexture2D(&spec, nullptr, staging_.put()));
}

void Readback::copy(ID3D11DeviceContext* context, ID3D11Texture2D* texture)
{
    context->CopyResource(staging_.p, texture);
}

const char* Readback::read(ID3D11DeviceContext* context, QImage& image, qint64& mappedAt)
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging_.p, 0, D3D11_MAP_READ, 0, &mapped)))
        return "Capture readback failed";
    mappedAt = pacing::nowUs();
    image = QImage(size_, QImage::Format_RGB32);
    if (!image.isNull())
        for (int y = 0; y < size_.height(); ++y)
            std::memcpy(image.scanLine(y),
                        static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch,
                        size_t(size_.width()) * 4);
    context->Unmap(staging_.p, 0);
    return image.isNull() ? "Capture image allocation failed" : nullptr;
}
} // namespace video
