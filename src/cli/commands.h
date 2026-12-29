#pragma once
#include <QString>
#include <functional>
#include <memory>

// What a program that started toffee-cli can ask of it while it streams: one command per line on
// stdin, such as `brightness 4`.
namespace cli {
struct Command {
    int brightness = 0; // 1 to 5, or 0 for none
    QString error;
};
Command parseCommand(const QString& line);

// Hands each line of stdin on, in the thread of the application, until stdin or the reader ends.
class CommandReader {
public:
    explicit CommandReader(std::function<void(const QString&)> take);
    ~CommandReader();
    CommandReader(const CommandReader&) = delete;
    CommandReader& operator=(const CommandReader&) = delete;

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};
} // namespace cli
