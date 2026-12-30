#include "commands.h"
#include "common/wire_limits.h"
#include <QCoreApplication>
#include <QMetaObject>
#include <QStringList>
#include <iostream>
#include <string>
#include <thread>

namespace cli {
Command parseCommand(const QString& line)
{
    const QStringList words = line.simplified().split(' ', Qt::SkipEmptyParts);
    Command command;
    if (words.isEmpty())
        return command;
    const QString value = words.size() == 2 ? words[1] : QString();
    if (words[0] == "brightness")
    {
        const int level = value.toInt(); // 0 if it is no number
        if (level < int(GAMEPAD_BRIGHTNESS_MIN) || level > int(GAMEPAD_BRIGHTNESS_MAX))
            command.error = "brightness takes a level from 1 to 5";
        else
            command.brightness = level;
    } else if (words[0] == "rumble")
    {
        if (value == "on" || value == "off")
            command.rumble = value == "on";
        else
            command.error = "rumble takes on or off";
    } else
        command.error = "Unknown command \"" + words[0] + "\"";
    return command;
}

// Outlives the reader: its thread may still wait for a line then. Only the application's thread
// touches `take`.
struct CommandReader::Shared {
    std::function<void(const QString&)> take;
};

CommandReader::CommandReader(std::function<void(const QString&)> take)
    : shared_(std::make_shared<Shared>(Shared{std::move(take)}))
{
    std::thread([shared = shared_] {
        std::string line;
        while (std::getline(std::cin, line))
        {
            auto* app = QCoreApplication::instance();
            if (!app)
                return;
            QMetaObject::invokeMethod(
                app,
                [shared, text = QString::fromUtf8(line)] {
                    if (shared->take)
                        shared->take(text);
                },
                Qt::QueuedConnection);
        }
    }).detach();
}

CommandReader::~CommandReader() { shared_->take = nullptr; }
} // namespace cli
