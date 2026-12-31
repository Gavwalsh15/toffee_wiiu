#include "dsu/dsu_server.h"
#include "inputs/gamepad_buttons.h"
#include "inputs/input_controller.h"
#include "stream/stream_controller.h"
#include "common/wire_limits.h"
#include "app/config.h"
#include "autostart.h"
#include "commands.h"
#include "profile.h"
#include "transport/device_transport.h"
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QTextStream>
#include <QTimer>
#include <optional>
#include <windows.h>

namespace {
enum ExitCode { Ok = 0, Failed = 1, Usage = 2, NoDevice = 3, NoSource = 4 };

const char* const Version = app::config::APP_VERSION;
constexpr double Pi = 3.14159265358979;
constexpr int RetryMs = 2000; // between attempts to find a bridge or source

// Writes UTF-8 to a console as Unicode, whatever its code page.
class ConsoleDevice : public QIODevice {
  public:
    explicit ConsoleDevice(HANDLE console) : console_(console) { open(WriteOnly | Unbuffered); }

  protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 size) override
    {
        const QString text = decoder_(QByteArrayView(data, size));
        DWORD written = 0;
        const bool done =
            WriteConsoleW(console_, text.utf16(), DWORD(text.size()), &written, nullptr);
        return done ? size : -1;
    }

  private:
    const HANDLE console_;
    QStringDecoder decoder_{QStringDecoder::Utf8};
};

// UTF-8 when the output goes to a file or a pipe.
QTextStream& textStream(QTextStream& stream, DWORD handle)
{
    const HANDLE console = GetStdHandle(handle);
    DWORD mode = 0;
    if (GetConsoleMode(console, &mode))
        stream.setDevice(new ConsoleDevice(console));
    return stream;
}

QTextStream& out()
{
    static QTextStream file(stdout);
    static QTextStream& stream = textStream(file, STD_OUTPUT_HANDLE);
    return stream;
}

QTextStream& err()
{
    static QTextStream file(stderr);
    static QTextStream& stream = textStream(file, STD_ERROR_HANDLE);
    return stream;
}

BOOL WINAPI onInterrupt(DWORD)
{
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    return TRUE;
}

QString findBridge()
{
    QString best;
    int bestScore = 0;
    for (const auto& port : QSerialPortInfo::availablePorts())
        if (const int score = bridgePortScore(port); score > bestScore)
        {
            best = port.portName();
            bestScore = score;
        }
    return best;
}

void usage()
{
    out() << "toffee-cli " << Version << R"(: stream to the Wii U GamePad and read its input

Usage: toffee-cli <command> [options]

Commands:
  ports      List serial ports and mark the likely bridge
  sources    List displays, windows and playback devices
  stream     Stream a display or window to the GamePad until stopped (Ctrl+C)
  input      Print the GamePad's input as it arrives
  dsu        Serve GamePad input over DSU without streaming
  pair       Make the bridge forget its GamePad and wait for a new one to pair
  profiles   Show the config file and the profiles in it, or save one:
             profiles save <name> [options]
  autostart  Start toffee-cli when you log in: autostart install|remove|status
  help       Show this text

Run "toffee-cli <command> --help" for a command's options.
Exit codes: 0 done, 1 failed, 2 bad usage, 3 bridge not found, 4 source not found.
)";
}

void emitEvent(bool json, const QString& event, const QString& text, const QJsonObject& more = {})
{
    if (!json)
    {
        out() << text << Qt::endl;
        return;
    }
    QJsonObject object = more;
    object["event"] = event;
    object["message"] = text;
    out() << QJsonDocument(object).toJson(QJsonDocument::Compact) << Qt::endl;
}

// What the GamePad says about its power and sound, while it is on.
QJsonObject powerFields(const InputController& input)
{
    if (!input.active())
        return {};
    return {{"battery", input.batteryLevel()},  {"batteryRaw", input.batteryRaw()},
            {"pluggedIn", input.pluggedIn()},   {"charging", input.charging()},
            {"headphones", input.headphones()}, {"volume", input.volume()}};
}

void reportPairing(const StreamController& stream, bool json, int& shown)
{
    const int code = stream.pairingCodeValue();
    if (code == shown)
        return;
    shown = code;
    if (code >= 0)
        emitEvent(json, "pairing",
                  "Pair the GamePad: press its SYNC button and enter " + stream.pairingCode() +
                      " (" + stream::pairingNames(code) + ")",
                  {{"code", stream::pairingNames(code)}});
}

void reportAntenna(const StreamController& stream, bool json, int& shown)
{
    const int antenna = stream.antenna();
    if (antenna < 0 || antenna == shown)
        return;
    shown = antenna;
    if (antenna == int(ANTENNA_FIXED))
        emitEvent(json, "antenna",
                  "This bridge cannot switch its antenna: the board has no switch Toffee knows, or "
                  "its firmware is too old",
                  {{"antenna", QJsonValue::Null}});
    else
    {
        const QString name = antenna == int(ANTENNA_EXTERNAL) ? "external" : "onboard";
        emitEvent(json, "antenna", "Antenna: " + name, {{"antenna", name}});
    }
}

int listPorts(bool json)
{
    QJsonArray array;
    const auto ports = QSerialPortInfo::availablePorts();
    for (const auto& port : ports)
    {
        const bool bridge = bridgePortScore(port) > 0;
        if (json)
            array.append(QJsonObject{{"name", port.portName()},
                                     {"description", port.description()},
                                     {"manufacturer", port.manufacturer()},
                                     {"likelyBridge", bridge}});
        else
            out() << port.portName().leftJustified(8) << port.description()
                  << (bridge ? "  <- likely bridge" : "") << Qt::endl;
    }
    if (json)
        out() << QJsonDocument(array).toJson(QJsonDocument::Compact) << Qt::endl;
    else if (ports.isEmpty())
        out() << "No serial ports found." << Qt::endl;
    return Ok;
}

int listSources(bool json)
{
    StreamController stream;
    QJsonArray array;
    for (const int mode : {video::Scene::DisplayCapture, video::Scene::WindowCapture})
    {
        stream.setSceneMode(mode);
        const auto targets = stream.captureTargets();
        for (int i = 0; i < targets.size(); ++i)
        {
            const QString label = targets[i].toMap().value("label").toString();
            const char* kind = mode == video::Scene::DisplayCapture ? "display" : "window";
            if (json)
                array.append(QJsonObject{{"kind", kind}, {"index", i}, {"label", label}});
            else
                out() << kind << ' ' << QString::number(i).rightJustified(3) << "  " << label
                      << Qt::endl;
        }
    }
    for (const auto& item : AudioCapture::devices())
    {
        const auto device = item.toMap();
        if (json)
            array.append(QJsonObject{{"kind", "audioDevice"}, {"id", device.value("id").toString()},
                                     {"label", device.value("name").toString()}});
        else
            out() << "audio   " << device.value("name").toString() << "  ["
                  << device.value("id").toString() << "]" << Qt::endl;
    }
    if (json)
        out() << QJsonDocument(array).toJson(QJsonDocument::Compact) << Qt::endl;
    return Ok;
}

bool selectSource(StreamController& stream, int mode, const QString& wanted)
{
    if (stream.sceneMode() != mode)
        stream.setSceneMode(mode);
    else
        stream.refreshCaptureTargets();
    const auto targets = stream.captureTargets();
    static const QRegularExpression digits("^\\d+$");
    const bool number = digits.match(wanted).hasMatch();
    const bool window = mode == video::Scene::WindowCapture;
    int found = -1;
    for (int i = 0; i < targets.size() && found < 0 && (window || !number); ++i)
    {
        const QString label = targets[i].toMap().value("label").toString();
        // cmd.exe shows the running command in its window's title.
        if (window && label.contains("toffee-cli", Qt::CaseInsensitive))
            continue;
        if (label.contains(wanted, Qt::CaseInsensitive))
            found = i;
    }
    if (found < 0 && number && wanted.toInt() < targets.size())
        found = wanted.toInt();
    stream.setCaptureTarget(found);
    return found >= 0;
}

QList<QCommandLineOption> profileOptions()
{
    return {{"profile", "Use a profile from the config file (see: toffee-cli profiles)", "name"},
            {"config", "Config file to read (default: config.ini in Toffee's data folder)", "file"}};
}

QCommandLineOption antennaOption()
{
    return {"antenna", "Antenna the bridge uses from now on: onboard or external", "which"};
}

QList<QCommandLineOption> sessionOptions(bool streaming)
{
    QList<QCommandLineOption> options = profileOptions();
    options
        << QCommandLineOption{"port", "Serial port of the bridge (default: find it)", "name"}
        << QCommandLineOption{"json", "Print events as JSON lines"}
        << QCommandLineOption{"dsu", "Serve input over DSU on 127.0.0.1 for any DSU client"}
        << QCommandLineOption{"dsu-port", "DSU port (default 26760)", "port", "26760"}
        << QCommandLineOption{"brightness", "GamePad screen brightness, 1 to 5 (default 3)",
                              "level", "3"}
        << QCommandLineOption{"keep-going",
                              "Wait for the bridge and the source, and carry on after losing them"}
        << QCommandLineOption{"background", "Close the console window, for starting at login"}
        << antennaOption();
    if (streaming)
        options
            << QCommandLineOption{"display", "Display to stream: index or part of its name",
                                  "display"}
            << QCommandLineOption{"window", "Window to stream: part of its title", "title"}
            << QCommandLineOption{"no-audio", "Do not send PC audio"}
            << QCommandLineOption{"audio-gain", "Audio volume boost, 0.5 to 4 (default 2)", "gain",
                                  "2"}
            << QCommandLineOption{"audio-device",
                                  "Playback device name or endpoint ID (default follows Windows)",
                                  "device"}
            << QCommandLineOption{"menu",
                                  "What holding HOME shows, in order: brightness, volume, rumble, "
                                  "mute; or off (default: all four)",
                                  "items"}
            << QCommandLineOption{"touch-mouse", "Let the GamePad's touch screen move the mouse"}
            << QCommandLineOption{"virtual-pad",
                                  "Present the GamePad to Windows as an Xbox 360 controller"}
            << QCommandLineOption{"xbox-layout", "With --virtual-pad: bottom button is A"}
            << QCommandLineOption{"seconds", "Stop after this many seconds", "n"}
            << QCommandLineOption{"source-wait",
                                  "Seconds to wait for the window to appear (default 30)", "n",
                                  "30"};
    return options;
}

QList<QCommandLineOption> demoOptions()
{
    QList<QCommandLineOption> options = profileOptions();
    options << QCommandLineOption{"dsu-port", "DSU port (default 26760)", "port", "26760"}
            << QCommandLineOption{"simulate", "Send moving fake input instead of using the bridge"};
    return options;
}

QList<QCommandLineOption> pairOptions()
{
    QList<QCommandLineOption> options = profileOptions();
    options << QCommandLineOption{"port", "Serial port of the bridge (default: find it)", "name"}
            << QCommandLineOption{"json", "Print events as JSON lines"} << antennaOption();
    return options;
}

// Every option any command takes, so a profile shared by several commands can hold them all.
QSet<QString> allOptionNames()
{
    QSet<QString> names;
    for (const auto& list : {sessionOptions(true), demoOptions(), pairOptions()})
        for (const auto& option : list)
            for (const auto& name : option.names())
                names.insert(name);
    return names;
}

// Fills in the options a --profile (or the [default] profile) stands for. Reports and returns
// false if the config file is unusable.
bool applyProfile(QStringList& arguments, const QList<QCommandLineOption>& valid)
{
    QString error;
    if (cli::expandProfile(arguments, valid, allOptionNames(), error))
        return true;
    err() << error << Qt::endl;
    return false;
}

int listProfiles(const QStringList& arguments)
{
    const QString path = cli::configPath(arguments);
    QFile file(path);
    out() << "Config file: " << QDir::toNativeSeparators(path) << Qt::endl;
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        out() << "It does not exist yet. Create it with lines like:\n\n"
                 "  [default]\n"
                 "  brightness = 3\n\n"
                 "  [cemu]\n"
                 "  dsu = true\n"
                 "  dsu-port = 26761\n\n"
                 "then run: toffee-cli dsu --profile cemu"
              << Qt::endl;
        return Ok;
    }
    const auto config = cli::parseConfig(QString::fromUtf8(file.readAll()));
    if (!config.error.isEmpty())
    {
        err() << config.error << Qt::endl;
        return Failed;
    }
    for (const auto& name : config.names)
        out() << (name == "default" ? "default  (always applied)" : name) << "  - "
              << config.sections.value(name).size() << " option(s)" << Qt::endl;
    return Ok;
}

// ---- profiles save and autostart ----

QList<QCommandLineOption> everyOption()
{
    QList<QCommandLineOption> all;
    QSet<QString> seen;
    for (const auto& list : {sessionOptions(true), demoOptions(), pairOptions()})
        for (const auto& option : list)
            if (!seen.contains(option.names().constFirst()))
            {
                seen.insert(option.names().constFirst());
                all << option;
            }
    return all;
}

bool validProfileName(const QString& name)
{
    static const QRegularExpression pattern("^[a-z0-9][a-z0-9_-]*$");
    return pattern.match(name).hasMatch();
}

int saveProfileCommand(const QStringList& arguments)
{
    const QString name = arguments.value(2).toLower();
    if (!validProfileName(name))
    {
        err() << "Usage: toffee-cli profiles save <name> [options]\n"
                 "A name has letters, digits, - and _."
              << Qt::endl;
        return Usage;
    }
    QStringList rest{arguments.value(0)};
    rest << arguments.mid(3);
    QCommandLineParser parser;
    const auto options = everyOption();
    parser.addOptions(options);
    if (!parser.parse(rest) || !parser.positionalArguments().isEmpty())
    {
        err() << (parser.errorText().isEmpty() ? "Unexpected argument" : parser.errorText())
              << Qt::endl;
        return Usage;
    }
    QList<cli::Entry> entries;
    for (const auto& option : options)
    {
        const QString key = option.names().constFirst();
        if (key == "profile" || key == "config" || !parser.isSet(key))
            continue;
        entries.append({key, option.valueName().isEmpty() ? "true" : parser.value(key), 0});
    }
    if (entries.isEmpty())
    {
        err() << "Give the options the profile should hold, for example:\n"
                 "  toffee-cli profiles save tv --display 1 --no-audio"
              << Qt::endl;
        return Usage;
    }
    QString error;
    const QString path = cli::configPath(rest);
    if (!cli::saveProfile(path, name, entries, error))
    {
        err() << error << Qt::endl;
        return Failed;
    }
    out() << "Saved profile \"" << name << "\" in " << QDir::toNativeSeparators(path) << Qt::endl;
    return Ok;
}

int runAutostart(const QStringList& arguments)
{
    const QString action = arguments.value(1);
    QStringList rest{arguments.value(0)};
    rest << arguments.mid(2);
    QCommandLineParser parser;
    parser.addOptions(profileOptions());
    parser.addOption(
        {"command", "What to start: stream or dsu (default stream)", "name", "stream"});
    if (!parser.parse(rest) || !parser.positionalArguments().isEmpty() ||
        (action != "install" && action != "remove" && action != "status"))
    {
        err() << "Usage: toffee-cli autostart install [--profile name] [--command stream|dsu]\n"
                 "       toffee-cli autostart remove\n"
                 "       toffee-cli autostart status"
              << Qt::endl;
        return Usage;
    }
    QString error;
    if (action == "status")
    {
        const QString line = cli::installedAutostart();
        if (line.isEmpty())
            out() << "Not set up. Use: toffee-cli autostart install --profile <name>" << Qt::endl;
        else
            out() << "Starts at login: " << line << Qt::endl;
        return Ok;
    }
    if (action == "remove")
    {
        if (!cli::removeAutostart(error))
        {
            err() << error << Qt::endl;
            return Failed;
        }
        out() << "toffee-cli no longer starts at login" << Qt::endl;
        return Ok;
    }

    const QString command = parser.value("command");
    if (command != "stream" && command != "dsu")
    {
        err() << "--command must be stream or dsu" << Qt::endl;
        return Usage;
    }
    const QString profile = parser.value("profile").trimmed();
    const QString config =
        parser.isSet("config")
            ? QDir::toNativeSeparators(QFileInfo(parser.value("config")).absoluteFilePath())
            : QString();
    QStringList probe{rest.value(0)};
    if (!profile.isEmpty())
        probe << "--profile" << profile;
    if (!config.isEmpty())
        probe << "--config" << config;
    if (!cli::expandProfile(probe, sessionOptions(command == "stream"), allOptionNames(), error))
    {
        err() << error << Qt::endl;
        return Usage;
    }
    const QString line =
        cli::autostartCommand(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                              command, profile, config);
    if (!cli::installAutostart(line, error))
    {
        err() << error << Qt::endl;
        return Failed;
    }
    out() << "toffee-cli will start when you log in:\n  " << line
          << "\nUndo it with: toffee-cli autostart remove" << Qt::endl;
    return Ok;
}

int openBridge(StreamController& stream, const QCommandLineParser& parser, bool json,
               bool quiet = false)
{
    QString port = parser.value("port");
    if (port.isEmpty())
        port = findBridge();
    if (port.isEmpty())
    {
        if (!quiet)
            err() << "No bridge found. Plug it in, or give --port. See: toffee-cli ports"
                  << Qt::endl;
        return NoDevice;
    }
    emitEvent(json, "connecting", "Connecting to " + port, {{"port", port}});
    stream.connectDevice(port);
    return Ok;
}

// ANTENNA_FIXED without the option, or -1 if its value is wrong.
int chosenAntenna(const QCommandLineParser& parser)
{
    if (!parser.isSet("antenna"))
        return ANTENNA_FIXED;
    const QString antenna = parser.value("antenna").toLower();
    if (antenna == "onboard")
        return ANTENNA_ONBOARD;
    if (antenna == "external")
        return ANTENNA_EXTERNAL;
    err() << "--antenna must be onboard or external" << Qt::endl;
    return -1;
}

int runSession(QGuiApplication& app, const QStringList& arguments, const QString& command)
{
    const bool streaming = command == "stream";
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions(sessionOptions(streaming));
    parser.process(arguments);
    if (parser.isSet("background"))
        FreeConsole();
    const bool keepGoing = parser.isSet("keep-going");
    bool sourceLost = false;
    const bool json = parser.isSet("json");

    StreamController stream;
    if (parser.isSet("brightness"))
    {
        bool ok = false;
        const int level = parser.value("brightness").toInt(&ok);
        if (!ok || level < int(GAMEPAD_BRIGHTNESS_MIN) || level > int(GAMEPAD_BRIGHTNESS_MAX))
        {
            err() << "--brightness must be 1 to 5" << Qt::endl;
            return Usage;
        }
        stream.setGamepadBrightness(level);
    }
    const int antenna = chosenAntenna(parser);
    if (antenna < 0)
        return Usage;
    stream.selectAntenna(antenna);
    DsuServer dsu;
    dsu.setInput(stream.input());
    if (parser.isSet("dsu"))
    {
        bool ok = false;
        const int port = parser.value("dsu-port").toInt(&ok);
        if (!ok || port < 1 || port > 65535)
        {
            err() << "--dsu-port must be 1 to 65535" << Qt::endl;
            return Usage;
        }
        dsu.setPort(quint16(port));
        dsu.setEnabled(true);
        emitEvent(json, "dsu", dsu.status());
        if (dsu.status().startsWith("Could not"))
            return Failed;
    }

    QString window, display;
    const auto findSource = [&] {
        return window.isEmpty() ? selectSource(stream, video::Scene::DisplayCapture, display)
                                : selectSource(stream, video::Scene::WindowCapture, window);
    };
    if (streaming)
    {
        window = parser.value("window");
        display = parser.value("display");
        if (!window.isEmpty() && !display.isEmpty())
        {
            err() << "Choose one of --display and --window" << Qt::endl;
            return Usage;
        }
        if (window.isEmpty() && display.isEmpty())
            display = "0";
        stream.setAudioEnabled(!parser.isSet("no-audio"));
        stream.setAudioGain(parser.value("audio-gain").toDouble());
        if (parser.isSet("menu"))
        {
            bool enabled = true;
            auto items = menu::defaultItems();
            QString error;
            if (!menu::parseItems(parser.value("menu"), enabled, items, error))
            {
                err() << "--menu: " << error << Qt::endl;
                return Usage;
            }
            stream.setQuickMenu(enabled);
            stream.setQuickMenuItems(std::move(items));
        }
        const QString wantedAudio = parser.value("audio-device");
        if (!wantedAudio.isEmpty())
        {
            stream.setAudioDeviceName(wantedAudio);
            bool found = false;
            for (const auto& item : AudioCapture::devices())
            {
                const auto device = item.toMap();
                const QString id = device.value("id").toString();
                const QString name = device.value("name").toString();
                if (id.compare(wantedAudio, Qt::CaseInsensitive) == 0 ||
                    name.contains(wantedAudio, Qt::CaseInsensitive))
                {
                    stream.setAudioDeviceId(id);
                    found = true;
                    break;
                }
            }
            if (!found && !keepGoing)
            {
                err() << "No playback device matches \"" << wantedAudio
                      << "\". See: toffee-cli sources" << Qt::endl;
                return NoSource;
            }
            if (!found)
            {
                stream.setAudioDeviceId(wantedAudio);
                emitEvent(json, "waiting",
                          "Waiting for the playback device \"" + wantedAudio + "\"");
            }
        }
        stream.input()->setTouchAsMouse(parser.isSet("touch-mouse"));
        stream.input()->setXboxLayout(parser.isSet("xbox-layout"));
        stream.input()->setVirtualPad(parser.isSet("virtual-pad"));
        sourceLost = !findSource();
        if (sourceLost && window.isEmpty() && !keepGoing)
        {
            err() << "No display matches \"" << display << "\". See: toffee-cli sources"
                  << Qt::endl;
            return NoSource;
        }
    }

    if (const int code = openBridge(stream, parser, json, keepGoing); code != Ok)
    {
        if (!keepGoing || code != NoDevice)
            return code;
        emitEvent(json, "waiting", "Waiting for the bridge");
    }

    SetConsoleCtrlHandler(onInterrupt, TRUE);
    int result = Ok;
    bool started = false, waitedForWindow = false, sawReady = false;
    int shownPairing = -1, shownAntenna = -1;
    QObject::connect(&stream, &StreamController::audioNotice, &app, [&](const QString& message) {
        emitEvent(json, "audio", message);
    });
    QElapsedTimer sinceStart, sinceBridgeTry, sinceSourceTry;
    sinceStart.start();
    sinceBridgeTry.start();
    QString lastStatus, lastCaptureError, lastError;

    QTimer tick;
    tick.setInterval(250);
    QObject::connect(&tick, &QTimer::timeout, &app, [&] {
        reportPairing(stream, json, shownPairing);
        if (parser.isSet("antenna"))
            reportAntenna(stream, json, shownAntenna);
        const bool ready = stream.ready() && !stream.antennaPending();
        if (ready && !sawReady)
        {
            sawReady = true;
            emitEvent(json, "ready", "GamePad ready");
        }
        if (keepGoing && !stream.connected())
        {
            if (sawReady)
            {
                sawReady = started = false;
                emitEvent(json, "waiting", "Lost the bridge; waiting for it");
            }
            if (!stream.reconnecting() && !stream.busy() && sinceBridgeTry.elapsed() >= RetryMs)
            {
                sinceBridgeTry.restart();
                openBridge(stream, parser, json, true);
            }
        }
        if (!streaming)
            return;
        if (!started && sourceLost)
        {
            if (sinceSourceTry.isValid() && sinceSourceTry.elapsed() < RetryMs)
                return;
            sinceSourceTry.start();
            if (!findSource())
            {
                if (!waitedForWindow)
                    emitEvent(json, "waiting",
                              QString("Waiting for a %1 matching \"%2\"")
                                  .arg(window.isEmpty() ? "display" : "window",
                                       window.isEmpty() ? display : window));
                waitedForWindow = true;
                if (!keepGoing && sinceStart.elapsed() > parser.value("source-wait").toInt() * 1000)
                {
                    err() << "No window matches \"" << window << "\". See: toffee-cli sources"
                          << Qt::endl;
                    result = NoSource;
                    app.quit();
                }
                return;
            }
            sourceLost = waitedForWindow = false;
        }
        if (!started && !sourceLost && ready && stream.sourceReady() &&
            stream.captureError().isEmpty())
        {
            started = true;
            stream.startStream();
            emitEvent(json, "streaming", "Streaming");
        }
        if (stream.captureError().isEmpty())
            lastCaptureError.clear();
        else if (!keepGoing)
        {
            err() << stream.captureError() << Qt::endl;
            result = Failed;
            app.quit();
        } else
        {
            if (stream.captureError() != lastCaptureError)
                emitEvent(json, "waiting", stream.captureError());
            lastCaptureError = stream.captureError();
            if (stream.busy())
                stream.stopStream();
            started = false;
            sourceLost = true;
        }
    });
    tick.start();

    QTimer report;
    report.setInterval(1000);
    QObject::connect(&report, &QTimer::timeout, &app, [&] {
        const QString line = stream.status() + (stream.streaming() ? " | " + stream.metrics() : "");
        if (json)
        {
            QJsonObject fields = powerFields(*stream.input());
            fields["streaming"] = stream.streaming();
            fields["ready"] = stream.ready();
            fields["dsuClients"] = dsu.clients();
            fields["brightness"] = stream.gamepadBrightness();
            fields["rumble"] = stream.rumbleEnabled();
            emitEvent(true, "status", line, fields);
        } else if (line != lastStatus || stream.streaming())
            out() << line << Qt::endl;
        lastStatus = line;
        if (!stream.error().isEmpty() && !(keepGoing && stream.error() == lastError))
            err() << stream.error() << Qt::endl;
        lastError = stream.error();
    });
    report.start();

    // With --json another program runs this one, and can change these settings meanwhile.
    std::optional<cli::CommandReader> commands;
    if (json)
        commands.emplace([&](const QString& line) {
            const auto command = cli::parseCommand(line);
            if (command.brightness)
                stream.setGamepadBrightness(command.brightness);
            else if (command.rumble)
                stream.setRumbleEnabled(*command.rumble);
            else if (!command.error.isEmpty())
                emitEvent(json, "command", command.error);
        });

    QObject::connect(stream.input(), &InputController::powerButtonChanged, &app, [&](bool pressed) {
        emitEvent(json, "powerButton", pressed ? "Power button pressed" : "Power button released",
                  {{"pressed", pressed}});
    });
    if (command == "input")
    {
        QObject::connect(stream.input(), &InputController::changed, &app, [&] {
            auto* input = stream.input();
            static qint64 last = 0;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (now - last < 100)
                return;
            last = now;
            const auto axes = input->axes();
            const QString line = QString("buttons=0x%1 axes=[%2 %3 %4 %5] touch=%6 (%7,%8)")
                                     .arg(input->buttons(), 6, 16, QChar('0'))
                                     .arg(axes.value(0).toDouble(), 0, 'f', 2)
                                     .arg(axes.value(1).toDouble(), 0, 'f', 2)
                                     .arg(axes.value(2).toDouble(), 0, 'f', 2)
                                     .arg(axes.value(3).toDouble(), 0, 'f', 2)
                                     .arg(input->touchActive())
                                     .arg(input->touchX())
                                     .arg(input->touchY());
            if (json)
            {
                QJsonObject fields = powerFields(*input);
                fields["buttons"] = qint64(input->buttons());
                fields["axes"] = QJsonArray::fromVariantList(axes);
                fields["accel"] = QJsonArray::fromVariantList(input->accel());
                fields["gyro"] = QJsonArray::fromVariantList(input->gyro());
                fields["touch"] = input->touchActive();
                fields["touchX"] = input->touchX();
                fields["touchY"] = input->touchY();
                emitEvent(true, "input", line, fields);
            } else
                out() << line << Qt::endl;
        });
    }
    if (streaming && parser.isSet("seconds"))
        QTimer::singleShot(parser.value("seconds").toInt() * 1000, &app, &QCoreApplication::quit);

    const int code = app.exec();
    emitEvent(json, "stopped", "Stopped");
    return result != Ok ? result : code;
}

int runDsuDemo(QGuiApplication& app, const QStringList& arguments)
{
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions(demoOptions());
    parser.process(arguments);
    InputController input;
    DsuServer dsu;
    dsu.setInput(&input);
    dsu.setPort(quint16(parser.value("dsu-port").toInt()));
    dsu.setEnabled(true);
    out() << dsu.status() << "\nSending fake input: the left stick circles and the buttons cycle."
          << Qt::endl;
    if (dsu.status().startsWith("Could not"))
        return Failed;
    QObject::connect(&input, &InputController::rumbleRequested, &app,
                     [](int strength) { out() << "Rumble " << strength << Qt::endl; });
    SetConsoleCtrlHandler(onInterrupt, TRUE);
    quint32 sequence = 1;
    QElapsedTimer clock;
    clock.start();
    QTimer feed;
    feed.setInterval(5);
    QObject::connect(&feed, &QTimer::timeout, &app, [&] {
        const double t = clock.elapsed() / 1000.0;
        quint16 sticks[4];
        for (int i = 0; i < 4; ++i)
        {
            const double angle = t * 2.0 + (i % 2) * Pi / 2;
            sticks[i] = quint16(
                std::lround(gamepad::StickCentre + 1000 * (i < 2 ? std::cos(angle) : 0)));
        }
        input.report(sequence++,
                     InputController::makeReport(gamepad::PadA >> (int(t) % 4), sticks));
    });
    feed.start();
    QTimer status;
    status.setInterval(2000);
    QObject::connect(&status, &QTimer::timeout, &app, [&] { out() << dsu.status() << Qt::endl; });
    status.start();
    return app.exec();
}

int runPair(QGuiApplication& app, const QStringList& arguments)
{
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions(pairOptions());
    parser.process(arguments);
    const bool json = parser.isSet("json");

    StreamController stream;
    const int antenna = chosenAntenna(parser);
    if (antenna < 0)
        return Usage;
    if (const int code = openBridge(stream, parser, json); code != Ok)
        return code;
    SetConsoleCtrlHandler(onInterrupt, TRUE);
    int result = Failed;
    int waitedMs = 0, shownPairing = -1, shownAntenna = -1;
    bool asked = false, sawCode = false;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &app, [&] {
        waitedMs += 50;
        if (!asked && stream.connected())
        {
            asked = true;
            stream.forgetPairing();
            // Not before: a restart for the antenna would swallow the pairing request.
            stream.selectAntenna(antenna);
            emitEvent(json, "pair",
                      "The bridge is restarting into pairing (Ctrl+C to stop waiting)");
        } else if (!asked && waitedMs >= 5000)
        {
            err() << "Could not open the bridge's port" << Qt::endl;
            app.quit();
        }
        if (!asked)
            return;
        reportPairing(stream, json, shownPairing);
        if (parser.isSet("antenna"))
            reportAntenna(stream, json, shownAntenna);
        sawCode = sawCode || shownPairing >= 0;
        if (sawCode && stream.ready())
        {
            emitEvent(json, "paired", "GamePad paired");
            result = Ok;
            app.quit();
        }
    });
    poll.start(50);
    app.exec();
    return result;
}
} // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(app::config::APP_NAME);
    QGuiApplication::setApplicationVersion(app::config::APP_VERSION);
    QGuiApplication::setOrganizationName(app::config::APP_NAME);
    QStringList arguments = app.arguments();
    if (arguments.contains("--background"))
        FreeConsole();
    if (arguments.size() < 2 || arguments[1] == "help" || arguments[1] == "--help" ||
        arguments[1] == "-h")
    {
        usage();
        return arguments.size() < 2 ? Usage : Ok;
    }
    if (arguments[1] == "--version" || arguments[1] == "version")
    {
        out() << "toffee-cli " << Version << Qt::endl;
        return Ok;
    }
    const QString command = arguments[1];
    arguments.removeAt(1);
    const bool json = arguments.contains("--json");
    if (command == "ports")
        return listPorts(json);
    if (command == "sources")
        return listSources(json);
    if (command == "profiles")
        return arguments.value(1) == "save" ? saveProfileCommand(arguments)
                                            : listProfiles(arguments);
    if (command == "autostart")
        return runAutostart(arguments);
    if (command == "stream" || command == "input")
        return applyProfile(arguments, sessionOptions(command == "stream"))
                   ? runSession(app, arguments, command)
                   : Usage;
    if (command == "pair")
        return applyProfile(arguments, pairOptions()) ? runPair(app, arguments) : Usage;
    if (command == "dsu")
    {
        if (arguments.contains("--simulate"))
            return applyProfile(arguments, demoOptions()) ? runDsuDemo(app, arguments) : Usage;
        if (!applyProfile(arguments, sessionOptions(false)))
            return Usage;
        arguments.append("--dsu");
        return runSession(app, arguments, "dsu");
    }
    err() << "Unknown command \"" << command << "\".\n" << Qt::endl;
    usage();
    return Usage;
}
