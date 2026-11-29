#include "core/gelboorucredentials.h"

#include <QStringList>
#include <QUrl>

namespace panbooru::core
{

namespace
{
QString decoded(QStringView part)
{
    return QUrl::fromPercentEncoding(part.toUtf8()).trimmed();
}

bool allDigits(const QString &s)
{
    if (s.isEmpty())
        return false;
    for (const QChar c : s)
        if (c < u'0' || c > u'9')
            return false;
    return true;
}

bool hasSpace(const QString &s)
{
    for (const QChar c : s)
        if (c.isSpace())
            return true;
    return false;
}
} // namespace

bool looksLikeGelbooruCredentials(const QString &text)
{
    const QString plain = QUrl::fromPercentEncoding(text.toUtf8());
    return plain.contains(QLatin1String("api_key="), Qt::CaseInsensitive) ||
           plain.contains(QLatin1String("user_id="), Qt::CaseInsensitive);
}

std::optional<GelbooruCredentialPair> parseGelbooruCredentials(const QString &text)
{
    QString s = text.trimmed();
    if (const qsizetype q = s.indexOf(u'?'); q >= 0)
        s = s.mid(q + 1); // a pasted URL: keep its query
    std::optional<QString> userId;
    std::optional<QString> apiKey;
    for (const QString &part : s.split(u'&', Qt::SkipEmptyParts)) {
        const qsizetype eq = part.indexOf(u'=');
        if (eq <= 0)
            continue;
        const QString name = decoded(QStringView(part).left(eq)).toLower();
        const QString value = decoded(QStringView(part).mid(eq + 1));
        if (name == QLatin1String("user_id"))
            userId = value;
        else if (name == QLatin1String("api_key"))
            apiKey = value;
    }
    if (!userId || !apiKey || !allDigits(*userId) || apiKey->isEmpty() || hasSpace(*apiKey))
        return std::nullopt;
    return GelbooruCredentialPair{*userId, *apiKey};
}

} // namespace panbooru::core
