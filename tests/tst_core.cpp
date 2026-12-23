// Config, matching and variables, without a keyboard or windows.
#include "Config.h"
#include "DateFormat.h"
#include "Lang.h"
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
        QVERIFY(!type("xyzw"));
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
        QCOMPARE(settingsFor(c, {false, "", "com.apple.Terminal", ""}).backend, QString("clipboard"));
        QCOMPARE(settingsFor(c, {false, "", "com.apple.Safari", ""}).backend, QString("inject"));
    }

    void visibleLengthCountsGraphemes()
    {
        QCOMPARE(visibleLength("abc"), 3);
        QCOMPARE(visibleLength("👍🏽x"), 2);
        QCOMPARE(visibleLength("a\nb"), 3);
    }

    // --- config ---------------------------------------------------------------------------

    void emptyAndCommentOnlyFiles()
    {
        write(root() + "/match/a.yml", "");
        write(root() + "/match/b.yml", "# только комментарий\n");
        write(root() + "/globals.yml", "");
        write(root() + "/config/default.yml", "# nothing\n");
        const Config c = loadConfig(root());
        QVERIFY(c.errors.isEmpty());
        QVERIFY(c.matches.isEmpty());
    }

    void notAMapIsAnError()
    {
        write(root() + "/match/a.yml", "- just\n- a list\n");
        write(root() + "/globals.yml", "plain text\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.errors.size(), 2);
    }

    void yamlErrorNamesFileAndLine()
    {
        write(root() + "/match/broken.yml", "matches:\n  - trigger: \":a\"\n    replace: [unclosed\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.errors.size(), 1);
        QVERIFY2(c.errors.first().startsWith("match/broken.yml:"), qPrintable(c.errors.first()));
    }

    void missingImportIsAnError()
    {
        write(root() + "/match/a.yml", "imports:\n  - \"nope.yml\"\nmatches:\n  - trigger: \":a\"\n    replace: a\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.matches.size(), 1);
        QCOMPARE(c.errors.size(), 1);
    }

    void nestedFoldersAreRead()
    {
        write(root() + "/match/work/jira.yml", "matches:\n  - trigger: \":j\"\n    replace: j\n");
        write(root() + "/match/work/deep/more.yaml", "matches:\n  - trigger: \":k\"\n    replace: k\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.matches.size(), 2);
    }

    void duplicateGlobalKeepsTheFirst()
    {
        write(root() + "/globals.yml", "x: first\n");
        write(root() + "/match/a.yml", "global_vars:\n  - name: x\n    type: echo\n    params:\n      echo: second\n"
                                       "matches:\n  - trigger: \":x\"\n    replace: \"{{x}}\"\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.warnings.size(), 1);
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, QString("first"));
    }

    void espansoGlobalVarsListInGlobalsFile()
    {
        write(root() + "/globals.yml", "global_vars:\n  - name: who\n    type: echo\n    params:\n      echo: QA\n");
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":w\"\n    replace: \"{{who}}\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, QString("QA"));
    }

    void badGlobalShapes()
    {
        write(root() + "/globals.yml", "list:\n  - a\n  - b\nmap:\n  no_type: here\nok: fine\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.errors.size(), 2);
        QCOMPARE(c.globals.size(), 1);
    }

    void unknownVariableTypeIsAnError()
    {
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":a\"\n    replace: \"{{v}}\"\n    vars:\n"
                                       "      - name: v\n        type: teleport\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.errors.size(), 1);
        QCOMPARE(c.matches.size(), 1);
    }

    void formatsAndImages()
    {
        write(root() + "/match/a.yml",
              "matches:\n"
              "  - trigger: \":h\"\n    html: \"<b>{{n}}</b>\"\n"
              "  - trigger: \":m\"\n    markdown: \"**{{n}}**\"\n"
              "  - trigger: \":i\"\n    image_path: \"$CONFIG/pic.png\"\n");
        write(root() + "/globals.yml", "n: Typix\n");
        const Config c = loadConfig(root());
        QVERIFY(c.errors.isEmpty());
        FakeHost host;
        Renderer r(c, host);
        const Rendered html = r.render(c.matches.at(0));
        QCOMPARE(html.format, Match::Format::Html);
        QCOMPARE(html.text, QString("<b>Typix</b>"));
        QCOMPARE(r.render(c.matches.at(1)).format, Match::Format::Markdown);
        QCOMPARE(r.render(c.matches.at(2)).imagePath, root() + "/pic.png");
    }

    void matchOptionsAreRead()
    {
        write(root() + "/match/a.yml",
              "matches:\n  - trigger: \":o\"\n    replace: o\n    force_mode: CLIPBOARD\n    label: Метка\n"
              "    uppercase_style: capitalize_words\n    left_word: yes\n    search_terms: [one, two]\n");
        const Config c = loadConfig(root());
        const Match& m = c.matches.first();
        QCOMPARE(m.forceMode, QString("clipboard"));
        QCOMPARE(m.label, QString("Метка"));
        QCOMPARE(m.uppercaseStyle, QString("capitalize_words"));
        QVERIFY(m.leftWord);
        QVERIFY(!m.rightWord);
        QCOMPARE(m.searchTerms, QStringList({"one", "two"}));
        QCOMPARE(m.line, 2);
    }

    void settingsAloneForTheLanguage()
    {
        write(root() + "/config/default.yml", "language: en\nbackend: inject\n");
        write(root() + "/match/a.yml", "matches:\n  - trigger: \":a\"\n    replace: a\n");
        const Settings s = loadSettings(root());
        QCOMPARE(s.language, QString("en"));
        QCOMPARE(s.backend, QString("inject"));
        write(root() + "/config/default.yml", "language: [broken\n");
        QCOMPARE(loadSettings(root()).language, QString());  // no crash, defaults
        QDir(root() + "/config").removeRecursively();
        QCOMPARE(loadSettings(root()).backend, QString("auto"));
    }

    void allSettingsAreRead()
    {
        write(root() + "/config/default.yml",
              "enable: false\nbackend: Clipboard\nclipboard_threshold: 7\nsearch_shortcut: CTRL+SHIFT+F\n"
              "toggle_key: LEFT_ALT\nundo_backspace: no\npreserve_clipboard: off\nrestore_clipboard_delay: 50\n"
              "pre_paste_delay: 33\npaste_key_hold: 200\ninject_delay: 2\nkey_delay: 3\nbackspace_delay: 9\n"
              "paste_shortcut: CMD+SHIFT+V\nword_separators: [\" \", \"-\"]\nshow_notifications: false\n"
              "show_icon: false\nlanguage: EN\nallow_package_commands: true\nauto_restart: true\n");
        const Settings s = loadConfig(root()).settings;
        QVERIFY(!s.enable);
        QCOMPARE(s.backend, QString("clipboard"));
        QCOMPARE(s.clipboardThreshold, 7);
        QCOMPARE(s.searchShortcut, QString("CTRL+SHIFT+F"));
        QCOMPARE(s.toggleKey, QString("LEFT_ALT"));
        QVERIFY(!s.undoBackspace);
        QVERIFY(!s.preserveClipboard);
        QCOMPARE(s.restoreClipboardDelay, 50);
        QCOMPARE(s.prePasteDelay, 33);
        QCOMPARE(s.pasteKeyHold, 200);
        QCOMPARE(s.injectDelay, 2);
        QCOMPARE(s.keyDelay, 3);
        QCOMPARE(s.backspaceDelay, 9);
        QCOMPARE(s.pasteShortcut, QString("CMD+SHIFT+V"));
        QCOMPARE(s.wordSeparators, QString(" -"));
        QVERIFY(!s.showNotifications);
        QVERIFY(!s.showIcon);
        QCOMPARE(s.language, QString("en"));
        QVERIFY(s.allowPackageCommands);
    }

    void delaysAreBounded()
    {
        write(root() + "/config/default.yml", "paste_key_hold: 99999999\nkey_delay: -5\n");
        const Settings s = loadConfig(root()).settings;
        QCOMPARE(s.pasteKeyHold, 5000);
        QCOMPARE(s.keyDelay, 0);
    }

    void pausesDependOnTheApplication()
    {
        write(root() + "/config/default.yml", "paste_key_hold: 77\n");
        const Config c = loadConfig(root());
        AppInfo notes;
        notes.plain = true;
        const Settings fast = settingsFor(c, notes);
        QCOMPARE(fast.prePasteDelay, 10);
        QCOMPARE(fast.backspaceDelay, 1);
        QCOMPARE(fast.pasteKeyHold, 77);  // what the config says holds everywhere
        const Settings web = settingsFor(c, {});
        QCOMPARE(web.prePasteDelay, 100);
        QCOMPARE(web.backspaceDelay, 5);
        QCOMPARE(web.pasteKeyHold, 77);
    }

    void defaultsWithoutConfig()
    {
        const Settings s = settingsFor(loadConfig(root()), {});
        QVERIFY(s.enable);
        QCOMPARE(s.backend, QString("auto"));
        QCOMPARE(s.clipboardThreshold, 100);
        QCOMPARE(s.prePasteDelay, 100);
        QCOMPARE(s.pasteKeyHold, 120);
        QCOMPARE(s.backspaceDelay, 5);
        QVERIFY(!s.allowPackageCommands);
    }

    void appConfigFilters()
    {
        write(root() + "/config/term.yml", "filter_exec: \"Terminal$\"\nbackend: clipboard\n");
        write(root() + "/config/title.yml", "filter_title: \"Jira\"\npre_paste_delay: 300\n");
        write(root() + "/config/both.yml", "filter_class: \"edge\"\nfilter_title: \"Grafana\"\nenable: false\n");
        write(root() + "/config/nofilter.yml", "backend: inject\n");
        write(root() + "/config/linux.yml", "filter_os: linux\nfilter_class: \".*\"\nenable: false\n");
        const Config c = loadConfig(root());
        QCOMPARE(c.appConfigs.size(), 3);
        QCOMPARE(c.warnings.size(), 1);
        QCOMPARE(settingsFor(c, {false, "/System/Applications/Utilities/Terminal.app/Contents/MacOS/Terminal", "", ""}).backend,
                 QString("clipboard"));
        QCOMPARE(settingsFor(c, {false, "", "com.microsoft.edgemac", "[MP-1] - Jira"}).prePasteDelay, 300);
        QVERIFY(settingsFor(c, {false, "", "com.microsoft.edgemac", "[MP-1] - Jira"}).enable);
        QVERIFY(!settingsFor(c, {false, "", "com.microsoft.edgemac", "Logs - Grafana"}).enable);
        QVERIFY(settingsFor(c, {false, "", "com.apple.Safari", "Logs - Grafana"}).enable);
    }

    void invalidFilterRegexIsAnError()
    {
        write(root() + "/config/bad.yml", "filter_title: \"(\"\n");
        QCOMPARE(loadConfig(root()).errors.size(), 1);
    }

    // --- variables ------------------------------------------------------------------------

    void localOverridesAndChains()
    {
        write(root() + "/globals.yml", "a: \"A{{b}}\"\nb: B\nc: \"{{a}}-{{a}}\"\n");
        write(root() + "/match/x.yml",
              "matches:\n"
              "  - trigger: \":c\"\n    replace: \"{{c}}\"\n"
              "  - trigger: \":l\"\n    replace: \"{{a}}\"\n    vars:\n      - name: b\n        type: echo\n"
              "        params:\n          echo: local\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.at(0)).text, QString("AB-AB"));
        // A global that uses {{b}} sees the snippet's own b.
        QCOMPARE(r.render(c.matches.at(1)).text, QString("Alocal"));
    }

    void injectVarsOff()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":r\"\n    replace: \"{{raw}}\"\n    vars:\n"
              "      - name: raw\n        type: echo\n        inject_vars: false\n        params:\n          echo: \"{{keep}}\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, QString("{{keep}}"));
    }

    void variableRunsOncePerExpansion()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":r\"\n    replace: \"{{n}} {{n}}\"\n    vars:\n"
              "      - name: n\n        type: random\n        params:\n          choices: [a, b, c, d, e, f, g, h]\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        for (int i = 0; i < 50; ++i) {
            const QStringList parts = r.render(c.matches.first()).text.split(' ');
            QCOMPARE(parts.size(), 2);
            QCOMPARE(parts.at(0), parts.at(1));
        }
    }

    void randomChoicesAreFilled()
    {
        write(root() + "/globals.yml", "who: Typix\n");
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":r\"\n    replace: \"{{n}}\"\n    vars:\n"
              "      - name: n\n        type: random\n        params:\n          choices: [\"hi {{who}}\"]\n"
              "  - trigger: \":e\"\n    replace: \"[{{n}}]\"\n    vars:\n"
              "      - name: n\n        type: random\n        params:\n          choices: []\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.at(0)).text, QString("hi Typix"));
        QCOMPARE(r.render(c.matches.at(1)).text, QString("[]"));
    }

    void dateVariableOptions()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":d\"\n    replace: \"{{d}}\"\n    vars:\n"
              "      - name: d\n        type: date\n        params:\n          format: \"%Y-%m-%d\"\n          offset: 86400\n"
              "  - trigger: \":m\"\n    replace: \"{{m}}\"\n    vars:\n"
              "      - name: m\n        type: date\n        params:\n          format: \"%B\"\n          locale: ru-RU\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.at(0)).text, QDate::currentDate().addDays(1).toString("yyyy-MM-dd"));
        QCOMPARE(r.render(c.matches.at(1)).text, QLocale(QLocale::Russian).standaloneMonthName(QDate::currentDate().month()));
    }

#ifndef Q_OS_WIN
    void shellOptions()
    {
        write(root() + "/match/x.yml",
              "matches:\n"
              "  - trigger: \":t\"\n    replace: \"[{{o}}]\"\n    vars:\n      - name: o\n        type: shell\n"
              "        params:\n          cmd: \"echo '  padded  '\"\n          trim: false\n" SHELL_LINE
              "  - trigger: \":f\"\n    replace: \"[{{o}}]\"\n    vars:\n      - name: o\n        type: shell\n"
              "        params:\n          cmd: \"exit 3\"\n" SHELL_LINE);
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QVERIFY(r.render(c.matches.at(0)).text.startsWith("[  padded  "));
        QCOMPARE(r.render(c.matches.at(1)).text, QString("[]"));
        QCOMPARE(r.warnings.size(), 1);
    }
#endif

#ifndef Q_OS_WIN
    void scriptGetsConfigPath()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":s\"\n    replace: \"{{o}}\"\n    vars:\n      - name: o\n        type: script\n"
              "        params:\n          args: [\"/bin/echo\", \"%CONFIG%/x\"]\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, root() + "/x");
    }

    void shellSeesEarlierVariables()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":s\"\n    replace: \"{{a}}|{{o}}\"\n    vars:\n"
              "      - name: a\n        type: echo\n        params:\n          echo: first\n"
              "      - name: o\n        type: shell\n        params:\n          cmd: \"echo $TYPIX_A $ESPANSO_A\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.render(c.matches.first()).text, QString("first|first first"));
    }
#endif

    void choiceCancelStopsEverything()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":c\"\n    replace: \"{{a}} {{b}}\"\n    vars:\n"
              "      - name: a\n        type: choice\n        params:\n          values: [x, y]\n"
              "      - name: b\n        type: clipboard\n");
        const Config c = loadConfig(root());
        FakeHost host;
        host.answer = -1;
        Renderer r(c, host);
        QVERIFY(r.render(c.matches.first()).cancelled);
        host.answer = 1;
        QCOMPARE(r.render(c.matches.first()).text, QString("y from clipboard"));
    }

    void cursorWithCase()
    {
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":hi\"\n    replace: \"hello $|$world\"\n    propagate_case: true\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        const Rendered out = r.render(c.matches.first(), ":HI");
        QCOMPARE(out.text, QString("HELLO WORLD"));
        QCOMPARE(out.cursorBack, 5);
    }

    void htmlHasNoCursorMove()
    {
        write(root() + "/match/x.yml", "matches:\n  - trigger: \":h\"\n    html: \"<b>a$|$b</b>\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        const Rendered out = r.render(c.matches.first());
        QCOMPARE(out.text, QString("<b>ab</b>"));
        QCOMPARE(out.cursorBack, 0);
    }

    void previewFillsPlainGlobalsOnly()
    {
        write(root() + "/globals.yml", "v: \"3.21\"\nsh:\n  type: shell\n  params:\n    cmd: \"echo should-not-run\"\n");
        write(root() + "/match/x.yml",
              "matches:\n  - trigger: \":p\"\n    replace: \"\\n\\n  Версия {{v}} {{sh}}\\nвторая строка\"\n");
        const Config c = loadConfig(root());
        FakeHost host;
        Renderer r(c, host);
        QCOMPARE(r.preview(c.matches.first()), QString("Версия 3.21 {{sh}}"));
    }

    void capitalizeWords()
    {
        QCOMPARE(applyCase("hello big world", ":HW", "capitalize_words"), QString("Hello Big World"));
        QCOMPARE(applyCase("hello big world", ":HW", "capitalize"), QString("Hello big world"));
        QCOMPARE(applyCase("hello", ":Hw", "uppercase"), QString("Hello"));
        QCOMPARE(applyCase("hello", ":hw", "uppercase"), QString("hello"));
        QCOMPARE(applyCase("привет", ":ПР", "uppercase"), QString("ПРИВЕТ"));
        QCOMPARE(applyCase("123 go", ":1", "uppercase"), QString("123 go"));
    }

    // --- dates, texts, lengths ------------------------------------------------------------

    void moreDateFormats()
    {
        const QDateTime t(QDate(2026, 1, 5), QTime(23, 7, 9, 45));
        const QLocale en(QLocale::English);
        QCOMPARE(formatDate(t, "%e|%k|%l|%P|%j|%u|%w|%C|%_d", en), QString(" 5|23|11|pm|005|1|1|20| 5"));
        QCOMPARE(formatDate(t, "%F %T %R %D", en), QString("2026-01-05 23:07:09 23:07 01/05/26"));
        QCOMPARE(formatDate(t, "%a %b %h", en), QString("Mon Jan Jan"));
        QCOMPARE(formatDate(t, "%f", en), QString("045000000"));
        QCOMPARE(formatDate(t, "%q %", en), QString("%q %"));
        QCOMPARE(formatDate(t, "%n%t", en), QString("\n\t"));
        QCOMPARE(formatDate(t, "%A", QLocale(QLocale::Russian)), QString("понедельник"));
        QVERIFY(formatDate(t, "%z", en).size() == 5);
        QVERIFY(formatDate(t, "%:z", en).contains(':'));
        QCOMPARE(formatDate(t, "%s", en), QString::number(t.toSecsSinceEpoch()));
    }

    void langFallback()
    {
        QCOMPARE(typix::tr("no.such.key"), QString("no.such.key"));
        QCOMPARE(typix::tr("no.such.key", {"a", "b"}), QString("no.such.key: a, b"));
        loadLanguage(R"({"k": "%1 и %2"})");
        QCOMPARE(typix::tr("k", {"раз", "два"}), QString("раз и два"));
        loadLanguage("not json");
        QCOMPARE(typix::tr("k"), QString("k"));
    }

    void graphemes()
    {
        QCOMPARE(visibleLength(""), 0);
        QCOMPARE(visibleLength("🇺🇿🇷🇺"), 2);          // flags
        QCOMPARE(visibleLength("е́ж"), 2);          // combining accent
        QCOMPARE(visibleLength("👨‍👩‍👧"), 1);            // family emoji
        QCOMPARE(visibleLength("\r\n"), 1);
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
