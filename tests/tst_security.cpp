// Typix must not become a way into the keyboard: commands from files that are not only the
// person's do not run, and broken or hostile config files cannot crash it.
#include "Config.h"
#include "Renderer.h"

#include <QDir>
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
    QString clipboardText() override { return QStringLiteral("secret clipboard"); }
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
