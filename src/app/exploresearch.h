#pragma once

#include "core/exploresearch.h"
#include "multifeed.h"
#include "sourcecontroller.h"
#include "workspacecontroller.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

/// The Explore page's search: the active view's result list, its paging and the requests behind
/// it. One per page, created in QML:
///
///     ExploreSearch { id: results; source: SourceController; workspace: Workspace; ready: ... }
///
/// The page keeps layout and user-event wiring; this object owns the request token (a newer search
/// supersedes every older one, whose replies are never applied), the posted-day window lookups
/// (shared per range, failures not kept), the first page, later pages (one at a time, at least
/// 250 ms apart) and the failed-batch state behind the bottom Retry. Results, paging, totals and
/// the applied filters are written to `Workspace` per view, so switching views and restarting
/// restore them. Transient upstream failures are retried inside `SourceController`.
///
/// Properties (read-only unless noted):
/// - `source`, `workspace` (write once): the singletons it talks to
/// - `ready` (writable): the workspace is ready; `loadMore` does nothing until then
/// - `posts`: the loaded posts of the active view, in order
/// - `loading` (first page), `paging` (a later page), `exhausted` (the last page arrived)
/// - `moreComing`: not exhausted, or only because every booru failed; `keepLoading` then asks
///   the failed ones again, which `loadMore` leaves to Retry
/// - `error`: the first page failed (posts empty); `batchError`: a later page failed
/// - `errorCode`: the backend's code for `error` ("" when fine). BOORU_UNAVAILABLE (the view's
///   booru is off, removed, or unusable in this workspace) and BOORU_UNSUPPORTED (the query can't
///   be written for it) are not retried: the view keeps its booru until the user changes it or
///   retries. A view whose search failed with BOORU_UNAVAILABLE searches again once when its
///   booru becomes usable (BooruRegistry::usable in this workspace), and on `retryUnavailable`.
///   After RATE_LIMITED (a first or later page) `error` or `batchError` names the booru, and the
///   request is made again when the wait is over, at most `kMaxRateLimitRetries` times in a row
///   and only for waits up to `kMaxRateLimitWaitMs`; not for Multi-Booru views
///
/// Booru: every request for a view goes to that view's booru (`Workspace` view `booru`, read with
/// core::viewFilters), whatever booru the `filters` handed in name (their resolved ids are then
/// dropped, core::filtersOnBooru). The posted-day window lookups and the hidden counts are kept
/// per booru. When the shown view's booru changes (`Workspace.setViewBooru`), every request out
/// for it is dropped and the list empties; the caller starts the new search.
/// - `resolvingDates`, `resolvingFrom`, `resolvingTo`: posted days are being resolved to ids
/// - `settledKey`: `"<viewId>:<query>"` of the last search whose first page arrived
/// - `total`: how many posts the active view's search matches upstream (after the blacklist),
///   -1 while unknown (loading, or Gelbooru gave no count). Restored by `adopt`.
///
/// Multi-Booru: a view with `multi` set is searched by a MultiFeed instead, one per view, which
/// asks every usable booru (the default first, then in Settings order) except the view's
/// `leftOut`; in a safe workspace Gelbooru alone, also when it is left out. `searchesMany` is the one place that decides which way
/// a view goes; the properties and methods here mean the same for both. A feed lives until its
/// view closes or changes its query, boorus, safe mode or workspace, or is searched again; while
/// another view is active it goes on with the posts already asked for, into its own view. A view
/// restored without a feed gets one on its first `loadMore`, which continues its stored posts.
/// For such a view `total` is -1 and no hidden count is asked; `error` means that every booru
/// failed (`batchError` when posts are shown), a single failing booru only shows in
/// - `noBooruLeft`: the shown Multi-Booru view has no posts and no booru to ask: each is off,
///   removed, without its key or left out. False in a safe workspace
/// - `booruStates`: MultiFeed::booruStates of the shown view; empty for a single-booru view and
///   while the view has no feed
/// - `tagMatches`: which tag each booru of the shown view uses for each plain tag of its query,
///   {typedTag: [{booru, name, icon, used, state, isDefault}]}. `isDefault`: the booru searched
///   as typed, which is the feed's own default booru as long as it runs. `state`: "same" | "translated" | "missing" |
///   "unknown" (not answered yet, failed, or no feed; `used` is "" then and when missing). The
///   default booru's is always "same". Only what is known already: nothing is asked for it
/// - `retryBooru(booru)`: asks a failed booru of the shown view again
///
/// Methods:
/// - `restart(viewId, query, filters)`: a new search in the active view: clears the results and
///   progress, records `filters` as applied, loads the first page
/// - `restore(viewId)`: searches again what back or forward brought back to the view: like
///   `restart`, with the filters, order and blacklist it was searched with
/// - `load(viewId, query, filters)`: first page only (the list is replaced when it arrives)
/// - `adopt(viewId)`: shows a view's stored results (view switch); returns false when it has none
///   and needs a search (a Multi-Booru feed still waiting for its first posts needs none)
/// - `loadMore()`, `retry()`: next page / retry what failed, for the active view
/// - `retryUnavailable()`: `retry()` while the error is BOORU_UNAVAILABLE (the view's booru picked
///   again in the menu); nothing otherwise
/// - `cancel()`: drops every outstanding request
/// - `stageDates(from, to)`: starts resolving a staged posted range ahead of the search
/// - `indexOf(postId)`, `contains(postId)`
/// - filter helpers on `Workspace` view maps: `filtersOf(view)`, `defaultFilters()`,
///   `scopeOf(view)`, `savedPayload(view)`, `safeFilterEmpty(view, safeMode)`, `loneTag(query)`,
///   `submittedFilters(requested, view)`, `tagActionFilters(view, keep)`
///
/// Tag blacklist (docs/features/tag-blacklist.md, "Explore: left out upstream"): a new search
/// (`restart`, or `load` of a view with no applied search for its query) copies the current
/// effective list into the view's applied map; its later pages, a reload and the checkpoint keep
/// that list, and each page request sends it (an empty list for a view searched without it).
/// Switched off in a view, the blacklist stays off for that view's later searches.
/// - `blacklistRevision`: changes when the current list or safe mode changes, and when a hidden
///   count arrives (bind to it)
/// - `blacklistIndicator(view)`: `{state: "" | "on" | "off", leftOut: [term], skipped: [term],
///   hidden}` for the search row's Blacklist filter. `hidden` is how many posts
///   the blacklist removed from the whole search, -1 while unknown: after the first page of an
///   "on" search arrives, Gelbooru is asked once for the total without the blacklist
///   (`SourceController::countPosts`) and the page's total is subtracted. Kept per view and
///   upstream tags, in memory only; later pages don't count again.
/// - `toggledApplied(view)`: the applied map for "Search without the blacklist" (from an "on"
///   view) or "Search with the blacklist" (from an "off" view): same query and filters, the
///   other blacklist state.
/// - `toggleBlacklist(viewId)`: runs that view's search again in place with `toggledApplied`
///   (a new search: results, progress and the hidden count start over).
class ExploreSearch : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(SourceController *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(WorkspaceController *workspace READ workspace WRITE setWorkspace NOTIFY
                   workspaceChanged)
    Q_PROPERTY(bool ready READ ready WRITE setReady NOTIFY readyChanged)
    Q_PROPERTY(int pageSize READ pageSize CONSTANT)
    Q_PROPERTY(QVariantList posts READ posts NOTIFY postsChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool paging READ paging NOTIFY stateChanged)
    Q_PROPERTY(bool exhausted READ exhausted NOTIFY stateChanged)
    Q_PROPERTY(bool moreComing READ moreComing NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString errorCode READ errorCode NOTIFY stateChanged)
    Q_PROPERTY(QString batchError READ batchError NOTIFY stateChanged)
    Q_PROPERTY(bool resolvingDates READ resolvingDates NOTIFY stateChanged)
    Q_PROPERTY(QString resolvingFrom READ resolvingFrom NOTIFY stateChanged)
    Q_PROPERTY(QString resolvingTo READ resolvingTo NOTIFY stateChanged)
    Q_PROPERTY(QString settledKey READ settledKey NOTIFY stateChanged)
    Q_PROPERTY(double total READ total NOTIFY stateChanged)
    Q_PROPERTY(bool noBooruLeft READ noBooruLeft NOTIFY stateChanged)
    /// [] for a single-booru view.
    Q_PROPERTY(QVariantList booruStates READ booruStates NOTIFY booruStatesChanged)
    /// For the active Multi-Booru view: {typedTag: [{booru, name, icon, used, state,
    /// isDefault}]}, one entry per participant in order. `state`: "same" | "translated" | "missing" | "unknown" (not
    /// answered yet).
    Q_PROPERTY(QVariantMap tagMatches READ tagMatches NOTIFY tagMatchesChanged)
    Q_PROPERTY(int blacklistRevision READ blacklistRevision NOTIFY blacklistChanged)

public:
    explicit ExploreSearch(QObject *parent = nullptr);
    ~ExploreSearch() override;

    SourceController *source() const { return m_source; }
    void setSource(SourceController *source);
    WorkspaceController *workspace() const { return m_workspace; }
    void setWorkspace(WorkspaceController *workspace);
    bool ready() const { return m_ready; }
    void setReady(bool ready);
    int pageSize() const { return panbooru::core::explorePageSize; }
    QVariantList posts() const { return m_posts; }
    bool loading() const { return m_loading; }
    bool paging() const { return m_paging; }
    bool exhausted() const { return m_exhausted; }
    bool moreComing() const { return !m_exhausted || !m_batchError.isEmpty(); }
    QString error() const { return m_error; }
    QString errorCode() const { return m_errorCode; }
    QString batchError() const { return m_batchError; }
    bool resolvingDates() const { return m_resolvingDates; }
    QString resolvingFrom() const { return m_resolvingFrom; }
    QString resolvingTo() const { return m_resolvingTo; }
    QString settledKey() const { return m_settledKey; }
    double total() const { return m_total; }
    bool noBooruLeft() const;
    QVariantList booruStates() const;
    QVariantMap tagMatches() const { return m_tagMatches; }
    int blacklistRevision() const { return m_blacklistRevision; }

    Q_INVOKABLE void restart(const QString &viewId, const QString &query, const QVariantMap &filters);
    Q_INVOKABLE void restore(const QString &viewId);
    Q_INVOKABLE void load(const QString &viewId, const QString &query, const QVariantMap &filters);
    Q_INVOKABLE bool adopt(const QString &viewId);
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void keepLoading();
    Q_INVOKABLE void retryUnavailable();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void retryBooru(const QString &booru);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void stageDates(const QString &from, const QString &to);
    Q_INVOKABLE int indexOf(const QString &postId) const;
    Q_INVOKABLE bool contains(const QString &postId) const { return m_ids.contains(postId); }

    Q_INVOKABLE QVariantMap filtersOf(const QVariantMap &view) const;
    Q_INVOKABLE QVariantMap defaultFilters() const;
    Q_INVOKABLE QVariantMap scopeOf(const QVariantMap &view) const;
    Q_INVOKABLE QVariantMap savedPayload(const QVariantMap &view) const;
    Q_INVOKABLE bool safeFilterEmpty(const QVariantMap &view, bool safeMode) const;
    Q_INVOKABLE QString loneTag(const QString &query) const;
    Q_INVOKABLE QVariantMap submittedFilters(const QVariantMap &requested,
                                             const QVariantMap &view) const;
    Q_INVOKABLE QVariantMap tagActionFilters(const QVariantMap &view, bool keep) const;
    Q_INVOKABLE QVariantMap blacklistIndicator(const QVariantMap &view) const;
    Q_INVOKABLE QVariantMap toggledApplied(const QVariantMap &view) const;
    /// Runs the view's search again in place with the other blacklist state (toggledApplied).
    Q_INVOKABLE void toggleBlacklist(const QString &viewId);

signals:
    void sourceChanged();
    void workspaceChanged();
    void readyChanged();
    void postsChanged();
    /// Shown posts changed in place (a Multi-Booru tile gained a copy: same `id`, same place);
    /// follows `postsChanged`.
    void postsUpdated(const QVariantList &posts);
    void stateChanged();
    void blacklistChanged();
    void booruStatesChanged();
    void tagMatchesChanged();

private:
    using Filters = panbooru::core::SearchFilters;
    /// Why a request failed: the backend's error code, and for RATE_LIMITED the wait.
    struct Failure {
        QString code;
        qint64 retryAfterMs = 0;
    };
    /// `fetched`: the posts the booru's page held before the reply check dropped any (the page
    /// size paging goes by); `posts.size()` when the booru does not say (Gelbooru).
    using PageHandler = std::function<void(bool ok, const QVariantList &posts, double total,
                                           const Failure &failure, int fetched)>;
    using WindowHandler =
        std::function<void(bool ok, const Filters &window, const Failure &failure)>;
    struct WindowEntry;

    void fetchPage(const QString &tags, int page, const Filters &filters,
                   const panbooru::core::BlacklistList &blacklist, PageHandler handler);
    panbooru::core::BlacklistList currentBlacklist() const;
    void restartWith(const QString &viewId, const QString &query, const QVariantMap &filters,
                     const QVariantMap &applied);
    bool safeMode() const;
    void resolveWindow(const Filters &filters, WindowHandler handler);
    void onSearchFinished(int token, bool ok, const QVariantList &posts, double total,
                          const Failure &failure, int fetched);
    /// The next page of the active view, without loadMore's checks (an empty view included).
    void fetchMore();
    /// The request of `fetchMore`, with the upstream query `tags`.
    void fetchNext(const QString &tags);
    /// A page whose every post the reply check dropped is not the end: the next one is asked for
    /// after the page gap, at most kMaxEmptyPages times in a row.
    void followEmptyPage();
    static constexpr int kMaxEmptyPages = 10;
    /// What to show for a failed request to `booru`: `otherwise`, unless it is rate limiting.
    /// Then this also sets the timer that asks again.
    QString failureText(const Failure &failure, const QString &booru, const QString &otherwise);
    void retryAfterRateLimit();
    static constexpr int kMaxRateLimitRetries = 5;
    static constexpr qint64 kMaxRateLimitWaitMs = 5 * 60 * 1000;
    void onDateBoundsFinished(int token, bool ok, const QVariantMap &bounds, const QString &code);
    void countHidden(const QString &viewId, const QString &tags, const Filters &filters,
                     const panbooru::core::BlacklistList &sent, double pageTotal);
    void onCountFinished(int token, bool ok, double totalWithout);
    /// A search starts in `viewId`: its old number goes and its pending count is cancelled, so
    /// neither can label the new search.
    void forgetHidden(const QString &viewId);
    static QString hiddenKey(const QString &viewId, const QString &booru, const QString &tags)
    {
        return viewId + QLatin1Char('\n') + booru + QLatin1Char('\n') + tags;
    }
    /// The booru of `viewId` as the workspace holds it; `fallback` when there is no such view.
    QString booruOf(const QString &viewId, const QString &fallback) const;
    void cancelSearches();
    /// The list, errors and progress of the shown view are empty again and nothing is out for it.
    void clearShown();

    // Multi-Booru views
    /// The view's results come from a MultiFeed.
    bool searchesMany(const QString &viewId) const;
    /// The boorus a Multi-Booru search of the view asks, best first.
    QStringList participants(const QString &viewId) const;
    MultiFeed *feedOf(const QString &viewId) const;
    QVariantMap currentTagMatches() const;
    void updateTagMatches(); ///< emits when they are others now
    /// `load` for a Multi-Booru view.
    void loadFeed(const QString &viewId, const QString &query, const Filters &filters,
                  const panbooru::core::BlacklistList &blacklist);
    /// `loadMore` for the shown Multi-Booru view.
    void loadMoreFeed();
    /// A new feed of the view, continuing `shown`; null when no booru takes part.
    MultiFeed *startFeed(const QString &viewId, const QString &query, const Filters &filters,
                         const panbooru::core::BlacklistList &blacklist, const QVariantList &shown);
    void addFeedPosts(const QString &viewId, const QVariantList &posts);
    void updateFeedPosts(const QString &viewId, const QVariantList &posts);
    /// Takes over the state of the shown view's feed.
    void showFeed();
    /// Ends the view's feed: nothing of it arrives any more.
    void dropFeed(const QString &viewId);
    /// Ends the feeds whose view is gone or is another search by now.
    void dropStaleFeeds();
    /// `Workspace.setViewBooru`: drops the view's hidden counts and, when it is the view shown,
    /// everything in flight for it and the posts of the old booru.
    void viewBooruChanged(const QString &viewId);
    /// The boorus or safe mode changed: a BOORU_UNAVAILABLE view whose booru is now usable
    /// searches again (once per `m_retryWhenUsable`).
    void boorusChanged();
    void setPosts(const QVariantList &posts);
    /// `posts` with `blacklisted` and `blacklistTag`, as library posts have them, when the view asks
    /// for one post by its id: the blacklist didn't leave it out, so it is drawn blurred.
    QVariantList marked(const QVariantList &posts) const;
    void changed() { emit stateChanged(); }

    QPointer<SourceController> m_source;
    QPointer<WorkspaceController> m_workspace;
    bool m_ready = false;

    QString m_viewId; ///< the view last loaded or adopted
    QVariantList m_posts;
    QSet<QString> m_ids;
    bool m_loading = false;
    bool m_paging = false;
    bool m_exhausted = false;
    QString m_error;
    QString m_errorCode;
    QString m_batchError;
    bool m_resolvingDates = false;
    QString m_resolvingFrom;
    QString m_resolvingTo;
    QString m_settledKey;
    double m_total = -1;
    int m_blacklistRevision = 0;
    QMetaObject::Connection m_backendConnection;
    QMetaObject::Connection m_registryConnection;
    bool m_retryWhenUsable = false; ///< set by a BOORU_UNAVAILABLE failure

    struct Feed {
        MultiFeed *feed = nullptr; ///< owned
        QString workspaceId;
        bool safe = false;
        QString query; ///< the view's query when it started
    };
    QHash<QString, Feed> m_feeds; ///< by view id
    QVariantMap m_tagMatches;

    int m_requestId = 0;
    qint64 m_lastPageAt = 0;
    QTimer m_gapTimer;
    QTimer m_emptyTimer; ///< followEmptyPage
    int m_emptyPages = 0;
    QTimer m_rateLimitTimer; ///< retryAfterRateLimit
    int m_rateLimitedRequest = 0; ///< `m_requestId` when it was set
    int m_rateLimitRetries = 0;   ///< automatic ones since the last success or new search
    QHash<int, PageHandler> m_searches;               // SourceController.search token -> handler
    QHash<int, std::shared_ptr<WindowEntry>> m_bounds; // SourceController.dateBounds token -> entry
    QHash<QString, std::shared_ptr<WindowEntry>> m_windows; // windowKey -> lookup
    struct PendingCount {
        QString key;
        double pageTotal = 0;
    };
    QHash<int, PendingCount> m_counts; // SourceController.countPosts token -> what it counts
    QHash<QString, int> m_hidden;      // hiddenKey -> posts the blacklist hid
};
