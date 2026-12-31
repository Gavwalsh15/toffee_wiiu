#pragma once
#include "overlay.h"
#include <QByteArray>
#include <QImage>
#include <memory>
#include <mutex>

namespace video {
struct PreparedCapture {
    QImage image;      // the picture without the menu
    QByteArray pixels; // the picture with it, as I420, ready to encode
    qint64 sourceUs = 0, convertUs = 0;
    bool reused = false, menuShown = false;
    QSize sourceSize;
};

QByteArray i420(const QImage& image);
// The same with the menu drawn on top; `view` may be null.
QByteArray i420(QImage image, const MenuView* view);

class CaptureConverter {
  public:
    PreparedCapture prepare(const QImage& image, quint64 serial);
    // Any thread. Null removes the menu.
    void setOverlay(std::shared_ptr<const MenuView> view);
    std::shared_ptr<const MenuView> overlay() const;

  private:
    PreparedCapture cached_;
    quint64 serial_ = 0;
    std::shared_ptr<const MenuView> cachedOverlay_;
    mutable std::mutex overlayMutex_;
    std::shared_ptr<const MenuView> overlay_;
};
} // namespace video
