#include "ReferenceMatcher.h"

#include "Renderer.h"

namespace typix::reference {

namespace {
const int kKeep = 256;  // characters remembered; longer triggers are not supported
}

void ReferenceMatcher::setConfig(const Config* config)
{
    config_ = config;
    regexes_.clear();
    buffer_.clear();
    if (!config_)
        return;
    prefixMode_ = true;
    starts_.clear();
    before_ = QChar();
    for (const Match& m : config_->matches) {
        regexes_.append(m.regex.isEmpty() ? QRegularExpression()
                                          : QRegularExpression(QStringLiteral("(?:%1)$").arg(m.regex)));
        if (!m.regex.isEmpty())
            prefixMode_ = false;
        for (const QString& t : m.triggers) {
            const QChar first = t.at(0);
            for (QChar c : {first, m.propagateCase ? first.toUpper() : first, m.propagateCase ? first.toLower() : first}) {
                if (!starts_.contains(c))
                    starts_ += c;
            }
        }
    }
}

bool ReferenceMatcher::leadsToTrigger(const QString& text) const
{
    for (const Match& m : config_->matches) {
        const Qt::CaseSensitivity cs = m.propagateCase ? Qt::CaseInsensitive : Qt::CaseSensitive;
        for (const QString& t : m.triggers) {
            if (t.startsWith(text, cs) || (m.rightWord && text.size() == t.size() + 1 && text.startsWith(t, cs)))
                return true;
        }
    }
    return false;
}

bool ReferenceMatcher::isSeparator(QChar c) const
{
    return config_ && config_->settings.wordSeparators.contains(c);
}

void ReferenceMatcher::backspace()
{
    if (buffer_.isEmpty())
        return;
    buffer_.chop(buffer_.size() >= 2 && buffer_.back().isLowSurrogate() ? 2 : 1);
}

std::optional<Detection> ReferenceMatcher::feed(const QString& chars)
{
    if (!config_ || chars.isEmpty())
        return std::nullopt;
    if (!prefixMode_) {
        buffer_ += chars;
        if (buffer_.size() > kKeep * 2)
            buffer_ = buffer_.right(kKeep);
        return check();
    }
    for (const QChar c : chars) {
        if (buffer_.isEmpty() && !starts_.contains(c)) {
            before_ = c;  // ordinary typing: nothing to remember
            continue;
        }
        buffer_ += c;
        if (auto hit = check())
            return hit;
        if (leadsToTrigger(buffer_))
            continue;
        // This text leads nowhere; the last character may start a new trigger ("::tst").
        const QChar last = buffer_.size() > 1 ? buffer_.at(buffer_.size() - 2) : before_;
        buffer_.clear();
        before_ = last;
        if (starts_.contains(c)) {
            buffer_ = c;
            if (!leadsToTrigger(buffer_))
                buffer_.clear();
        }
        if (buffer_.isEmpty())
            before_ = c;
    }
    return std::nullopt;
}

std::optional<Detection> ReferenceMatcher::check()
{
    const bool endsWithSeparator = isSeparator(buffer_.back());
    struct Hit {
        int match;
        qsizetype start;    // where the trigger begins in the buffer
        qsizetype length;   // trigger length without the separator
        QString trailing;
        QHash<QString, QString> captures;
    };
    QList<Hit> hits;

    for (int i = 0; i < config_->matches.size(); ++i) {
        const Match& m = config_->matches.at(i);
        const Qt::CaseSensitivity cs = m.propagateCase ? Qt::CaseInsensitive : Qt::CaseSensitive;
        for (const QString& t : m.triggers) {
            QString trailing;
            qsizetype end = buffer_.size();
            if (m.rightWord) {
                // A word trigger fires on the separator after it.
                if (!endsWithSeparator)
                    continue;
                trailing = buffer_.right(1);
                end -= 1;
            }
            if (end < t.size() || QStringView(buffer_).left(end).right(t.size()).compare(t, cs) != 0)
                continue;
            const qsizetype start = end - t.size();
            if (m.leftWord && start > 0 && !isSeparator(buffer_.at(start - 1)))
                continue;
            if (m.leftWord && start == 0 && !before_.isNull() && !isSeparator(before_))
                continue;
            hits.append({i, start, t.size(), trailing, {}});
        }
        if (regexes_.at(i).isValid() && !m.regex.isEmpty()) {
            const auto rm = regexes_.at(i).match(buffer_);
            if (rm.hasMatch() && rm.capturedLength() > 0) {
                Hit hit{i, rm.capturedStart(), rm.capturedLength(), {}, {}};
                for (const QString& name : regexes_.at(i).namedCaptureGroups()) {
                    if (!name.isEmpty())
                        hit.captures.insert(name, rm.captured(name));
                }
                hits.append(hit);
            }
        }
    }
    if (hits.isEmpty())
        return std::nullopt;

    // The longest trigger wins; snippets sharing exactly that trigger become a choice.
    const Hit* best = &hits.first();
    for (const Hit& h : hits) {
        if (h.length > best->length)
            best = &h;
    }
    Detection d;
    d.typed = buffer_.mid(best->start, best->length);
    d.trailing = best->trailing;
    d.captures = best->captures;
    d.deleteCount = visibleLength(buffer_.mid(best->start));
    for (const Hit& h : hits) {
        if (h.length == best->length && h.trailing == best->trailing && !d.matches.contains(h.match)
            && buffer_.mid(h.start, h.length).compare(d.typed, Qt::CaseInsensitive) == 0)
            d.matches.append(h.match);
    }
    buffer_.clear();
    before_ = QChar();
    return d;
}

}  // namespace typix::reference
