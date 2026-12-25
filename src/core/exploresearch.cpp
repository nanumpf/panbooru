#include "exploresearch.h"

#include "postedwindow.h"
#include "safemode.h"

#include <QRandomGenerator>
#include <QRegularExpression>

#include <cmath>

namespace panbooru::core
{

namespace
{

/// A number as JavaScript prints it in a string (integers without a fraction).
QString jsNumber(double value)
{
    if (std::isfinite(value) && value == std::floor(value) && std::abs(value) < 1e15)
        return QString::number(qint64(value));
    return QString::number(value, 'g', 17);
}

std::optional<qint64> optionalId(const QVariantMap &map, const char *key)
{
    const QVariant value = map.value(QLatin1String(key));
    if (!value.isValid() || value.isNull())
        return std::nullopt;
    bool ok = false;
    const double number = value.toDouble(&ok);
    if (!ok || !std::isfinite(number))
        return std::nullopt;
    return qint64(number);
}

QStringList stringList(const QVariant &value)
{
    return value.toStringList();
}

QVariantList variantList(const QStringList &list)
{
    QVariantList out;
    out.reserve(list.size());
    for (const QString &item : list)
        out.append(item);
    return out;
}

} // namespace

const QStringList &exploreRatingChoices()
{
    static const QStringList choices{QStringLiteral("General"), QStringLiteral("Sensitive"),
                                     QStringLiteral("Questionable"), QStringLiteral("Explicit")};
    return choices;
}

const QStringList &exploreMediaChoices()
{
    static const QStringList choices{QStringLiteral("Images"), QStringLiteral("Animated images"),
                                     QStringLiteral("Videos")};
    return choices;
}

const QStringList &exploreSortChoices()
{
    static const QStringList choices{QStringLiteral("Newest"), QStringLiteral("Oldest"),
                                     QStringLiteral("Highest score"), QStringLiteral("Random")};
    return choices;
}

SearchFilters defaultSearchFilters()
{
    SearchFilters f;
    f.rating = exploreRatingChoices();
    f.media = exploreMediaChoices();
    return f;
}

SearchFilters filtersFromMap(const QVariantMap &map)
{
    SearchFilters f;
    f.rating = stringList(map.value("rating"));
    f.media = stringList(map.value("media"));
    const QString sort = map.value("sort").toString();
    if (!sort.isEmpty())
        f.sort = sort;
    f.seed = map.value("seed").toDouble();
    f.postedFrom = map.value("postedFrom").toString();
    f.postedTo = map.value("postedTo").toString();
    f.fromId = optionalId(map, "fromId");
    f.toId = optionalId(map, "toId");
    f.booru = booruOrGelbooru(map.value("booru").toString());
    return f;
}

QVariantMap filtersToMap(const SearchFilters &f)
{
    QVariantMap m{{"rating", variantList(f.rating)},
                  {"media", variantList(f.media)},
                  {"sort", f.sort},
                  {"seed", f.seed},
                  {"postedFrom", f.postedFrom},
                  {"postedTo", f.postedTo}};
    if (f.fromId)
        m.insert("fromId", double(*f.fromId));
    if (f.toId)
        m.insert("toId", double(*f.toId));
    m.insert("booru", f.booru);
    return m;
}

QString viewBooru(const QVariantMap &view)
{
    return booruOrGelbooru(view.value("booru").toString());
}

bool viewMulti(const QVariantMap &view)
{
    return view.value("multi").toBool();
}

QStringList viewLeftOut(const QVariantMap &view)
{
    return normalizedBoorus(stringList(view.value("leftOut")));
}

SearchFilters viewFilters(const QVariantMap &view)
{
    SearchFilters f = defaultSearchFilters();
    const QVariant applied = view.value("applied");
    const QVariantMap a = applied.toMap();
    if (applied.isValid() && !applied.isNull() && a.contains("query")
        && a.value("query").toString() == view.value("query").toString()) {
        f = filtersFromMap(a);
        if (f.seed != f.seed) // NaN
            f.seed = 0;
    }
    f.booru = viewBooru(view);
    return f;
}

SearchFilters filtersOnBooru(const SearchFilters &filters, const QString &booru)
{
    SearchFilters f = filters;
    f.booru = booruOrGelbooru(booru);
    if (f.booru != filters.booru) {
        f.fromId.reset();
        f.toId.reset();
    }
    return f;
}

QVariantMap appliedMap(const QString &query, const SearchFilters &f, const BlacklistList &blacklist,
                       bool blacklistOff)
{
    QVariantMap m{{"query", query},
                  {"rating", variantList(f.rating)},
                  {"media", variantList(f.media)},
                  {"sort", f.sort}};
    if (f.sort == QLatin1String("Random"))
        m.insert("seed", f.seed);
    if (!f.postedFrom.isEmpty())
        m.insert("postedFrom", f.postedFrom);
    if (!f.postedTo.isEmpty())
        m.insert("postedTo", f.postedTo);
    if (f.fromId)
        m.insert("fromId", double(*f.fromId));
    if (f.toId)
        m.insert("toId", double(*f.toId));
    if (!blacklist.isEmpty())
        m.insert("blacklist", blacklistToJson(blacklist).toVariantMap());
    if (blacklistOff)
        m.insert("blacklistOff", true);
    return m;
}

QString sortTag(const QString &sort, double seed)
{
    if (sort == QLatin1String("Oldest"))
        return QStringLiteral("sort:id:asc");
    if (sort == QLatin1String("Highest score"))
        return QStringLiteral("sort:score");
    if (sort == QLatin1String("Random"))
        return QStringLiteral("sort:random:") + jsNumber(seed);
    return {};
}

QString mediaTag(const QStringList &media)
{
    const bool images = media.contains(QLatin1String("Images"));
    const bool animated = media.contains(QLatin1String("Animated images"));
    const bool videos = media.contains(QLatin1String("Videos"));
    if ((images && animated && videos) || (!images && !animated && !videos))
        return {};
    if (videos && !images && !animated)
        return QStringLiteral("video");
    if (animated && !images && !videos)
        return QStringLiteral("animated");
    if (!images)
        return QStringLiteral("{animated ~ video}");
    QStringList parts;
    if (!videos)
        parts.append(QStringLiteral("-video"));
    if (!animated)
        parts.append(QStringLiteral("-animated"));
    return parts.join(QLatin1Char(' '));
}

QString upstreamQuery(const QString &query, const SearchFilters &f)
{
    QStringList extra = postedWindowTags(PostedWindow{f.fromId, f.toId});
    extra.append(sortTag(f.sort, f.seed));
    extra.append(mediaTag(f.media));
    extra.removeAll(QString());
    if (extra.isEmpty())
        return query;
    return (query + QLatin1Char(' ') + extra.join(QLatin1Char(' '))).trimmed();
}

QString loneTag(const QString &query)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList tokens = query.trimmed().split(space, Qt::SkipEmptyParts);
    if (tokens.size() != 1 || tokens.first().startsWith(QLatin1Char('-'))
        || tokens.first().contains(QLatin1Char(':')))
        return {};
    return tokens.first();
}

bool safeFilterEmpty(const SearchFilters &f, bool safeMode)
{
    if (!safeMode)
        return false;
    return !f.rating.isEmpty() && f.rating.size() < exploreRatingChoices().size()
           && !f.rating.contains(QLatin1String("General"));
}

QVariantMap savedSearchPayload(const QString &query, const SearchFilters &f, bool multi,
                               const QStringList &leftOut)
{
    QVariantMap out{{"query", query.trimmed()}};
    if (f.rating.size() < exploreRatingChoices().size())
        out.insert("rating", variantList(f.rating));
    if (f.media.size() < exploreMediaChoices().size())
        out.insert("media", variantList(f.media));
    if (f.sort != QLatin1String("Newest"))
        out.insert("sort", f.sort);
    if (!f.postedFrom.isEmpty())
        out.insert("postedFrom", f.postedFrom);
    if (!f.postedTo.isEmpty())
        out.insert("postedTo", f.postedTo);
    if (f.booru != kGelbooru)
        out.insert("booru", f.booru);
    if (multi) {
        out.insert("multi", true);
        if (const QStringList left = normalizedBoorus(leftOut); !left.isEmpty())
            out.insert("leftOut", left);
    }
    return out;
}

QVariantMap searchScope(const QString &query, const SearchFilters &f, bool multi)
{
    QVariantMap scope{{"source", QStringLiteral("gelbooru")},
                      {"sourceAlbumId", QString()},
                      {"query", query.trimmed()},
                      {"rating", variantList(f.rating)},
                      {"media", variantList(f.media)},
                      {"sort", f.sort},
                      {"seed", f.seed},
                      {"booru", f.booru}};
    if (!f.postedFrom.isEmpty())
        scope.insert("postedFrom", f.postedFrom);
    if (!f.postedTo.isEmpty())
        scope.insert("postedTo", f.postedTo);
    if (multi)
        scope.insert("multi", true);
    return scope;
}

QStringList ratingRestriction(const SearchFilters &f)
{
    return f.rating.size() < exploreRatingChoices().size() ? f.rating : QStringList();
}

ViewBlacklist viewBlacklist(const QVariantMap &view)
{
    const QVariant applied = view.value("applied");
    if (!applied.isValid() || applied.isNull())
        return {};
    const QVariantMap a = applied.toMap();
    if (!a.contains("query") || a.value("query").toString() != view.value("query").toString())
        return {};
    ViewBlacklist out;
    out.applied = true;
    out.list = blacklistFromJson(QJsonValue::fromVariant(a.value("blacklist")));
    out.off = a.value("blacklistOff").toBool();
    return out;
}

bool blacklistSwitchedOff(const QVariantMap &view)
{
    return view.value("applied").toMap().value("blacklistOff").toBool();
}

UpstreamTerms searchBlacklistTerms(const QString &tags, const QStringList &ratings,
                                   const BlacklistList &list, bool safe)
{
    // A query for one post by its id asks for that post, whatever its tags.
    static const QRegularExpression onePost(QStringLiteral("^\\s*id:\\d+\\s*$"));
    if (list.isEmpty() || onePost.match(tags).hasMatch())
        return {};
    QString query = tags;
    QStringList restriction = ratings;
    if (safe) {
        query = stripRatingTerms(tags);
        restriction = safeRatings(ratings);
    }
    QSet<QString> distinct;
    for (const QString &r : restriction)
        if (const QString n = normalizeRating(r); !n.isEmpty())
            distinct.insert(n);
    if (distinct.size() >= exploreRatingChoices().size())
        restriction.clear();
    return upstreamTerms(list, query, restriction, safe);
}

BlacklistIndicator blacklistIndicator(const ViewBlacklist &view, const QString &tags,
                                      const QStringList &ratings, const BlacklistList &current,
                                      bool safe)
{
    BlacklistIndicator out;
    if (view.off) {
        if (!current.isEmpty())
            out.state = QStringLiteral("off");
        return out;
    }
    const UpstreamTerms terms = searchBlacklistTerms(tags, ratings, view.list, safe);
    for (const QString &term : terms.terms)
        out.leftOut.append(term.mid(1));
    out.skipped = terms.skipped;
    if (!out.leftOut.isEmpty() || !out.skipped.isEmpty())
        out.state = QStringLiteral("on");
    return out;
}

double newRandomSeed()
{
    // Same range as Math.floor(Math.random() * 10001).
    return double(QRandomGenerator::global()->bounded(10001));
}

SearchFilters submittedFilters(const QVariantMap &requested, const SearchFilters &previous,
                               double randomSeed)
{
    SearchFilters next;
    next.rating = stringList(requested.value("rating"));
    next.media = stringList(requested.value("media"));
    const QString sort = requested.value("sort").toString();
    next.sort = exploreSortChoices().contains(sort) ? sort : QStringLiteral("Newest");
    next.seed = next.sort == QLatin1String("Random") ? randomSeed : 0;
    next.postedFrom = requested.value("postedFrom").toString();
    next.postedTo = requested.value("postedTo").toString();
    next.booru = previous.booru;
    if (previous.postedFrom == next.postedFrom && previous.postedTo == next.postedTo) {
        next.fromId = previous.fromId;
        next.toId = previous.toId;
    }
    return next;
}

SearchFilters tagActionFilters(const SearchFilters &previous, bool keep)
{
    if (keep)
        return previous;
    SearchFilters f = defaultSearchFilters();
    f.booru = previous.booru;
    return f;
}

PageMerge mergePage(const QVariantList &incoming, QSet<QString> &seen, int pageSize)
{
    PageMerge merge;
    merge.filled = incoming.size() < pageSize;
    for (const QVariant &post : incoming) {
        const QString id = post.toMap().value("id").toString();
        if (seen.contains(id))
            continue;
        seen.insert(id);
        merge.fresh.append(post);
    }
    return merge;
}

MoreDecision decideMore(const MoreState &s)
{
    if (s.paging || s.loading || s.failed || s.exhausted || s.loaded == 0 || !s.ready)
        return MoreDecision::Skip;
    if (s.now - s.lastPageAt < explorePageGapMs)
        return MoreDecision::Later;
    return MoreDecision::Fetch;
}

} // namespace panbooru::core
