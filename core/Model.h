#pragma once
// What Typix knows after reading the configuration folder. Same meaning as Espanso's files:
// config/*.yml are settings, match/*.yml are snippets, globals.yml are variables shared by all snippets.

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace typix {

// One variable: {{name}} in a snippet. A plain string in globals.yml becomes type "echo".
struct VarDef {
    QString name;
    QString type;        // echo, date, shell, script, clipboard, random, choice, match
    QVariantMap params;  // the "params:" mapping as it was written
    bool injectVars = true;  // {{other}} inside params is filled in first
    QString source;      // file it came from, for messages
    // shell / script run only when this is set: the file belongs to the person and nobody else
    // can change it, and it is not a downloaded package (see Config::loadConfig).
    bool commandsAllowed = true;
};

struct Match {
    QStringList triggers;  // empty for regex-only matches
    QString regex;         // "regex:" trigger, tested against the end of what was typed
    QString replace;       // text, or HTML / Markdown depending on format
    enum class Format { Text, Html, Markdown } format = Format::Text;
    QString imagePath;     // "image_path:": pasted as a picture
    QList<VarDef> vars;
    bool leftWord = false;   // "word:" sets both
    bool rightWord = false;
    bool propagateCase = false;
    QString uppercaseStyle = QStringLiteral("uppercase");  // uppercase, capitalize, capitalize_words
    QString forceMode;       // "", "clipboard", "keys"
    QString label;
    QStringList searchTerms;
    QString source;
    int line = 0;
};

// Settings from config/default.yml; an app-specific file overrides some of them.
struct Settings {
    // A pause the config does not mention depends on the application: editors built on web pages
    // need time, ordinary text fields do not. See settlePauses().
    static constexpr int kAuto = -1;
    bool enable = true;
    QString backend = QStringLiteral("auto");  // auto, clipboard, inject
    int clipboardThreshold = 100;              // longer texts are pasted, shorter ones typed
    QString searchShortcut = QStringLiteral("ALT+SPACE");
    QString toggleKey = QStringLiteral("OFF");  // double press of a modifier pauses Typix
    bool undoBackspace = true;
    bool preserveClipboard = true;
    int restoreClipboardDelay = 300;  // ms
    // ms between removing the trigger and pasting: rich editors (Jira) close their ":" emoji
    // suggestions only after a moment, and a paste that comes too early lands in them as well.
    int prePasteDelay = kAuto;
    // ms the paste key (V) is held down, as a person holds it. Rich web editors (Jira, TinyMCE,
    // CKEditor) prepare for the paste when V goes down and clean up when it goes up; the browser
    // delivers the paste itself a little later, so a 2 ms tap let both the editor and the browser
    // insert the text.
    int pasteKeyHold = kAuto;
    int injectDelay = 0;              // ms between typed chunks
    int keyDelay = 0;                 // ms between key events
    // ms between the Backspace events that remove the trigger: editors built on web pages
    // (VS Code, Jira) lose some when they come 1 ms apart.
    int backspaceDelay = kAuto;
    QString pasteShortcut;  // empty: Cmd+V on macOS, Ctrl+V on Windows
    QString wordSeparators = QStringLiteral(" ,.?!;:\r\n\t()[]{}\"'");
    bool showNotifications = true;
    bool showIcon = true;
    QString language;  // "", "ru", "en"
    // Espanso packages (match/packages) come from other people: their shell / script variables
    // stay off unless this is turned on.
    bool allowPackageCommands = false;
};

// config/<name>.yml with filters: used while the matching application is in front.
struct AppConfig {
    QString filterExec;   // regex on the executable path
    QString filterClass;  // regex on the bundle identifier
    QString filterTitle;  // regex on the focused window title
    QVariantMap overrides;  // enable, backend, clipboard_threshold, ...
};

struct Config {
    QString root;
    Settings settings;
    QList<AppConfig> appConfigs;
    QList<Match> matches;
    QList<VarDef> globals;
    QStringList errors;    // shown in the menu; the rest of the config still works
    QStringList warnings;
    bool needsTitle() const
    {
        for (const AppConfig& a : appConfigs) {
            if (!a.filterTitle.isEmpty())
                return true;
        }
        return false;
    }
    QStringList files;     // every file that was read, for the reload watcher
};

}  // namespace typix
