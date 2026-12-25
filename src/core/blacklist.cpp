#include "blacklist.h"

#include "queryitems.h"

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
    bool restrictsRatings = false; ///< every post has an asked rating, not as one alternative
    bool onePost = false;          ///< asks for one post by its id
};

QueryTerms queryTerms(const QString &query)
{
    QueryTerms out;
    // `alternative`: one of several terms of an OR group. The posts found need not match it, so it
    // excludes nothing for the others and doesn't restrict their rating.
    const auto add = [&out](QString term, bool alternative) {
        const bool excluded = term.startsWith(QLatin1Char('-'));
        if (excluded)
            term.remove(0, 1);
        if (term.isEmpty() || (excluded && alternative))
            return;
        static const QRegularExpression oneId(QStringLiteral("^id:=?\\d+\\z"));
        if (!excluded && !alternative && oneId.match(term).hasMatch())
            out.onePost = true;
        if (!term.startsWith(kRatingPrefix)) {
            (excluded ? out.excludedTags : out.askedTags).insert(term);
            return;
        }
        const QString rating = normalizeRating(QStringView(term).mid(kRatingPrefix.size()));
        if (rating.isEmpty())
            return;
        (excluded ? out.excludedRatings : out.askedRatings).insert(rating);
        if (!excluded && !alternative)
            out.restrictsRatings = true;
    };
    const QString lower = query.toLower();
    if (const auto items = parseQueryItems(lower)) {
        for (const QueryItem &item : *items)
            for (const QString &term : item.terms)
                add(term, item.terms.size() > 1);
        return out;
    }
    // Broken syntax: the terms as they stand.
    for (QString token : lower.split(whitespace(), Qt::SkipEmptyParts)) {
        while (token.startsWith(QLatin1Char('{')))
            token.remove(0, 1);
        while (token.endsWith(QLatin1Char('}')))
            token.chop(1);
        const bool alternative = token.startsWith(QLatin1Char('~'));
        add(alternative ? token.mid(1) : token, alternative);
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
    qsizetype lineStart = 0;
    int lineIndex = 0;
    while (lineStart <= text.size()) {
        qsizetype lineEnd = text.indexOf(QLatin1Char('\n'), lineStart);
        if (lineEnd < 0)
            lineEnd = text.size();
        qsizetype i = lineStart;
        while (i < lineEnd && text.at(i).isSpace())
            ++i;
        const bool comment = i < lineEnd && text.at(i) == QLatin1Char('#');
        while (!comment && i < lineEnd) {
            const qsizetype start = i;
            while (i < lineEnd && !text.at(i).isSpace())
                ++i;
            const QString word = text.mid(start, i - start);
            BlacklistTerm parsed;
            parsed.line = lineIndex;
            parsed.start = int(start);
            parsed.length = int(word.size());
            if (word.startsWith(QLatin1Char('-'))) {
                parsed.kind = BlacklistTerm::Kind::Error;
                parsed.message = QStringLiteral("Ignored: no exceptions");
            } else if (word.contains(QLatin1Char('*'))) {
                parsed.kind = BlacklistTerm::Kind::Error;
                parsed.message = QStringLiteral("Ignored: no wildcards");
            } else {
                const QString term = word.toLower();
                if (term.startsWith(kRatingPrefix)) {
                    const QString rating =
                        normalizeRating(QStringView(term).mid(kRatingPrefix.size()));
                    if (rating.isEmpty()) {
                        parsed.kind = BlacklistTerm::Kind::Error;
                        parsed.message = QStringLiteral("Ignored: unknown rating");
                    } else {
                        parsed.kind = BlacklistTerm::Kind::Rating;
                        parsed.term = rating;
                        appendUnique(out.list.ratings, rating);
                    }
                } else {
                    parsed.kind = BlacklistTerm::Kind::Tag;
                    parsed.term = term;
                    appendUnique(out.list.tags, term);
                }
            }
            out.terms.append(parsed);
            while (i < lineEnd && text.at(i).isSpace())
                ++i;
        }
        lineStart = lineEnd + 1;
        ++lineIndex;
    }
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

bool asksForOnePost(const QString &query)
{
    return queryTerms(query).onePost;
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
        if (q.onePost || q.askedTags.contains(tag))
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
        if (q.onePost || q.askedRatings.contains(rating) || restriction.contains(rating)) {
            out.skipped.append(ratingTerm(rating));
            continue;
        }
        // A restriction that leaves this rating out (or a query that asks for other ratings)
        // already excludes it.
        if (!restriction.isEmpty() || q.restrictsRatings)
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
