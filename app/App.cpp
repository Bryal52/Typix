#include "App.h"

#include "Donate.h"

#include "Lang.h"
#include "Logo.h"
#include "Picker.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QTextDocument>
#include <QUrl>

namespace typix {

void Injector::run(const platform::Injection& job)
{
    qInfo("inject: %d backspaces, %lld chars, %s", job.backspaces, qint64(job.text.size()), job.paste ? "paste" : "keys");
    platform::inject(job);
    emit finished();
}

namespace {

// First run: the folder gets a commented default.yml, globals.yml and match/base.yml.
void ensureDefaults(const QString& root)
{
    const QList<QPair<QString, QString>> files = {
        {QStringLiteral(":/defaults/default.yml"), QStringLiteral("config/default.yml")},
        {QStringLiteral(":/defaults/globals.yml"), QStringLiteral("globals.yml")},
        {QStringLiteral(":/defaults/base.yml"), QStringLiteral("match/base.yml")},
    };
    const bool fresh = !QFileInfo::exists(root + QStringLiteral("/config/default.yml"))
                       && !QFileInfo::exists(root + QStringLiteral("/match"));
    for (const auto& [from, to] : files) {
        const QString target = root + QLatin1Char('/') + to;
        // globals.yml is created even in an existing folder: it is where Typix differs from Espanso.
        if (QFileInfo::exists(target) || (!fresh && !to.startsWith(QLatin1String("globals"))))
            continue;
        QDir().mkpath(QFileInfo(target).path());
        QFile::copy(from, target);
        QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
    }
}

}  // namespace

App::App()
{
    root_ = defaultRoot();
    injector_ = new Injector;
    injector_->moveToThread(&injectThread_);
    connect(&injectThread_, &QThread::finished, injector_, &QObject::deleteLater);
    connect(injector_, &Injector::finished, this, [this] {
        injecting_ = false;
        busy_ = false;
        lastInsert_.restart();
        undo_ = pendingUndo_;
        pendingUndo_ = {};
        if (undo_.armed)
            listener_.reportNext();
        matcher_.reset();
    });
    injectThread_.start();

    connect(&listener_, &platform::KeyListener::typed, this, &App::onTyped);
    connect(&listener_, &platform::KeyListener::backspace, this, &App::onBackspace);
    connect(&listener_, &platform::KeyListener::capturedKey, this, &Picker::key);
    connect(&listener_, &platform::KeyListener::reset, this, [this] {
        Picker::click();
        undo_.armed = false;
        matcher_.reset();
    });
    connect(&listener_, &platform::KeyListener::searchShortcut, this, &App::onSearch);
    connect(&listener_, &platform::KeyListener::toggleKey, this, [this] { setPaused(!paused_); });

    reloadTimer_.setSingleShot(true);
    reloadTimer_.setInterval(300);
    connect(&reloadTimer_, &QTimer::timeout, this, [this] {
        if (busy_) {
            reloadTimer_.start();
            return;
        }
        if (configSignature() == signature_) {
            watchFiles();  // a file replaced by an editor drops out of the watcher
            return;
        }
        reload(true);
    });
    connect(&watcher_, &QFileSystemWatcher::fileChanged, &reloadTimer_, qOverload<>(&QTimer::start));
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, &reloadTimer_, qOverload<>(&QTimer::start));

    accessTimer_.setInterval(1500);
    connect(&accessTimer_, &QTimer::timeout, this, &App::tryListen);
}

App::~App()
{
    injectThread_.quit();
    injectThread_.wait();
}

void App::start()
{
    ensureDefaults(root_);
    // The snippets hold personal data (IDs, phone numbers): other accounts on this computer
    // have no business reading them.
    QFile::setPermissions(root_, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // The keyboard first: triggers work while the menu is still being made.
    const bool trusted = platform::accessibilityTrusted(false);
    qInfo("start: version %s, config %s, accessibility %s", TYPIX_VERSION, qUtf8Printable(root_), trusted ? "yes" : "no");
    readConfig();
    if (trusted)
        tryListen();
    buildMenu();
    tray_.setIcon(trayIcon(false));
    showConfig(false);
    tray_.setToolTip(QStringLiteral("Typix"));
    tray_.setContextMenu(menu_);
    tray_.setVisible(config_.settings.showIcon);
    if (!platform::launchAtLogin() && !QFileInfo::exists(root_ + QStringLiteral("/.login-asked"))) {
        // Like Espanso's service: start with the system unless the person turns it off.
        platform::setLaunchAtLogin(true);
        QFile marker(root_ + QStringLiteral("/.login-asked"));
        (void)marker.open(QIODevice::WriteOnly);
    }
    if (trusted) {
        notify(typix::tr("msg.started", {QString::number(config_.matches.size()), QString::number(config_.globals.size())}));
    } else {
        platform::accessibilityTrusted(true);  // asks the person
        accessTimer_.start();
        updateMenu();
    }
    if (!config_.errors.isEmpty())
        notify(typix::tr("menu.errors", {QString::number(config_.errors.size())}));
}

void App::tryListen()
{
    const bool trusted = platform::accessibilityTrusted(false);
    if (!trusted || !listener_.start()) {
        if (trusted)
            qWarning("keyboard: the system refused the event tap");
        if (!accessTimer_.isActive())
            accessTimer_.start();
        updateMenu();
        return;
    }
    accessTimer_.stop();
    listener_.reportNext();
    qInfo("keyboard: listening");
    updateMenu();
}

// --- Config ------------------------------------------------------------------------------------

// The part the keyboard needs; the menu and the rest can follow.
void App::readConfig()
{
    qInfo("config: reading %s", qUtf8Printable(root_));
    config_ = loadConfig(root_);
    matcher_.setConfig(&config_);
    listener_.setInterest(matcher_.interest());
    listener_.setSearchShortcut(config_.settings.searchShortcut);
    listener_.setToggleKey(config_.settings.toggleKey);
}

void App::reload(bool announce)
{
    // Not in the middle of an expansion: the list and the insertion refer to the snippets by
    // their place in the config, and a new config would mix them up. It comes right after.
    if (busy_) {
        reloadTimer_.start();
        return;
    }
    readConfig();
    showConfig(announce);
}

void App::showConfig(bool announce)
{
    tray_.setVisible(config_.settings.showIcon);
    watchFiles();
    updateMenu();
    for (const QString& e : config_.errors)
        qWarning("%s", qUtf8Printable(e));
    for (const QString& w : config_.warnings)
        qWarning("%s", qUtf8Printable(w));
    if (announce) {
        notify(config_.errors.isEmpty()
                   ? typix::tr("msg.reloaded", {QString::number(config_.matches.size()), QString::number(config_.globals.size())})
                   : typix::tr("menu.errors", {QString::number(config_.errors.size())}));
    }
}

void App::watchFiles()
{
    // Only paths that are not watched yet: watching a folder again counts as a change on macOS,
    // and the config would be read over and over.
    const QStringList watched = watcher_.files() + watcher_.directories();
    QStringList paths = {root_, root_ + QStringLiteral("/config"), root_ + QStringLiteral("/match")};
    paths += config_.files;
    for (const QString& p : std::as_const(paths)) {
        if (QFileInfo::exists(p) && !watched.contains(p))
            watcher_.addPath(p);
    }
    signature_ = configSignature();
}

// Names, sizes and times of every config file: a reload happens only when this changes.
QString App::configSignature() const
{
    QStringList parts;
    QDirIterator it(root_, {QStringLiteral("*.yml"), QStringLiteral("*.yaml")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info = it.nextFileInfo();
        parts.append(QStringLiteral("%1|%2|%3").arg(info.filePath()).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch()));
    }
    parts.sort();
    return parts.join(QLatin1Char('\n'));
}

// --- Menu --------------------------------------------------------------------------------------

void App::buildMenu()
{
    menu_ = new QMenu;
    status_ = menu_->addAction(QString());
    status_->setEnabled(false);
    grant_ = menu_->addAction(typix::tr("menu.grant"), this, [] {
        platform::accessibilityTrusted(true);
        platform::openAccessibilitySettings();
    });
    errors_ = menu_->addAction(QString(), this, &App::showErrors);
    menu_->addSeparator();
    pause_ = menu_->addAction(typix::tr("menu.pause"), this, [this](bool on) { setPaused(on); });
    pause_->setCheckable(true);
    search_ = menu_->addAction(typix::tr("menu.search"), this, &App::onSearch);
    menu_->addSeparator();
    menu_->addAction(typix::tr("menu.globals"), this, [this] { platform::openInEditor(root_ + QStringLiteral("/globals.yml")); });
    menu_->addAction(typix::tr("menu.matches"), this, [this] { platform::openInEditor(root_ + QStringLiteral("/match/base.yml")); });
    menu_->addAction(typix::tr("menu.settings"), this, [this] {
        platform::openInEditor(root_ + QStringLiteral("/config/default.yml"));
    });
    menu_->addAction(typix::tr("menu.folder"), this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(root_)); });
    menu_->addAction(typix::tr("menu.reload"), this, [this] { reload(true); });
    menu_->addSeparator();
    login_ = menu_->addAction(typix::tr("menu.login"), this, [](bool on) { platform::setLaunchAtLogin(on); });
    login_->setCheckable(true);
    menu_->addAction(typix::tr("menu.about"), this, [this] {
        platform::activateSelf();
        QMessageBox box(QMessageBox::NoIcon, QStringLiteral("Typix"), typix::tr("msg.about", {QStringLiteral(TYPIX_VERSION), root_}));
        box.setIconPixmap(QPixmap::fromImage(appIcon(128)));
        box.exec();
    });
    menu_->addAction(coffeeIcon(), typix::tr("menu.donate"), this, [] { showDonateWindow(); });
    menu_->addAction(typix::tr("menu.quit"), qApp, &QApplication::quit);
    connect(menu_, &QMenu::aboutToShow, this, &App::updateMenu);
}

void App::updateMenu()
{
    if (!menu_)
        return;
    const bool listening = listener_.running();
    QString status;
    if (!listening)
        status = typix::tr("menu.status.no_access");
    else if (paused_)
        status = typix::tr("menu.status.paused");
    else if (platform::secureInputEnabled())
        status = typix::tr("menu.status.secure");
    else
        status = typix::tr("menu.status.running", {QString::number(config_.matches.size()), QString::number(config_.globals.size())});
    status_->setText(status);
    grant_->setVisible(!listening);
    errors_->setVisible(!config_.errors.isEmpty());
    errors_->setText(typix::tr("menu.errors", {QString::number(config_.errors.size())}));
    pause_->setChecked(paused_);
    search_->setText(typix::tr("menu.search") + (config_.settings.searchShortcut.compare(QLatin1String("off"), Qt::CaseInsensitive)
                                              ? QStringLiteral("  (%1)").arg(config_.settings.searchShortcut)
                                              : QString()));
    login_->setChecked(platform::launchAtLogin());
}

void App::setPaused(bool paused)
{
    paused_ = paused;
    matcher_.reset();
    undo_.armed = false;
    tray_.setIcon(trayIcon(paused_));
    updateMenu();
    notify(paused_ ? typix::tr("msg.paused") : typix::tr("msg.resumed"));
}

void App::notify(const QString& text)
{
    if (config_.settings.showNotifications && tray_.isVisible())
        tray_.showMessage(QStringLiteral("Typix"), text, trayIcon(false), 3000);
}

void App::showErrors()
{
    platform::activateSelf();
    QMessageBox box(QMessageBox::Warning, typix::tr("msg.errors_title"), typix::tr("msg.errors", {config_.errors.join(QStringLiteral("\n\n"))}));
    box.exec();
}

// --- Typing ------------------------------------------------------------------------------------

void App::onTyped(const QString& chars)
{
    undo_.armed = false;
    if (paused_ || busy_ || !config_.settings.enable) {
        matcher_.reset();
        return;
    }
    if (!keySeen_) {
        keySeen_ = true;
        qInfo("keyboard: the first key arrived");
    }
    if (const auto detection = matcher_.feed(chars))
        expand(*detection);
    // Why nothing happened, for the log: how much fitted, never what was typed.
    else if (const auto fitted = matcher_.givenUp(); fitted && *fitted > 1)
        qInfo("no trigger: only the first %d characters fitted one", *fitted);
}

void App::onBackspace()
{
    if (undo_.armed && !busy_ && !paused_) {
        undo_.armed = false;
        platform::Injection job;
        job.settings = undo_.settings;
        job.backspaces = undo_.deleteCount;
        job.text = undo_.restore;
        runInjection(job);
        return;
    }
    undo_.armed = false;
    matcher_.backspace();
}

void App::expand(const Detection& detection)
{
    const AppInfo front = platform::frontApp(config_.needsTitle());
    qInfo("trigger %s: %d snippet(s) in %s", qUtf8Printable(detection.typed), int(detection.matches.size()),
          qUtf8Printable(front.bundleId));
    const Settings settings = settingsFor(config_, front);
    if (!settings.enable)
        return;
    // The same trigger again right after its text went in is an echo, not a new request.
    if (detection.typed == lastTrigger_ && lastInsert_.isValid() && lastInsert_.elapsed() < 1500) {
        qWarning("trigger %s ignored: it was just expanded", qUtf8Printable(detection.typed));
        return;
    }
    lastTrigger_ = detection.typed;
    busy_ = true;
    popupShown_ = false;
    const qint64 prevPid = platform::frontTarget();
    if (detection.matches.size() == 1) {
        insert(config_.matches.at(detection.matches.first()), detection, prevPid, settings);
        return;
    }

    // Several snippets: the trigger goes away before the list shows. Web editors react to
    // what was typed (Jira opens emoji suggestions after ":"), and while the person chooses
    // they have time to settle, so the text is later pasted into a clean place.
    platform::Injection removal;
    removal.settings = settings;
    removal.backspaces = detection.deleteCount;
    platform::inject(removal);
    Detection removed = detection;
    removed.deleteCount = 0;

    QList<Match> candidates;
    QList<Picker::Item> items;
    Renderer previews(config_, *this);
    for (int i : detection.matches) {
        const Match& m = config_.matches.at(i);
        candidates.append(m);
        items.append({m.label.isEmpty() ? previews.preview(m) : m.label, detection.typed, m.replace});
    }
    const int chosen = pick(typix::tr("picker.choose"), items);
    qInfo("choice: %d", chosen);
    if (chosen < 0) {
        // Cancelled: the trigger comes back as it was typed.
        platform::Injection restore;
        restore.settings = settings;
        restore.text = detection.typed + detection.trailing;
        injectWhenFront(prevPid, restore);
        return;
    }
    insert(candidates.at(chosen), removed, prevPid, settings);
}

void App::onSearch()
{
    if (busy_ || paused_ || !listener_.running())
        return;
    busy_ = true;
    popupShown_ = true;
    const qint64 prevPid = platform::frontTarget();
    const Settings settings = settingsFor(config_, platform::frontApp(config_.needsTitle()));
    QList<Picker::Item> items;
    QList<int> indexes;
    Renderer previews(config_, *this);
    for (int i = 0; i < config_.matches.size(); ++i) {
        const Match& m = config_.matches.at(i);
        if (m.triggers.isEmpty())
            continue;
        items.append({m.label.isEmpty() ? previews.preview(m) : m.label, m.triggers.join(QStringLiteral("  ")),
                      m.searchTerms.join(QLatin1Char(' ')) + QLatin1Char(' ') + m.replace});
        indexes.append(i);
    }
    const int chosen = pick(typix::tr("picker.search"), items);
    if (chosen < 0) {
        platform::activateTarget(prevPid);
        busy_ = false;
        return;
    }
    const Match chosenMatch = config_.matches.at(indexes.at(chosen));
    insert(chosenMatch, Detection{}, prevPid, settings);
}

void App::insert(const Match& match, const Detection& detection, qint64 prevPid, const Settings& settings)
{
    Renderer renderer(config_, *this);
    const Rendered out = renderer.render(match, detection.typed, detection.captures);
    for (const QString& w : std::as_const(renderer.warnings))
        qWarning("%s", qUtf8Printable(w));
    if (out.cancelled) {
        if (!detection.typed.isEmpty() && detection.deleteCount == 0) {
            // The trigger went away before the list of snippets; it comes back.
            platform::Injection restore;
            restore.settings = settings;
            restore.text = detection.typed + detection.trailing;
            injectWhenFront(prevPid, restore);
            return;
        }
        if (popupShown_)
            platform::activateTarget(prevPid);
        busy_ = false;
        return;
    }

    platform::Injection job;
    job.settings = settings;
    job.backspaces = detection.deleteCount;
    switch (out.format) {
    case Match::Format::Html: {
        QTextDocument doc;
        doc.setHtml(out.text);
        job.html = out.text;
        job.text = doc.toPlainText();
        job.paste = true;
        break;
    }
    case Match::Format::Markdown: {
        QTextDocument doc;
        doc.setMarkdown(out.text);
        job.html = doc.toHtml();
        job.text = out.text;
        job.paste = true;
        break;
    }
    case Match::Format::Text:
        job.text = out.text;
        break;
    }
    job.text += detection.trailing;
    if (!out.imagePath.isEmpty()) {
        job.imagePath = out.imagePath;
        job.paste = true;
    }
    if (out.cursorBack > 0)
        job.cursorBack = out.cursorBack + visibleLength(detection.trailing);
    if (!job.paste) {
        if (match.forceMode == QLatin1String("clipboard"))
            job.paste = true;
        else if (match.forceMode == QLatin1String("keys"))
            job.paste = false;
        else if (settings.backend == QLatin1String("clipboard"))
            job.paste = true;
        else if (settings.backend == QLatin1String("auto"))
            job.paste = job.text.size() > settings.clipboardThreshold;
    }

    qInfo("insert: %d backspaces, %lld chars, %s", job.backspaces, qint64(job.text.size()), job.paste ? "paste" : "keys");
    pendingUndo_ = {};
    if (settings.undoBackspace && detection.deleteCount > 0 && out.format == Match::Format::Text
        && job.imagePath.isEmpty() && job.cursorBack == 0 && !job.text.isEmpty()) {
        pendingUndo_.armed = true;
        pendingUndo_.deleteCount = visibleLength(job.text) - 1;  // the person's Backspace removed one
        pendingUndo_.restore = detection.typed;
        pendingUndo_.settings = settings;
    }
    if (popupShown_)
        injectWhenFront(prevPid, job);
    else
        runInjection(job);
}

// After a list the keyboard goes back to the application first. The event loop keeps running
// meanwhile: macOS finishes the switch only then, and keys sent earlier land in the wrong place.
void App::injectWhenFront(qint64 target, const platform::Injection& job)
{
    platform::activateTarget(target);
    auto* timer = new QTimer(this);
    auto* elapsed = new QElapsedTimer;
    elapsed->start();
    connect(timer, &QTimer::timeout, this, [this, timer, elapsed, target, job] {
        const bool front = platform::frontTarget() == target;
        if (!front && elapsed->elapsed() < 1500)
            return;
        qInfo("focus back: %s after %lld ms", front ? "yes" : "no", elapsed->elapsed());
        timer->stop();  // fires once: deleteLater alone could let one more tick through
        timer->disconnect();
        timer->deleteLater();
        delete elapsed;
        runInjection(job);
    });
    timer->start(10);
}

void App::runInjection(const platform::Injection& job)
{
    // One insertion at a time: a second one while the first is on its way is a mistake.
    if (injecting_) {
        qWarning("insert skipped: another one is still running");
        return;
    }
    injecting_ = true;
    busy_ = true;
    matcher_.reset();
    QMetaObject::invokeMethod(injector_, [this, job] { injector_->run(job); }, Qt::QueuedConnection);
}

int App::pick(const QString& placeholder, const QList<Picker::Item>& items)
{
    popupShown_ = true;
    listener_.setCapture(true);
    QTimer alive;  // stops ticking only when Typix hangs
    connect(&alive, &QTimer::timeout, this, [this] { listener_.setCapture(true); });
    alive.start(1000);
    const int chosen = Picker::pick(placeholder, items);
    alive.stop();
    listener_.setCapture(false);
    return chosen;
}

// --- RenderHost --------------------------------------------------------------------------------

QString App::clipboardText()
{
    return QApplication::clipboard()->text();
}

std::optional<int> App::choose(const QString& title, const QStringList& labels)
{
    QList<Picker::Item> items;
    for (const QString& l : labels)
        items.append({l, QString(), QString()});
    popupShown_ = true;
    const int chosen = pick(title.isEmpty() ? typix::tr("picker.choose") : title, items);
    if (chosen < 0)
        return std::nullopt;
    return chosen;
}

}  // namespace typix
