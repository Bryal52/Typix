#include "DateFormat.h"

#include <QTimeZone>

namespace typix {

namespace {

QString pad(int value, int width, QChar flag)
{
    QString s = QString::number(value);
    if (flag == QLatin1Char('-'))
        return s;
    const QChar fill = flag == QLatin1Char('_') ? QLatin1Char(' ') : QLatin1Char('0');
    return s.rightJustified(width, fill);
}

QString offset(const QDateTime& when, bool colon)
{
    const int secs = when.offsetFromUtc();
    const int abs = qAbs(secs);
    return QStringLiteral("%1%2%3%4")
        .arg(secs < 0 ? QLatin1Char('-') : QLatin1Char('+'))
        .arg(abs / 3600, 2, 10, QLatin1Char('0'))
        .arg(colon ? QStringLiteral(":") : QString())
        .arg(abs / 60 % 60, 2, 10, QLatin1Char('0'));
}

}  // namespace

QString formatDate(const QDateTime& when, const QString& format, const QLocale& locale)
{
    const QDate d = when.date();
    const QTime t = when.time();
    QString out;
    for (int i = 0; i < format.size(); ++i) {
        const QChar c = format.at(i);
        if (c != QLatin1Char('%') || i + 1 >= format.size()) {
            out += c;
            continue;
        }
        QChar flag = QChar();
        QChar spec = format.at(++i);
        if ((spec == QLatin1Char('-') || spec == QLatin1Char('_') || spec == QLatin1Char('0')) && i + 1 < format.size()) {
            flag = spec;
            spec = format.at(++i);
        }
        bool colon = false;
        if (spec == QLatin1Char(':') && i + 1 < format.size() && format.at(i + 1) == QLatin1Char('z')) {
            colon = true;
            spec = format.at(++i);
        }
        const int hour12 = t.hour() % 12 == 0 ? 12 : t.hour() % 12;
        switch (spec.unicode()) {
        case 'Y': out += QString::number(d.year()); break;
        case 'C': out += pad(d.year() / 100, 2, flag); break;
        case 'y': out += pad(d.year() % 100, 2, flag); break;
        case 'm': out += pad(d.month(), 2, flag); break;
        case 'b': case 'h': out += locale.monthName(d.month(), QLocale::ShortFormat); break;
        case 'B': out += locale.standaloneMonthName(d.month(), QLocale::LongFormat); break;
        case 'd': out += pad(d.day(), 2, flag); break;
        case 'e': out += pad(d.day(), 2, flag.isNull() ? QLatin1Char('_') : flag); break;
        case 'a': out += locale.dayName(d.dayOfWeek(), QLocale::ShortFormat); break;
        case 'A': out += locale.standaloneDayName(d.dayOfWeek(), QLocale::LongFormat); break;
        case 'u': out += QString::number(d.dayOfWeek()); break;
        case 'w': out += QString::number(d.dayOfWeek() % 7); break;
        case 'j': out += pad(d.dayOfYear(), 3, flag); break;
        case 'V': out += pad(d.weekNumber(), 2, flag); break;
        case 'H': out += pad(t.hour(), 2, flag); break;
        case 'k': out += pad(t.hour(), 2, flag.isNull() ? QLatin1Char('_') : flag); break;
        case 'I': out += pad(hour12, 2, flag); break;
        case 'l': out += pad(hour12, 2, flag.isNull() ? QLatin1Char('_') : flag); break;
        case 'p': out += t.hour() < 12 ? QStringLiteral("AM") : QStringLiteral("PM"); break;
        case 'P': out += t.hour() < 12 ? QStringLiteral("am") : QStringLiteral("pm"); break;
        case 'M': out += pad(t.minute(), 2, flag); break;
        case 'S': out += pad(t.second(), 2, flag); break;
        case 'f': out += pad(t.msec() * 1000000, 9, flag); break;
        case 's': out += QString::number(when.toSecsSinceEpoch()); break;
        case 'z': out += offset(when, colon); break;
        case 'Z': out += when.timeZoneAbbreviation(); break;
        case 'D': out += formatDate(when, QStringLiteral("%m/%d/%y"), locale); break;
        case 'x': out += formatDate(when, QStringLiteral("%m/%d/%y"), locale); break;
        case 'F': out += formatDate(when, QStringLiteral("%Y-%m-%d"), locale); break;
        case 'T': case 'X': out += formatDate(when, QStringLiteral("%H:%M:%S"), locale); break;
        case 'R': out += formatDate(when, QStringLiteral("%H:%M"), locale); break;
        case 'r': out += formatDate(when, QStringLiteral("%I:%M:%S %p"), locale); break;
        case 'c': out += formatDate(when, QStringLiteral("%a %b %e %H:%M:%S %Y"), locale); break;
        case 'n': out += QLatin1Char('\n'); break;
        case 't': out += QLatin1Char('\t'); break;
        case '%': out += QLatin1Char('%'); break;
        default: out += QLatin1Char('%') + spec; break;
        }
    }
    return out;
}

}  // namespace typix
