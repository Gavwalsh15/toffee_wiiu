#pragma once
#include <QString>

// A per-user Run key entry that starts toffee-cli at login.
namespace cli {
constexpr auto RunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto RunValue = "Toffee CLI";

// The command line the Run key holds. `profile` and `config` may be empty.
QString autostartCommand(const QString& exe, const QString& command, const QString& profile,
                         const QString& config);

bool installAutostart(const QString& commandLine, QString& error, const QString& key = RunKey);
bool removeAutostart(QString& error, const QString& key = RunKey);
// The installed command line, or an empty string.
QString installedAutostart(const QString& key = RunKey);
} // namespace cli
