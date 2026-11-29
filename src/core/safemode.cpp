#include "safemode.h"

#include <QRegularExpression>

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
/// One piece of a query: "{", "}", "~" or a term.
QStringList pieces(const QString &query)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    QStringList out;
    for (const QString &token : query.split(space, Qt::SkipEmptyParts)) {
        int start = 0;
        int end = int(token.size());
        while (start < end && token.at(start) == QLatin1Char('{'))
            out.append(QStringLiteral("{")), ++start;
        int closing = 0;
        while (end > start && token.at(end - 1) == QLatin1Char('}'))
            ++closing, --end;
        if (end > start)
            out.append(token.mid(start, end - start));
        for (int i = 0; i < closing; ++i)
            out.append(QStringLiteral("}"));
    }
    return out;
}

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
    for (const QString &piece : pieces(query))
        if (isMark(piece) || !isRatingTerm(piece))
            list.append(piece);

    // Tidy until stable: a "~" needs a term (or group) on both sides; "{}" groups are empty.
    bool changed = true;
    while (changed) {
        changed = false;
        QStringList next;
        for (int i = 0; i < list.size(); ++i) {
            const QString &piece = list.at(i);
            if (piece == u"~") {
                const QString prev = next.isEmpty() ? QString() : next.last();
                const QString after = i + 1 < list.size() ? list.at(i + 1) : QString();
                if (prev.isEmpty() || prev == u"{" || prev == u"~" || after.isEmpty() ||
                    after == u"}" || after == u"~") {
                    changed = true;
                    continue;
                }
            }
            if (piece == u"}" && !next.isEmpty() && next.last() == u"{") {
                next.removeLast();
                changed = true;
                continue;
            }
            // A group left with a single term is just that term ("{a}" -> "a").
            if (piece == u"}" && next.size() >= 2 && !isMark(next.last()) &&
                next.at(next.size() - 2) == u"{") {
                const QString term = next.takeLast();
                next.last() = term;
                changed = true;
                continue;
            }
            next.append(piece);
        }
        list = next;
    }

    // Glue braces back onto their neighbouring terms ("{a ~ b}").
    QString out;
    for (int i = 0; i < list.size(); ++i) {
        const QString &piece = list.at(i);
        const bool glue = !out.isEmpty() && (out.endsWith(QLatin1Char('{')) || piece == u"}");
        if (!out.isEmpty() && !glue)
            out += QLatin1Char(' ');
        out += piece;
    }
    return out;
}

} // namespace panbooru::core
