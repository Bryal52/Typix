// The network ban (macOS): the same command works before it and is refused after it. Only this
// computer's own address is used, nothing goes outside.
#include "Config.h"
#include "Lockdown.h"
#include "Renderer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace typix;

class Host : public RenderHost {
public:
    QString clipboardText() override { return {}; }
    std::optional<int> choose(const QString&, const QStringList&) override { return 0; }
};

class TestNetwork : public QObject {
    Q_OBJECT

    int server = -1;
    int port = 0;

    static QString run(const QString& command)
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/match");
        QFile f(dir.path() + "/match/a.yml");
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write(QStringLiteral("matches:\n  - trigger: \":x\"\n    replace: \"{{o}}\"\n    vars:\n      - name: o\n"
                               "        type: shell\n        params:\n          cmd: \"%1\"\n").arg(command).toUtf8());
        f.close();
        const Config c = loadConfig(dir.path());
        Host host;
        Renderer r(c, host);
        return r.render(c.matches.first()).text;
    }
    QString connectCommand() const
    {
        return QStringLiteral("nc -z -w 2 127.0.0.1 %1 >/dev/null 2>&1 && echo yes || echo no").arg(port);
    }

private slots:
    void initTestCase()
    {
        server = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        QCOMPARE(bind(server, reinterpret_cast<sockaddr*>(&a), sizeof(a)), 0);
        QCOMPARE(listen(server, 8), 0);
        socklen_t size = sizeof(a);
        getsockname(server, reinterpret_cast<sockaddr*>(&a), &size);
        port = ntohs(a.sin_port);
    }

    void openBeforeTheBan()
    {
        QVERIFY(!platform::networkRefused());
        QCOMPARE(run(connectCommand()), QString("yes"));
    }

    void refusedAfterIt()
    {
        QElapsedTimer t;
        t.start();
        QVERIFY(platform::lockNetwork() == platform::Lockdown::On);
        qInfo("switched on in %.2f ms", t.nsecsElapsed() / 1e6);
        QVERIFY(platform::networkRefused());
    }

    void commandsCannotConnect() { QCOMPARE(run(connectCommand()), QString("no")); }

    void commandsCannotListen()
    {
        QCOMPARE(run("perl -MIO::Socket::INET -e 'print IO::Socket::INET->new(Listen=>1,LocalPort=>0) ? q(yes) : q(no)'"),
                 QString("no"));
    }

    void namesAreNotLookedUp()
    {
        QCOMPARE(run("perl -MSocket -e 'print gethostbyname(q(example.com)) ? q(yes) : q(no)'"), QString("no"));
    }

    void otherProgramsCannotBeAsked()
    {
        for (const char* program : {"/usr/bin/open", "/usr/bin/osascript", "/usr/bin/shortcuts", "/bin/launchctl"}) {
            const QString out = run(QStringLiteral("%1 -h >/dev/null 2>&1 </dev/null; echo $?").arg(program));
            QVERIFY2(out == "126", qPrintable(QStringLiteral("%1: %2").arg(program, out)));
        }
    }

    void ordinaryCommandsStillWork()
    {
        QCOMPARE(run("echo hello | tr a-z A-Z"), QString("HELLO"));
        QCOMPARE(run("date +%Y"), QDate::currentDate().toString("yyyy"));
    }

    void noCommandsWhenTheBanFailed()
    {
        Renderer::setCommandsOff(true);
        QCOMPARE(run("echo hello"), QString());
        Renderer::setCommandsOff(false);
    }
};

QTEST_GUILESS_MAIN(TestNetwork)
#include "tst_network.moc"
