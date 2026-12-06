#include "profile.h"
#include <QFile>
#include <QStandardPaths>

namespace cli {
namespace {
constexpr auto DefaultSection = "default";

// The value of `--name value` or `--name=value`, the last time it appears.
QString argumentValue(const QStringList& arguments, const QString& name)
{
    QString found;
    for (int i = 1; i < arguments.size(); ++i)
    {
        const QString& argument = arguments[i];
        if (argument == "--" + name && i + 1 < arguments.size())
            found = arguments[++i];
        else if (argument.startsWith("--" + name + "="))
            found = argument.mid(name.size() + 3);
    }
    return found;
}

bool flagValue(const QString& value, bool& on)
{
    static const QStringList yes = {"true", "yes", "on", "1"}, no = {"false", "no", "off", "0"};
    const QString lower = value.toLower();
    if (yes.contains(lower))
        on = true;
    else if (no.contains(lower))
        on = false;
    else
        return false;
    return true;
}
} // namespace

ConfigFile parseConfig(const QString& text)
{
    ConfigFile config;
    QString section = DefaultSection;
    int number = 0;
    for (const QString& raw : text.split('\n'))
    {
        ++number;
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        if (line.startsWith('['))
        {
            if (!line.endsWith(']') || line.size() < 3)
            {
                config.error = QString("line %1: a section looks like [name]").arg(number);
                return config;
            }
            section = line.mid(1, line.size() - 2).trimmed().toLower();
            if (!config.names.contains(section))
                config.names.append(section);
            continue;
        }
        const int equals = line.indexOf('=');
        if (equals <= 0)
        {
            config.error = QString("line %1: expected option = value").arg(number);
            return config;
        }
        QString key = line.left(equals).trimmed().toLower();
        while (key.startsWith('-'))
            key.remove(0, 1);
        QString value = line.mid(equals + 1).trimmed();
        if (value.size() >= 2 && value.startsWith('"') && value.endsWith('"'))
            value = value.mid(1, value.size() - 2);
        if (!config.names.contains(section))
            config.names.append(section);
        config.sections[section].append({key, value, number});
    }
    return config;
}

QString defaultConfigPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/config.ini";
}

QString configPath(const QStringList& arguments)
{
    const QString given = argumentValue(arguments, "config");
    return given.isEmpty() ? defaultConfigPath() : given;
}

bool expandProfile(QStringList& arguments, const QList<QCommandLineOption>& valid,
                   const QSet<QString>& others, QString& error)
{
    const QString wanted = argumentValue(arguments, "profile").trimmed().toLower();
    const bool explicitFile = !argumentValue(arguments, "config").isEmpty();
    const QString path = configPath(arguments);

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        // No file is fine until the user asks for something from it.
        if (!wanted.isEmpty() || explicitFile)
        {
            error = QString("Cannot read the config file %1").arg(path);
            return false;
        }
        return true;
    }
    const ConfigFile config = parseConfig(QString::fromUtf8(file.readAll()));
    if (!config.error.isEmpty())
    {
        error = QString("%1, %2").arg(path, config.error);
        return false;
    }
    if (!wanted.isEmpty() && wanted != DefaultSection && !config.sections.contains(wanted))
    {
        error = QString("%1 has no profile \"%2\" (it has: %3)")
                    .arg(path, wanted, config.names.join(", "));
        return false;
    }

    QStringList added;
    for (const QString& name : {QString(DefaultSection), wanted})
    {
        for (const Entry& entry : config.sections.value(name))
        {
            const QString where = QString("%1, line %2").arg(path).arg(entry.line);
            if (entry.key == "profile" || entry.key == "config")
            {
                error = QString("%1: \"%2\" cannot be set in the file").arg(where, entry.key);
                return false;
            }
            const QCommandLineOption* option = nullptr;
            for (const auto& candidate : valid)
                if (candidate.names().contains(entry.key))
                    option = &candidate;
            if (!option)
            {
                if (others.contains(entry.key))
                    continue; // meant for another command
                error = QString("%1: unknown option \"%2\"").arg(where, entry.key);
                return false;
            }
            const QString flag = "--" + option->names().constFirst();
            if (!option->valueName().isEmpty())
            {
                added << flag + "=" + entry.value;
                continue;
            }
            bool on = false;
            if (!flagValue(entry.value, on))
            {
                error = QString("%1: \"%2\" is on or off, not \"%3\"")
                            .arg(where, entry.key, entry.value);
                return false;
            }
            if (on)
                added << flag;
        }
        if (wanted.isEmpty() || wanted == DefaultSection)
            break;
    }
    for (int i = 0; i < added.size(); ++i)
        arguments.insert(1 + i, added[i]);
    return true;
}
} // namespace cli
