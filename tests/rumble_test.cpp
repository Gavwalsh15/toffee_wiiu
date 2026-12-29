#include "check.h"
#include "stream/stream_controller.h"
#include <QCoreApplication>
#include <QElapsedTimer>

namespace {
void wait(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    stream::RumbleDriver rumble;
    int pulses = 0, stops = 0;
    QObject::connect(&rumble, &stream::RumbleDriver::pulse, [&] { ++pulses; });
    QObject::connect(&rumble, &stream::RumbleDriver::stopped, [&] { ++stops; });

    rumble.setStrength(255);
    wait(250);
    CHECK(pulses > 0);

    // Off stops the motor at once, and a game that asks again does not start it.
    rumble.setEnabled(false);
    CHECK(stops == 1 && !rumble.enabled());
    pulses = 0;
    rumble.setStrength(200);
    wait(250);
    CHECK(pulses == 0);

    // On again goes on with what the game asks for now.
    rumble.setEnabled(true);
    wait(250);
    CHECK(pulses > 0);
    rumble.setStrength(0);
    pulses = 0;
    wait(250);
    CHECK(pulses == 0);
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all rumble tests passed");
    return 0;
}
