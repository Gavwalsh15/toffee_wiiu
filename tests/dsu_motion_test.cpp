#include "check.h"
#include "common/crc32.h"
#include "dsu/dsu_server.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace {
constexpr quint32 TypePad = 0x100002;
constexpr int MotionOffset = 76, PadPacketSize = 100;

// The request that subscribes a DSU client to the pad data.
QByteArray padRequest()
{
    QByteArray packet(28, '\0');
    std::memcpy(packet.data(), "DSUC", 4);
    qToLittleEndian(quint16(1001), packet.data() + 4);
    qToLittleEndian(quint16(packet.size() - 16), packet.data() + 6);
    qToLittleEndian(TypePad, packet.data() + 16);
    qToLittleEndian(toffee_crc32(packet.constData(), size_t(packet.size())), packet.data() + 8);
    return packet;
}

bool waitFor(const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return done();
}

// What a DSU client reads for a report with these raw sensor values: x, y, z, pitch, yaw, roll.
std::vector<float> motion(const int (&accel)[3], const int (&gyro)[3])
{
    QUdpSocket client;
    client.bind(QHostAddress::LocalHost, 0);
    quint16 port = 0;
    {
        QUdpSocket probe;
        probe.bind(QHostAddress::LocalHost, 0);
        port = probe.localPort();
    }
    InputController input;
    DsuServer server;
    server.setInput(&input);
    server.setPort(port);
    server.setEnabled(true);
    client.writeDatagram(padRequest(), QHostAddress::LocalHost, port);
    if (!waitFor([&] { return server.clients() == 1; }))
        return {};

    const quint16 sticks[4] = {gamepad::StickCentre, gamepad::StickCentre, gamepad::StickCentre,
                               gamepad::StickCentre};
    QByteArray report = InputController::makeReport(0, sticks);
    for (int i = 0; i < 3; ++i)
    {
        qToLittleEndian(qint16(accel[i]), report.data() + 15 + 2 * i);
        for (int byte = 0; byte < 3; ++byte)
            report[21 + 3 * i + byte] = char(quint32(gyro[i]) >> (8 * byte));
    }
    input.report(1, report);
    if (!waitFor([&] { return client.hasPendingDatagrams(); }))
        return {};
    QByteArray packet(int(client.pendingDatagramSize()), '\0');
    client.readDatagram(packet.data(), packet.size());
    if (packet.size() != PadPacketSize)
        return {};
    std::vector<float> result;
    for (int i = 0; i < 6; ++i)
        result.push_back(qFromLittleEndian<float>(packet.constData() + MotionOffset + 4 * i));
    return result;
}

bool near(const std::vector<float>& actual, const std::vector<float>& expected)
{
    if (actual.size() != expected.size())
        return false;
    bool same = true;
    for (size_t i = 0; i < actual.size(); ++i)
        same = same && std::abs(actual[i] - expected[i]) < 0.01f;
    if (!same)
        for (size_t i = 0; i < actual.size(); ++i)
            std::fprintf(stderr, "  [%d] %.3f, expected %.3f\n", int(i), actual[i], expected[i]);
    return same;
}

// The poses measured on a GamePad, in g.
void accelerometerFollowsTheClient()
{
    CHECK(near(motion({0, 0, -8000}, {0, 0, 0}), {0, -1, 0, 0, 0, 0})); // flat, screen up
    CHECK(near(motion({-8000, 0, 0}, {0, 0, 0}), {0, 0, 1, 0, 0, 0}));  // upright, top edge up
    CHECK(near(motion({0, 8000, 0}, {0, 0, 0}), {1, 0, 0, 0, 0, 0}));   // on the right edge
}

// The turns measured on a GamePad: 15400 counts are 120 degrees per second.
void gyroFollowsTheClient()
{
    // held upright: turning right, tilting the top edge towards you, turning clockwise like a wheel
    CHECK(near(motion({0, 0, 0}, {15400, 0, 0}), {0, 0, 0, 0, 0, -120}));
    CHECK(near(motion({0, 0, 0}, {0, 15400, 0}), {0, 0, 0, 120, 0, 0}));
    CHECK(near(motion({0, 0, 0}, {0, 0, -15400}), {0, 0, 0, 0, 120, 0}));
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    accelerometerFollowsTheClient();
    gyroFollowsTheClient();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all DSU motion tests passed");
    return 0;
}
