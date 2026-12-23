#include "Config.h"

#include "Lang.h"

#include <yaml-cpp/yaml.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace typix {

QString defaultRoot()
{
    const QString env = qEnvironmentVariable("TYPIX_HOME");
    if (!env.isEmpty())
        return QDir::cleanPath(env);
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) + QStringLiteral("/Typix");
#else
    return QDir::homePath() + QStringLiteral("/Library/Application Support/Typix");
#endif
}

namespace {

const QStringList kVarTypes = {
    QStringLiteral("echo"), QStringLiteral("date"), QStringLiteral("shell"), QStringLiteral("script"),
    QStringLiteral("clipboard"), QStringLiteral("random"), QStringLiteral("choice"), QStringLiteral("match"),
};

QString scalar(const YAML::Node& n)
{
    return n && n.IsScalar() ? QString::fromStdString(n.Scalar()) : QString();
}

// YAML aliases (&a … *a) let a few hundred bytes stand for billions of values ("billion
// laughs": 454 bytes took 872 MB, 1.8 KB more than 4 GB). Converting gives up past these limits.
const int kMaxValues = 100000;
const int kMaxNesting = 64;
struct TooBig {};

QVariant toVariant(const YAML::Node& n, int& budget, int depth)
{
    if (--budget < 0 || depth > kMaxNesting)
        throw TooBig{};
    switch (n.Type()) {
    case YAML::NodeType::Scalar:
        return QString::fromStdString(n.Scalar());
    case YAML::NodeType::Sequence: {
        QVariantList list;
        for (const auto& item : n)
            list.append(toVariant(item, budget, depth + 1));
        return list;
    }
    case YAML::NodeType::Map: {
        QVariantMap map;
        for (const auto& kv : n)
            map.insert(scalar(kv.first), toVariant(kv.second, budget, depth + 1));
        return map;
    }
    default:
        return {};
    }
}

// Throws TooBig when the value is unreasonably large.
QVariant toVariant(const YAML::Node& n)
{
    int budget = kMaxValues;
    return toVariant(n, budget, 0);
}

bool truthy(const QVariant& v)
{
    const QString s = v.toString().trimmed().toLower();
    return s == QLatin1String("true") || s == QLatin1String("yes") || s == QLatin1String("on") || s == QLatin1String("1");
}

int lineOf(const YAML::Node& n)
{
    return n.Mark().is_null() ? 0 : n.Mark().line + 1;
}

void applySettings(Settings& s, const QVariantMap& m)
{
    auto has = [&](const char* k) { return m.contains(QLatin1String(k)); };
    auto get = [&](const char* k) { return m.value(QLatin1String(k)); };
    // Milliseconds; a slip like 100000 must not freeze the insertion for minutes.
    auto delay = [&](const char* k) { return qBound(0, get(k).toInt(), 5000); };
    if (has("enable")) s.enable = truthy(get("enable"));
    if (has("backend")) s.backend = get("backend").toString().trimmed().toLower();
    if (has("clipboard_threshold")) s.clipboardThreshold = get("clipboard_threshold").toInt();
    if (has("search_shortcut")) s.searchShortcut = get("search_shortcut").toString().trimmed();
    if (has("toggle_key")) s.toggleKey = get("toggle_key").toString().trimmed();
    if (has("undo_backspace")) s.undoBackspace = truthy(get("undo_backspace"));
    if (has("preserve_clipboard")) s.preserveClipboard = truthy(get("preserve_clipboard"));
    if (has("restore_clipboard_delay")) s.restoreClipboardDelay = delay("restore_clipboard_delay");
    if (has("pre_paste_delay")) s.prePasteDelay = delay("pre_paste_delay");
    if (has("paste_key_hold")) s.pasteKeyHold = delay("paste_key_hold");
    if (has("inject_delay")) s.injectDelay = delay("inject_delay");
    if (has("key_delay")) s.keyDelay = delay("key_delay");
    if (has("backspace_delay")) s.backspaceDelay = delay("backspace_delay");
    if (has("paste_shortcut")) s.pasteShortcut = get("paste_shortcut").toString().trimmed();
    if (has("word_separators")) {
        QString seps;
        for (const QVariant& v : get("word_separators").toList())
            seps += v.toString();
        if (!seps.isEmpty())
            s.wordSeparators = seps;
    }
    if (has("show_notifications")) s.showNotifications = truthy(get("show_notifications"));
    if (has("show_icon")) s.showIcon = truthy(get("show_icon"));
    if (has("language")) s.language = get("language").toString().trimmed().toLower();
    if (has("allow_package_commands")) s.allowPackageCommands = truthy(get("allow_package_commands"));
}

class Loader {
public:
    Loader(Config& cfg) : cfg(cfg) {}

    void load()
    {
        loadSettings();
        loadGlobalsFile(cfg.root + QStringLiteral("/globals.yml"));
        loadMatches();
    }

private:
    Config& cfg;
    QSet<QString> loadedMatchFiles;
    QHash<QString, bool> commandTrust;
    QSet<QString> globalNames;

    QString shown(const QString& path) const { return QDir(cfg.root).relativeFilePath(path); }

    // Commands are a way to run anything at all; they are taken only from files that are the
    // person's own: inside the config folder, owned by them and writable by nobody else (nor is
    // any folder on the way), and not a package someone else wrote.
    bool commandsAllowedIn(const QString& path)
    {
        if (auto it = commandTrust.constFind(path); it != commandTrust.cend())
            return *it;
        const bool allowed = checkCommandTrust(path);
        commandTrust.insert(path, allowed);
        return allowed;
    }

    bool checkCommandTrust(const QString& path) const
    {
        const QString root = QFileInfo(cfg.root).canonicalFilePath();
        const QString file = QFileInfo(path).canonicalFilePath();
        if (root.isEmpty() || file.isEmpty() || !file.startsWith(root + QLatin1Char('/')))
            return false;
        const QString packages = root + QStringLiteral("/match/packages/");
        if (file.startsWith(packages) && !cfg.settings.allowPackageCommands)
            return false;
#ifndef Q_OS_WIN
        for (QString p = file; p.size() >= root.size(); p = QFileInfo(p).path()) {
            const QFileInfo info(p);
            if (info.ownerId() != uint(getuid()))
                return false;
            if (info.permissions() & (QFile::WriteGroup | QFile::WriteOther))
                return false;
            if (p == root)
                break;
        }
#endif
        return true;
    }

    void error(const QString& file, int line, const QString& message)
    {
        cfg.errors.append(QStringLiteral("%1:%2 — %3").arg(shown(file)).arg(line).arg(message));
    }
    void warning(const QString& file, int line, const QString& message)
    {
        cfg.warnings.append(QStringLiteral("%1:%2 — %3").arg(shown(file)).arg(line).arg(message));
    }

    bool read(const QString& path, YAML::Node& out)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            error(path, 0, tr("err.read"));
            return false;
        }
        cfg.files.append(path);
        const QByteArray bytes = f.readAll();
        try {
            out = YAML::Load(bytes.toStdString());
        } catch (const YAML::Exception& e) {
            error(path, e.mark.is_null() ? 0 : e.mark.line + 1, QString::fromStdString(e.msg));
            return false;
        }
        return true;
    }

    // --- config/ ----------------------------------------------------------------------------

    void loadSettings()
    {
        const QDir dir(cfg.root + QStringLiteral("/config"));
        const QStringList names = dir.entryList({QStringLiteral("*.yml"), QStringLiteral("*.yaml")}, QDir::Files, QDir::Name);
        for (const QString& name : names) {
            const QString path = dir.filePath(name);
            YAML::Node doc;
            if (!read(path, doc) || !doc || doc.IsNull())
                continue;  // missing, unreadable or only comments
            if (!doc.IsMap()) {
                error(path, lineOf(doc), tr("err.not_map"));
                continue;
            }
            QVariantMap map;
            try {
                map = toVariant(doc).toMap();
            } catch (const TooBig&) {
                error(path, lineOf(doc), tr("err.too_big"));
                continue;
            }
            if (name == QLatin1String("default.yml") || name == QLatin1String("default.yaml")) {
                applySettings(cfg.settings, map);
                continue;
            }
            const QString os = map.value(QStringLiteral("filter_os")).toString().toLower();
            if (!os.isEmpty() && os != QLatin1String("macos"))
                continue;
            AppConfig app;
            app.filterExec = map.value(QStringLiteral("filter_exec")).toString();
            app.filterClass = map.value(QStringLiteral("filter_class")).toString();
            app.filterTitle = map.value(QStringLiteral("filter_title")).toString();
            app.overrides = map;
            for (const QString* re : {&app.filterExec, &app.filterClass, &app.filterTitle}) {
                if (!re->isEmpty() && !QRegularExpression(*re).isValid())
                    error(path, 0, tr("err.regex", {*re}));
            }
            if (app.filterExec.isEmpty() && app.filterClass.isEmpty() && app.filterTitle.isEmpty())
                warning(path, 0, tr("warn.no_filter"));
            else
                cfg.appConfigs.append(app);
        }
    }

    // --- variables --------------------------------------------------------------------------

    // name: given by globals.yml's key instead of a "name:" field.
    bool parseVar(const YAML::Node& n, const QString& file, VarDef& v, const QString& name = {})
    {
        if (!n.IsMap()) {
            error(file, lineOf(n), tr("err.var_not_map"));
            return false;
        }
        v.name = name.isEmpty() ? scalar(n["name"]).trimmed() : name;
        v.type = scalar(n["type"]).trimmed().toLower();
        v.source = file;
        v.commandsAllowed = commandsAllowedIn(file);
        if (v.name.isEmpty()) {
            error(file, lineOf(n), tr("err.var_name"));
            return false;
        }
        if (!kVarTypes.contains(v.type)) {
            error(file, lineOf(n), tr("err.var_type", {v.name, v.type}));
            return false;
        }
        if (n["params"]) {
            try {
                v.params = toVariant(n["params"]).toMap();
            } catch (const TooBig&) {
                error(file, lineOf(n), tr("err.too_big"));
                return false;
            }
        }
        if (n["inject_vars"])
            v.injectVars = truthy(scalar(n["inject_vars"]));
        return true;
    }

    void addGlobal(const VarDef& v, const QString& file, int line)
    {
        if (globalNames.contains(v.name)) {
            warning(file, line, tr("warn.global_dup", {v.name}));
            return;
        }
        globalNames.insert(v.name);
        cfg.globals.append(v);
    }

    void addGlobalList(const YAML::Node& list, const QString& file)
    {
        if (!list.IsSequence()) {
            error(file, lineOf(list), tr("err.not_list", {QStringLiteral("global_vars")}));
            return;
        }
        for (const auto& item : list) {
            VarDef v;
            if (parseVar(item, file, v))
                addGlobal(v, file, lineOf(item));
        }
    }

    // globals.yml: "name: value" for plain text, "name: {type: …, params: …}" for the rest,
    // and Espanso's "global_vars:" list is understood as well.
    void loadGlobalsFile(const QString& path)
    {
        if (!QFileInfo::exists(path))
            return;
        YAML::Node doc;
        if (!read(path, doc) || !doc || doc.IsNull())
            return;
        if (!doc.IsMap()) {
            error(path, lineOf(doc), tr("err.not_map"));
            return;
        }
        for (const auto& kv : doc) {
            const QString name = scalar(kv.first).trimmed();
            const YAML::Node& value = kv.second;
            if (name == QLatin1String("global_vars")) {
                addGlobalList(value, path);
                continue;
            }
            VarDef v;
            v.name = name;
            v.source = path;
            v.commandsAllowed = commandsAllowedIn(path);
            if (value.IsScalar() || value.IsNull()) {
                v.type = QStringLiteral("echo");
                v.params.insert(QStringLiteral("echo"), scalar(value));
            } else if (value.IsMap() && value["type"]) {
                // No YAML::Clone: it would expand an alias bomb as well.
                if (!parseVar(value, path, v, name))
                    continue;
            } else {
                error(path, lineOf(value), tr("err.global_format", {name}));
                continue;
            }
            addGlobal(v, path, lineOf(kv.first));
        }
    }

    // --- match/ -----------------------------------------------------------------------------

    void loadMatches()
    {
        const QString dir = cfg.root + QStringLiteral("/match");
        QStringList paths;
        QDirIterator it(dir, {QStringLiteral("*.yml"), QStringLiteral("*.yaml")}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            // Files starting with "_" are only read when another file imports them (as in Espanso).
            if (!QFileInfo(path).fileName().startsWith(QLatin1Char('_')))
                paths.append(path);
        }
        std::sort(paths.begin(), paths.end());
        for (const QString& path : paths)
            loadMatchFile(path);
    }

    void loadMatchFile(const QString& path)
    {
        const QString canonical = QFileInfo(path).canonicalFilePath();
        if (canonical.isEmpty() || loadedMatchFiles.contains(canonical))
            return;
        loadedMatchFiles.insert(canonical);
        YAML::Node doc;
        if (!read(path, doc) || !doc || doc.IsNull())
            return;
        if (!doc.IsMap()) {
            error(path, lineOf(doc), tr("err.not_map"));
            return;
        }
        if (const YAML::Node imports = doc["imports"]) {
            if (!imports.IsSequence()) {
                error(path, lineOf(imports), tr("err.not_list", {QStringLiteral("imports")}));
            } else {
                for (const auto& item : imports) {
                    const QString rel = scalar(item);
                    const QString target = QFileInfo(rel).isAbsolute() ? rel : QFileInfo(path).dir().filePath(rel);
                    if (!QFileInfo::exists(target))
                        error(path, lineOf(item), tr("err.import_missing", {rel}));
                    else
                        loadMatchFile(target);
                }
            }
        }
        // Unlike Espanso, global_vars of any file are seen by every snippet in every file.
        if (const YAML::Node globals = doc["global_vars"])
            addGlobalList(globals, path);
        if (const YAML::Node matches = doc["matches"]) {
            if (!matches.IsSequence()) {
                error(path, lineOf(matches), tr("err.not_list", {QStringLiteral("matches")}));
                return;
            }
            for (const auto& item : matches)
                parseMatch(item, path);
        }
    }

    void parseMatch(const YAML::Node& n, const QString& file)
    {
        const int line = lineOf(n);
        if (!n.IsMap()) {
            error(file, line, tr("err.match_not_map"));
            return;
        }
        Match m;
        m.source = file;
        m.line = line;
        if (n["trigger"])
            m.triggers.append(scalar(n["trigger"]));
        if (const YAML::Node list = n["triggers"]) {
            if (list.IsSequence()) {
                for (const auto& t : list)
                    m.triggers.append(scalar(t));
            } else {
                error(file, lineOf(list), tr("err.not_list", {QStringLiteral("triggers")}));
            }
        }
        m.triggers.removeAll(QString());
        m.regex = scalar(n["regex"]);
        if (!m.regex.isEmpty() && !QRegularExpression(m.regex).isValid()) {
            error(file, line, tr("err.regex", {m.regex}));
            return;
        }
        if (m.triggers.isEmpty() && m.regex.isEmpty()) {
            error(file, line, tr("err.no_trigger"));
            return;
        }
        if (n["form"]) {
            error(file, line, tr("err.form"));
            return;
        }
        if (n["replace"]) {
            m.replace = scalar(n["replace"]);
        } else if (n["html"]) {
            m.replace = scalar(n["html"]);
            m.format = Match::Format::Html;
        } else if (n["markdown"]) {
            m.replace = scalar(n["markdown"]);
            m.format = Match::Format::Markdown;
        } else if (n["image_path"]) {
            m.imagePath = scalar(n["image_path"]).replace(QStringLiteral("$CONFIG"), cfg.root);
        } else {
            error(file, line, tr("err.no_replace", {m.triggers.value(0, m.regex)}));
            return;
        }
        if (const YAML::Node vars = n["vars"]) {
            if (!vars.IsSequence()) {
                error(file, lineOf(vars), tr("err.not_list", {QStringLiteral("vars")}));
            } else {
                for (const auto& item : vars) {
                    VarDef v;
                    if (parseVar(item, file, v))
                        m.vars.append(v);
                }
            }
        }
        const bool word = truthy(scalar(n["word"]));
        m.leftWord = word || truthy(scalar(n["left_word"]));
        m.rightWord = word || truthy(scalar(n["right_word"]));
        m.propagateCase = truthy(scalar(n["propagate_case"]));
        if (n["uppercase_style"])
            m.uppercaseStyle = scalar(n["uppercase_style"]).trimmed().toLower();
        m.forceMode = scalar(n["force_mode"]).trimmed().toLower();
        m.label = scalar(n["label"]);
        if (const YAML::Node terms = n["search_terms"]; terms && terms.IsSequence()) {
            for (const auto& t : terms)
                m.searchTerms.append(scalar(t));
        }
        cfg.matches.append(m);
    }
};

bool filterFits(const QString& pattern, const QString& value)
{
    return pattern.isEmpty() || QRegularExpression(pattern).match(value).hasMatch();
}

}  // namespace

Config loadConfig(const QString& root)
{
    Config cfg;
    cfg.root = QDir::cleanPath(root);
    Loader(cfg).load();
    return cfg;
}

Settings loadSettings(const QString& root)
{
    Settings s;
    for (const char* name : {"/config/default.yml", "/config/default.yaml"}) {
        QFile f(root + QLatin1String(name));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        try {
            const YAML::Node doc = YAML::Load(f.readAll().toStdString());
            if (doc && doc.IsMap())
                applySettings(s, toVariant(doc).toMap());
        } catch (const YAML::Exception&) {
            // loadConfig reports it with the file and line
        } catch (const TooBig&) {
            // the same
        }
        break;
    }
    return s;
}

static void settlePauses(Settings& s, bool plain)
{
    auto settle = [plain](int& value, int web, int fast) {
        if (value == Settings::kAuto)
            value = plain ? fast : web;
    };
    settle(s.prePasteDelay, 100, 10);
    settle(s.pasteKeyHold, 120, 30);
    settle(s.backspaceDelay, 5, 1);
}

Settings settingsFor(const Config& config, const AppInfo& app)
{
    Settings s = config.settings;
    for (const AppConfig& a : config.appConfigs) {
        if (filterFits(a.filterExec, app.exec) && filterFits(a.filterClass, app.bundleId)
            && filterFits(a.filterTitle, app.title))
            applySettings(s, a.overrides);
    }
    settlePauses(s, app.plain);
    return s;
}

}  // namespace typix
