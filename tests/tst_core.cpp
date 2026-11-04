// Config, matching and variables, without a keyboard or windows.
#include "Config.h"
#include "DateFormat.h"
#include "Matcher.h"
#include "Renderer.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace typix;

namespace {

#ifdef Q_OS_WIN
#define SHELL_LINE "          shell: cmd\n"
#else
#define SHELL_LINE ""
#endif

void write(const QString& path, const QByteArray& text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

class FakeHost : public RenderHost {
public:
    QString clipboard = QStringLiteral("from clipboard");
    int answer = 0;
    QStringList asked;
    QString clipboardText() override { return clipboard; }
    std::optional<int> choose(const QString& title, const QStringList& labels) override
    {
        asked = labels;
        Q_UNUSED(title);
        if (answer < 0)
            return std::nullopt;
        return answer;
    }
};

const Match* find(const Config& c, const QString& trigger, int nth = 0)
{
    for (const Match& m : c.matches) {
        if (m.triggers.contains(trigger) && nth-- == 0)
            return &m;
    }
    return nullptr;
}

}  // namespace

class TestCore : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir;
    QString root() const { return dir.path(); }

private slots:
    void init()
    {
        QDir(root()).removeRecursively();
        QDir().mkpath(root());
    }

    void globalsReachEveryFile()
    {
        write(root() + "/globals.yml",
              "version: \"2.5.0 (100)\"\n"
              "device: Pixel 9\n"
              "full: \"{{device}}, {{version}}\"\n"
              "today:\n  type: date\n  params:\n    format: \"%Y\"\n");
        write(root() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":v\"\n    replace: \"Версия: {{version}}\"\n"
              "  - trigger: \":f\"\n    replace: \"{{full}} / {{today}}\"\n");
        write(root() + "/match/b.yml",
              "global_vars:\n  - name: team\n    type: echo\n    params:\n      echo: QA\n"
              "matches:\n  - trigger: \":local\"\n    replace: \"{{version}}\"\n    vars:\n"
              "      - name: version\n        type: echo\n        params:\n          echo: local\n");
        write(root() + "/match/c.yml", "matches:\n  - trigger: \":t\"\n    replace: \"{{team}}\"\n");

        const Config c = loadConfig(root());
        QVERIFY2(c.errors.isEmpty(), qPrintable(c.errors.join('\n')));
        QCOMPARE(c.matches.size(), 4);
        QCOMPARE(c.globals.size(), 5);
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(*find(c, ":v")).text, QString("Версия: 2.5.0 (100)"));
        QCOMPARE(r.render(*find(c, ":f")).text,
                 QString("Pixel 9, 2.5.0 (100) / %1").arg(QDate::currentDate().year()));
        // A snippet's own variable wins over a global with the same name.
        QCOMPARE(r.render(*find(c, ":local")).text, QString("local"));
        // global_vars from b.yml are visible in c.yml (in Espanso they would not be).
        QCOMPARE(r.render(*find(c, ":t")).text, QString("QA"));
    }

    void unknownVariableStaysVisible()
    {
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":x\"\n    replace: \"a {{nope}} b\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, QString("a {{nope}} b"));
        QCOMPARE(r.warnings.size(), 1);
    }

    void loopIsStopped()
    {
        write(root() + "/globals.yml", "a: \"{{b}}\"\nb: \"{{a}}\"\n");
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":x\"\n    replace: \"{{a}}\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        r.render(c.matches.first());  // must return, not hang
        QVERIFY(!r.warnings.isEmpty());
    }

    void errorsKeepTheRest()
    {
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":ok\"\n    replace: fine\n"
                                       "  - trigger: \":bad\"\n"
                                       "  - trigger: \":form\"\n    form: \"[[x]]\"\n");
        write(root() + "/match/broken.yml", "matches:\n  - trigger: \":b\"\n   replace: [\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.matches.size(), 1);
        QCOMPARE(c.errors.size(), 3);
        QVERIFY(c.errors.join('\n').contains("broken.yml:"));
    }

    void importsAndUnderscoreFiles()
    {
        write(root() + "/match/_shared.yml", "matches:\n  - trigger: \":s\"\n    replace: shared\n");
        write(root() + "/match/_unused.yml", "matches:\n  - trigger: \":u\"\n    replace: unused\n");
        write(root() + "/match/main.yml", "imports:\n  - \"_shared.yml\"\nmatches:\n  - trigger: \":m\"\n    replace: m\n");
        const Config c = loadConfig(root());
        QVERIFY(find(c, ":s"));
        QVERIFY(!find(c, ":u"));
        QVERIFY(find(c, ":m"));
    }

    void matcherBasics()
    {
        write(root() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":NAME\"\n    replace: one\n"
              "  - trigger: \":NAME\"\n    replace: two\n"
              "  - trigger: \"brb\"\n    replace: \"be right back\"\n    word: true\n"
              "  - trigger: \":hi\"\n    replace: hello\n    propagate_case: true\n"
              "  - regex: \":add\\\\((?P<n>\\\\d+)\\\\)\"\n    replace: \"n={{n}}\"\n");
        const Config c = loadConfig(root());
        QVERIFY2(c.errors.isEmpty(), qPrintable(c.errors.join('\n')));
        Matcher m;
        m.setConfig(&c);

        // Several snippets for one trigger become one choice.
        for (QChar ch : QString(":NAM"))
            QVERIFY(!m.feed(ch));
        auto d = m.feed("E");
        QVERIFY(d);
        QCOMPARE(d->matches.size(), 2);
        QCOMPARE(d->deleteCount, 5);

        // Word triggers wait for the separator and keep it.
        for (QChar ch : QString("xbrb"))
            QVERIFY(!m.feed(ch));
        QVERIFY(!m.feed(" "));  // "xbrb" is not the word "brb"
        for (QChar ch : QString("brb"))
            QVERIFY(!m.feed(ch));
        d = m.feed(",");
        QVERIFY(d);
        QCOMPARE(d->trailing, QString(","));
        QCOMPARE(d->deleteCount, 4);

        // propagate_case
        m.reset();
        for (QChar ch : QString(":H"))
            m.feed(ch);
        d = m.feed("I");
        QVERIFY(d);
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.at(d->matches.first()), d->typed).text, QString("HELLO"));
        m.reset();
        for (QChar ch : QString(":H"))
            m.feed(ch);
        d = m.feed("i");
        QCOMPARE(r.render(c.matches.at(d->matches.first()), d->typed).text, QString("Hello"));

        // Backspace edits the remembered text.
        m.reset();
        for (QChar ch : QString(":hx"))
            m.feed(ch);
        m.backspace();
        QVERIFY(m.feed("i"));

        // Regex with a named group.
        m.reset();
        for (QChar ch : QString(":add(42"))
            m.feed(ch);
        d = m.feed(")");
        QVERIFY(d);
        QCOMPARE(r.render(c.matches.at(d->matches.first()), d->typed, d->captures).text, QString("n=42"));
    }

    void tracksOnlyFromTriggerStart()
    {
        write(root() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":tst\"\n    replace: one\n"
              "  - trigger: \":tst\"\n    replace: two\n"
              "  - trigger: \":UID\"\n    replace: id\n"
              "  - trigger: \"brb\"\n    replace: back\n    word: true\n");
        const Config c = loadConfig(root());
        Matcher m;
        m.setConfig(&c);
        auto type = [&](const QString& text) {
            std::optional<Detection> last;
            for (QChar ch : text) {
                if (auto d = m.feed(ch))
                    last = d;
            }
            return last;
        };

        // Ordinary text is not remembered at all.
        QVERIFY(!type("Привет, как дела"));
        QCOMPARE(m.buffer(), QString());
        // Tracking starts at ":" and goes on only while a trigger is still possible.
        QVERIFY(!type("abc :t"));
        QCOMPARE(m.buffer(), QString(":t"));
        QVERIFY(!type("x"));
        QCOMPARE(m.buffer(), QString());
        // A trigger in the middle of a sentence, right after other characters.
        auto d = type("смотри:tst");
        QVERIFY(d);
        QCOMPARE(d->matches.size(), 2);
        QCOMPARE(d->deleteCount, 4);
        // "::tst": the second ":" starts over.
        d = type("::tst");
        QVERIFY(d);
        QCOMPARE(d->typed, QString(":tst"));
        // A word trigger still needs a boundary before it.
        QVERIFY(!type("xbrb "));
        d = type("ok brb ");
        QVERIFY(d);
        QCOMPARE(d->trailing, QString(" "));
        // Backspace inside a trigger.
        QVERIFY(!type(":UX"));
        m.reset();
        QVERIFY(!type(":UIx"));
        QVERIFY(!type(":U"));
        m.backspace();
        QVERIFY(type("UID"));
    }

    void variableTypes()
    {
        write(root() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":sh\"\n    replace: \"[{{out}}]\"\n    vars:\n"
              "      - name: who\n        type: echo\n        params:\n          echo: world\n"
              "      - name: out\n        type: shell\n        params:\n          cmd: \"echo hi {{who}}\"\n" SHELL_LINE
              "  - trigger: \":clip\"\n    replace: \"<{{c}}>\"\n    vars:\n      - name: c\n        type: clipboard\n"
              "  - trigger: \":ch\"\n    replace: \"{{c}}\"\n    vars:\n      - name: c\n        type: choice\n"
              "        params:\n          values:\n            - a\n            - label: Bee\n              id: b\n"
              "  - trigger: \":cur\"\n    replace: \"ab$|$cd\"\n"
              "  - trigger: \":nested\"\n    replace: \"<{{m}}>\"\n    vars:\n      - name: m\n        type: match\n"
              "        params:\n          trigger: \":cur\"\n");
        const Config c = loadConfig(root());
        QVERIFY2(c.errors.isEmpty(), qPrintable(c.errors.join('\n')));
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(*find(c, ":sh")).text, QString("[hi world]"));
        QCOMPARE(r.render(*find(c, ":clip")).text, QString("<from clipboard>"));
        host.answer = 1;
        QCOMPARE(r.render(*find(c, ":ch")).text, QString("b"));
        QCOMPARE(host.asked, QStringList({"a", "Bee"}));
        host.answer = -1;
        QVERIFY(r.render(*find(c, ":ch")).cancelled);
        const Rendered cur = r.render(*find(c, ":cur"));
        QCOMPARE(cur.text, QString("abcd"));
        QCOMPARE(cur.cursorBack, 2);
        QCOMPARE(r.render(*find(c, ":nested")).text, QString("<abcd>"));
    }

    void dates()
    {
        const QDateTime t(QDate(2026, 3, 7), QTime(9, 5, 3));
        const QLocale en(QLocale::English);
        QCOMPARE(formatDate(t, "%d.%m.%Y", en), QString("07.03.2026"));
        QCOMPARE(formatDate(t, "%-d/%-m %H:%M:%S", en), QString("7/3 09:05:03"));
        QCOMPARE(formatDate(t, "%A %B %y", en), QString("Saturday March 26"));
        QCOMPARE(formatDate(t, "%I %p %%", en), QString("09 AM %"));
    }

    void appSettings()
    {
        write(root() + "/config/default.yml", "backend: inject\nclipboard_threshold: 50\nsearch_shortcut: \"off\"\n");
        write(root() + "/config/term.yml", "filter_class: \"com\\\\.apple\\\\.Terminal\"\nbackend: clipboard\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.settings.backend, QString("inject"));
        QCOMPARE(c.settings.clipboardThreshold, 50);
        QCOMPARE(settingsFor(c, {"", "com.apple.Terminal", ""}).backend, QString("clipboard"));
        QCOMPARE(settingsFor(c, {"", "com.apple.Safari", ""}).backend, QString("inject"));
    }

    void visibleLengthCountsGraphemes()
    {
        QCOMPARE(visibleLength("abc"), 3);
        QCOMPARE(visibleLength("👍🏽x"), 2);
        QCOMPARE(visibleLength("a\nb"), 3);
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
