#include "check.h"
#include "encoder/drh_encoder.h"
#include <cmath>
#include <vector>

namespace {
using namespace toffee::video;
constexpr int SharpestQp = 8, IdrQp = 36;

// A smooth picture with fine grain in its upper rows, which set how large the encoded picture gets.
// The seed picks the scene, the shift moves it sideways.
std::vector<uint8_t> scene(unsigned seed, int grainRows, int shift = 0)
{
    std::vector<uint8_t> pixels(I420_BYTES, 128);
    for (int y = 0; y < int(HEIGHT); ++y)
        for (int x = 0; x < int(WIDTH); ++x)
        {
            const unsigned at = unsigned(x + shift);
            unsigned noise = (at * 73856093u) ^ (unsigned(y) * 19349663u) ^ (seed * 83492791u);
            noise = (noise ^ (noise >> 13)) * 1274126177u;
            const double wave =
                60 * std::sin((at + seed * 97) / 40.0) * std::cos((y + seed * 31) / 30.0);
            pixels[size_t(y) * WIDTH + size_t(x)] =
                uint8_t(128 + wave + (y < grainRows ? int(noise >> 16) % 5 - 2 : 0));
        }
    return pixels;
}

bool isIdr(const std::vector<uint8_t>& record) { return record[0]; }

ToffeeEncoder encoder() { return ToffeeEncoder("fast", SharpestQp); }

// Five still pictures, then another scene.
ToffeeEncoder::Picture pictureAfterCut(int grainRows)
{
    ToffeeEncoder live = encoder();
    auto still = scene(1, grainRows), next = scene(2, grainRows);
    live.encode(still, true);
    for (int i = 0; i < 5; ++i)
        live.encode(still, false, SharpestQp);
    return live.encode(next, false, SharpestQp);
}

// While a picture is on its way over USB no sound arrives, and the bridge has only so much in
// store.
void suddenPictureLeavesRoomForSound()
{
    // As P pictures these have 40, 56 and more than 64 KB.
    for (int grainRows : {80, 160, 480})
    {
        const auto cut = pictureAfterCut(grainRows);
        CHECK(cut.record.size() <= ToffeeEncoder::MaxIdrBytes);
        CHECK(isIdr(cut.record));
        CHECK(cut.qp >= IdrQp);
    }
}

// Black and white blocks in the upper half, whose edges take many bits at any QP.
std::vector<uint8_t> blocks(int size)
{
    std::vector<uint8_t> pixels(I420_BYTES, 128);
    for (int y = 0; y < int(HEIGHT); ++y)
        for (int x = 0; x < int(WIDTH); ++x)
        {
            unsigned noise = unsigned(x / size) * 73856093u ^ unsigned(y / size) * 19349663u;
            noise = (noise ^ (noise >> 13)) * 1274126177u;
            pixels[size_t(y) * WIDTH + size_t(x)] =
                y < int(HEIGHT) / 2 && (noise >> 16 & 1) ? 235 : 16;
        }
    return pixels;
}

void requestedIdrGetsCoarserToFit()
{
    auto easy = scene(1, 0), hard = blocks(3);
    ToffeeEncoder live = encoder();
    CHECK(live.encode(easy, true).qp == IdrQp);

    const auto fitted = live.encode(hard, true);
    CHECK(isIdr(fitted.record));
    CHECK(fitted.qp > IdrQp);
    CHECK(fitted.record.size() <= ToffeeEncoder::MaxIdrBytes || fitted.qp == MAX_PICTURE_QP);
}

// An IDR is coarser, so whatever is small enough stays a P picture.
void smallerPicturesStayP()
{
    const auto cut = pictureAfterCut(0);
    CHECK(cut.record.size() > ToffeeEncoder::MaxSuddenBytes / 2);
    CHECK(!isIdr(cut.record));
    CHECK(cut.qp == SharpestQp);

    ToffeeEncoder live = encoder();
    auto first = scene(1, 160);
    live.encode(first, true);
    for (int i = 1; i <= 10; ++i)
    {
        auto moved = scene(1, 160, i * 2);
        CHECK(!isIdr(live.encode(moved, false, 20).record));
    }
}
} // namespace

int main()
{
    suddenPictureLeavesRoomForSound();
    requestedIdrGetsCoarserToFit();
    smallerPicturesStayP();
    return test::failures ? 1 : 0;
}
