#pragma once

#include "core/blacklist.h"
#include "core/postkey.h"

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
/// kept only while `postedFrom` / `postedTo` and `booru` stay the same.
///
/// `booru` (native, not in the TypeScript original) is the booru the search runs on
/// (core::PostKey::booru). It belongs to the view, not to its applied search: `viewFilters` reads
/// it from the view's `booru` (empty: Gelbooru), and `appliedMap` does not store it.
struct SearchFilters {
    QStringList rating;
    QStringList media;
    QString sort = QStringLiteral("Newest");
    double seed = 0;
    QString postedFrom;
    QString postedTo;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    QString booru = kGelbooru;

    bool dated() const { return !postedFrom.isEmpty() || !postedTo.isEmpty(); }
    /// Every posted day has its id. A range up to a day that isn't over yet has no `toId`: its days
    /// are looked up again for the next search.
    bool resolved() const
    {
        return (postedFrom.isEmpty() || fromId) && (postedTo.isEmpty() || toId);
    }
    bool operator==(const SearchFilters &) const = default;
};

/// Every rating and media kind, newest first, no dates.
SearchFilters defaultSearchFilters();
/// From the QML filters object (`{rating, media, sort, seed, postedFrom, postedTo, fromId?,
/// toId?, booru}`); missing keys take the defaults of `SearchFilters` (an empty booru too).
SearchFilters filtersFromMap(const QVariantMap &map);
/// The QML filters object; `fromId` / `toId` only when set.
QVariantMap filtersToMap(const SearchFilters &filters);
/// The view's booru: its `booru`, "gelbooru" when empty or missing (views from before boorus).
QString viewBooru(const QVariantMap &view);
/// Whether the view searches every usable booru (`multi` of a `Workspace` view map; off when
/// missing) and the boorus it leaves out (`leftOut`, normalized; empty when missing).
bool viewMulti(const QVariantMap &view);
QStringList viewLeftOut(const QVariantMap &view);
/// The filters a view's results were fetched with: its `applied` map when that belongs to the
/// view's current query, the defaults otherwise; either way on the view's booru (`viewBooru`).
/// `view` is a `Workspace` view map.
SearchFilters viewFilters(const QVariantMap &view);
/// `filters` moved to `booru`: on another booru the resolved ids (`fromId`, `toId`) go, as they
/// are post ids of the old one; everything else stays (the posted days too).
SearchFilters filtersOnBooru(const SearchFilters &filters, const QString &booru);

/// The `applied` map stored per view (`Workspace.setApplied`): seed only for Random, dates and ids
/// only when set. `blacklist` and `blacklistOff` (docs/features/tag-blacklist.md) are the list the
/// search was applied with, in the form `appliedToJson` writes (`blacklist: {tags, ratings}` when
/// not empty, `blacklistOff: true` when set).
QVariantMap appliedMap(const QString &query, const SearchFilters &filters,
                       const BlacklistList &blacklist = {}, bool blacklistOff = false);
/// "sort:id:asc", "sort:score", "sort:random:<seed>" or "" for Newest.
QString sortTag(const QString &sort, double seed);
/// The media restriction: "" (all or none), "video", "animated", "{animated ~ video}", or
/// "-video" / "-animated" tags.
QString mediaTag(const QStringList &media);
/// The query sent upstream: the visible query plus window, sort and media tags.
QString upstreamQuery(const QString &query, const SearchFilters &filters);
/// The single plain tag of `query` (no "-", no ":"), or "" when it is not exactly one.
QString loneTag(const QString &query);
/// A safe workspace intersects the rating filter with General; a filter without General is empty.
bool safeFilterEmpty(const SearchFilters &filters, bool safeMode);
/// Saved-search body for the applied query: only the filters that differ from the defaults (a
/// `booru` only when it isn't Gelbooru). A Multi-Booru search adds `multi: true` and, when some
/// are left out, `leftOut`; boorus left out mean nothing without `multi` and are not written.
QVariantMap savedSearchPayload(const QString &query, const SearchFilters &filters,
                               bool multi = false, const QStringList &leftOut = {});
/// The gallery's selection scope for the view's results; `source` is the selection's kind
/// ("gelbooru": a remote search), `booru` the booru it runs on. `multi` adds `multi: true`, and
/// `blacklistOff` (a view searched without the blacklist) `blacklistOff: true`.
QVariantMap searchScope(const QString &query, const SearchFilters &filters, bool multi = false,
                        bool blacklistOff = false);
/// Ratings to restrict the search to; empty when every rating is selected.
QStringList ratingRestriction(const SearchFilters &filters);

// ---- tag blacklist (docs/features/tag-blacklist.md, "Explore: left out upstream") ----

/// The blacklist a view's search runs with: the list fixed when the search was applied, and
/// whether it was searched without it.
struct ViewBlacklist {
    BlacklistList list;
    bool off = false;
    /// The view has an applied search for its current query. Without one, the next search of the
    /// view is a new search and takes the current list.
    bool applied = false;

    /// The list the search sends: empty when `off`.
    BlacklistList sent() const { return off ? BlacklistList{} : list; }
    bool operator==(const ViewBlacklist &) const = default;
};
/// From a `Workspace` view map: its `applied` map's blacklist when that belongs to the view's
/// current query (like `viewFilters`).
ViewBlacklist viewBlacklist(const QVariantMap &view);
/// Whether the blacklist is switched off in the view, whichever query it was last applied to: its
/// next search keeps it off.
bool blacklistSwitchedOff(const QVariantMap &view);

/// The `-term`s `SourceService::search` sends for `list`, given the tags and the rating
/// restriction it was called with (`ratings`: any case, empty or all four = no restriction).
/// Applies the safe-mode rewrite first, like the search: in a safe workspace the query's own
/// rating terms are dropped and no rating terms are sent.
UpstreamTerms searchBlacklistTerms(const QString &tags, const QStringList &ratings,
                                   const BlacklistList &list, bool safe);

/// What the search row shows for a view (`SearchRow.blacklistState`): "on" when the view's search
/// sent blacklisted terms or skipped some because the query asks for them, "off" for a view
/// searched without the blacklist while the current list is not empty, "" otherwise.
struct BlacklistIndicator {
    QString state;
    QStringList leftOut; ///< the terms sent, without their `-` (`gore`, `rating:explicit`)
    QStringList skipped; ///< the terms not sent because the query asks for them
    bool operator==(const BlacklistIndicator &) const = default;
};
BlacklistIndicator blacklistIndicator(const ViewBlacklist &view, const QString &tags,
                                      const QStringList &ratings, const BlacklistList &current,
                                      bool safe);

/// A new seed for the Random order: a whole number from 0 to 10000.
double newRandomSeed();
/// The filters of a search the user ran from the search row. An unknown sort falls back to
/// Newest; Random takes `randomSeed`. Ids already resolved for the same days are kept. The
/// booru is `previous`'s (the view's).
SearchFilters submittedFilters(const QVariantMap &requested, const SearchFilters &previous,
                               double randomSeed);
/// Filters for a tag action: defaults, or the previous filters when the tag is appended. The
/// booru stays `previous`'s either way.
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
