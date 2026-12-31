#include "autostart.h"
#include <QSettings>

namespace cli {
namespace {
QString quoted(const QString& text) { return "\"" + text + "\""; }
} // namespace

QString autostartCommand(const QString& exe, const QString& command, const QString& profile,
                         const QString& config)
{
    QString line = quoted(exe) + " " + command;
    if (!profile.isEmpty())
        line += " --profile " + quoted(profile);
    if (!config.isEmpty())
        line += " --config " + quoted(config);
    return line + " --keep-going --background";
}

bool installAutostart(const QString& commandLine, QString& error, const QString& key)
{
    QSettings settings(key, QSettings::NativeFormat);
    settings.setValue(RunValue, commandLine);
    settings.sync();
    if (settings.status() != QSettings::NoError)
    {
        error = "Could not write the Run key " + key;
        return false;
    }
    return true;
}

bool removeAutostart(QString& error, const QString& key)
{
    QSettings settings(key, QSettings::NativeFormat);
    settings.remove(RunValue);
    settings.sync();
    if (settings.status() != QSettings::NoError)
    {
        error = "Could not change the Run key " + key;
        return false;
    }
    return true;
}

QString installedAutostart(const QString& key)
{
    QSettings settings(key, QSettings::NativeFormat);
    return settings.value(RunValue).toString();
}
} // namespace cli
