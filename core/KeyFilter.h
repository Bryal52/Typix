#pragma once
// Decides on the listener's thread which typed characters the matcher has to see at all. A trigger
// begins with a known character and has a known length, so everything typed further away from such
// a character is dropped right there: it wakes nobody up and never leaves the listener.

#include <QString>

namespace typix {

// What the matcher waits for; comes from Matcher::interest().
struct KeyInterest {
    QString starts;          // characters triggers begin with
    int length = 0;          // the longest trigger with its separator
    bool everything = true;  // regex triggers can begin with anything
};

class KeyFilter {
public:
    void setInterest(const KeyInterest& interest)
    {
        interest_ = interest;
        reset();
    }

    // What to pass on for these typed characters; empty when nothing.
    QString typed(const QString& chars)
    {
        if (interest_.everything)
            return chars;
        bool start = false;
        for (QChar c : chars)
            start = start || interest_.starts.contains(c);
        const bool following = since_ < interest_.length;
        const QChar before = dropped_;
        dropped_ = QChar();
        if (start)
            since_ = 0;
        if (following || start)
            since_ += int(chars.size());
        if (!following && !start) {
            dropped_ = chars.back();
            return {};
        }
        // The character right before was dropped, but word triggers depend on it.
        return before.isNull() ? chars : before + chars;
    }
    void backspace()
    {
        if (since_ > 0)
            --since_;
    }
    void reset()
    {
        since_ = interest_.length;
        dropped_ = QChar();
    }

private:
    KeyInterest interest_;
    int since_ = 0;  // characters since the last one that may begin a trigger
    QChar dropped_;  // the previous character, when it was not passed on
};

}  // namespace typix
