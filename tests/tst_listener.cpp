// From a key event to a recognised trigger, the way it goes in the app: listener, filter, signal,
// matcher. The events are handed to the listener directly; nothing is listened to or typed.
#include "Matcher.h"
#include "Platform.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace typix;

class TestListener : public QObject {
    Q_OBJECT

    Config config;
    Matcher matcher;
    platform::KeyListener listener;
    QStringList fired;

    void type(const QString& text)
    {
        for (const QChar c : text)
            QVERIFY(listener.simulate(c == ':' ? 41 : 17, c == ':' ? 0x20002 : 0x100, QString(c)));
        QCoreApplication::processEvents();
    }

private slots:
    void initTestCase()
    {
        // TYPIX_TEST_CONFIG: a real config folder to try instead.
        QTemporaryDir dir;
        const QString real = qEnvironmentVariable("TYPIX_TEST_CONFIG");
        if (real.isEmpty()) {
            QDir().mkpath(dir.path() + "/match");
            QFile f(dir.path() + "/match/a.yml");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("matches:\n  - trigger: \":tst\"\n    replace: a\n  - trigger: \":tst\"\n    replace: b\n"
                    "  - trigger: \":espanso\"\n    replace: c\n");
        }
        config = loadConfig(real.isEmpty() ? dir.path() : real);
        matcher.setConfig(&config);
        listener.setInterest(matcher.interest());
        connect(&listener, &platform::KeyListener::typed, this, [this](const QString& chars) {
            if (const auto d = matcher.feed(chars))
                fired.append(d->typed);
        });
        connect(&listener, &platform::KeyListener::backspace, this, [this] { matcher.backspace(); });
        connect(&listener, &platform::KeyListener::reset, this, [this] { matcher.reset(); });
    }
    void init() { fired.clear(); }

    void atTheStart()
    {
        type(":tst");
        QCOMPARE(fired, QStringList({":tst"}));
    }
    void afterALotOfText()
    {
        type("обычный длинный текст без триггеров, а потом :tst");
        QCOMPARE(fired, QStringList({":tst"}));
    }
    void manyTimes()
    {
        for (int i = 0; i < 50; ++i)
            type("слово :tst");
        QCOMPARE(fired.size(), 50);
    }
    void corrected()
    {
        type("текст :tx");
        listener.simulate(51, 0, QString(QChar(0x7f)));
        type("st");
        QCOMPARE(fired, QStringList({":tst"}));
    }
    void openListTakesTheKeys()
    {
        listener.setCapture(true);
        QVERIFY(!listener.simulate(36, 0, "\r"));
        listener.setCapture(false);
        type(" :tst");
        QCOMPARE(fired, QStringList({":tst"}));
    }
};

QTEST_GUILESS_MAIN(TestListener)
#include "tst_listener.moc"
