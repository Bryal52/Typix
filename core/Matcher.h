#pragma once
// Remembers the last typed characters and notices when they end with a trigger.

#include "Model.h"

#include <QHash>
#include <QRegularExpression>
#include <optional>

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

    // Adds typed characters; returns what fired, if anything. The buffer is cleared after a hit.
    // Without regex triggers only what can still become a trigger is remembered: tracking starts
    // at a character a trigger begins with (":" for ":tst") and stops as soon as the text
    // cannot lead to any trigger any more. Other typing is not looked at at all.
    std::optional<Detection> feed(const QString& chars);
    void backspace();
    void reset()
    {
        buffer_.clear();
        before_ = QChar();
    }
    const QString& buffer() const { return buffer_; }

private:
    bool isSeparator(QChar c) const;
    std::optional<Detection> check();
    bool leadsToTrigger(const QString& text) const;

    const Config* config_ = nullptr;
    QList<QRegularExpression> regexes_;  // per match; invalid when it has no regex trigger
    QString buffer_;
    bool prefixMode_ = false;  // no regex triggers: track only from a trigger's first character
    QString starts_;           // characters triggers begin with
    QChar before_;             // what was typed right before the buffer (none: a boundary)
};

}  // namespace typix
