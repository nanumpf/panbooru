#include "safemode.h"

#include "querytokens.h"


namespace panbooru::core
{

bool isSafeRating(QStringView rating)
{
    return rating.trimmed().compare(u"general", Qt::CaseInsensitive) == 0;
}

QStringList safeRatings(const QStringList &requested)
{
    if (requested.isEmpty())
        return {QStringLiteral("general")};
    for (const QString &r : requested)
        if (isSafeRating(r))
            return {QStringLiteral("general")};
    return {};
}

namespace
{
bool isRatingTerm(const QString &term)
{
    QStringView core(term);
    while (!core.isEmpty() && (core.front() == u'-' || core.front() == u'~'))
        core = core.mid(1);
    return core.startsWith(u"rating:", Qt::CaseInsensitive);
}

bool isMark(const QString &piece)
{
    return piece == u"{" || piece == u"}" || piece == u"~";
}
} // namespace

QString stripRatingTerms(const QString &query)
{
    QStringList list;
    for (const QString &piece : queryPieces(query))
        if (isMark(piece) || !isRatingTerm(piece))
            list.append(piece);

    return tidyQueryGroups(list.join(QLatin1Char(' ')));
}

bool isLiteralSearchTag(QStringView name)
{
    if (name.isEmpty() || name.front() == u'-' || name.front() == u'~')
        return false;
    for (const QChar c : name)
        if (c == u'*' || c == u'{' || c == u'}' || c.isSpace())
            return false;
    return true;
}

bool isTagShownInSafeMode(qint64 generalCount, qint64 total)
{
    if (generalCount <= 0)
        return false;
    return total <= 0 || generalCount * 10 >= total;
}

bool isTagCheckFresh(qint64 storedTotal, qint64 currentTotal, qint64 checkedAtMs, qint64 nowMs)
{
    if (nowMs - checkedAtMs > kTagCheckMaxAgeMs)
        return false;
    return qAbs(currentTotal - storedTotal) * 5 <= storedTotal;
}

} // namespace panbooru::core
