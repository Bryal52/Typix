#pragma once
// Interface texts live in resources/lang/<code>.json; code only knows their keys.

#include <QString>
#include <QStringList>

namespace typix {

// Loads the texts of one language from a JSON object {"key": "text with %1"}.
void loadLanguage(const QByteArray& json);
// The text for a key with %1, %2… filled in; the key itself when the text is missing.
QString tr(const char* key, const QStringList& args = {});

}  // namespace typix
