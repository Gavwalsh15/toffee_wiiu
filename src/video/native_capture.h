#pragma once
#include <QImage>
#include <QString>
#include <functional>
#include <memory>

namespace video {
class NativeCapture {
  public:
    NativeCapture();
    ~NativeCapture();
    struct Source {
        // The display's Windows name, such as \\.\DISPLAY2 (QScreen::name() returns it).
        QString display;
        quintptr window = 0; // an HWND, which comes before `display`
    };
    void start(Source source, std::function<void(QImage)> frame,
               std::function<void(QString)> error);
    void stop();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace video
