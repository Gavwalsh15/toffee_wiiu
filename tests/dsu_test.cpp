#include "check.h"
#include "common/crc32.h"
#include "dsu/dsu_server.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <cstring>
#include <functional>
#include <vector>

namespace {
constexpr quint32 TypePad = 0x100002, TypeMotors = 0x110001, TypeRumble = 0x110002;
constexpr int BatteryOffset = 30, MotorsOffset = 31, PadPacketSize = 100;
constexpr int PowerStatus = 4, RawBattery = 5, Volume = 14, BatteryLevel = 73;

bool waitFor(const std::function<bool()>& done, int timeoutMs = 2000)
{
    QElapsedTimer timer;
    timer.start();
    bool finished = done();
    while (!finished && timer.elapsed() < timeoutMs)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        finished = done();
    }
    return finished;
}

// A GamePad at rest, on battery, with this battery level in the report's own scale.
QByteArray restingReport(int batteryLevel = 6, int powerStatus = 0)
{
    const quint16 sticks[4] = {gamepad::StickCentre, gamepad::StickCentre, gamepad::StickCentre,
                               gamepad::StickCentre};
    QByteArray report = InputController::makeReport(0, sticks);
    report[PowerStatus] = char(powerStatus);
    report[BatteryLevel] = char(batteryLevel << 4);
    return report;
}

// A server with a GamePad behind it and one client that has subscribed to its data.
class Session {
  public:
    Session()
    {
        client_.bind(QHostAddress::LocalHost, 0);
        {
            QUdpSocket probe;
            probe.bind(QHostAddress::LocalHost, 0);
            port_ = probe.localPort();
        }
        server.setInput(&input);
        server.setPort(port_);
        server.setEnabled(true);
        QObject::connect(&input, &InputController::rumbleRequested,
                         [this](int strength) { rumbles.push_back(strength); });
        request(TypePad);
        CHECK(waitFor([&] { return server.clients() == 1; }));
    }
    void report(const QByteArray& bytes) { CHECK(input.report(++sequence_, bytes)); }
    // Sends a request for slot 0, with extra bytes after the part that names the pad.
    void request(quint32 type, const QByteArray& extra = {}, quint8 slot = 0)
    {
        QByteArray packet(28, '\0');
        std::memcpy(packet.data(), "DSUC", 4);
        packet[20] = 1; // by slot
        packet[21] = char(slot);
        packet.append(extra);
        qToLittleEndian(quint16(1001), packet.data() + 4);
        qToLittleEndian(quint16(packet.size() - 16), packet.data() + 6);
        qToLittleEndian(type, packet.data() + 16);
        qToLittleEndian(toffee_crc32(packet.constData(), size_t(packet.size())), packet.data() + 8);
        client_.writeDatagram(packet, QHostAddress::LocalHost, port_);
    }
    void rumble(int strength, int motor = 0, quint8 slot = 0)
    {
        request(TypeRumble, QByteArray(1, char(motor)) + QByteArray(1, char(strength)), slot);
    }
    // The next answer of this type, or nothing.
    QByteArray answer(quint32 type)
    {
        QByteArray packet;
        waitFor([&] {
            while (client_.hasPendingDatagrams())
            {
                packet.resize(int(client_.pendingDatagramSize()));
                client_.readDatagram(packet.data(), packet.size());
                if (packet.size() >= 20 &&
                    qFromLittleEndian<quint32>(packet.constData() + 16) == type)
                    return true;
            }
            packet.clear();
            return false;
        });
        return packet;
    }
    InputController input;
    DsuServer server;
    std::vector<int> rumbles;

  private:
    QUdpSocket client_;
    quint16 port_ = 0;
    quint32 sequence_ = 0;
};

int dsuBattery(int level, int powerStatus)
{
    Session session;
    session.report(restingReport(level, powerStatus));
    const QByteArray packet = session.answer(TypePad);
    return packet.size() == PadPacketSize ? quint8(packet[BatteryOffset]) : -1;
}

void batteryReachesTheClient()
{
    using namespace gamepad;
    CHECK(dsuBattery(6, 0) == 0x05); // full
    CHECK(dsuBattery(5, 0) == 0x04); // high
    CHECK(dsuBattery(4, 0) == 0x03); // medium
    CHECK(dsuBattery(3, 0) == 0x02); // low
    CHECK(dsuBattery(2, 0) == 0x02); // very low, but not dying
    CHECK(dsuBattery(1, 0) == 0x02);
    CHECK(dsuBattery(0, 0) == 0x00); // the GamePad gives no level
    CHECK(dsuBattery(0, PowerPluggedIn | PowerCharging) == 0xEE);
    CHECK(dsuBattery(0, PowerPluggedIn) == 0xEF); // plugged in and done charging
}

void reportCarriesPowerAndVolume()
{
    using namespace gamepad;
    InputController input;
    QByteArray report = restingReport(4, PowerPluggedIn | PowerHeadphones);
    report[RawBattery] = char(0xA0);
    report[Volume] = char(0xC8);
    CHECK(input.report(1, report));
    CHECK(input.batteryLevel() == 4);
    CHECK(input.batteryRaw() == 0xA0);
    CHECK(input.pluggedIn());
    CHECK(!input.charging());
    CHECK(input.headphones());
    CHECK(input.volume() == 0xC8);

    // A touch shares its bytes with the battery level and must not change it.
    report[BatteryLevel - 1] = char(0xFF);
    report[BatteryLevel] = char(0x80 | (4 << 4) | 0x0F);
    CHECK(input.report(2, report));
    CHECK(input.batteryLevel() == 4);

    input.bridgeLost();
    CHECK(input.batteryLevel() == 0);
    CHECK(!input.pluggedIn());
    CHECK(!input.headphones());
}

void powerButtonIsReportedOnce()
{
    using gamepad::PowerButton;
    InputController input;
    std::vector<bool> events;
    QObject::connect(&input, &InputController::powerButtonChanged,
                     [&](bool pressed) { events.push_back(pressed); });
    quint32 sequence = 0;
    auto send = [&](int powerStatus) {
        CHECK(input.report(++sequence, restingReport(6, powerStatus)));
    };
    // Still held from switching the GamePad on: not a press.
    send(PowerButton);
    CHECK(events.empty());
    send(0);
    CHECK(events.empty());
    send(PowerButton);
    send(PowerButton);
    CHECK(input.powerButton());
    send(0);
    CHECK((events == std::vector<bool>{true, false}));
    // Switched off by holding the button: it does not stay pressed.
    send(PowerButton);
    input.bridgeLost();
    CHECK((events == std::vector<bool>{true, false, true, false}));
}

void clientsCanRumble()
{
    Session session;
    session.request(TypeMotors);
    QByteArray motors = session.answer(TypeMotors);
    CHECK(motors.size() == 32 && motors[MotorsOffset] == 0); // no GamePad yet

    session.rumble(200);
    session.request(TypeMotors);
    session.answer(TypeMotors); // the rumble request before it has been handled
    CHECK(session.rumbles.empty());

    session.report(restingReport());
    session.request(TypeMotors);
    motors = session.answer(TypeMotors);
    CHECK(motors.size() == 32 && motors[MotorsOffset] == 1);

    session.rumble(200);
    session.rumble(200);
    session.rumble(90, 1);    // a motor the GamePad does not have
    session.rumble(90, 0, 1); // another pad
    session.rumble(0);
    CHECK(waitFor([&] { return session.rumbles.size() >= 2; }));
    CHECK((session.rumbles == std::vector<int>{200, 0}));
}

void rumbleStopsWithTheClient()
{
    Session session;
    session.report(restingReport());
    session.rumble(200);
    CHECK(waitFor([&] { return session.rumbles.size() == 1; }));
    session.server.setEnabled(false);
    CHECK((session.rumbles == std::vector<int>{200, 0}));

    Session silent;
    silent.server.setRumbleTimeout(50);
    silent.report(restingReport());
    silent.rumble(200);
    CHECK(waitFor([&] { return silent.rumbles.size() == 2; }));
    CHECK((silent.rumbles == std::vector<int>{200, 0}));
}

void quickMenuKeepsInputFromGames()
{
    InputController input;
    input.setQuickMenuAvailable(true);
    int steps = 0;
    QObject::connect(&input, &InputController::menuActionRequested,
                     [&](const menu::Action& action) { steps += action.step; });
    const quint16 pushed[4] = {gamepad::StickMax, gamepad::StickCentre, gamepad::StickCentre,
                               gamepad::StickCentre};
    quint32 sequence = 0;
    const auto send = [&](quint32 buttons) {
        CHECK(input.report(++sequence, InputController::makeReport(buttons, pushed)));
    };
    send(gamepad::PadA);
    CHECK(input.gameButtons() == gamepad::PadA);
    CHECK(input.gameAxes() == input.axes());

    send(0);
    CHECK(waitFor([&] {
        send(gamepad::Home);
        return input.quickMenu().open();
    }));
    send(gamepad::Up);
    CHECK(steps == 1);
    CHECK(input.buttons() == gamepad::Up);
    CHECK(input.gameButtons() == 0);
    CHECK(input.gameAxes() == QVariantList({0.0, 0.0, 0.0, 0.0}));
    CHECK(input.gameRawAxes().value(0).toInt() == gamepad::StickCentre);

    input.setQuickMenuAvailable(false);
    send(gamepad::Up);
    CHECK(input.gameButtons() == 0);
    send(0);
    send(gamepad::Up);
    CHECK(input.gameButtons() == gamepad::Up);
    CHECK(input.gameAxes() == input.axes());
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    batteryReachesTheClient();
    reportCarriesPowerAndVolume();
    powerButtonIsReportedOnce();
    clientsCanRumble();
    rumbleStopsWithTheClient();
    quickMenuKeepsInputFromGames();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all DSU tests passed");
    return 0;
}
