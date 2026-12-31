#include "check.h"
#include "cli/autostart.h"
#include "cli/profile.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

namespace {
const QList<cli::Entry> TvEntries = {{"display", "1", 0}, {"no-audio", "true", 0}};

QStringList values(const cli::ConfigFile& config, const QString& section)
{
    QStringList out;
    for (const auto& entry : config.sections.value(section))
        out << entry.key + "=" + entry.value;
    return out;
}

void newFile()
{
    const auto config = cli::parseConfig(cli::withProfile("", "tv", TvEntries));
    CHECK(config.error.isEmpty());
    CHECK(config.names == QStringList{"tv"});
    CHECK(values(config, "tv") == QStringList({"display=1", "no-audio=true"}));
}

void replacesOnlyItsSection()
{
    const QString before =
        "# mine\n[default]\nbrightness = 4\n\n[tv]\ndisplay = 0\n\n[cemu]\ndsu = true\n";
    const auto config = cli::parseConfig(cli::withProfile(before, "tv", TvEntries));
    CHECK(config.error.isEmpty());
    CHECK(values(config, "tv") == QStringList({"display=1", "no-audio=true"}));
    CHECK(values(config, "default") == QStringList({"brightness=4"}));
    CHECK(values(config, "cemu") == QStringList({"dsu=true"}));
    CHECK(cli::withProfile(before, "tv", TvEntries).startsWith("# mine\n"));
}

void replacesTheLastSection()
{
    const auto config =
        cli::parseConfig(cli::withProfile("[a]\nx = 1\n[tv]\ndisplay = 0\n", "tv", TvEntries));
    CHECK(values(config, "a") == QStringList({"x=1"}));
    CHECK(values(config, "tv") == QStringList({"display=1", "no-audio=true"}));
}

void defaultReplacesLeadingOptions()
{
    const QString before = "brightness = 2\n[tv]\ndisplay = 0\n";
    const auto config =
        cli::parseConfig(cli::withProfile(before, "default", {{"brightness", "5", 0}}));
    CHECK(values(config, "default") == QStringList({"brightness=5"}));
    CHECK(values(config, "tv") == QStringList({"display=0"}));
}

void quotesValuesWithSpaces()
{
    const auto text = cli::withProfile("", "cemu", {{"window", "Cemu 2.0", 0}});
    CHECK(text.contains("window = \"Cemu 2.0\""));
    CHECK(values(cli::parseConfig(text), "cemu") == QStringList({"window=Cemu 2.0"}));
}

void savesToDisk()
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const QString path = directory.filePath("sub/config.ini");
    QString error;
    CHECK(cli::saveProfile(path, "tv", TvEntries, error));
    CHECK(cli::saveProfile(path, "cemu", {{"dsu", "true", 0}}, error));
    CHECK(cli::saveProfile(path, "tv", {{"display", "2", 0}}, error));
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    const auto config = cli::parseConfig(QString::fromUtf8(file.readAll()));
    CHECK(config.names == QStringList({"cemu", "tv"}));
    CHECK(values(config, "tv") == QStringList({"display=2"}));
}

QStringList expanded(const QString& config, const QStringList& typed)
{
    QTemporaryDir directory;
    const QString path = directory.filePath("config.ini");
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly));
    file.write(config.toUtf8());
    file.close();
    QStringList arguments = QStringList{"toffee-cli", "--config=" + path} + typed;
    QString error;
    const QList<QCommandLineOption> valid = {
        {"config", "", "file"}, {"profile", "", "name"}, {"display", "", "n"},
        {"window", "", "title"}, {"brightness", "", "level"}, {"no-audio", ""}};
    CHECK(cli::expandProfile(arguments, valid, {}, error));
    CHECK(error.isEmpty());
    arguments.removeAt(arguments.indexOf("--config=" + path));
    return arguments.mid(1);
}

void laterSourceReplacesTheOtherKind()
{
    const QString config = "[default]\ndisplay = 1\n[cemu]\nwindow = Cemu\n";
    CHECK(expanded(config, {}) == QStringList({"--display=1"}));
    CHECK(expanded(config, {"--window", "X"}) == QStringList({"--window", "X"}));
    CHECK(expanded(config, {"--profile=cemu"}) == QStringList({"--window=Cemu", "--profile=cemu"}));
    CHECK(expanded(config, {"--profile=cemu", "--display=0"}) ==
          QStringList({"--profile=cemu", "--display=0"}));
}

void sourcesOfOneSectionStillClash()
{
    CHECK(expanded("[default]\ndisplay = 1\nwindow = X\n", {}) ==
          QStringList({"--display=1", "--window=X"}));
}

void profileTurnsAnOptionOff()
{
    const QString config = "[default]\nno-audio = true\nbrightness = 2\n[tv]\nno-audio = off\n";
    CHECK(expanded(config, {}) == QStringList({"--no-audio", "--brightness=2"}));
    CHECK(expanded(config, {"--profile=tv"}) == QStringList({"--brightness=2", "--profile=tv"}));
}

void autostartLine()
{
    CHECK(cli::autostartCommand("C:\\Toffee\\toffee-cli.exe", "stream", "tv", "") ==
          "\"C:\\Toffee\\toffee-cli.exe\" stream --profile \"tv\" --keep-going --background");
    CHECK(cli::autostartCommand("a.exe", "dsu", "", "c.ini") ==
          "\"a.exe\" dsu --config \"c.ini\" --keep-going --background");
}

void autostartRegistry()
{
    const QString key = "HKEY_CURRENT_USER\\Software\\ToffeeTest";
    QString error;
    CHECK(cli::installedAutostart(key).isEmpty());
    CHECK(cli::installAutostart("\"a.exe\" stream", error, key));
    CHECK(cli::installedAutostart(key) == "\"a.exe\" stream");
    CHECK(cli::installAutostart("\"b.exe\" stream", error, key));
    CHECK(cli::installedAutostart(key) == "\"b.exe\" stream");
    CHECK(cli::removeAutostart(error, key));
    CHECK(cli::installedAutostart(key).isEmpty());
}
} // namespace

int main()
{
    newFile();
    replacesOnlyItsSection();
    replacesTheLastSection();
    defaultReplacesLeadingOptions();
    quotesValuesWithSpaces();
    savesToDisk();
    laterSourceReplacesTheOtherKind();
    sourcesOfOneSectionStillClash();
    profileTurnsAnOptionOff();
    autostartLine();
    autostartRegistry();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all profile tests passed");
    return 0;
}
