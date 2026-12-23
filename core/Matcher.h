#pragma once
// Remembers the last typed characters and notices when they end with a trigger.

#include "KeyFilter.h"
#include "Model.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <optional>
#include <utility>

namespace typix {

struct Detection {
    QList<int> matches;  // indexes into Config::matches; several when they share the trigger
    QString typed;       // the trigger exactly as typed (case matters for propagate_case)
    int deleteCount = 0;  // Backspaces that remove the trigger and the trailing separator
    QString trailing;     // separator typed after a word trigger, put back after the text
    QHash<QString, QString> captures;  // named groups of a regex trigger
};

class Matcher {
public:
    void setConfig(const Config* config);
    // Which typed characters can matter to this config.
    KeyInterest interest() const;

    // Adds typed characters; returns what fired, if anything. The buffer is cleared after a hit.
    // Without regex triggers only what can still become a trigger is remembered: tracking starts
    // at a character a trigger begins with (":" for ":tst") and stops as soon as the text
    // cannot lead to any trigger any more. Other typing is not looked at at all.
    std::optional<Detection> feed(const QString& chars);
    void backspace();
    // Forgets what was typed; the memory is overwritten, not just released.
    void reset();
    const QString& buffer() const { return buffer_; }
    // How far the last beginning of a trigger got before it was given up, for the log: "3 of the
    // characters fitted". Numbers only. Empty when nothing was given up since the last call.
    std::optional<int> givenUp() { return std::exchange(givenUp_, std::nullopt); }

private:
    // One trigger of one snippet. Triggers are found by hash lookups of the buffer's endings,
    // so the cost per key does not grow with the number of snippets.
    struct Entry {
        int match;
        int order;  // position among the snippet's triggers, for a stable result order
        bool leftWord;
        bool rightWord;
    };

    bool isSeparator(QChar c) const;
    std::optional<Detection> check();
    bool leadsToTrigger(const QString& text) const;
    void wipe();

    const Config* config_ = nullptr;
    QHash<QString, QList<Entry>> exact_;   // case-sensitive triggers
    QHash<QString, QList<Entry>> folded_;  // propagate_case triggers, keyed case-folded
    QSet<QString> prefixes_;               // every beginning of an exact trigger
    QSet<QString> foldedPrefixes_;         // every beginning of a folded trigger, folded
    QSet<QString> wordTriggers_;           // right-word triggers (exact)
    QSet<QString> foldedWordTriggers_;     // right-word triggers (folded)
    QList<int> lengths_;                   // distinct trigger lengths, longest first
    QList<int> regexMatches_;              // snippets with a regex trigger
    QList<QRegularExpression> regexes_;    // per snippet; invalid when it has no regex trigger
    QString buffer_;
    // Characters typed after buffer_ that fit no trigger: a slip Backspace may still take back.
    // Only their number is kept.
    int wrong_ = 0;
    QChar wrongLast_;
    int longest_ = 0;  // the longest trigger with its separator
    std::optional<int> givenUp_;
    bool prefixMode_ = false;  // no regex triggers: track only from a trigger's first character
    QString starts_;           // characters triggers begin with
    QChar before_;             // what was typed right before the buffer (none: a boundary)
};

}  // namespace typix
