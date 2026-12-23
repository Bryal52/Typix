#include "Matcher.h"

#include "Renderer.h"

#include <algorithm>

namespace typix {

namespace {
// Characters remembered when regex triggers need the whole recent text; longer is cut to kKeep.
const int kKeep = 256;
}

void Matcher::setConfig(const Config* config)
{
    reset();
    config_ = config;
    exact_.clear();
    folded_.clear();
    prefixes_.clear();
    foldedPrefixes_.clear();
    wordTriggers_.clear();
    foldedWordTriggers_.clear();
    lengths_.clear();
    regexMatches_.clear();
    regexes_.clear();
    starts_.clear();
    prefixMode_ = true;
    if (!config_)
        return;
    for (int i = 0; i < config_->matches.size(); ++i) {
        const Match& m = config_->matches.at(i);
        regexes_.append(m.regex.isEmpty() ? QRegularExpression()
                                          : QRegularExpression(QStringLiteral("(?:%1)$").arg(m.regex)));
        if (!m.regex.isEmpty()) {
            prefixMode_ = false;
            regexMatches_.append(i);
        }
        for (int order = 0; order < m.triggers.size(); ++order) {
            const QString& t = m.triggers.at(order);
            const Entry entry{i, order, m.leftWord, m.rightWord};
            const QString key = m.propagateCase ? t.toCaseFolded() : t;
            (m.propagateCase ? folded_ : exact_)[key].append(entry);
            QSet<QString>& prefixes = m.propagateCase ? foldedPrefixes_ : prefixes_;
            for (int k = 1; k <= key.size(); ++k)
                prefixes.insert(key.left(k));
            if (m.rightWord)
                (m.propagateCase ? foldedWordTriggers_ : wordTriggers_).insert(key);
            if (!lengths_.contains(int(t.size())))
                lengths_.append(int(t.size()));
            const QChar first = t.at(0);
            for (QChar c : {first, first.toUpper(), first.toLower()}) {
                if ((c == first || m.propagateCase) && !starts_.contains(c))
                    starts_ += c;
            }
        }
    }
    std::sort(lengths_.begin(), lengths_.end(), std::greater<int>());
    longest_ = lengths_.isEmpty() ? 0 : lengths_.first() + 1;
}

KeyInterest Matcher::interest() const
{
    return {starts_, longest_, !prefixMode_};
}

bool Matcher::leadsToTrigger(const QString& text) const
{
    if (prefixes_.contains(text) || wordTriggers_.contains(text.chopped(1)))
        return true;
    if (foldedPrefixes_.isEmpty())
        return false;
    const QString folded = text.toCaseFolded();
    return foldedPrefixes_.contains(folded) || foldedWordTriggers_.contains(folded.chopped(1));
}

bool Matcher::isSeparator(QChar c) const
{
    return config_ && config_->settings.wordSeparators.contains(c);
}

void Matcher::wipe()
{
    buffer_.fill(QChar(0));
    buffer_.clear();
    wrong_ = 0;
}

void Matcher::reset()
{
    wipe();
    before_ = QChar();
}

void Matcher::backspace()
{
    if (wrong_ > 0) {
        --wrong_;
        return;
    }
    if (buffer_.isEmpty())
        return;
    buffer_.chop(buffer_.size() >= 2 && buffer_.back().isLowSurrogate() ? 2 : 1);
}

std::optional<Detection> Matcher::feed(const QString& chars)
{
    if (!config_ || chars.isEmpty())
        return std::nullopt;
    if (!prefixMode_) {
        buffer_ += chars;
        if (buffer_.size() > kKeep * 2) {
            const QString kept = buffer_.right(kKeep);
            wipe();
            buffer_ = kept;
        }
        return check();
    }
    for (const QChar c : chars) {
        if (buffer_.isEmpty() && !starts_.contains(c)) {
            before_ = c;  // ordinary typing: nothing to remember
            continue;
        }
        if (wrong_ == 0) {
            buffer_ += c;
            if (auto hit = check())
                return hit;
            if (leadsToTrigger(buffer_))
                continue;
            buffer_.chop(1);
        }
        // A character that fits no trigger. It may begin a new one ("::tst")…
        if (starts_.contains(c)) {
            before_ = wrong_ > 0 ? wrongLast_ : buffer_.back();
            wipe();
            buffer_ = c;
            if (auto hit = check())
                return hit;
            continue;
        }
        // … or be a slip: the beginning is kept a little longer in case Backspace takes it back.
        ++wrong_;
        wrongLast_ = c;
        if (buffer_.size() + wrong_ >= longest_) {
            givenUp_ = int(buffer_.size());
            wipe();
            before_ = c;
        }
    }
    return std::nullopt;
}

std::optional<Detection> Matcher::check()
{
    if (buffer_.isEmpty())
        return std::nullopt;
    const bool endsWithSeparator = isSeparator(buffer_.back());
    struct Hit {
        int match;
        int order;          // triggers first in the snippet's order, then its regex
        qsizetype start;    // where the trigger begins in the buffer
        qsizetype length;   // trigger length without the separator
        QString trailing;
        QHash<QString, QString> captures;
    };
    QList<Hit> hits;

    auto look = [&](const QString& candidate, qsizetype start, bool wordEnd) {
        auto consider = [&](const QList<Entry>& entries) {
            for (const Entry& e : entries) {
                if (e.rightWord != wordEnd)
                    continue;
                if (e.leftWord && start > 0 && !isSeparator(buffer_.at(start - 1)))
                    continue;
                if (e.leftWord && start == 0 && !before_.isNull() && !isSeparator(before_))
                    continue;
                hits.append({e.match, e.order, start, candidate.size(), wordEnd ? buffer_.right(1) : QString(), {}});
            }
        };
        if (auto it = exact_.constFind(candidate); it != exact_.cend())
            consider(*it);
        if (!folded_.isEmpty()) {
            if (auto it = folded_.constFind(candidate.toCaseFolded()); it != folded_.cend())
                consider(*it);
        }
    };
    const qsizetype size = buffer_.size();
    for (int length : std::as_const(lengths_)) {
        if (size >= length)
            look(buffer_.right(length), size - length, false);
        // A word trigger fires on the separator after it.
        if (endsWithSeparator && size >= length + 1)
            look(buffer_.mid(size - 1 - length, length), size - 1 - length, true);
    }
    for (int i : std::as_const(regexMatches_)) {
        const auto rm = regexes_.at(i).match(buffer_);
        if (rm.hasMatch() && rm.capturedLength() > 0) {
            Hit hit{i, 1 << 20, rm.capturedStart(), rm.capturedLength(), {}, {}};
            for (const QString& name : regexes_.at(i).namedCaptureGroups()) {
                if (!name.isEmpty())
                    hit.captures.insert(name, rm.captured(name));
            }
            hits.append(hit);
        }
    }
    if (hits.isEmpty())
        return std::nullopt;

    // In snippet order, as the config lists them.
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.match != b.match ? a.match < b.match : a.order < b.order;
    });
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
    wipe();
    before_ = QChar();
    return d;
}

}  // namespace typix
