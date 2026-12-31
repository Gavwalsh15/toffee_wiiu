#pragma once
#include <QImage>
#include <QSize>
#include "common/com_ptr.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

namespace video {
// Takes pictures of a display or window. Belongs to one thread.
class PictureReader {
  public:
    struct Timing {
        qint64 acquireAt = 0, acquired = 0, released = 0, scaled = 0, mappedAt = 0;
        unsigned accumulatedFrames = 0;
    };
    enum class Status {
        Picture,  // `image` holds a new picture
        NoChange, // nothing changed
        Failed,   // `error` says why; the capture cannot go on
    };
    virtual ~PictureReader() = default;
    virtual Status read(QImage& image, Timing& timing, const char*& error) = 0;

  protected:
    static Status failed(const char*& error, const char* why)
    {
        error = why;
        return Status::Failed;
    }
};

struct GpuScale {
    Com<ID3D11VideoDevice> device;
    Com<ID3D11VideoContext> context;
    Com<ID3D11VideoProcessorEnumerator> enumerator;
    Com<ID3D11VideoProcessor> processor;
    Com<ID3D11Texture2D> input, output;
    Com<ID3D11VideoProcessorInputView> inputView;
    Com<ID3D11VideoProcessorOutputView> outputView;
    QSize size;
    // `letterboxed` gives a picture of the stream's size, whatever the source's shape.
    bool init(ID3D11Device* d, ID3D11DeviceContext* c, QSize source, bool letterboxed = false);
    bool blit();
};

// A texture's copy in main memory.
class Readback {
  public:
    bool init(ID3D11Device* device, QSize size);
    void copy(ID3D11DeviceContext* context, ID3D11Texture2D* texture);
    // Null, or why it failed.
    const char* read(ID3D11DeviceContext* context, QImage& image, qint64& mappedAt);

  private:
    Com<ID3D11Texture2D> staging_;
    QSize size_;
};
} // namespace video
