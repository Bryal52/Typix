#pragma once
// The menu bar application: reads the config, listens to the keyboard, expands snippets.

#include "Config.h"
#include "Matcher.h"
#include "Picker.h"
#include "Platform.h"
#include "Renderer.h"

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QObject>
#include <QSystemTrayIcon>
#include <QThread>
#include <QTimer>

class QAction;
class QMenu;

namespace typix {

class Injector : public QObject {
    Q_OBJECT
public:
    void run(const platform::Injection& job);
signals:
    void finished();
};

class App : public QObject, public RenderHost {
    Q_OBJECT
public:
    App();
    ~App() override;
    void start();

    // RenderHost
    QString clipboardText() override;
    std::optional<int> choose(const QString& title, const QStringList& labels) override;

private:
    void readConfig();
    void reload(bool announce);
    void showConfig(bool announce);
    void watchFiles();
    QString configSignature() const;
    void buildMenu();
    void updateMenu();
    void tryListen();
    void setPaused(bool paused);
    void notify(const QString& text);
    void showErrors();

    void onTyped(const QString& chars);
    void onBackspace();
    void onSearch();
    void expand(const Detection& detection);
    // Renders the snippet and inserts it after removing `backspaces` characters.
    void insert(const Match& match, const Detection& detection, qint64 prevPid, const Settings& settings);
    void injectWhenFront(qint64 target, const platform::Injection& job);
    void runInjection(const platform::Injection& job);
    // The list, with the keyboard listener handing it the keys while it is open.
    int pick(const QString& placeholder, const QList<Picker::Item>& items);

    QString root_;
    Config config_;
    Matcher matcher_;
    platform::KeyListener listener_;
    QSystemTrayIcon tray_;
    QMenu* menu_ = nullptr;
    QAction* status_ = nullptr;
    QAction* grant_ = nullptr;
    QAction* errors_ = nullptr;
    QAction* pause_ = nullptr;
    QAction* search_ = nullptr;
    QAction* login_ = nullptr;
    QThread injectThread_;
    Injector* injector_ = nullptr;
    QFileSystemWatcher watcher_;
    QTimer reloadTimer_;
    QTimer accessTimer_;
    QString signature_;
    bool keySeen_ = false;
    bool paused_ = false;
    bool busy_ = false;        // a list is open or text is being inserted
    bool popupShown_ = false;  // a list was shown during the current expansion
    bool injecting_ = false;   // an insertion is on its way
    QString lastTrigger_;
    QElapsedTimer lastInsert_;

    // Backspace right after an expansion brings the trigger back (undo_backspace).
    struct Undo {
        bool armed = false;
        int deleteCount = 0;
        QString restore;
        Settings settings;
    } undo_;
    Undo pendingUndo_;
};

}  // namespace typix
