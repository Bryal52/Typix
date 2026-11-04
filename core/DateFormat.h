#pragma once

#include <QDateTime>
#include <QLocale>
#include <QString>

namespace typix {

// strftime-style format, as Espanso's date variable takes it: %d.%m.%Y, %H:%M, %A, %-d …
// Flags after % : "-" no padding, "_" pad with spaces, "0" pad with zeros.
QString formatDate(const QDateTime& when, const QString& format, const QLocale& locale);

}  // namespace typix
