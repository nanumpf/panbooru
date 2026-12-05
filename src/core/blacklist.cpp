#include "blacklist.h"

#include <QJsonArray>
#include <QRegularExpression>

namespace panbooru::core
{
namespace
{
const QRegularExpression &whitespace()
{
    static const QRegularExpression re(QStringLiteral("\\s+"));
    return re;
}

constexpr QStringView kRatingPrefix = u"rating:";

QString ratingTerm(const QString &rating)
{
    return kRatingPrefix.toString() + rating;
}

void appendUnique(QStringList &list, const QString &value)
{
    if (!list.contains(value))
        list.append(value);
}

/// What a search query asks for and what it already excludes (lowercase names; ratings
/// normalized).
struct QueryTerms {
    QSet<QString> askedTags;
    QSet<QString> excludedTags;
    QSet<QString> askedRatings;
    QSet<QString> excludedRatings;
};

QueryTerms queryTerms(const QString &query)
{
    QueryTerms out;
    for (QString token : query.toLower().split(whitespace(), Qt::SkipEmptyParts)) {
        while (token.startsWith(QLatin1Char('{')))
            token.remove(0, 1);
        while (token.endsWith(QLatin1Char('}')))
            token.chop(1);
        bool excluded = false;
        if (token.startsWith(QLatin1Char('-'))) {
            excluded = true;
            token.remove(0, 1);
        } else if (token.startsWith(QLatin1Char('~'))) {
            token.remove(0, 1);
        }
        if (token.isEmpty())
            continue;
        if (token.startsWith(kRatingPrefix)) {
            const QString rating = normalizeRating(QStringView(token).mid(kRatingPrefix.size()));
            if (!rating.isEmpty())
                (excluded ? out.excludedRatings : out.askedRatings).insert(rating);
            continue;
        }
        (excluded ? out.excludedTags : out.askedTags).insert(token);
    }
    return out;
}

QStringList jsonStrings(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue &item : value.toArray())
        if (item.isString())
            out.append(item.toString());
    return out;
}

QJsonArray toArray(const QStringList &list)
{
    QJsonArray out;
    for (const QString &s : list)
        out.append(s);
    return out;
}
} // namespace

QString normalizeRating(QStringView rating)
{
    const QString r = rating.trimmed().toString().toLower();
    static const QStringList names{QStringLiteral("general"), QStringLiteral("sensitive"),
                                   QStringLiteral("questionable"), QStringLiteral("explicit")};
    for (const QString &name : names)
        if (r == name || (r.size() == 1 && r.at(0) == name.at(0)))
            return name;
    return {};
}

ParsedBlacklist parseList(const QString &text)
{
    ParsedBlacklist out;
    for (QString raw : text.split(QLatin1Char('\n'))) {
        if (raw.endsWith(QLatin1Char('\r')))
            raw.chop(1);
        const QString line = raw.trimmed();
        BlacklistLine parsed;
        if (line.isEmpty()) {
            parsed.kind = BlacklistLine::Kind::Blank;
        } else if (line.startsWith(QLatin1Char('#'))) {
            parsed.kind = BlacklistLine::Kind::Comment;
        } else if (line.contains(whitespace())) {
            parsed.kind = BlacklistLine::Kind::Error;
            parsed.message = QStringLiteral("Ignored: one tag per line");
        } else if (line.startsWith(QLatin1Char('-'))) {
            parsed.kind = BlacklistLine::Kind::Error;
            parsed.message = QStringLiteral("Ignored: no exceptions");
        } else if (line.contains(QLatin1Char('*'))) {
            parsed.kind = BlacklistLine::Kind::Error;
            parsed.message = QStringLiteral("Ignored: no wildcards");
        } else {
            const QString term = line.toLower();
            if (term.startsWith(kRatingPrefix)) {
                const QString rating = normalizeRating(QStringView(term).mid(kRatingPrefix.size()));
                if (rating.isEmpty()) {
                    parsed.kind = BlacklistLine::Kind::Error;
                    parsed.message = QStringLiteral("Ignored: unknown rating");
                } else {
                    parsed.kind = BlacklistLine::Kind::Rating;
                    parsed.term = rating;
                    appendUnique(out.list.ratings, rating);
                }
            } else {
                parsed.kind = BlacklistLine::Kind::Tag;
                parsed.term = term;
                appendUnique(out.list.tags, term);
            }
        }
        out.lines.append(parsed);
    }
    return out;
}

SplitPaste splitPaste(const QString &text)
{
    SplitPaste out;
    QStringList lines;
    for (QString raw : text.split(QLatin1Char('\n'))) {
        if (raw.endsWith(QLatin1Char('\r')))
            raw.chop(1);
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            lines.append(line);
            continue;
        }
        const QStringList terms = line.split(whitespace(), Qt::SkipEmptyParts);
        if (terms.size() > 1) {
            ++out.splitLines;
            out.splitTags += int(terms.size());
        }
        lines.append(terms);
    }
    out.text = lines.join(QLatin1Char('\n'));
    return out;
}

BlacklistList effectiveList(const BlacklistList &global, bool useGlobal,
                            const BlacklistList &workspace)
{
    BlacklistList out;
    if (useGlobal)
        out = global;
    for (const QString &tag : workspace.tags)
        appendUnique(out.tags, tag);
    for (const QString &rating : workspace.ratings)
        appendUnique(out.ratings, rating);
    return out;
}

UpstreamTerms upstreamTerms(const BlacklistList &list, const QString &query,
                            const QStringList &selectedRatings, bool safe)
{
    UpstreamTerms out;
    if (list.isEmpty())
        return out;
    const QueryTerms q = queryTerms(query);
    for (const QString &tag : list.tags) {
        if (q.excludedTags.contains(tag))
            continue;
        if (q.askedTags.contains(tag))
            out.skipped.append(tag);
        else
            out.terms.append(QLatin1Char('-') + tag);
    }
    if (safe)
        return out;
    QSet<QString> restriction;
    for (const QString &r : selectedRatings) {
        const QString rating = normalizeRating(r);
        if (!rating.isEmpty())
            restriction.insert(rating);
    }
    for (const QString &rating : list.ratings) {
        if (q.excludedRatings.contains(rating))
            continue;
        if (q.askedRatings.contains(rating) || restriction.contains(rating)) {
            out.skipped.append(ratingTerm(rating));
            continue;
        }
        // A restriction that leaves this rating out (or a query that asks for other ratings)
        // already excludes it.
        if (!restriction.isEmpty() || !q.askedRatings.isEmpty())
            continue;
        out.terms.append(QLatin1Char('-') + ratingTerm(rating));
    }
    return out;
}

BlacklistMatcher::BlacklistMatcher(const BlacklistList &list)
    : m_tags(list.tags.cbegin(), list.tags.cend()),
      m_ratings(list.ratings.cbegin(), list.ratings.cend())
{
}

QString BlacklistMatcher::match(const QStringList &postTags, const QString &rating) const
{
    if (!m_tags.isEmpty()) {
        for (const QString &tag : postTags) {
            // Saved tags are lowercase already; only fold when needed.
            if (m_tags.contains(tag))
                return tag;
            const QString lower = tag.toLower();
            if (lower != tag && m_tags.contains(lower))
                return lower;
        }
    }
    if (!m_ratings.isEmpty()) {
        const QString r = normalizeRating(rating);
        if (!r.isEmpty() && m_ratings.contains(r))
            return ratingTerm(r);
    }
    return {};
}

QString matchingTag(const BlacklistList &list, const QStringList &postTags, const QString &rating)
{
    return BlacklistMatcher(list).match(postTags, rating);
}

QJsonObject blacklistToJson(const BlacklistList &list)
{
    return {{"tags", toArray(list.tags)}, {"ratings", toArray(list.ratings)}};
}

BlacklistList blacklistFromJson(const QJsonValue &value)
{
    BlacklistList out;
    if (!value.isObject())
        return out;
    const QJsonObject object = value.toObject();
    for (const QString &tag : jsonStrings(object.value("tags"))) {
        const QString t = tag.trimmed().toLower();
        if (!t.isEmpty() && !t.contains(whitespace()))
            appendUnique(out.tags, t);
    }
    for (const QString &rating : jsonStrings(object.value("ratings"))) {
        const QString r = normalizeRating(rating);
        if (!r.isEmpty())
            appendUnique(out.ratings, r);
    }
    return out;
}

} // namespace panbooru::core
