#include "Renderer.h"

#include "DateFormat.h"
#include "Lang.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QTextBoundaryFinder>

namespace typix {

namespace {

const int kMaxDepth = 16;
const QString kCursor = QStringLiteral("$|$");

const QRegularExpression& placeholder()
{
    static const QRegularExpression re(QStringLiteral(R"(\{\{\s*([^{}\s]+?)\s*\}\})"));
    return re;
}

QString envName(const QString& var)
{
    QString s = var.toUpper();
    for (QChar& c : s) {
        if (!c.isLetterOrNumber())
            c = QLatin1Char('_');
    }
    return s;
}

QString capitalizeFirst(const QString& text)
{
    QString s = text;
    for (int i = 0; i < s.size(); ++i) {
        if (s.at(i).isLetter()) {
            s[i] = s.at(i).toUpper();
            break;
        }
    }
    return s;
}

QString capitalizeWords(const QString& text)
{
    QString s = text;
    bool start = true;
    for (int i = 0; i < s.size(); ++i) {
        if (s.at(i).isLetter()) {
            if (start)
                s[i] = s.at(i).toUpper();
            start = false;
        } else if (s.at(i).isSpace()) {
            start = true;
        }
    }
    return s;
}

}  // namespace

int visibleLength(const QString& text)
{
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    int count = 0;
    while (finder.toNextBoundary() != -1)
        ++count;
    return count;
}

QString applyCase(const QString& text, const QString& trigger, const QString& typed, const QString& style)
{
    Q_UNUSED(trigger);
    QString letters;
    for (QChar c : typed) {
        if (c.isLetter())
            letters += c;
    }
    if (letters.isEmpty() || !letters.at(0).isUpper())
        return text;
    const bool allUpper = letters.size() > 1 && letters == letters.toUpper();
    if (!allUpper)
        return capitalizeFirst(text);
    if (style == QLatin1String("capitalize"))
        return capitalizeFirst(text);
    if (style == QLatin1String("capitalize_words"))
        return capitalizeWords(text);
    return text.toUpper();
}

struct Renderer::Scope {
    QHash<QString, const VarDef*> locals;
    QHash<QString, QString> captures;
    QHash<QString, QString> values;  // already evaluated, so a variable runs once per expansion
    QSet<QString> resolving;         // guards against {{a}} → {{b}} → {{a}}
};

static bool commandsOff = false;

void Renderer::setCommandsOff(bool off)
{
    commandsOff = off;
}

Renderer::Renderer(const Config& config, RenderHost& host) : config_(config), host_(host)
{
    for (const VarDef& v : config_.globals)
        globals_.insert(v.name, &v);
}

Rendered Renderer::render(const Match& match, const QString& typed, const QHash<QString, QString>& captures)
{
    cancelled_ = false;
    Rendered out;
    out.format = match.format;
    out.imagePath = match.imagePath;
    Scope scope;
    for (const VarDef& v : match.vars)
        scope.locals.insert(v.name, &v);
    scope.captures = captures;

    QString text = fill(match.replace, scope, 0);
    if (cancelled_) {
        out.cancelled = true;
        return out;
    }
    if (match.propagateCase && !typed.isEmpty()) {
        for (const QString& t : match.triggers) {
            if (t.compare(typed, Qt::CaseInsensitive) == 0) {
                text = applyCase(text, t, typed, match.uppercaseStyle);
                break;
            }
        }
    }
    const int cursor = text.indexOf(kCursor);
    if (cursor >= 0) {
        if (match.format == Match::Format::Text)
            out.cursorBack = visibleLength(text.mid(cursor + kCursor.size()));
        text.remove(cursor, kCursor.size());
    }
    out.text = text;
    return out;
}

QString Renderer::preview(const Match& match)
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
    QString out;
    qsizetype last = 0;
    auto it = placeholder().globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        const VarDef* var = globals_.value(m.captured(1), nullptr);
        const bool plain = var && (var->type == QLatin1String("echo") || var->type == QLatin1String("date"));
        const auto value = plain ? global(m.captured(1)) : std::nullopt;
        out += value ? *value : m.captured(0);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    return out.left(120);
}

std::optional<QString> Renderer::global(const QString& name)
{
    cancelled_ = false;
    Scope scope;
    return resolve(name, scope, 0);
}

QString Renderer::fill(const QString& text, Scope& scope, int depth)
{
    QString out;
    qsizetype last = 0;
    auto it = placeholder().globalMatch(text);
    while (it.hasNext() && !cancelled_) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        const QString name = m.captured(1);
        if (const auto value = resolve(name, scope, depth))
            out += *value;
        else
            out += m.captured(0);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    return out;
}

std::optional<QString> Renderer::resolve(const QString& name, Scope& scope, int depth)
{
    if (scope.captures.contains(name))
        return scope.captures.value(name);
    if (scope.values.contains(name))
        return scope.values.value(name);
    const VarDef* var = scope.locals.value(name, nullptr);
    if (!var)
        var = globals_.value(name, nullptr);
    if (!var) {
        warnings.append(tr("warn.unknown_var", {name}));
        return std::nullopt;
    }
    if (depth > kMaxDepth || scope.resolving.contains(name)) {
        warnings.append(tr("warn.var_loop", {name}));
        return std::nullopt;
    }
    scope.resolving.insert(name);
    const auto value = evaluate(*var, scope, depth + 1);
    scope.resolving.remove(name);
    if (value)
        scope.values.insert(name, *value);
    return value;
}

QString Renderer::fillCommand(const QString& text, Scope& scope, int depth, Shell shell)
{
    QString out;
    qsizetype last = 0;
    auto it = placeholder().globalMatch(text);
    while (it.hasNext() && !cancelled_) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        const QString name = m.captured(1);
        if (resolve(name, scope, depth)) {
            const QString var = QStringLiteral("TYPIX_") + envName(name);
            switch (shell) {
            case Shell::Posix: out += QStringLiteral("\"$") + var + QLatin1Char('"'); break;
            case Shell::PowerShell: out += QStringLiteral("$env:") + var; break;
            case Shell::Cmd: out += QLatin1Char('!') + var + QLatin1Char('!'); break;
            }
        } else {
            out += m.captured(0);
        }
        last = m.capturedEnd();
    }
    out += text.mid(last);
    return out;
}

QVariant Renderer::fillParams(const QVariant& value, Scope& scope, int depth)
{
    if (value.typeId() == QMetaType::QVariantList) {
        QVariantList list;
        for (const QVariant& v : value.toList())
            list.append(fillParams(v, scope, depth));
        return list;
    }
    if (value.typeId() == QMetaType::QVariantMap) {
        QVariantMap map = value.toMap();
        for (auto it = map.begin(); it != map.end(); ++it)
            it.value() = fillParams(it.value(), scope, depth);
        return map;
    }
    return fill(value.toString(), scope, depth);
}

std::optional<QString> Renderer::evaluate(const VarDef& var, Scope& scope, int depth)
{
    // random and choice fill in only the option that was picked.
    const bool lazyLists = var.type == QLatin1String("random") || var.type == QLatin1String("choice");
    const QVariantMap p = var.injectVars && !lazyLists ? fillParams(var.params, scope, depth).toMap() : var.params;
    if (cancelled_)
        return std::nullopt;

    if (var.type == QLatin1String("echo"))
        return p.value(QStringLiteral("echo")).toString();

    if (var.type == QLatin1String("date")) {
        QDateTime now = QDateTime::currentDateTime();
        now = now.addSecs(p.value(QStringLiteral("offset")).toLongLong());
        const QString localeName = p.value(QStringLiteral("locale")).toString().replace(QLatin1Char('-'), QLatin1Char('_'));
        const QLocale locale = localeName.isEmpty() ? QLocale(QLocale::English) : QLocale(localeName);
        return formatDate(now, p.value(QStringLiteral("format"), QStringLiteral("%H:%M")).toString(), locale);
    }

    if (var.type == QLatin1String("clipboard"))
        return host_.clipboardText();

    if (var.type == QLatin1String("random")) {
        const QVariantList choices = var.params.value(QStringLiteral("choices")).toList();
        if (choices.isEmpty())
            return QString();
        const QString pick = choices.at(QRandomGenerator::global()->bounded(int(choices.size()))).toString();
        return var.injectVars ? fill(pick, scope, depth) : pick;
    }

    if (var.type == QLatin1String("choice")) {
        QStringList labels, ids;
        for (const QVariant& v : var.params.value(QStringLiteral("values")).toList()) {
            if (v.typeId() == QMetaType::QVariantMap) {
                const QVariantMap m = v.toMap();
                ids.append(m.value(QStringLiteral("id")).toString());
                labels.append(m.value(QStringLiteral("label"), ids.last()).toString());
            } else {
                ids.append(v.toString());
                labels.append(v.toString());
            }
        }
        const auto chosen = host_.choose(var.name, labels);
        if (!chosen) {
            cancelled_ = true;
            return std::nullopt;
        }
        return var.injectVars ? fill(ids.value(*chosen), scope, depth) : ids.value(*chosen);
    }

    if (var.type == QLatin1String("match")) {
        const QString trigger = p.value(QStringLiteral("trigger")).toString();
        for (const Match& m : config_.matches) {
            if (m.triggers.contains(trigger)) {
                if (depth > kMaxDepth)
                    break;
                Scope inner;
                for (const VarDef& v : m.vars)
                    inner.locals.insert(v.name, &v);
                QString text = fill(m.replace, inner, depth + 1);
                return text.remove(kCursor);
            }
        }
        warnings.append(tr("warn.no_match", {trigger}));
        return QString();
    }

    // shell and script: a program whose output is the value.
    if (commandsOff) {
        warnings.append(tr("warn.commands_off", {var.name}));
        return QString();
    }
    if (!var.commandsAllowed) {
        warnings.append(tr("warn.command_untrusted", {var.name, QDir(config_.root).relativeFilePath(var.source)}));
        return QString();
    }
    QString program;
    QStringList args;
    QString nativeArgs;  // cmd.exe reads its command line as is, without Qt's quoting
    if (var.type == QLatin1String("shell")) {
        // Variables reach the command through the environment, never as part of its text:
        // a value copied from somewhere (clipboard, a regex group) cannot become a command.
        const QString rawCmd = var.params.value(QStringLiteral("cmd")).toString();
#ifdef Q_OS_WIN
        // As in Espanso: PowerShell unless another shell is named.
        const QString shell = p.value(QStringLiteral("shell"), QStringLiteral("powershell")).toString().toLower();
        if (shell == QLatin1String("cmd")) {
            // Delayed expansion (!X!) happens after cmd has parsed the line; %X% would not be safe.
            const QString cmd = var.injectVars ? fillCommand(rawCmd, scope, depth, Shell::Cmd) : rawCmd;
            program = QStringLiteral("cmd");
            nativeArgs = QStringLiteral("/V:ON /C ") + cmd;
        } else if (shell == QLatin1String("powershell") || shell == QLatin1String("pwsh")) {
            const QString cmd = var.injectVars ? fillCommand(rawCmd, scope, depth, Shell::PowerShell) : rawCmd;
            program = shell;
            args = {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), cmd};
        } else {
            const QString cmd = var.injectVars ? fillCommand(rawCmd, scope, depth, Shell::Posix) : rawCmd;
            program = shell;  // wsl, bash … take "-c"
            args = {QStringLiteral("-c"), cmd};
        }
#else
        const QString cmd = var.injectVars ? fillCommand(rawCmd, scope, depth, Shell::Posix) : rawCmd;
        QString shell = p.value(QStringLiteral("shell"), QStringLiteral("sh")).toString();
        if (!shell.startsWith(QLatin1Char('/')))
            shell = QStringLiteral("/bin/") + shell;
        program = shell;
        args = {QStringLiteral("-c"), cmd};
#endif
    } else {
        for (const QVariant& a : p.value(QStringLiteral("args")).toList()) {
            QString arg = a.toString();
            arg.replace(QStringLiteral("%CONFIG%"), config_.root).replace(QStringLiteral("$CONFIG"), config_.root);
            args.append(arg);
        }
        if (args.isEmpty())
            return QString();
        program = args.takeFirst();
    }
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_MACOS
    // Started from the login agent, the app gets a bare PATH; Homebrew tools should still be found.
    env.insert(QStringLiteral("PATH"), QStringLiteral("/opt/homebrew/bin:/usr/local/bin:") + env.value(QStringLiteral("PATH"), QStringLiteral("/usr/bin:/bin:/usr/sbin:/sbin")));
#endif
    env.insert(QStringLiteral("CONFIG"), config_.root);
    for (const QHash<QString, QString>* values : {&scope.captures, &scope.values}) {
        for (auto it = values->begin(); it != values->end(); ++it) {
            env.insert(QStringLiteral("TYPIX_") + envName(it.key()), it.value());
            env.insert(QStringLiteral("ESPANSO_") + envName(it.key()), it.value());
        }
    }
    proc.setProcessEnvironment(env);
    proc.setWorkingDirectory(config_.root);
#ifdef Q_OS_WIN
    if (!nativeArgs.isEmpty())
        proc.setNativeArguments(nativeArgs);
#endif
    proc.start(program, args);
    if (!proc.waitForFinished(10000)) {
        proc.kill();
        warnings.append(tr("warn.command_failed", {var.name, proc.errorString()}));
        return QString();
    }
    QString output = QString::fromUtf8(proc.readAllStandardOutput());
    // Only the exit code: the command's error output can hold anything and goes to the log.
    if (proc.exitCode() != 0)
        warnings.append(tr("warn.command_exit", {var.name, QString::number(proc.exitCode())}));
    if (p.value(QStringLiteral("debug")).toString() == QLatin1String("true"))
        output += QString::fromUtf8(proc.readAllStandardError());
    const QString trim = p.value(QStringLiteral("trim"), QStringLiteral("true")).toString().toLower();
    if (trim != QLatin1String("false") && trim != QLatin1String("no"))
        output = output.trimmed();
    return output;
}

}  // namespace typix
