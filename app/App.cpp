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
#include <QRegularExpression>
#include <QTextDocument>
#include <QUrl>

namespace typix {

void Injector::run(const platform::Injection& job)
{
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
        QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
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
        busy_ = false;
        undo_ = pendingUndo_;
        pendingUndo_ = {};
        matcher_.reset();
    });
    injectThread_.start();

    connect(&listener_, &platform::KeyListener::typed, this, &App::onTyped);
    connect(&listener_, &platform::KeyListener::backspace, this, &App::onBackspace);
    connect(&listener_, &platform::KeyListener::reset, this, [this] {
        undo_.armed = false;
        matcher_.reset();
    });
    connect(&listener_, &platform::KeyListener::searchShortcut, this, &App::onSearch);
    connect(&listener_, &platform::KeyListener::toggleKey, this, [this] { setPaused(!paused_); });

    reloadTimer_.setSingleShot(true);
    reloadTimer_.setInterval(300);
    connect(&reloadTimer_, &QTimer::timeout, this, [this] {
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
    buildMenu();
    tray_.setIcon(trayIcon(false));
    reload(false);
    tray_.setToolTip(QStringLiteral("Typix"));
    tray_.setContextMenu(menu_);
    tray_.setVisible(config_.settings.showIcon);
    if (!platform::launchAtLogin() && !QFileInfo::exists(root_ + QStringLiteral("/.login-asked"))) {
        // Like Espanso's service: start with the system unless the person turns it off.
        platform::setLaunchAtLogin(true);
        QFile marker(root_ + QStringLiteral("/.login-asked"));
        (void)marker.open(QIODevice::WriteOnly);
    }
    const bool trusted = platform::accessibilityTrusted(true);
    qInfo("start: version %s, config %s, accessibility %s", TYPIX_VERSION, qUtf8Printable(root_), trusted ? "yes" : "no");
    if (trusted) {
        tryListen();
        notify(typix::tr("msg.started", {QString::number(config_.matches.size()), QString::number(config_.globals.size())}));
    } else {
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
    qInfo("keyboard: listening");
    updateMenu();
}

// --- Config ------------------------------------------------------------------------------------

void App::reload(bool announce)
{
    qInfo("config: reading %s", qUtf8Printable(root_));
    config_ = loadConfig(root_);
    matcher_.setConfig(&config_);
    listener_.setSearchShortcut(config_.settings.searchShortcut);
    listener_.setToggleKey(config_.settings.toggleKey);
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
    if (const auto detection = matcher_.feed(chars))
        expand(*detection);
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
    const AppInfo front = platform::frontApp();
    qInfo("trigger %s: %d snippet(s) in %s", qUtf8Printable(detection.typed), int(detection.matches.size()),
          qUtf8Printable(front.bundleId));
    const Settings settings = settingsFor(config_, front);
    if (!settings.enable)
        return;
    busy_ = true;
    popupShown_ = false;
    const qint64 prevPid = platform::frontTarget();
    int index = detection.matches.first();
    if (detection.matches.size() > 1) {
        QList<Picker::Item> items;
        for (int i : detection.matches) {
            const Match& m = config_.matches.at(i);
            items.append({m.label.isEmpty() ? preview(m) : m.label, detection.typed, m.replace});
        }
        popupShown_ = true;
        const int chosen = Picker::pick(typix::tr("picker.choose"), items);
        qInfo("choice: %d", chosen);
        if (chosen < 0) {
            platform::activateTarget(prevPid);
            busy_ = false;
            return;
        }
        index = detection.matches.at(chosen);
    }
    insert(config_.matches.at(index), detection, prevPid);
}

void App::onSearch()
{
    if (busy_ || paused_ || !listener_.running())
        return;
    busy_ = true;
    popupShown_ = true;
    const qint64 prevPid = platform::frontTarget();
    QList<Picker::Item> items;
    QList<int> indexes;
    for (int i = 0; i < config_.matches.size(); ++i) {
        const Match& m = config_.matches.at(i);
        if (m.triggers.isEmpty())
            continue;
        items.append({m.label.isEmpty() ? preview(m) : m.label, m.triggers.join(QStringLiteral("  ")),
                      m.searchTerms.join(QLatin1Char(' ')) + QLatin1Char(' ') + m.replace});
        indexes.append(i);
    }
    const int chosen = Picker::pick(typix::tr("picker.search"), items);
    if (chosen < 0) {
        platform::activateTarget(prevPid);
        busy_ = false;
        return;
    }
    insert(config_.matches.at(indexes.at(chosen)), Detection{}, prevPid);
}

void App::insert(const Match& match, const Detection& detection, qint64 prevPid)
{
    const Settings settings = settingsFor(config_, platform::frontApp());
    Renderer renderer(config_, *this);
    const Rendered out = renderer.render(match, detection.typed, detection.captures);
    for (const QString& w : std::as_const(renderer.warnings))
        qWarning("%s", qUtf8Printable(w));
    if (popupShown_) {
        // Give the keyboard back to the application the text is meant for.
        platform::activateTarget(prevPid);
        platform::waitFront(prevPid, 1000);
    }
    if (out.cancelled) {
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
    runInjection(job);
}

void App::runInjection(const platform::Injection& job)
{
    busy_ = true;
    matcher_.reset();
    QMetaObject::invokeMethod(injector_, [this, job] { injector_->run(job); }, Qt::QueuedConnection);
}

// First line of the snippet with plain global variables filled in, for the lists.
QString App::preview(const Match& match)
{
    if (!match.imagePath.isEmpty())
        return QFileInfo(match.imagePath).fileName();
    QString text;
    for (const QString& line : match.replace.split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty()) {
            text = line.trimmed();
            break;
        }
    }
    static const QRegularExpression placeholder(QStringLiteral(R"(\{\{\s*([^{}\s]+?)\s*\}\})"));
    Renderer renderer(config_, *this);
    QString out;
    qsizetype last = 0;
    auto it = placeholder.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        bool plain = false;
        for (const VarDef& v : config_.globals)
            plain = plain || (v.name == m.captured(1) && v.type == QLatin1String("echo"));
        const auto value = plain ? renderer.global(m.captured(1)) : std::nullopt;
        out += value ? *value : m.captured(0);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    return out.left(120);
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
    const int chosen = Picker::pick(title.isEmpty() ? typix::tr("picker.choose") : title, items);
    if (chosen < 0)
        return std::nullopt;
    return chosen;
}

}  // namespace typix
