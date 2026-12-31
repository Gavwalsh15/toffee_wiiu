#include "check.h"
#include "encoder/drh_encoder.h"
#include "stream/stream_state.h"
#include "video/capture_converter.h"
#include "video/overlay.h"
#include <QGuiApplication>
#include <QPainter>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr int SourceFrames = 8;
constexpr int TimedFrames = 300;
constexpr int WarmupFrames = 20;
constexpr int EncodedFrames = 120;
constexpr int SharpestQp = 8;

double microseconds(Clock::duration d)
{
    return std::chrono::duration<double, std::micro>(d).count();
}

// A desktop-like picture: flat areas, moving windows and a little grain.
QImage source(int width, int height, int index)
{
    QImage image(width, height, QImage::Format_RGB32);
    QPainter painter(&image);
    QLinearGradient gradient(0, 0, 0, height);
    gradient.setColorAt(0, QColor(40, 60 + index, 90));
    gradient.setColorAt(1, QColor(15, 25, 50));
    painter.fillRect(image.rect(), gradient);
    for (int i = 0; i < 40; ++i)
    {
        const int x = (i * 97 + index * 11) % width, y = (i * 53 + index * 5) % height;
        painter.fillRect(x, y, width / 6, height / 7, QColor(30 + i * 5, 200 - i * 3, 80 + i * 2));
    }
    return image;
}

std::vector<QImage> sources(int width, int height)
{
    std::vector<QImage> all;
    for (int i = 0; i < SourceFrames; ++i)
        all.push_back(source(width, height, i));
    return all;
}

std::shared_ptr<const video::MenuView> menu(int selected = 1)
{
    using video::Icon;
    video::MenuView view;
    view.title = "Quick menu";
    view.clock = "21:35";
    view.battery = 4;
    view.tiles = {{"Brightness", Icon::Brightness, 3, 5, -1},
                  {"Volume", Icon::Volume, 4, 5, -1},
                  {"Rumble", Icon::Rumble, -1, 5, 1},
                  {"Mute", Icon::Mute, -1, 5, 0}};
    view.selected = selected;
    view.hints = {{video::Button::LeftRight, "Select"},
                  selected < 2 ? video::MenuHint{video::Button::UpDown, "Adjust"}
                               : video::MenuHint{video::Button::A, "Switch"},
                  {video::Button::B, "Close"}};
    return std::make_shared<const video::MenuView>(view);
}

struct Stats {
    double mean = 0, p50 = 0, p99 = 0, max = 0;
};

Stats summarise(std::vector<double> values)
{
    std::sort(values.begin(), values.end());
    Stats stats;
    for (const double v : values)
        stats.mean += v;
    stats.mean /= double(values.size());
    stats.p50 = values[values.size() / 2];
    stats.p99 = values[values.size() * 99 / 100];
    stats.max = values.back();
    return stats;
}

Stats timePrepare(const std::vector<QImage>& images, std::shared_ptr<const video::MenuView> view)
{
    video::CaptureConverter converter;
    converter.setOverlay(std::move(view));
    std::vector<double> times;
    quint64 serial = 1;
    for (int i = 0; i < WarmupFrames + TimedFrames; ++i)
    {
        const auto start = Clock::now();
        const auto result = converter.prepare(images[i % SourceFrames], serial++);
        const double elapsed = microseconds(Clock::now() - start);
        CHECK(!result.pixels.isEmpty());
        if (i >= WarmupFrames)
            times.push_back(elapsed);
    }
    return summarise(times);
}

std::vector<uint8_t> pixelsOf(const video::PreparedCapture& capture)
{
    return {capture.pixels.begin(), capture.pixels.end()};
}

void printStats(const char* label, const Stats& s)
{
    std::printf("  %-28s mean %7.0f us  p50 %7.0f  p99 %7.0f  max %7.0f\n", label, s.mean, s.p50,
                s.p99, s.max);
}

void prepareCost()
{
    for (const auto size : {QSize(1920, 1080), QSize(864, 480)})
    {
        std::printf("prepare() on a %dx%d source, %d frames\n", size.width(), size.height(),
                    TimedFrames);
        const auto images = sources(size.width(), size.height());
        printStats("no menu", timePrepare(images, nullptr));
        printStats("menu, 4 items", timePrepare(images, menu()));
    }
}

struct Encoded {
    size_t bytes = 0;
    double x264Ms = 0;
    size_t largest = 0;
    int idrs = 0, worstQp = 0, lastQp = 0;
};

Encoded encodeMoving(const std::vector<QImage>& images, std::shared_ptr<const video::MenuView> view)
{
    video::CaptureConverter converter;
    converter.setOverlay(std::move(view));
    ToffeeEncoder live("fast", SharpestQp);
    stream::PictureSizeControl control;
    control.begin(SharpestQp);
    Encoded total;
    quint64 serial = 1;
    for (int i = 0; i < EncodedFrames; ++i)
    {
        auto pixels = pixelsOf(converter.prepare(images[i % SourceFrames], serial++));
        ToffeeEncoder::Metrics metrics;
        const auto [record, qp] = live.encode(pixels, i == 0, control.qp(), &metrics);
        control.encoded(qsizetype(record.size()), record[0], qp);
        if (i == 0)
            continue;
        total.worstQp = std::max(total.worstQp, control.qp());
        total.lastQp = control.qp();
        total.bytes += record.size();
        total.x264Ms += double(metrics.x264_us) / 1000.0;
        total.largest = std::max(total.largest, record.size());
        total.idrs += record[0] ? 1 : 0;
    }
    return total;
}

void encodedCostWhileMoving()
{
    std::printf("x264 over moving content, QP %d and up as the app picks it, %d P pictures\n",
                SharpestQp, EncodedFrames - 1);
    const auto images = sources(864, 480);
    const Encoded plain = encodeMoving(images, nullptr);
    const Encoded with = encodeMoving(images, menu());
    const double n = EncodedFrames - 1;
    const auto print = [n](const char* label, const Encoded& e) {
        std::printf("  %-13s %6.1f KB/picture  largest %5.1f KB  x264 %5.2f ms  IDRs %d  "
                    "QP worst %d, last %d\n",
                    label, e.bytes / n / 1024, e.largest / 1024.0, e.x264Ms / n, e.idrs, e.worstQp,
                    e.lastQp);
    };
    print("no menu", plain);
    print("menu showing", with);
}

void encodedCostOfChanges()
{
    std::printf("x264 on a still 864x480 screen: size of the picture that carries each change\n");
    const auto image = source(864, 480, 0);
    video::CaptureConverter converter;
    ToffeeEncoder live("fast", SharpestQp);
    quint64 serial = 1;
    const auto send = [&](const char* label, bool idr) {
        auto pixels = pixelsOf(converter.prepare(image, serial++));
        const auto record = live.encode(pixels, idr, SharpestQp).record;
        std::printf("  %-26s %7.1f KB%s\n", label, record.size() / 1024.0,
                    record[0] ? "  (IDR)" : "");
        return record.size();
    };
    send("first picture", true);
    for (int i = 0; i < 4; ++i)
        send("still", false);
    converter.setOverlay(menu(0));
    const size_t appears = send("menu appears", false);
    send("menu still showing", false);
    converter.setOverlay(menu(1));
    send("highlight moves down", false);
    converter.setOverlay(nullptr);
    send("menu closes", false);
    std::printf("  limit for a P picture: %.1f KB\n",
                double(ToffeeEncoder::MaxSuddenBytes) / 1024.0);
    CHECK(appears < ToffeeEncoder::MaxSuddenBytes * 2);
}

void correctness()
{
    const auto image = source(1920, 1080, 3);
    video::CaptureConverter converter;
    const auto plain = converter.prepare(image, 1);
    CHECK(!plain.reused);
    CHECK(converter.prepare(image, 1).reused);

    const auto view = menu(qEnvironmentVariableIntValue("TOFFEE_OVERLAY_SELECTED"));
    converter.setOverlay(view);
    const auto shown = converter.prepare(image, 1);
    CHECK(!shown.reused);
    CHECK(shown.menuShown && !plain.menuShown);
    CHECK(shown.pixels != plain.pixels);
    CHECK(shown.image == plain.image);
    CHECK(converter.prepare(image, 1).reused);

    if (const auto path = qEnvironmentVariable("TOFFEE_OVERLAY_PNG"); !path.isEmpty())
    {
        QImage picture = plain.image;
        video::drawMenu(picture, *view);
        picture.save(path);
    }
    converter.setOverlay(nullptr);
    const auto gone = converter.prepare(image, 1);
    CHECK(!gone.reused);
    CHECK(gone.image == plain.image);
    CHECK(gone.pixels == plain.pixels);
    std::puts("correctness: the menu shows, is cached, and leaves the picture as it was");
}
} // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    correctness();
    prepareCost();
    encodedCostWhileMoving();
    encodedCostOfChanges();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    return 0;
}
