#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

namespace panbooru::core
{

/// Pure parts of the Explore page's search: the filters a search runs with, how they become the
/// upstream Gelbooru tags and the maps stored per view, and the paging decisions. The requests
/// themselves (search, date bounds) and the per-view storage live in the app layer
/// (`ExploreSearch`, `WorkspaceController`).

/// Results per upstream page. A page with fewer posts is the last one.
inline constexpr int explorePageSize = 20;
/// Minimum time between the end of one page request and the start of the next.
inline constexpr qint64 explorePageGapMs = 250;

/// "General", "Sensitive", "Questionable", "Explicit".
const QStringList &exploreRatingChoices();
/// "Images", "Animated images", "Videos".
const QStringList &exploreMediaChoices();
/// "Newest", "Oldest", "Highest score", "Random".
const QStringList &exploreSortChoices();

/// The filters of one search. `fromId` / `toId` are the posted days resolved to post ids; they are
/// kept only while `postedFrom` / `postedTo` stay the same.
struct SearchFilters {
    QStringList rating;
    QStringList media;
    QString sort = QStringLiteral("Newest");
    double seed = 0;
    QString postedFrom;
    QString postedTo;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;

    bool dated() const { return !postedFrom.isEmpty() || !postedTo.isEmpty(); }
    bool resolved() const { return fromId.has_value() || toId.has_value(); }
    bool operator==(const SearchFilters &) const = default;
};

/// Every rating and media kind, newest first, no dates.
SearchFilters defaultSearchFilters();
/// From the QML filters object (`{rating, media, sort, seed, postedFrom, postedTo, fromId?,
/// toId?}`); missing keys take the defaults of `SearchFilters`.
SearchFilters filtersFromMap(const QVariantMap &map);
/// The QML filters object; `fromId` / `toId` only when set.
QVariantMap filtersToMap(const SearchFilters &filters);
/// The filters a view's results were fetched with: its `applied` map when that belongs to the
/// view's current query, the defaults otherwise. `view` is a `Workspace` view map.
SearchFilters viewFilters(const QVariantMap &view);

/// The `applied` map stored per view (`Workspace.setApplied`): seed only for Random, dates and ids
/// only when set.
QVariantMap appliedMap(const QString &query, const SearchFilters &filters);
/// "sort:id:asc", "sort:score", "sort:random:<seed>" or "" for Newest.
QString sortTag(const QString &sort, double seed);
/// The media restriction: "" (all or none), "video", "animated", or "-video" / "-animated" tags.
QString mediaTag(const QStringList &media);
/// The query sent upstream: the visible query plus window, sort and media tags.
QString upstreamQuery(const QString &query, const SearchFilters &filters);
/// The single plain tag of `query` (no "-", no ":"), or "" when it is not exactly one.
QString loneTag(const QString &query);
/// A safe workspace intersects the rating filter with General; a filter without General is empty.
bool safeFilterEmpty(const SearchFilters &filters, bool safeMode);
/// Saved-search body for the applied query: only the filters that differ from the defaults.
QVariantMap savedSearchPayload(const QString &query, const SearchFilters &filters);
/// The gallery's selection scope for the view's results.
QVariantMap searchScope(const QString &query, const SearchFilters &filters);
/// Ratings to restrict the search to; empty when every rating is selected.
QStringList ratingRestriction(const SearchFilters &filters);

/// The filters of a search the user ran from the search row. An unknown sort falls back to
/// Newest; Random takes `randomSeed`. Ids already resolved for the same days are kept.
SearchFilters submittedFilters(const QVariantMap &requested, const SearchFilters &previous,
                               double randomSeed);
/// Filters for a tag action: defaults, or the previous filters when the tag is appended.
SearchFilters tagActionFilters(const SearchFilters &previous, bool keep);

/// One page merged into the loaded results.
struct PageMerge {
    QVariantList fresh; ///< posts whose id was not loaded yet, in order
    bool filled = false; ///< the page was short: there is nothing after it
};
/// Splits off the posts not in `seen` (and adds their ids to it).
PageMerge mergePage(const QVariantList &incoming, QSet<QString> &seen,
                    int pageSize = explorePageSize);

/// What a request for the next page does.
enum class MoreDecision {
    Fetch, ///< request the next page now
    Later, ///< too soon after the last page: try again after `explorePageGapMs`
    Skip,  ///< nothing to do (busy, failed, exhausted, empty or not ready)
};
struct MoreState {
    bool ready = false;
    bool loading = false;
    bool paging = false;
    bool failed = false; ///< the first page failed
    bool exhausted = false;
    int loaded = 0;
    qint64 now = 0;
    qint64 lastPageAt = 0;
};
MoreDecision decideMore(const MoreState &state);

} // namespace panbooru::core
