#pragma once
// Everything that talks to the operating system. Only macOS for now; Windows gets its own file.

#include "Config.h"
#include "KeyFilter.h"

#include <QObject>
#include <memory>

namespace typix::platform {

// Watches the keyboard of the whole system on a thread of its own. Signals arrive in the
// thread that owns the object (the main thread). Typix's own key events are not reported.
class KeyListener : public QObject {
    Q_OBJECT
public:
    explicit KeyListener(QObject* parent = nullptr);
    ~KeyListener() override;

    // False when the system refused (no Accessibility permission yet).
    bool start();
    bool running() const;
    // "ALT+SPACE", "CTRL+SHIFT+T", "OFF". Typix swallows that key combination.
    void setSearchShortcut(const QString& shortcut);
    // "ALT", "LEFT_CTRL", "OFF": pressed twice quickly, pauses or resumes Typix.
    void setToggleKey(const QString& key);
    // Typed characters that cannot belong to a trigger are not reported.
    void setInterest(const KeyInterest& interest);
    // Report the next key whatever it is (it ends the chance to undo an expansion).
    void reportNext();
    // Repeated while the list is open: a few seconds without it and the keyboard goes back to the
    // applications, so a hang can never keep it.
    // While on, keys go to capturedKey instead of the application (Typix's list is open).
    void setCapture(bool on);
    // For tests: a key press handled as if the system had delivered it; nothing is sent anywhere.
    // True when the application would still get the key.
    bool simulate(int keyCode, unsigned long long flags, const QString& text);

signals:
    void typed(const QString& chars);
    void backspace();
    void reset();          // click, arrows, shortcuts: the typed text is no longer a trigger
    void searchShortcut();
    void toggleKey();
    // key: Qt::Key_Up / Down / PageUp / PageDown / Return / Escape / Backspace, otherwise 0 with the text.
    void capturedKey(int key, const QString& text);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// One insertion: remove what was typed, then put the text in.
struct Injection {
    int backspaces = 0;
    bool paste = false;   // through the clipboard (otherwise typed as keys)
    QString text;         // plain text
    QString html;         // when set, pasted as rich text with text as the plain alternative
    QString imagePath;    // when set, pasted as a picture
    int cursorBack = 0;   // Left arrow presses afterwards
    Settings settings;    // delays, paste shortcut, clipboard restoring
};

// Sends key events; blocks for the duration, so it is called on a worker thread.
void inject(const Injection& job);

bool accessibilityTrusted(bool prompt);
void openAccessibilitySettings();
bool secureInputEnabled();
// Whether the system lets Typix send key events (asks nothing, sends nothing).
bool canSendKeys();

// The window title costs a question to that application: only for configs with filter_title.
AppInfo frontApp(bool withTitle);
// Where the keyboard goes now: the application on macOS, the window on Windows.
qint64 frontTarget();
// Brings Typix's visible window (the list) to the front and gives it the keyboard.
void activateSelf();

void activateTarget(qint64 target);

bool launchAtLogin();
void setLaunchAtLogin(bool on);

// Opens a text file in the editor the system uses for it (TextEdit when there is none).
void openInEditor(const QString& path);

}  // namespace typix::platform
