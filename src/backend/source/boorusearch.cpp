#include "boorusearch.h"

#include "core/booruquery.h"
#include "core/exploresearch.h"
#include "core/safemode.h"

#include <QJsonArray>

namespace panbooru::backend::boorusearch
{

std::optional<QString> searchTags(const QString &query, const QStringList &ratings, bool safe)
{
    QString effectiveQuery = query;
    QStringList effectiveRatings = ratings;
    if (safe) {
        // Safe workspace: the view's rating filter intersected with General, and no rating terms
        // of the query's own (docs/SAFE-MODE-PLAN.md section 5).
        effectiveQuery = core::stripRatingTerms(query);
        effectiveRatings = core::safeRatings(ratings);
        if (effectiveRatings.isEmpty())
            return std::nullopt;
    }
    const QString ratingText = gelbooru::compileRatingTags(effectiveRatings);
    return ratingText.isEmpty() ? effectiveQuery
                                : (effectiveQuery + QLatin1Char(' ') + ratingText).trimmed();
}

QStringList normalizedRatings(const QStringList &ratings)
{
    QStringList out;
    for (const QString &r : ratings)
        if (const QString n = core::normalizeRating(r); !n.isEmpty() && !out.contains(n))
            out << n;
    return out;
}

MatchedBlacklist matchedBlacklist(const QStringList &blacklist, const QString &query,
                                  const QString &matchedQuery,
                                  const QHash<QString, core::TagMatch> &matches)
{
    const QStringList asked = core::upstreamTerms({blacklist, {}}, query, {}, false).skipped;
    const QSet<QString> typedInQuery(asked.cbegin(), asked.cend());
    const QStringList terms = matchedQuery.toLower().split(QLatin1Char(' '));
    QSet<QString> excluded(terms.cbegin(), terms.cend()); // `-name`
    MatchedBlacklist out;
    for (const QString &tag : blacklist) {
        if (typedInQuery.contains(tag))
            continue;
        const auto it = matches.constFind(tag);
        const QString name = it == matches.constEnd() ? tag : it->name.toLower(); // "": missing
        if (name != tag)
            out.typed.append(tag);
        const QString term = QLatin1Char('-') + name;
        if (!name.isEmpty() && !excluded.contains(term)) {
            excluded.insert(term);
            out.sent.append(name);
        }
    }
    return out;
}

BooruSearch booruSearch(const QString &query, const QStringList &requestedRatings,
                        const core::BlacklistList &blacklist, bool safe,
                        const core::BooruProfile &profile, const MatchedBlacklist &matched)
{
    BooruSearch out;
    const QStringList ratings = normalizedRatings(requestedRatings);
    const std::optional<QString> base = searchTags(query, ratings, safe);
    if (!base) {
        out.kind = BooruSearch::Kind::Nothing;
        return out;
    }
    const std::optional<QString> translated = core::translateQuery(*base, profile);
    if (!translated) {
        out.kind = BooruSearch::Kind::Unsupported;
        return out;
    }
    QStringList terms{*translated};
    for (const QString &term : core::searchBlacklistTerms(query, ratings, blacklist, safe).terms) {
        static const QString ratingPrefix = QStringLiteral("-rating:");
        if (term.startsWith(ratingPrefix))
            out.excluded.ratings << term.mid(ratingPrefix.size());
        else
            out.excluded.tags << term.mid(1);
        // A term the booru can't read is only checked here.
        if (const std::optional<QString> t = core::translateQuery(term, profile))
            terms << *t;
    }
    for (const QString &tag : matched.sent)
        if (const auto t = core::translateQuery(QLatin1Char('-') + tag, profile))
            terms << *t;
    out.excluded.tags << matched.sent << matched.typed;
    out.tags = terms.join(QLatin1Char(' ')).trimmed();

    static const QStringList all{"general", "sensitive", "questionable", "explicit"};
    for (const QString &r : safe ? core::safeRatings(ratings) : ratings)
        if (all.contains(r))
            out.ratings.insert(r);
    if (out.ratings.size() == all.size())
        out.ratings.clear();
    return out;
}

QList<gelbooru::Post> requestedPosts(const BooruSearch &search, const QList<gelbooru::Post> &posts)
{
    const core::BlacklistMatcher matcher(search.excluded);
    QList<gelbooru::Post> kept;
    for (const gelbooru::Post &p : posts) {
        const QString rating = p.json.value(QStringLiteral("rating")).toString();
        if (!search.ratings.isEmpty() && !search.ratings.contains(rating))
            continue;
        QStringList tags;
        for (const QJsonValue &t : p.json.value(QStringLiteral("tags")).toArray())
            tags << t.toString();
        if (!matcher.isEmpty() && !matcher.match(tags, rating).isEmpty())
            continue;
        kept.append(p);
    }
    return kept;
}

} // namespace panbooru::backend::boorusearch
