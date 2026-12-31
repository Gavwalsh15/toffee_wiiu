#include "profile.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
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

QString withProfile(const QString& existing, const QString& name, const QList<Entry>& entries)
{
    const bool isDefault = name == DefaultSection;
    QStringList kept;
    bool inTarget = false, implicitTarget = isDefault, sawHeader = false;
    for (QString line : existing.split('\n'))
    {
        if (line.endsWith('\r'))
            line.chop(1);
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith('[') && trimmed.endsWith(']'))
        {
            sawHeader = true;
            implicitTarget = false;
            inTarget = trimmed.mid(1, trimmed.size() - 2).trimmed().toLower() == name;
            if (inTarget)
                continue;
        } else if (inTarget)
            continue;
        else if (implicitTarget && !sawHeader && trimmed.contains('=') &&
                 !trimmed.startsWith('#') && !trimmed.startsWith(';'))
            continue;
        kept << line;
    }
    while (!kept.isEmpty() && kept.last().trimmed().isEmpty())
        kept.removeLast();

    QString text = kept.join('\n');
    if (!text.isEmpty())
        text += "\n\n";
    text += "[" + name + "]\n";
    for (const Entry& entry : entries)
    {
        const bool quote = entry.value.contains(' ');
        text += entry.key + " = " + (quote ? "\"" + entry.value + "\"" : entry.value) + "\n";
    }
    return text;
}

bool saveProfile(const QString& path, const QString& name, const QList<Entry>& entries,
                 QString& error)
{
    QString existing;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        existing = QString::fromUtf8(file.readAll());
        file.close();
    }
    const QString text = withProfile(existing, name, entries);
    const ConfigFile check = parseConfig(text);
    if (!check.error.isEmpty())
    {
        error = QString("%1, %2").arg(path, check.error);
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text) || out.write(text.toUtf8()) < 0 ||
        !out.commit())
    {
        error = "Cannot write the config file " + path;
        return false;
    }
    return true;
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

// --display and --window choose the same thing.
static bool choosesSource(const QString& argument)
{
    return argument.startsWith("--display=") || argument.startsWith("--window=");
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
        QStringList layer;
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
                layer << flag + "=" + entry.value;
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
                layer << flag;
            else
                added.removeAll(flag);
        }
        if (std::any_of(layer.cbegin(), layer.cend(), choosesSource))
            added.removeIf(choosesSource);
        added << layer;
        if (wanted.isEmpty() || wanted == DefaultSection)
            break;
    }
    if (!argumentValue(arguments, "display").isEmpty() ||
        !argumentValue(arguments, "window").isEmpty())
        added.removeIf(choosesSource);
    for (int i = 0; i < added.size(); ++i)
        arguments.insert(1 + i, added[i]);
    return true;
}
} // namespace cli
