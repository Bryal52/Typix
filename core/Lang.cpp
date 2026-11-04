#include "Lang.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>

namespace typix {

static QHash<QString, QString>& texts()
{
    static QHash<QString, QString> map;
    return map;
}

void loadLanguage(const QByteArray& json)
{
    texts().clear();
    const QJsonObject obj = QJsonDocument::fromJson(json).object();
    for (auto it = obj.begin(); it != obj.end(); ++it)
        texts().insert(it.key(), it.value().toString());
}

QString tr(const char* key, const QStringList& args)
{
    QString text = texts().value(QString::fromUtf8(key));
    if (text.isEmpty()) {
        text = QString::fromUtf8(key);
        for (int i = 0; i < args.size(); ++i)
            text += (i ? QStringLiteral(", ") : QStringLiteral(": ")) + QStringLiteral("%%1").arg(i + 1);
    }
    for (const QString& a : args)
        text = text.arg(a);
    return text;
}

}  // namespace typix
