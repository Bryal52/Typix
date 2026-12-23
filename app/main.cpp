#include "App.h"
#include "Donate.h"
#include "Picker.h"
#include "Config.h"
#include "Lang.h"
#include "Lockdown.h"
#include "Platform.h"
#include "Renderer.h"

#include <QApplication>
#include <QWidget>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QLockFile>
#include <QTextStream>

#include <cstdio>

namespace {

QByteArray languageFile(const QString& code)
{
    QFile f(QStringLiteral(":/lang/%1.json").arg(code));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The language from default.yml, otherwise the system one (Russian or English).
void chooseLanguage(const QString& root)
{
    QString code = QLocale::system().language() == QLocale::Russian ? QStringLiteral("ru") : QStringLiteral("en");
    typix::loadLanguage(languageFile(code));
    const QString wanted = typix::loadSettings(root).language;
    if (!wanted.isEmpty() && wanted != code && !languageFile(wanted).isEmpty())
        typix::loadLanguage(languageFile(wanted));
}

// ~/Library/Logs/Typix.log: what happened, never what was typed. Starts over above 1 MB.
void logToFile(QtMsgType type, const QMessageLogContext&, const QString& message)
{
#ifdef Q_OS_WIN
    static QFile file(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + QStringLiteral("/Typix/typix.log"));
#else
    static QFile file(QDir::homePath() + QStringLiteral("/Library/Logs/Typix.log"));
#endif
    if (!file.isOpen()) {
        QDir().mkpath(QFileInfo(file).path());
        const bool big = file.size() > 1024 * 1024;
        if (!file.open(QIODevice::WriteOnly | (big ? QIODevice::Truncate : QIODevice::Append)))
            return;
        // Only the person can read it: it names the triggers that were used.
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    }
    const char* level = type == QtInfoMsg ? "info" : type == QtDebugMsg ? "debug" : type == QtWarningMsg ? "warn" : "error";
    file.write(QStringLiteral("%1 %2 %3\n").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                               QLatin1String(level), message).toUtf8());
    file.flush();
    std::fprintf(stderr, "%s\n", qUtf8Printable(message));
}

// Answers for the command line: no clipboard, the first option of every choice.
class CliHost : public typix::RenderHost {
public:
    QString clipboardText() override { return QString(); }
    std::optional<int> choose(const QString& title, const QStringList& labels) override
    {
        std::fprintf(stderr, "[choice %s: %s]\n", qUtf8Printable(title), qUtf8Printable(labels.value(0)));
        return labels.isEmpty() ? std::nullopt : std::optional<int>(0);
    }
};

int runCli(const QStringList& args, const QString& root)
{
    QTextStream out(stdout);
    const typix::Config config = typix::loadConfig(root);
    for (const QString& e : config.errors)
        std::fprintf(stderr, "error: %s\n", qUtf8Printable(e));
    for (const QString& w : config.warnings)
        std::fprintf(stderr, "warning: %s\n", qUtf8Printable(w));

    if (args.contains(QStringLiteral("--check"))) {
        out << "config: " << config.root << "\nsnippets: " << config.matches.size()
            << "\nglobal variables: " << config.globals.size() << "\nerrors: " << config.errors.size() << "\n";
        return config.errors.isEmpty() ? 0 : 1;
    }
    if (args.contains(QStringLiteral("--list"))) {
        for (const typix::Match& m : config.matches)
            out << (m.triggers.isEmpty() ? QStringLiteral("regex:") + m.regex : m.triggers.join(QStringLiteral(", ")))
                << "\n";
        return 0;
    }
    const int at = args.indexOf(QStringLiteral("--render"));
    if (at >= 0 && at + 1 < args.size()) {
        const QString trigger = args.at(at + 1);
        CliHost host;
        typix::Renderer renderer(config, host);
        int found = 0;
        for (const typix::Match& m : config.matches) {
            if (!m.triggers.contains(trigger))
                continue;
            const typix::Rendered r = renderer.render(m, trigger);
            out << "----- " << trigger << " #" << ++found << " -----\n" << r.text << "\n";
        }
        out.flush();
        for (const QString& w : std::as_const(renderer.warnings))
            std::fprintf(stderr, "warning: %s\n", qUtf8Printable(w));
        return found ? 0 : 1;
    }
    std::fprintf(stderr, "Typix [--config DIR] [--check | --list | --render TRIGGER]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    // Before anything else, the config included: from here on nothing gets out of this computer.
    const typix::platform::Lockdown lockdown = typix::platform::lockNetwork();
    typix::Renderer::setCommandsOff(lockdown == typix::platform::Lockdown::Failed);

    QStringList args;
    for (int i = 1; i < argc; ++i)
        args.append(QString::fromLocal8Bit(argv[i]));
    const int configAt = args.indexOf(QStringLiteral("--config"));
    if (configAt >= 0 && configAt + 1 < args.size())
        qputenv("TYPIX_HOME", QDir(args.at(configAt + 1)).absolutePath().toLocal8Bit());
    const bool cli = args.contains(QStringLiteral("--check")) || args.contains(QStringLiteral("--list"))
                     || args.contains(QStringLiteral("--render"));
    const QString root = typix::defaultRoot();

    // --security-check out.txt: is the network refused, and do the permissions work next to that.
    // Listens to nothing and types nothing.
    const int securityAt = args.indexOf(QStringLiteral("--security-check"));
    if (securityAt >= 0 && securityAt + 1 < args.size()) {
        QFile out(args.at(securityAt + 1));
        if (!out.open(QIODevice::WriteOnly))
            return 1;
        const auto yes = [](bool b) { return b ? "yes" : "no"; };
        out.write(QStringLiteral("network refused: %1\naccessibility: %2\ncan send keys: %3\n")
                      .arg(QLatin1String(yes(typix::platform::networkRefused())),
                           QLatin1String(yes(typix::platform::accessibilityTrusted(false))),
                           QLatin1String(yes(typix::platform::canSendKeys()))).toUtf8());
        return 0;
    }

    if (cli) {
        QCoreApplication app(argc, argv);
        chooseLanguage(root);
        return runCli(args, root);
    }

    // Qt on macOS makes the whole application active when it raises a window. The list must not: the
    // window being typed into would lose its focus and turn pale behind it.
    qputenv("QT_MAC_SET_RAISE_PROCESS", "0");
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Typix"));
    QApplication::setApplicationVersion(QStringLiteral(TYPIX_VERSION));
    QApplication::setQuitOnLastWindowClosed(false);

    chooseLanguage(root);
    const int snapAt = args.indexOf(QStringLiteral("--snapshot-picker"));
    if (snapAt >= 0 && snapAt + 1 < args.size()) {
        // --snapshot-picker out.png [trigger | ?filter]: the choice for one trigger, or the search.
        const typix::Config config = typix::loadConfig(root);
        CliHost host;
        typix::Renderer renderer(config, host);
        const QString extra = snapAt + 2 < args.size() ? args.at(snapAt + 2) : QString();
        const bool search = extra.isEmpty() || extra.startsWith(QLatin1Char('?'));
        QList<typix::Picker::Item> items;
        for (const typix::Match& m : config.matches) {
            if (!search && !m.triggers.contains(extra))
                continue;
            items.append({m.label.isEmpty() ? renderer.preview(m) : m.label,
                          search ? m.triggers.join(QStringLiteral("  ")) : extra, m.replace});
        }
        return typix::Picker::snapshot(typix::tr(search ? "picker.search" : "picker.choose"), items,
                                       search ? extra.mid(1) : QString())
                       .save(args.at(snapAt + 1))
                   ? 0
                   : 1;
    }

    const int donateAt = args.indexOf(QStringLiteral("--snapshot-donate"));
    if (donateAt >= 0 && donateAt + 1 < args.size()) {
        typix::showDonateWindow();
        QWidget* w = QApplication::activeWindow() ? QApplication::activeWindow() : QApplication::topLevelWidgets().value(0);
        return w && w->grab().save(args.at(donateAt + 1)) ? 0 : 1;
    }

    // One copy at a time: a second start (Finder, login) just leaves.
    QLockFile lock(QDir::tempPath() + QStringLiteral("/com.umid.typix.lock"));
    if (!lock.tryLock(100))
        return 0;

    qInstallMessageHandler(logToFile);
    if (lockdown == typix::platform::Lockdown::On)
        qInfo("network: refused by the system");
    else if (lockdown == typix::platform::Lockdown::Failed)
        qWarning("network: the ban could not be switched on, shell and script variables are off");
    typix::App typixApp;
    typixApp.start();
    return app.exec();
}
