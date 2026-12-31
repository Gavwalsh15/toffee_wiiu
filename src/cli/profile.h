#pragma once
#include <QCommandLineOption>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

// Profiles let toffee-cli read its options from a config file instead of the command line. The file
// is plain INI: each [section] is a profile and each `option = value` line is a command-line option
// without its leading dashes. A [default] section (or lines before any section) is applied every time.
namespace cli {
struct Entry {
    QString key, value;
    int line = 0;
};
struct ConfigFile {
    // Section name (lower case) to its entries, in file order. Names keeps the order sections appeared.
    QHash<QString, QList<Entry>> sections;
    QStringList names;
    QString error;
};

ConfigFile parseConfig(const QString& text);
// `existing` with the section `name` replaced by `entries`, which go at the end. The rest of the
// text stays as it was.
QString withProfile(const QString& existing, const QString& name, const QList<Entry>& entries);
bool saveProfile(const QString& path, const QString& name, const QList<Entry>& entries,
                 QString& error);
// config.ini in Toffee's data folder, beside the session logs.
QString defaultConfigPath();
// The file `--config` names, or the default.
QString configPath(const QStringList& arguments);

// Turns the --profile and --config in `arguments` into the options they stand for, placed before
// the other arguments so anything typed on the command line wins. `valid` is what the command takes;
// `others` are the options other commands take, which a shared profile may contain and are skipped
// here. Returns false with `error` set when the file or a profile cannot be used.
bool expandProfile(QStringList& arguments, const QList<QCommandLineOption>& valid,
                   const QSet<QString>& others, QString& error);
} // namespace cli
