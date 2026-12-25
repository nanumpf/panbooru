#include "search.h"

#include "core/collectionsort.h"
#include "core/safemode.h"
#include "safesql.h"
#include "query.h"
#include "sqlutil.h"
#include "tags.h"

#include <QCollator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QLocale>
#include <QSet>
#include <algorithm>
#include <numeric>
#include <utility>
#include <vector>

namespace panbooru::backend::library
{
namespace
{
using Scope = SearchSpec::Scope;

QString fromClause(Scope scope)
{
    const QString members = scope == Scope::Favorites ? QStringLiteral("favorites") : QStringLiteral("album_items");
    const QString key = scope == Scope::Favorites ? QStringLiteral("favorites.item_id")
                                                  : QStringLiteral("album_items.item_id");
    return QStringLiteral("%1 join saved_items on saved_items.id = %2 "
                          "join post_snapshots on post_snapshots.id = saved_items.snapshot_id %3")
        .arg(members, key, savedItemJoins()) +
           (scope == Scope::Album ? QStringLiteral(" where album_items.album_id = ?") : QString());
}

QString timeColumn(Scope scope)
{
    return scope == Scope::Favorites ? QStringLiteral("favorites.favorited_at")
                                     : QStringLiteral("album_items.added_at");
}

bool allowsMedia(const QStringList &selected, const QString &fileUrl)
{
    static const QStringList all = {QStringLiteral("Images"), QStringLiteral("Animated images"),
                                    QStringLiteral("Videos")};
    int chosen = 0;
    for (const QString &m : all)
        chosen += selected.contains(m) ? 1 : 0;
    if (selected.isEmpty() || chosen == all.size())
        return true;
    if (isVideoFile(fileUrl))
        return selected.contains(QStringLiteral("Videos"));
    if (isAnimatedFile(fileUrl))
        return selected.contains(QStringLiteral("Animated images"));
    return selected.contains(QStringLiteral("Images"));
}

/// Puts `rows`, which come ordered by id, in the Random order of `seed`.
QList<SavedRow> shuffled(QList<SavedRow> rows, qint64 seed)
{
    std::vector<std::pair<quint64, qsizetype>> places; // key, index: equal keys stay ordered by id
    places.reserve(size_t(rows.size()));
    for (qsizetype i = 0; i < rows.size(); ++i)
        places.emplace_back(core::randomOrderKey(rows.at(i).id, seed), i);
    std::sort(places.begin(), places.end());
    QList<SavedRow> out;
    out.reserve(rows.size());
    for (const auto &place : places)
        out.append(std::move(rows[place.second]));
    return out;
}

QList<SavedRow> loadRows(QSqlDatabase &db, Scope scope, const QString &albumId,
                         const QString &rawSort, qint64 seed)
{
    const QString sort = core::collectionSort(rawSort);
    const QString order = core::collectionOrder(sort, timeColumn(scope));
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("select %1 from %2 order by %3")
                  .arg(savedItemSelect(timeColumn(scope)), fromClause(scope), order));
    if (scope == Scope::Album)
        q.addBindValue(albumId);
    QList<SavedRow> rows;
    if (!q.exec())
        return rows;
    while (q.next())
        rows.append(savedRowFromQuery(q));
    if (sort == QLatin1String("Random"))
        return shuffled(std::move(rows), seed);
    return rows;
}

QStringList tagsOf(const SavedRow &row)
{
    QStringList names;
    for (const QJsonValue &tag : row.snapshot.value(QLatin1String("tags")).toArray())
        if (tag.isString())
            names.append(tag.toString());
    return names;
}

QString ratingOf(const SavedRow &row)
{
    const QJsonValue v = row.snapshot.value(QLatin1String("rating"));
    return v.isString() ? v.toString() : QString();
}

/// Null when the blacklist has no effect (Show mode or an empty list).
std::optional<core::BlacklistMatcher> matcherFor(const SearchBlacklist &blacklist)
{
    if (blacklist.mode == SearchBlacklist::Mode::Show || blacklist.list.isEmpty())
        return std::nullopt;
    return core::BlacklistMatcher(blacklist.list);
}

/// Blur marks `row`; Hide returns false for a match.
bool keepAfterBlacklist(const std::optional<core::BlacklistMatcher> &matcher,
                        SearchBlacklist::Mode mode, SavedRow &row)
{
    if (!matcher)
        return true;
    const QString tag = matcher->match(tagsOf(row), ratingOf(row));
    if (tag.isEmpty())
        return true;
    if (mode == SearchBlacklist::Mode::Hide)
        return false;
    row.blacklistTag = tag;
    return true;
}

/// What the query is matched against, per row.
QList<MatchCandidate> candidatesOf(const QList<SavedRow> &rows)
{
    QList<MatchCandidate> candidates;
    candidates.reserve(rows.size());
    auto number = [](const QJsonValue &v) -> std::optional<double> {
        if (v.isDouble())
            return v.toDouble();
        bool ok = false;
        const double n = v.toString().toDouble(&ok);
        return ok && v.isString() ? std::optional<double>(n) : std::nullopt;
    };
    for (const SavedRow &row : rows) {
        const QJsonObject &snap = row.snapshot;
        candidates.push_back({tagsOf(row), ratingOf(row), number(snap.value(QLatin1String("score"))),
                              number(snap.value(QLatin1String("width"))),
                              number(snap.value(QLatin1String("height"))),
                              number(snap.value(QLatin1String("remoteId"))),
                              md5FromFileUrl(snap.value(QLatin1String("fileUrl")).toString())});
    }
    return candidates;
}
} // namespace

SearchBlacklist::Mode SearchBlacklist::modeFromString(const QString &mode)
{
    if (mode == QLatin1String("hide"))
        return Mode::Hide;
    if (mode == QLatin1String("show"))
        return Mode::Show;
    return Mode::Blur;
}

QList<SavedRow> applyBlacklist(const QList<SavedRow> &rows, const SearchBlacklist &blacklist)
{
    const auto matcher = matcherFor(blacklist);
    if (!matcher)
        return rows;
    QList<SavedRow> out;
    out.reserve(rows.size());
    for (SavedRow row : rows)
        if (keepAfterBlacklist(matcher, blacklist.mode, row))
            out.append(std::move(row));
    return out;
}

SearchResult searchItems(QSqlDatabase &db, const SearchSpec &spec)
{
    SearchResult result;
    const QList<SavedRow> rows = loadRows(db, spec.scope, spec.albumId, spec.sort, spec.seed);
    QList<int> matches;
    if (spec.query.isEmpty() && ratingsOpen(spec.ratings)) {
        matches.resize(rows.size());
        std::iota(matches.begin(), matches.end(), 0);
    } else {
        const MatchOutcome matched = matchSavedPosts(candidatesOf(rows), spec.query, spec.ratings);
        result.explanation = matched.explanation;
        matches = matched.indexes;
    }

    const QSet<QString> excluded(spec.excludeIds.cbegin(), spec.excludeIds.cend());
    const auto blacklist = matcherFor(spec.blacklist);
    QList<SavedRow> kept;
    for (int index : matches) {
        SavedRow row = rows.at(index);
        if (excluded.contains(row.id))
            continue;
        if (spec.safeOnly && !core::isSafeRating(ratingOf(row)))
            continue;
        if (!keepAfterBlacklist(blacklist, spec.blacklist.mode, row))
            continue;
        if (!allowsMedia(spec.media, row.snapshot.value(QLatin1String("fileUrl")).toString()))
            continue;
        if (spec.postedFromMs || spec.postedToMs) {
            const QJsonValue posted = row.snapshot.value(QLatin1String("postedAt"));
            if (!posted.isDouble())
                continue;
            const double at = posted.toDouble();
            if (spec.postedFromMs && at < double(*spec.postedFromMs))
                continue;
            if (spec.postedToMs && at >= double(*spec.postedToMs))
                continue;
        }
        kept.append(row);
    }
    result.total = int(kept.size());
    const int from = std::clamp(spec.offset, 0, result.total);
    const int count = spec.limit < 0 ? result.total - from : std::min(spec.limit, result.total - from);
    result.rows = kept.mid(from, count);
    return result;
}

QJsonArray presentItems(const QList<SavedRow> &rows)
{
    QJsonArray out;
    for (const SavedRow &row : rows)
        out.append(itemToJson(row));
    return out;
}

int countItems(QSqlDatabase &db, SearchSpec::Scope scope, const QString &albumId, bool safeOnly)
{
    const QString safe = safeOnly ? QStringLiteral(" %1 ").arg(
                                        (scope == Scope::Favorites ? QStringLiteral("where ")
                                                                   : QStringLiteral("and ")) +
                                        safeItemSql(QStringLiteral("item_id")))
                                  : QString();
    if (scope == Scope::Favorites)
        return scalar(db, QStringLiteral("select count(*) from favorites") + safe).toInt();
    return scalar(db, QStringLiteral("select count(*) from album_items where album_id = ?") + safe,
                  {albumId})
        .toInt();
}

QList<TagSuggestion> suggestTags(QSqlDatabase &db, SearchSpec::Scope scope, const QString &albumId,
                                 const QString &pattern, bool safeOnly)
{
    QString prefix = pattern.trimmed().toLower();
    if (prefix.isEmpty())
        return {};
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("select post_snapshots.snapshot from %1")
                  .arg(scope == Scope::Favorites
                           ? QStringLiteral("favorites join saved_items on saved_items.id = favorites.item_id "
                                            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id")
                           : QStringLiteral("album_items join saved_items on saved_items.id = album_items.item_id "
                                            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id "
                                            "where album_items.album_id = ?")));
    if (scope == Scope::Album)
        q.addBindValue(albumId);
    QHash<QString, int> counts;
    if (q.exec()) {
        while (q.next()) {
            const QJsonObject snap = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
            if (safeOnly && !core::isSafeRating(snap.value(QLatin1String("rating")).toString()))
                continue;
            QSet<QString> unique;
            for (const QJsonValue &tag : snap.value(QLatin1String("tags")).toArray())
                if (tag.isString())
                    unique.insert(tag.toString());
            for (const QString &name : unique)
                if (name.toLower().startsWith(prefix))
                    counts[name] += 1;
        }
    }
    QList<TagSuggestion> out;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        out.push_back({it.key(), it.value(), {}});
    QCollator collator(QLocale(QStringLiteral("en_US")));
    std::sort(out.begin(), out.end(), [&](const TagSuggestion &a, const TagSuggestion &b) {
        if (a.count != b.count)
            return a.count > b.count;
        const int c = collator.compare(a.name, b.name);
        return c != 0 ? c < 0 : a.name < b.name;
    });
    QStringList names;
    for (const TagSuggestion &s : out)
        names.append(s.name);
    QHash<QString, QString> categories;
    for (const CachedTag &tag : readCachedTags(db, QStringLiteral("gelbooru"), names))
        categories.insert(tag.name, tag.category);
    for (TagSuggestion &s : out)
        s.category = categories.value(s.name, QStringLiteral("unknown"));
    return out;
}

QJsonObject cachedTagCategories(QSqlDatabase &db, const QStringList &names)
{
    QJsonObject out;
    for (const QString &name : names)
        out.insert(name, QStringLiteral("unknown"));
    for (const CachedTag &tag : readCachedTags(db, QStringLiteral("gelbooru"), names))
        if (!tag.category.isEmpty())
            out.insert(tag.name, tag.category);
    return out;
}

} // namespace panbooru::backend::library
