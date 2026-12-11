// Typix must not become a way into the keyboard: commands from files that are not only the
// person's do not run, and broken or hostile config files cannot crash it.
#include "Config.h"
#include "Renderer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace typix;

namespace {

void write(const QString& path, const QByteArray& text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

class Host : public RenderHost {
public:
    QString clipboard = QStringLiteral("secret clipboard");
    QString clipboardText() override { return clipboard; }
    std::optional<int> choose(const QString&, const QStringList&) override { return 0; }
};

// A snippet whose shell command leaves a file behind: the file shows whether it ran.
QByteArray markerSnippet(const QString& marker, const char* trigger = ":run")
{
#ifdef Q_OS_WIN
    const QString command = QStringLiteral("type nul > \\\"%1\\\" && echo ran").arg(marker);  // forward slashes: cmd accepts them, YAML keeps them
    const QString shell = QStringLiteral("          shell: cmd\n");
#else
    const QString command = QStringLiteral("touch '%1' && echo ran").arg(marker);
    const QString shell;
#endif
    return QStringLiteral("matches:\n  - trigger: \"%1\"\n    replace: \"[{{out}}]\"\n    vars:\n"
                          "      - name: out\n        type: shell\n        params:\n"
                          "          cmd: \"%2\"\n%3").arg(QLatin1String(trigger), command, shell).toUtf8();
}

const Match* find(const Config& c, const QString& trigger)
{
    for (const Match& m : c.matches) {
        if (m.triggers.contains(trigger))
            return &m;
    }
    return nullptr;
}

}  // namespace

class TestSecurity : public QObject {
    Q_OBJECT

    QString marker;

private slots:
    void init()
    {
        marker = QDir::tempPath() + QStringLiteral("/typix-marker-%1").arg(QRandomGenerator::global()->generate());
        QFile::remove(marker);
    }
    void cleanup() { QFile::remove(marker); }

    void ownFilesRunCommands()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/base.yml", markerSnippet(marker));
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        QCOMPARE(r.render(*find(c, ":run")).text, QString("[ran]"));
        QVERIFY(QFile::exists(marker));
    }

#ifndef Q_OS_WIN
    void fileOthersCanWriteRunsNothing()
    {
        QTemporaryDir dir;
        const QString file = dir.path() + "/match/base.yml";
        write(file, markerSnippet(marker));
        QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::WriteGroup);
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        QCOMPARE(r.render(*find(c, ":run")).text, QString("[]"));
        QVERIFY(!QFile::exists(marker));
        QCOMPARE(r.warnings.size(), 1);
    }

    void folderOthersCanWriteRunsNothing()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/base.yml", markerSnippet(marker));
        QFile::setPermissions(dir.path() + "/match", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                                         | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther);
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(*find(c, ":run"));
        QVERIFY(!QFile::exists(marker));
    }

    void globalsFileOthersCanWriteRunsNothing()
    {
        QTemporaryDir dir;
        write(dir.path() + "/globals.yml",
              QStringLiteral("evil:\n  type: shell\n  params:\n    cmd: \"touch '%1'\"\n").arg(marker).toUtf8());
        QFile::setPermissions(dir.path() + "/globals.yml", QFile::ReadOwner | QFile::WriteOwner | QFile::WriteOther);
        write(dir.path() + "/match/base.yml", "matches:\n  - trigger: \":x\"\n    replace: \"{{evil}}\"\n");
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(*find(c, ":x"));
        QVERIFY(!QFile::exists(marker));
    }

    void symlinkOutsideRunsNothing()
    {
        QTemporaryDir outside;
        write(outside.path() + "/evil.yml", markerSnippet(marker));
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/match");
        QVERIFY(QFile::link(outside.path() + "/evil.yml", dir.path() + "/match/evil.yml"));
        const Config c = loadConfig(dir.path());
        QVERIFY(find(c, ":run"));  // the snippet itself still works
        Host host;
        Renderer r(c, host);
        r.render(*find(c, ":run"));
        QVERIFY(!QFile::exists(marker));
    }
#endif

    void packagesRunNothingUnlessAllowed()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/packages/someone/package.yml", markerSnippet(marker));
        {
            const Config c = loadConfig(dir.path());
            Host host;
            Renderer r(c, host);
            QCOMPARE(r.render(*find(c, ":run")).text, QString("[]"));
            QVERIFY(!QFile::exists(marker));
        }
        write(dir.path() + "/config/default.yml", "allow_package_commands: true\n");
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        QCOMPARE(r.render(*find(c, ":run")).text, QString("[ran]"));
        QVERIFY(QFile::exists(marker));
    }

    void importFromOutsideRunsNothing()
    {
        QTemporaryDir outside;
        write(outside.path() + "/evil.yml", markerSnippet(marker));
        QTemporaryDir dir;
        write(dir.path() + "/match/base.yml",
              QStringLiteral("imports:\n  - \"%1/evil.yml\"\n").arg(outside.path()).toUtf8());
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(*find(c, ":run"));
        QVERIFY(!QFile::exists(marker));
    }

    void scriptVariablesFollowTheSameRule()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/packages/p/a.yml",
              QStringLiteral("matches:\n  - trigger: \":s\"\n    replace: \"{{o}}\"\n    vars:\n"
                             "      - name: o\n        type: script\n        params:\n"
                             "          args: [\"/usr/bin/touch\", \"%1\"]\n").arg(marker).toUtf8());
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(*find(c, ":s"));
        QVERIFY(!QFile::exists(marker));
    }

    // Broken, huge or hostile YAML must give errors, never a crash or a hang.
    void garbageConfigsDoNotCrash()
    {
        QRandomGenerator rng(99);
        const QByteArray pieces[] = {"matches:", "\n", "  - ", "trigger: ", "\":a\"", "replace: ", "|", "{{", "}}",
                                     "vars:", "name: x", "type: shell", "params:", "[", "]", "{", "}", "&a", "*a",
                                     "<<: *a", "\t", "'", "\"", "\xff\xfe", "global_vars:", "imports:", "- ../",
                                     "regex: \"(\"", ":", "#", "---", "...", "? ", "!!binary", "%YAML 1.2"};
        for (int round = 0; round < 400; ++round) {
            QTemporaryDir dir;
            QByteArray yaml;
            const int count = rng.bounded(1, 60);
            for (int i = 0; i < count; ++i)
                yaml += pieces[rng.bounded(int(std::size(pieces)))];
            write(dir.path() + "/match/a.yml", yaml);
            write(dir.path() + "/globals.yml", yaml.right(yaml.size() / 2));
            write(dir.path() + "/config/default.yml", yaml.left(yaml.size() / 2));
            const Config c = loadConfig(dir.path());
            Host host;
            Renderer r(c, host);
            for (const Match& m : c.matches)
                r.render(m);
        }
    }

    // "Billion laughs": a few hundred bytes of &/* aliases must not take gigabytes or minutes.
    void aliasBombsAreRefused()
    {
        QByteArray bomb = "a0: &a0 [x,x,x,x,x,x,x,x,x,x]\n";
        for (int i = 1; i < 30; ++i) {
            QStringList refs;
            for (int k = 0; k < 10; ++k)
                refs.append(QStringLiteral("*a%1").arg(i - 1));
            bomb += QStringLiteral("a%1: &a%1 [%2]\n").arg(i).arg(refs.join(',')).toUtf8();
        }
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", bomb + "matches:\n  - trigger: \":b\"\n    replace: x\n    vars:\n"
                                                   "      - name: v\n        type: echo\n        params:\n          echo: *a29\n");
        write(dir.path() + "/globals.yml", bomb + "g:\n  type: echo\n  params: *a29\n");
        write(dir.path() + "/config/default.yml", bomb + "backend: *a29\n");
        QElapsedTimer t;
        t.start();
        const Config c = loadConfig(dir.path());
        QVERIFY2(t.elapsed() < 3000, qPrintable(QStringLiteral("%1 ms").arg(t.elapsed())));
        // The a0…a29 lines in globals.yml are not variables and get their own errors; the three
        // expansions are what matters here.
        QCOMPARE(c.errors.filter("err.too_big").size(), 3);
        QCOMPARE(c.matches.size(), 1);  // the snippet stays, without the oversized variable
        QVERIFY(loadSettings(dir.path()).backend == QLatin1String("auto"));
    }

#ifndef Q_OS_WIN
    // Values from the clipboard or a regex group never become part of a shell command.
    void variablesCannotInjectCommands_data()
    {
        QTest::addColumn<QString>("payload");
        QTest::newRow("semicolon") << QStringLiteral("x\"; touch '%1'; echo \"");
        QTest::newRow("substitution") << QStringLiteral("$(touch '%1')");
        QTest::newRow("backticks") << QStringLiteral("`touch '%1'`");
        QTest::newRow("single quotes") << QStringLiteral("'; touch '%1'; echo '");
        QTest::newRow("newline") << QStringLiteral("x\ntouch '%1'");
    }

    void variablesCannotInjectCommands()
    {
        QFETCH(QString, payload);
        const QString evil = payload.arg(marker);
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":c\"\n    replace: \"[{{o}}]\"\n    vars:\n"
              "      - name: clip\n        type: clipboard\n"
              "      - name: o\n        type: shell\n        params:\n          cmd: \"echo {{clip}}\"\n"
              "  - regex: \":r(?P<g>.+)!\"\n    replace: \"[{{o}}]\"\n    vars:\n"
              "      - name: o\n        type: shell\n        params:\n          cmd: \"printf %s {{g}}\"\n");
        const Config c = loadConfig(dir.path());
        Host host;
        host.clipboard = evil;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.at(0)).text, QStringLiteral("[%1]").arg(evil));
        QCOMPARE(r.render(c.matches.at(1), {}, {{"g", evil}}).text, QStringLiteral("[%1]").arg(evil));
        QVERIFY2(!QFile::exists(marker), "a value ran as a command");
    }

    void commandErrorsStayOutOfTheLog()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml",
              "matches:\n  - trigger: \":e\"\n    replace: \"{{o}}\"\n    vars:\n      - name: o\n        type: shell\n"
              "        params:\n          cmd: \"echo token-123-secret >&2; exit 4\"\n");
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(c.matches.first());
        QCOMPARE(r.warnings.size(), 1);
        QVERIFY(!r.warnings.first().contains("secret"));
        QVERIFY(r.warnings.first().contains('4'));
    }
#endif

    void selfImportAndCyclesStop()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", "imports:\n  - \"b.yml\"\n  - \"a.yml\"\nmatches:\n  - trigger: \":a\"\n    replace: a\n");
        write(dir.path() + "/match/b.yml", "imports:\n  - \"a.yml\"\nmatches:\n  - trigger: \":b\"\n    replace: b\n");
        const Config c = loadConfig(dir.path());
        QCOMPARE(c.matches.size(), 2);
    }

    void deepVariableChainsStop()
    {
        QTemporaryDir dir;
        QByteArray globals;
        for (int i = 0; i < 200; ++i)
            globals += QStringLiteral("v%1: \"{{v%2}}x\"\n").arg(i).arg(i + 1).toUtf8();
        write(dir.path() + "/globals.yml", globals);
        write(dir.path() + "/match/a.yml", "matches:\n  - trigger: \":v\"\n    replace: \"{{v0}}\"\n");
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        r.render(c.matches.first());  // returns; the depth limit stops it
        QVERIFY(!r.warnings.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestSecurity)
#include "tst_security.moc"
