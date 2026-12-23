// The matcher: the same results as the 1.0.0 version on random typing, speed, and what it keeps
// in memory. No keyboard or screen is involved.
#include "Config.h"
#include "Matcher.h"
#include "reference/ReferenceMatcher.h"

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

QString describe(const std::optional<Detection>& d)
{
    if (!d)
        return QStringLiteral("-");
    QStringList captures;
    for (auto it = d->captures.begin(); it != d->captures.end(); ++it)
        captures.append(it.key() + QLatin1Char('=') + it.value());
    captures.sort();
    QStringList matches;
    for (int m : d->matches)
        matches.append(QString::number(m));
    return QStringLiteral("[%1] typed=%2 delete=%3 trailing=%4 captures=%5")
        .arg(matches.join(QLatin1Char(',')), d->typed)
        .arg(d->deleteCount)
        .arg(d->trailing, captures.join(QLatin1Char(';')));
}

// Configs that cover what triggers can be: the person's own style (":tst"), several snippets
// on one trigger, word triggers, propagate_case, overlapping triggers, Cyrillic and emoji.
const char* const kConfigs[] = {
    // 0: like the person's config
    "matches:\n"
    "  - trigger: \":tst\"\n    replace: a\n"
    "  - trigger: \":tst\"\n    replace: b\n"
    "  - trigger: \":task\"\n    replace: c\n"
    "  - trigger: \":UID\"\n    replace: d\n"
    "  - trigger: \":FIO\"\n    replace: e\n"
    "  - trigger: \":FIO\"\n    replace: f\n"
    "  - trigger: \":date\"\n    replace: g\n"
    "  - trigger: \":t\"\n    replace: h\n",
    // 1: words, case, overlaps, several triggers per snippet
    "matches:\n"
    "  - trigger: \"brb\"\n    replace: back\n    word: true\n"
    "  - trigger: \"br\"\n    replace: x\n    left_word: true\n"
    "  - trigger: \"rb\"\n    replace: y\n    right_word: true\n"
    "  - triggers: [\"hi\", \":hi\", \"hey\"]\n    replace: hello\n    propagate_case: true\n"
    "  - trigger: \"HI\"\n    replace: exact\n"
    "  - trigger: \"ab\"\n    replace: one\n"
    "  - trigger: \"aab\"\n    replace: two\n"
    "  - trigger: \"b\"\n    replace: three\n",
    // 2: Cyrillic, emoji, separators inside triggers
    "matches:\n"
    "  - trigger: \"ййя\"\n    replace: a\n"
    "  - trigger: \"й\"\n    replace: b\n    word: true\n"
    "  - trigger: \"👍👍\"\n    replace: c\n"
    "  - trigger: \"a b\"\n    replace: d\n"
    "  - trigger: \"Ёж\"\n    replace: e\n    propagate_case: true\n",
    // 3: regex triggers switch the matcher to remembering everything
    "matches:\n"
    "  - trigger: \":tst\"\n    replace: a\n"
    "  - regex: \":add\\\\((?P<n>\\\\d+)\\\\)\"\n    replace: \"{{n}}\"\n"
    "  - regex: \"x+y\"\n    replace: b\n"
    "  - trigger: \"xy\"\n    replace: c\n"
    "  - trigger: \"brb\"\n    replace: back\n    word: true\n",
};

// Characters typing is made of: what the triggers use, separators, and noise.
const QString kAlphabet = QStringLiteral(":tsakUIDFOdeh brbHIiyAB,.\nййяЁжё👍()1234+xq");

}  // namespace

class TestMatcher : public QObject {
    Q_OBJECT

private slots:
    void sameAsReference_data()
    {
        QTest::addColumn<int>("config");
        for (int i = 0; i < int(std::size(kConfigs)); ++i)
            QTest::newRow(qPrintable(QStringLiteral("config %1").arg(i))) << i;
    }

    void sameAsReference()
    {
        QFETCH(int, config);
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[config]);
        const Config c = loadConfig(dir.path());
        QVERIFY2(c.errors.isEmpty(), qPrintable(c.errors.join('\n')));

        Matcher fast;
        reference::ReferenceMatcher slow;
        fast.setConfig(&c);
        slow.setConfig(&c);
        QRandomGenerator rng(1234 + config);
        const QList<uint> letters = kAlphabet.toUcs4();
        for (int step = 0; step < 200000; ++step) {
            const int roll = rng.bounded(100);
            if (roll < 4) {
                // After a slip the new matcher remembers the beginning and 1.0.0 did not: that
                // difference has tests of its own.
                if (fast.buffer() != slow.buffer()) {
                    fast.reset();
                    slow.reset();
                }
                fast.backspace();
                slow.backspace();
            } else if (roll < 6) {
                fast.reset();
                slow.reset();
            } else {
                const QString ch = QString::fromUcs4(reinterpret_cast<const char32_t*>(&letters[rng.bounded(int(letters.size()))]), 1);
                const auto a = fast.feed(ch);
                const auto b = slow.feed(ch);
                if (describe(a) != describe(b)) {
                    QFAIL(qPrintable(QStringLiteral("step %1, typed \"%2\": new %3 buffer \"%4\" / reference %5 buffer \"%6\"")
                                         .arg(step).arg(ch, describe(a), fast.buffer(), describe(b), slow.buffer())));
                }
            }
        }
    }

    // The listener's filter may drop only what makes no difference: matcher behind the filter and
    // matcher that sees everything must agree on every key.
    void filterChangesNothing_data() { sameAsReference_data(); }

    void filterChangesNothing()
    {
        QFETCH(int, config);
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[config]);
        const Config c = loadConfig(dir.path());
        Matcher filtered, all;
        filtered.setConfig(&c);
        all.setConfig(&c);
        KeyFilter filter;
        filter.setInterest(filtered.interest());
        QRandomGenerator rng(77 + config);
        const QList<uint> letters = (kAlphabet + QStringLiteral("оченьдлинныйобычныйтекстбезтриггеров")).toUcs4();
        int hits = 0;
        for (int step = 0; step < 300000; ++step) {
            const int roll = rng.bounded(100);
            if (roll < 8) {
                filter.backspace();
                filtered.backspace();
                all.backspace();
            } else if (roll < 9) {
                filter.reset();
                filtered.reset();
                all.reset();
            } else {
                // Mostly noise, now and then a whole trigger with a space after it.
                QString text = QString::fromUcs4(reinterpret_cast<const char32_t*>(&letters[rng.bounded(int(letters.size()))]), 1);
                const QStringList& triggers = c.matches.at(rng.bounded(int(c.matches.size()))).triggers;
                if (roll < 14 && !triggers.isEmpty())
                    text = triggers.at(rng.bounded(int(triggers.size()))) + QLatin1Char(' ');
                for (const QChar ch : text) {
                    const auto a = filtered.feed(filter.typed(ch));
                    const auto b = all.feed(ch);
                    hits += b ? 1 : 0;
                    if (describe(a) != describe(b))
                        QFAIL(qPrintable(QStringLiteral("step %1 \"%2\": filtered %3 / all %4").arg(step).arg(ch, describe(a), describe(b))));
                }
            }
        }
        QVERIFY(hits > 100);
    }

    void ordinaryTypingStaysInTheListener()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[0]);
        const Config c = loadConfig(dir.path());
        Matcher m;
        m.setConfig(&c);
        KeyFilter filter;
        filter.setInterest(m.interest());
        for (QChar ch : QStringLiteral("пароль Qwerty-2026 и обычный текст"))
            QCOMPARE(filter.typed(ch), QString());
        QCOMPARE(filter.typed(":"), QString("т:"));
        QCOMPARE(filter.typed("t"), QString("t"));
    }

    // ":tx", Backspace, "st": every trigger, every place for the slip, slips of every length.
    void slipsCanBeCorrected()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml",
              "matches:\n  - trigger: \":tst\"\n    replace: a\n  - trigger: \":task\"\n    replace: b\n"
              "  - trigger: \":espanso\"\n    replace: c\n  - trigger: \":UID\"\n    replace: d\n");
        const Config c = loadConfig(dir.path());
        Matcher m;
        m.setConfig(&c);
        KeyFilter filter;
        filter.setInterest(m.interest());
        auto type = [&](const QString& text) {
            QString fired;
            for (QChar ch : text) {
                if (const auto d = m.feed(filter.typed(ch)))
                    fired += d->typed;
            }
            return fired;
        };
        for (const QString trigger : {":tst", ":task", ":espanso", ":UID"}) {
            for (int at = 1; at < trigger.size(); ++at) {
                for (int slip = 1; at + slip < 9; ++slip) {
                    QCOMPARE(type("просто длинный текст " + trigger.left(at)), QString());
                    QCOMPARE(type(QString(slip, QChar(u'ъ'))), QString());
                    for (int i = 0; i < slip; ++i) {
                        filter.backspace();
                        m.backspace();
                    }
                    QCOMPARE(type(trigger.mid(at)), trigger);
                }
            }
        }
        // Without the correction there is no trigger, and the log learns how far it got.
        m.givenUp();
        QCOMPARE(type(":tъst и дальше текст"), QString());
        QCOMPARE(m.givenUp(), std::optional<int>(2));
    }

    // Ordinary typing leaves nothing in memory; only a possible trigger is kept, never longer
    // than the longest trigger plus its separator.
    void keepsNoOrdinaryText()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[0]);
        const Config c = loadConfig(dir.path());
        Matcher m;
        m.setConfig(&c);
        const QString secret = QStringLiteral("мой пароль Qwerty-2026, PIN 4815 и номер карты 4111111111111111\n");
        for (int round = 0; round < 50; ++round) {
            for (QChar ch : secret) {
                m.feed(ch);
                QCOMPARE(m.buffer(), QString());
            }
        }
        QRandomGenerator rng(7);
        const QList<uint> letters = kAlphabet.toUcs4();
        for (int step = 0; step < 100000; ++step) {
            m.feed(QString::fromUcs4(reinterpret_cast<const char32_t*>(&letters[rng.bounded(int(letters.size()))]), 1));
            QVERIFY2(m.buffer().size() <= 6, qPrintable(m.buffer()));
            if (!m.buffer().isEmpty())
                QCOMPARE(m.buffer().at(0), QLatin1Char(':'));
        }
    }

    void regexModeKeepsALimitedTail()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[3]);
        const Config c = loadConfig(dir.path());
        Matcher m;
        m.setConfig(&c);
        for (int i = 0; i < 10000; ++i) {
            m.feed(QStringLiteral("z"));
            QVERIFY(m.buffer().size() <= 512);
        }
        m.reset();
        QCOMPARE(m.buffer(), QString());
    }

    void reloadForgetsTyping()
    {
        QTemporaryDir dir;
        write(dir.path() + "/match/a.yml", kConfigs[0]);
        const Config c = loadConfig(dir.path());
        Matcher m;
        m.setConfig(&c);
        m.feed(QStringLiteral(":UI"));
        QCOMPARE(m.buffer(), QString(":UI"));
        m.setConfig(&c);
        QCOMPARE(m.buffer(), QString());
        QVERIFY(!m.feed(QStringLiteral("D")));
    }

    void noConfigNoCrash()
    {
        Matcher m;
        QVERIFY(!m.feed(QStringLiteral(":tst")));
        m.backspace();
        m.reset();
        m.setConfig(nullptr);
        QVERIFY(!m.feed(QStringLiteral("x")));
    }

    // A thousand triggers: the cost per key must not depend on how many there are.
    void speed()
    {
        QTemporaryDir dir;
        QByteArray yaml = "matches:\n";
        for (int i = 0; i < 1000; ++i)
            yaml += QStringLiteral("  - trigger: \":t%1x\"\n    replace: v%1\n").arg(i).toUtf8();
        write(dir.path() + "/match/a.yml", yaml);
        const Config c = loadConfig(dir.path());
        QCOMPARE(c.matches.size(), 1000);

        QString text;
        QRandomGenerator rng(3);
        for (int i = 0; i < 50000; ++i)
            text += i % 7 == 0 ? QStringLiteral(":t%1").arg(rng.bounded(1200)) : QStringLiteral("слово ");

        auto run = [&](auto& matcher) {
            matcher.setConfig(&c);
            int hits = 0;
            QElapsedTimer t;
            t.start();
            for (QChar ch : text)
                hits += matcher.feed(QString(ch)) ? 1 : 0;
            return std::pair<qint64, int>(t.nsecsElapsed(), hits);
        };
        Matcher fast;
        reference::ReferenceMatcher slow;
        const auto [fastNs, fastHits] = run(fast);
        const auto [slowNs, slowHits] = run(slow);
        QCOMPARE(fastHits, slowHits);
        qInfo("%lld characters, 1000 triggers: new %.2f µs/key, 1.0.0 %.2f µs/key (%.1fx faster)",
              qint64(text.size()), fastNs / 1000.0 / text.size(), slowNs / 1000.0 / text.size(),
              double(slowNs) / double(qMax<qint64>(1, fastNs)));
        QVERIFY2(fastNs * 3 < slowNs, "the hash lookups should be much faster than scanning every trigger");
        QVERIFY2(fastNs / text.size() < 20000, "more than 20 µs per key");
    }
};

QTEST_GUILESS_MAIN(TestMatcher)
#include "tst_matcher.moc"
