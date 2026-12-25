#include "exploresearch.h"

#include "booruiconprovider.h"
#include "core/posteddate.h"
#include "backend/source/booruregistry.h"
#include "backend/source/sourceservice.h"
#include "core/postedwindow.h"
#include "core/tagmatch.h"
#include "sourcecontroller.h"
#include "workspacecontroller.h"

#include <QDateTime>

#include <utility>

using namespace panbooru::core;

/// One shared posted-window lookup on one booru. `done` with no `result`, or with a To day that
/// isn't over yet (no `toId`), never stays in the cache.
struct ExploreSearch::WindowEntry {
    QString key;
    bool toDay = false; // a To day is looked up
    bool done = false;
    std::optional<SearchFilters> result; // only fromId / toId are meaningful
    Failure failure;                     // when the lookup failed
    QList<WindowHandler> waiters;
};

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

/// The same days on two boorus are two lookups: their post ids are unrelated.
QString windowKey(const SearchFilters &f)
{
    return f.booru + QLatin1Char('\n') + lookupKey(f.postedFrom, f.postedTo, clientTimeZone());
}
} // namespace

ExploreSearch::ExploreSearch(QObject *parent) : QObject(parent)
{
    connect(this, &ExploreSearch::booruStatesChanged, this, &ExploreSearch::updateTagMatches);
    m_gapTimer.setSingleShot(true);
    m_gapTimer.setInterval(int(explorePageGapMs));
    connect(&m_gapTimer, &QTimer::timeout, this, &ExploreSearch::loadMore);
    m_emptyTimer.setSingleShot(true);
    m_emptyTimer.setInterval(int(explorePageGapMs));
    connect(&m_emptyTimer, &QTimer::timeout, this, [this] {
        if (m_ready && !m_loading && !m_paging && m_error.isEmpty() && m_batchError.isEmpty() &&
            !m_exhausted)
            fetchMore();
    });
    m_rateLimitTimer.setSingleShot(true);
    m_rateLimitTimer.setTimerType(Qt::PreciseTimer); // an early request would be refused
    connect(&m_rateLimitTimer, &QTimer::timeout, this, &ExploreSearch::retryAfterRateLimit);
}

ExploreSearch::~ExploreSearch()
{
    for (const Feed &entry : std::as_const(m_feeds))
        delete entry.feed;
    cancelSearches();
}

void ExploreSearch::setSource(SourceController *source)
{
    if (m_source == source)
        return;
    for (const QString &viewId : m_feeds.keys())
        dropFeed(viewId);
    cancelSearches();
    if (m_source)
        disconnect(m_source, nullptr, this, nullptr);
    disconnect(m_backendConnection);
    disconnect(m_registryConnection);
    m_source = source;
    m_bounds.clear();
    m_windows.clear();
    m_counts.clear(); // tokens of the old source
    if (m_source) {
        connect(m_source, &SourceController::searchFinished, this,
                [this](int token, bool ok, const QVariantList &posts, double total,
                       const QString &, const QString &code, int fetched,
                       const QVariantMap &extra) {
                    onSearchFinished(token, ok, posts, total,
                                     {code, extra.value("retryAfterMs").toLongLong()}, fetched);
                });
        connect(m_source, &SourceController::dateBoundsFinished, this,
                &ExploreSearch::onDateBoundsFinished);
        connect(m_source, &SourceController::countFinished, this,
                &ExploreSearch::onCountFinished);
        if (panbooru::backend::Backend *backend = m_source->appBackend()) {
            m_backendConnection = connect(
                backend, &panbooru::backend::Backend::changed, this, [this](const QString &kind) {
                    if (kind == QLatin1String("safeMode")) {
                        dropStaleFeeds();
                        boorusChanged();
                    }
                    if (kind != QLatin1String("blacklist") && kind != QLatin1String("safeMode"))
                        return;
                    ++m_blacklistRevision;
                    emit blacklistChanged();
                });
            if (auto *registry = backend->service<panbooru::backend::BooruRegistry>())
                m_registryConnection = connect(registry, &panbooru::backend::BooruRegistry::changed,
                                               this, &ExploreSearch::boorusChanged);
        }
    }
    emit sourceChanged();
}

void ExploreSearch::setWorkspace(WorkspaceController *workspace)
{
    if (m_workspace == workspace)
        return;
    for (const QString &viewId : m_feeds.keys())
        dropFeed(viewId);
    if (m_workspace)
        disconnect(m_workspace, nullptr, this, nullptr);
    m_workspace = workspace;
    if (m_workspace) {
        connect(m_workspace, &WorkspaceController::viewBooruChanged, this,
                &ExploreSearch::viewBooruChanged);
        // Multi-Booru state changed: what is out was asked for the old state, as with the booru.
        connect(m_workspace, &WorkspaceController::viewMultiChanged, this,
                &ExploreSearch::viewBooruChanged);
        connect(m_workspace, &WorkspaceController::viewsChanged, this,
                &ExploreSearch::dropStaleFeeds);
        connect(m_workspace, &WorkspaceController::workspaceChanged, this,
                &ExploreSearch::dropStaleFeeds);
    }
    emit workspaceChanged();
}

void ExploreSearch::viewBooruChanged(const QString &viewId)
{
    dropFeed(viewId);
    forgetHidden(viewId);
    if (viewId != m_viewId && (!m_workspace || viewId != m_workspace->activeId()))
        return;
    // Whatever is out was asked of the old booru: its replies must not land in the view.
    clearShown();
    updateTagMatches();
    changed();
}

void ExploreSearch::clearShown()
{
    ++m_requestId;
    cancelSearches();
    m_gapTimer.stop();
    m_emptyTimer.stop();
    m_emptyPages = 0;
    m_ids.clear();
    setPosts({});
    m_loading = false;
    m_paging = false;
    m_exhausted = false;
    m_resolvingDates = false;
    m_resolvingFrom.clear();
    m_resolvingTo.clear();
    m_total = -1;
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
}

void ExploreSearch::setReady(bool ready)
{
    if (m_ready == ready)
        return;
    m_ready = ready;
    emit readyChanged();
}

QVariantList ExploreSearch::marked(const QVariantList &posts) const
{
    const QVariantMap view = m_workspace ? m_workspace->viewById(m_viewId) : QVariantMap();
    const BlacklistMatcher matcher(viewBlacklist(view).sent());
    if (matcher.isEmpty() || !asksForOnePost(view.value("query").toString()))
        return posts;
    QVariantList out;
    for (const QVariant &value : posts) {
        QVariantMap post = value.toMap();
        const QString term =
            matcher.match(post.value("tags").toStringList(), post.value("rating").toString());
        post.insert("blacklisted", !term.isEmpty());
        post.insert("blacklistTag", term);
        out.append(post);
    }
    return out;
}

void ExploreSearch::setPosts(const QVariantList &posts)
{
    m_posts = marked(posts);
    emit postsChanged();
}

// ---- requests -------------------------------------------------------------------------------

void ExploreSearch::fetchPage(const QString &tags, int page, const Filters &filters,
                              const BlacklistList &blacklist, PageHandler handler)
{
    if (!m_source)
        return;
    const QStringList ratings = ratingRestriction(filters);
    const QVariant restriction = ratings.isEmpty() ? QVariant() : QVariant(ratings);
    const int token = m_source->search(tags, page, restriction, blacklist, filters.booru);
    m_searches.insert(token, std::move(handler));
}

BlacklistList ExploreSearch::currentBlacklist() const
{
    panbooru::backend::Backend *backend = m_source ? m_source->appBackend() : nullptr;
    return backend ? backend->blacklist() : BlacklistList{};
}

bool ExploreSearch::safeMode() const
{
    panbooru::backend::Backend *backend = m_source ? m_source->appBackend() : nullptr;
    return backend && backend->safeMode();
}

QString ExploreSearch::booruOf(const QString &viewId, const QString &fallback) const
{
    const QVariantMap view = m_workspace ? m_workspace->viewById(viewId) : QVariantMap();
    return view.isEmpty() ? fallback : viewBooru(view);
}

void ExploreSearch::onSearchFinished(int token, bool ok, const QVariantList &posts, double total,
                                     const Failure &failure, int fetched)
{
    const auto it = m_searches.find(token);
    if (it == m_searches.end())
        return;
    const PageHandler handler = std::move(it.value());
    m_searches.erase(it);
    handler(ok, posts, total, failure, fetched < 0 ? int(posts.size()) : fetched);
}

void ExploreSearch::cancelSearches()
{
    if (m_source) {
        for (auto it = m_searches.cbegin(); it != m_searches.cend(); ++it)
            m_source->cancel(it.key());
    }
    m_searches.clear();
}

void ExploreSearch::cancel()
{
    ++m_requestId;
    cancelSearches();
    m_gapTimer.stop();
    m_emptyTimer.stop();
    dropFeed(m_viewId);
}

void ExploreSearch::resolveWindow(const Filters &f, WindowHandler handler)
{
    if (!f.dated()) {
        handler(true, Filters{}, {});
        return;
    }
    if (f.resolved()) {
        Filters window;
        window.fromId = f.fromId;
        window.toId = f.toId;
        handler(true, window, {});
        return;
    }
    const QString key = windowKey(f);
    std::shared_ptr<WindowEntry> entry = m_windows.value(key);
    if (!entry && m_source) {
        entry = std::make_shared<WindowEntry>();
        entry->key = key;
        entry->toDay = !f.postedTo.isEmpty();
        m_windows.insert(key, entry);
        m_bounds.insert(m_source->dateBounds(f.postedFrom, f.postedTo, f.booru), entry);
    }
    if (!entry) {
        handler(false, Filters{}, {});
        return;
    }
    if (entry->done)
        handler(entry->result.has_value(), entry->result.value_or(Filters{}), entry->failure);
    else
        entry->waiters.append(std::move(handler));
}

void ExploreSearch::onDateBoundsFinished(int token, bool ok, const QVariantMap &bounds,
                                         const QString &code)
{
    const std::shared_ptr<WindowEntry> entry = m_bounds.take(token);
    if (!entry)
        return;
    entry->done = true;
    if (ok) {
        Filters window;
        const QVariant from = bounds.value("fromId");
        const QVariant to = bounds.value("toId");
        if (from.isValid() && !from.isNull())
            window.fromId = qint64(from.toDouble());
        if (to.isValid() && !to.isNull())
            window.toId = qint64(to.toDouble());
        entry->result = window;
    } else {
        entry->failure = {code, bounds.value("retryAfterMs").toLongLong()};
    }
    if ((!ok || (entry->toDay && !entry->result->toId)) && m_windows.value(entry->key) == entry)
        m_windows.remove(entry->key);
    const QList<WindowHandler> waiters = std::exchange(entry->waiters, {});
    for (const WindowHandler &waiter : waiters)
        waiter(entry->result.has_value(), entry->result.value_or(Filters{}), entry->failure);
}

void ExploreSearch::stageDates(const QString &from, const QString &to)
{
    if (!shouldPrefetchWindow(from, to))
        return;
    Filters f;
    f.postedFrom = from;
    f.postedTo = to;
    // Staged in the search row of the active view: on the boorus it searches.
    QStringList boorus{f.booru};
    if (m_workspace) {
        const QString active = m_workspace->activeId();
        boorus = searchesMany(active) ? participants(active)
                                      : QStringList{booruOf(active, f.booru)};
    }
    for (const QString &booru : std::as_const(boorus)) {
        f.booru = booru;
        resolveWindow(f, [](bool, const Filters &, const Failure &) {});
    }
}

// ---- searching ------------------------------------------------------------------------------

void ExploreSearch::restart(const QString &viewId, const QString &query, const QVariantMap &filters)
{
    // A new search: it takes the current blacklist and keeps it (docs/features/tag-blacklist.md).
    // Switched off in this view, the blacklist stays off.
    const Filters requested = filtersFromMap(filters);
    const bool off = m_workspace && blacklistSwitchedOff(m_workspace->viewById(viewId));
    restartWith(viewId, query, filters,
                appliedMap(query, filtersOnBooru(requested, booruOf(viewId, requested.booru)),
                           currentBlacklist(), off));
}

void ExploreSearch::restore(const QString &viewId)
{
    const QVariantMap view = m_workspace ? m_workspace->viewById(viewId) : QVariantMap();
    if (view.isEmpty())
        return;
    const QString query = view.value("query").toString();
    if (viewBlacklist(view).applied)
        restartWith(viewId, query, filtersOf(view), view.value("applied").toMap());
    else
        restart(viewId, query, filtersOf(view));
}

void ExploreSearch::toggleBlacklist(const QString &viewId)
{
    if (!m_workspace)
        return;
    const QVariantMap view = m_workspace->viewById(viewId);
    if (view.isEmpty())
        return;
    restartWith(viewId, view.value("query").toString(), filtersOf(view), toggledApplied(view));
}

void ExploreSearch::restartWith(const QString &viewId, const QString &query,
                                const QVariantMap &filters, const QVariantMap &applied)
{
    ++m_requestId;
    cancelSearches();
    m_ids.clear();
    setPosts({});
    if (m_workspace) {
        if (searchesMany(viewId))
            m_workspace->clearViewPosts(viewId);
        else
            m_workspace->storePosts({});
        m_workspace->resetProgress(viewId);
    }
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
    m_exhausted = false;
    changed();
    if (m_workspace)
        m_workspace->setApplied(viewId, applied);
    load(viewId, query, filters);
}

void ExploreSearch::load(const QString &viewId, const QString &query, const QVariantMap &filters)
{
    // On the view's booru, whatever the filters say (a view never changes its booru on its own);
    // ids the filters resolved on another booru go.
    const Filters requested = filtersFromMap(filters);
    const Filters f = filtersOnBooru(requested, booruOf(viewId, requested.booru));
    m_viewId = viewId;
    updateTagMatches();
    // The view's fixed blacklist. A view with no applied search for this query (a new or
    // branched view) is searched for the first time: it takes the current list now, and keeps the
    // blacklist off if it was switched off in this view.
    ViewBlacklist blacklist;
    if (m_workspace) {
        QVariantMap view = m_workspace->viewById(viewId);
        view.insert("query", query);
        blacklist = viewBlacklist(view);
        if (!blacklist.applied) {
            blacklist.list = currentBlacklist();
            blacklist.off = blacklistSwitchedOff(view);
            blacklist.applied = true;
            m_workspace->setApplied(viewId, appliedMap(query, f, blacklist.list, blacklist.off));
        }
    }
    forgetHidden(viewId);
    if (searchesMany(viewId)) {
        loadFeed(viewId, query, f, blacklist.sent());
        return;
    }
    const int id = ++m_requestId;
    m_rateLimitTimer.stop();
    m_rateLimitRetries = 0;
    m_emptyTimer.stop();
    m_emptyPages = 0;
    m_paging = false;
    m_loading = true;
    m_total = -1;
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
    m_exhausted = false;
    m_resolvingDates = f.dated() && !f.resolved();
    m_resolvingFrom = f.dated() ? f.postedFrom : QString();
    m_resolvingTo = f.dated() ? f.postedTo : QString();
    changed();

    const QPointer<ExploreSearch> self(this);
    resolveWindow(f, [self, this, id, viewId, query, f, blacklist](
                         bool resolved, const Filters &window, const Failure &failure) {
        if (!self || id != m_requestId)
            return;
        m_resolvingDates = false;
        if (!resolved) {
            m_error = failureText(failure, f.booru, tr("Posted dates could not be resolved"));
            m_errorCode = failure.code;
            m_retryWhenUsable = failure.code == QLatin1String("BOORU_UNAVAILABLE");
            m_loading = false;
            changed();
            return;
        }
        changed();
        Filters full = f;
        if (window.fromId)
            full.fromId = window.fromId;
        if (window.toId)
            full.toId = window.toId;
        if (f.dated() && (window.fromId || window.toId) && m_workspace)
            m_workspace->setApplied(viewId, appliedMap(query, full, blacklist.list, blacklist.off));
        const QString tags = upstreamQuery(query, full);
        if (m_workspace) {
            m_workspace->rememberResultTags(viewId, tags);
            m_workspace->rememberResultPage(viewId, 0);
            m_workspace->rememberResultsFilled(viewId, false);
        }
        fetchPage(tags, 0, full, blacklist.sent(),
                  [this, id, viewId, query, tags, full, blacklist](
                      bool ok, const QVariantList &list, double total, const Failure &failure,
                      int fetched) {
                      if (id != m_requestId)
                          return;
                      m_loading = false;
                      if (!ok) {
                          m_error = failureText(failure, full.booru, tr("Search failed"));
                          m_errorCode = failure.code;
                          m_retryWhenUsable = failure.code == QLatin1String("BOORU_UNAVAILABLE");
                          changed();
                          return;
                      }
                      m_rateLimitRetries = 0;
                      if (m_workspace)
                          m_workspace->rememberTotal(viewId, total);
                      // No count and no posts: the search matched nothing.
                      m_total = total > 0 ? total : list.isEmpty() ? 0 : -1;
                      countHidden(viewId, tags, full, blacklist.sent(), total);
                      // The first page is shown as delivered; later pages skip ids already here.
                      m_ids.clear();
                      for (const QVariant &post : list)
                          m_ids.insert(post.toMap().value("id").toString());
                      if (m_workspace)
                          m_workspace->storePosts(list);
                      setPosts(list);
                      // Short by the booru's page, not by what the reply check kept.
                      const bool filled = fetched < explorePageSize;
                      m_exhausted = filled;
                      if (m_workspace) {
                          m_workspace->rememberResultsFilled(viewId, filled);
                          m_workspace->rememberResultPage(viewId, filled ? 0 : 1);
                      }
                      m_settledKey = viewId + QLatin1Char(':') + query;
                      changed();
                      if (list.isEmpty() && !filled)
                          followEmptyPage();
                  });
    });
}

bool ExploreSearch::adopt(const QString &viewId)
{
    ++m_requestId;
    cancelSearches();
    m_gapTimer.stop(); // a page put off for the view shown before
    m_emptyTimer.stop();
    m_emptyPages = 0;
    m_viewId = viewId;
    m_paging = false;
    m_loading = false;
    m_resolvingDates = false;
    m_resolvingFrom.clear();
    m_resolvingTo.clear();
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
    const QVariantList stored = m_workspace ? m_workspace->postsFor(viewId) : QVariantList();
    m_ids.clear();
    for (const QVariant &post : stored)
        m_ids.insert(post.toMap().value("id").toString());
    m_posts = marked(stored);
    m_exhausted = !stored.isEmpty() && m_workspace && m_workspace->resultsFilled(viewId);
    const double known = m_workspace ? m_workspace->viewById(viewId).value("total").toDouble() : 0;
    m_total = stored.isEmpty() ? -1 : known > 0 ? known : -1;
    // With a feed still at work on the first posts, or without any, there is nothing to search
    // again.
    const MultiFeed *feed = feedOf(viewId);
    const bool fed = feed && !(stored.isEmpty() && feed->allFailed());
    // The state goes before the posts: the gallery decides about more of them as it gets them, and
    // must not go by the end or the error of the view shown before.
    if (fed) {
        showFeed();
    } else {
        changed();
        emit booruStatesChanged();
    }
    emit postsChanged();
    return fed || !stored.isEmpty();
}

void ExploreSearch::loadMore()
{
    if (m_workspace && searchesMany(m_workspace->activeId())) {
        loadMoreFeed();
        return;
    }
    const MoreDecision decision = decideMore({m_ready, m_loading, m_paging, !m_error.isEmpty(),
                                              m_exhausted, int(m_posts.size()), nowMs(),
                                              m_lastPageAt});
    if (decision == MoreDecision::Skip || !m_workspace)
        return;
    if (decision == MoreDecision::Later) {
        m_gapTimer.start();
        return;
    }
    fetchMore();
}

void ExploreSearch::keepLoading()
{
    if (m_exhausted && !m_batchError.isEmpty())
        retry();
    else
        loadMore();
}

void ExploreSearch::fetchMore()
{
    if (!m_workspace)
        return;
    const QString viewId = m_workspace->activeId();
    const QString tags = m_workspace->resultTagsFor(viewId);
    m_paging = true;
    m_rateLimitTimer.stop();
    m_batchError.clear();
    changed();
    if (!tags.isEmpty()) {
        fetchNext(tags);
        return;
    }
    // Restored posts. Their search may have run before its To day was over: that end is looked up
    // now, or posts of later days would follow.
    const QVariantMap view = m_workspace->activeViewMap();
    const Filters f = viewFilters(view);
    const QPointer<ExploreSearch> self(this);
    resolveWindow(f, [self, this, id = m_requestId, viewId, query = view.value("query").toString(),
                      f](bool resolved, const Filters &window, const Failure &failure) {
        if (!self || id != m_requestId || !m_workspace || m_workspace->activeId() != viewId)
            return;
        if (!resolved) {
            m_paging = false;
            m_lastPageAt = nowMs();
            m_batchError = failureText(failure, f.booru, tr("Could not load more results"));
            changed();
            return;
        }
        Filters full = f;
        if (window.fromId)
            full.fromId = window.fromId;
        if (window.toId)
            full.toId = window.toId;
        const QString tags = upstreamQuery(query, full);
        m_workspace->rememberResultTags(viewId, tags);
        fetchNext(tags);
    });
}

void ExploreSearch::fetchNext(const QString &tags)
{
    const int id = m_requestId;
    const QString viewId = m_workspace->activeId();
    const QVariantMap view = m_workspace->activeViewMap();
    const Filters f = viewFilters(view);
    const int page = m_workspace->resultPage(viewId, int(m_posts.size()), explorePageSize);
    const BlacklistList blacklist = viewBlacklist(view).sent();
    fetchPage(tags, page, f, blacklist,
              [this, id, viewId, page, booru = f.booru](bool ok, const QVariantList &list, double total,
                                       const Failure &failure, int fetched) {
        if (id != m_requestId)
            return;
        m_paging = false;
        m_lastPageAt = nowMs();
        if (!ok) {
            m_batchError = failureText(failure, booru, tr("Could not load more results"));
            changed();
            return;
        }
        m_rateLimitRetries = 0;
        if (m_workspace)
            m_workspace->rememberTotal(viewId, total);
        if (total > 0)
            m_total = total;
        PageMerge merge = mergePage(list, m_ids);
        // Short by the booru's page, not by what the reply check kept.
        merge.filled = fetched < explorePageSize;
        m_exhausted = merge.filled;
        if (m_workspace) {
            m_workspace->rememberResultsFilled(viewId, merge.filled);
            if (!merge.filled)
                m_workspace->rememberResultPage(viewId, page + 1);
        }
        if (!merge.fresh.isEmpty()) {
            m_emptyPages = 0;
            if (m_workspace)
                m_workspace->appendPosts(merge.fresh);
            setPosts(m_posts + merge.fresh);
        }
        changed();
        // Nothing new: every post was dropped, or uploads since pushed known ones onto this page.
        if (merge.fresh.isEmpty() && !merge.filled)
            followEmptyPage();
    });
}

void ExploreSearch::followEmptyPage()
{
    if (++m_emptyPages <= kMaxEmptyPages)
        m_emptyTimer.start();
}

QString ExploreSearch::failureText(const Failure &failure, const QString &booru,
                                   const QString &otherwise)
{
    if (failure.code != QLatin1String("RATE_LIMITED"))
        return otherwise;
    panbooru::backend::Backend *backend = m_source ? m_source->appBackend() : nullptr;
    auto *source = backend ? backend->service<panbooru::backend::SourceService>() : nullptr;
    const QString text =
        tr("%1 is rate limiting requests.").arg(source ? source->booruName(booru) : booru);
    if (m_rateLimitRetries >= kMaxRateLimitRetries || failure.retryAfterMs <= 0 ||
        failure.retryAfterMs > kMaxRateLimitWaitMs)
        return text;
    m_rateLimitedRequest = m_requestId;
    m_rateLimitTimer.start(int(failure.retryAfterMs) + 50);
    if (failure.retryAfterMs <= 60'000)
        return text + QLatin1Char(' ') + tr("Trying again in a moment.");
    const int minutes = int((failure.retryAfterMs + 59'999) / 60'000);
    return text + QLatin1Char(' ') + tr("Trying again in about %1 minutes.").arg(minutes);
}

void ExploreSearch::retryAfterRateLimit()
{
    if (m_rateLimitedRequest != m_requestId || !m_workspace || m_loading || m_paging ||
        (m_error.isEmpty() && m_batchError.isEmpty()) || m_workspace->activeId() != m_viewId)
        return; // another search or view since
    const int retries = m_rateLimitRetries + 1;
    retry();
    m_rateLimitRetries = retries; // `load` starts over
}

void ExploreSearch::boorusChanged()
{
    updateTagMatches();
    changed(); // noBooruLeft
    if (!m_retryWhenUsable || m_errorCode != QLatin1String("BOORU_UNAVAILABLE") || m_loading ||
        !m_workspace || !m_source || m_workspace->activeId() != m_viewId)
        return;
    panbooru::backend::Backend *backend = m_source->appBackend();
    auto *registry = backend ? backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    if (!registry)
        return;
    if (searchesMany(m_viewId) ? participants(m_viewId).isEmpty()
                               : !registry->usable(booruOf(m_viewId, {}), backend->safeMode()))
        return;
    m_retryWhenUsable = false; // one attempt each time the booru becomes usable
    retry();
}

void ExploreSearch::retryUnavailable()
{
    if (m_errorCode == QLatin1String("BOORU_UNAVAILABLE") && !m_loading)
        retry();
}

void ExploreSearch::retry()
{
    if (m_posts.isEmpty()) {
        if (!m_workspace)
            return;
        const QVariantMap view = m_workspace->activeViewMap();
        load(view.value("id").toString(), view.value("query").toString(),
             filtersToMap(viewFilters(view)));
    } else if (MultiFeed *feed = feedOf(m_viewId)) {
        for (const QVariant &state : feed->booruStates())
            feed->retry(state.toMap().value("id").toString()); // failed ones only
    } else {
        m_batchError.clear();
        changed();
        loadMore();
    }
}

// ---- Multi-Booru views ------------------------------------------------------------------------

bool ExploreSearch::searchesMany(const QString &viewId) const
{
    return m_workspace && viewMulti(m_workspace->viewById(viewId));
}

QStringList ExploreSearch::participants(const QString &viewId) const
{
    panbooru::backend::Backend *backend = m_source ? m_source->appBackend() : nullptr;
    const auto *registry = backend ? backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    if (!registry || !m_workspace)
        return {};
    const bool safe = backend->safeMode();
    QStringList boorus{registry->defaultBooru(safe)};
    for (const auto &entry : registry->entries())
        if (registry->usable(entry.profile.id, safe))
            boorus.append(entry.profile.id);
    boorus.removeDuplicates();
    boorus.removeAll(QString()); // no default: none is usable
    // Safe workspaces search Gelbooru alone, whatever the view leaves out elsewhere.
    if (!safe)
        for (const QString &leftOut : viewLeftOut(m_workspace->viewById(viewId)))
            boorus.removeAll(leftOut);
    return boorus;
}

bool ExploreSearch::noBooruLeft() const
{
    return m_source && m_posts.isEmpty() && !m_loading && !safeMode() && searchesMany(m_viewId) &&
           participants(m_viewId).isEmpty();
}

MultiFeed *ExploreSearch::feedOf(const QString &viewId) const
{
    return m_feeds.value(viewId).feed;
}

QVariantList ExploreSearch::booruStates() const
{
    const MultiFeed *feed = feedOf(m_viewId);
    return feed ? feed->booruStates() : QVariantList();
}

QVariantMap ExploreSearch::currentTagMatches() const
{
    using State = MultiFeed::TagUse::State;
    panbooru::backend::Backend *backend = m_source ? m_source->appBackend() : nullptr;
    const auto *registry = backend ? backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    if (!registry || !searchesMany(m_viewId))
        return {};
    const QStringList tags =
        matchableTags(m_workspace->viewById(m_viewId).value("query").toString());
    if (tags.isEmpty())
        return {};
    const MultiFeed *feed = feedOf(m_viewId);
    QStringList boorus;
    if (feed) {
        for (const QVariant &state : feed->booruStates())
            boorus.append(state.toMap().value("id").toString());
    } else {
        boorus = participants(m_viewId);
    }
    const QString defaultBooru =
        feed ? feed->defaultBooru() : registry->defaultBooru(backend->safeMode());
    const QList<panbooru::backend::BooruRegistry::Entry> entries = registry->entries();

    QVariantMap out;
    for (const QString &tag : tags) {
        QVariantList rows;
        for (const QString &id : std::as_const(boorus)) {
            MultiFeed::TagUse use;
            if (feed)
                use = feed->tagUse(id, tag);
            else if (id == defaultBooru)
                use = {State::Same, tag};
            const QString state = use.state == State::Same         ? QStringLiteral("same")
                                  : use.state == State::Translated ? QStringLiteral("translated")
                                  : use.state == State::Missing    ? QStringLiteral("missing")
                                                                   : QStringLiteral("unknown");
            QString name = id;
            QString icon;
            for (const auto &entry : entries) {
                if (entry.profile.id != id)
                    continue;
                name = entry.profile.name;
                icon = BooruIconProvider::urlFor(id, entry.iconPng);
            }
            rows.append(QVariantMap{{"booru", id},
                                    {"name", name},
                                    {"icon", icon},
                                    {"used", use.used},
                                    {"state", state},
                                    {"isDefault", id == defaultBooru}});
        }
        out.insert(tag, rows);
    }
    return out;
}

void ExploreSearch::updateTagMatches()
{
    QVariantMap next = currentTagMatches();
    if (next == m_tagMatches)
        return;
    m_tagMatches = std::move(next);
    emit tagMatchesChanged();
}

void ExploreSearch::retryBooru(const QString &booru)
{
    if (MultiFeed *feed = feedOf(m_viewId))
        feed->retry(booru);
}

void ExploreSearch::loadFeed(const QString &viewId, const QString &query, const Filters &filters,
                             const BlacklistList &blacklist)
{
    dropFeed(viewId);
    clearShown();
    m_workspace->clearViewPosts(viewId);
    if (MultiFeed *feed = startFeed(viewId, query, filters, blacklist, {})) {
        feed->start();
        showFeed();
        return;
    }
    m_error = tr("Search failed");
    m_errorCode = QStringLiteral("BOORU_UNAVAILABLE");
    m_retryWhenUsable = true;
    changed();
}

void ExploreSearch::loadMoreFeed()
{
    // Between a view switch and its `adopt` the list shown is another view's.
    if (!m_ready || m_loading || !m_error.isEmpty() || m_posts.isEmpty() ||
        m_viewId != m_workspace->activeId())
        return;
    if (MultiFeed *feed = feedOf(m_viewId)) {
        feed->more();
        return;
    }
    const QVariantMap view = m_workspace->activeViewMap();
    MultiFeed *feed = startFeed(m_viewId, view.value("query").toString(), viewFilters(view),
                                viewBlacklist(view).sent(), m_posts);
    if (feed) {
        feed->start();
        showFeed();
        return;
    }
    m_batchError = tr("Could not load more results");
    changed();
}

MultiFeed *ExploreSearch::startFeed(const QString &viewId, const QString &query,
                                    const Filters &filters, const BlacklistList &blacklist,
                                    const QVariantList &shown)
{
    MultiFeed::Config config;
    config.query = query;
    config.filters = filters;
    config.blacklist = blacklist;
    config.boorus = participants(viewId);
    config.shown = shown;
    config.resolveWindow = [this](const Filters &f, MultiFeed::WindowHandler handler) {
        resolveWindow(f, [handler = std::move(handler)](bool ok, const Filters &window,
                                                        const Failure &failure) {
            handler(ok, window, failure.code);
        });
    };
    if (config.boorus.isEmpty())
        return nullptr;
    panbooru::backend::Backend *backend = m_source->appBackend();
    config.defaultBooru = backend->service<panbooru::backend::BooruRegistry>()->defaultBooru(
        backend->safeMode());
    auto *feed = new MultiFeed(m_source, config, this);
    m_feeds.insert(viewId, {feed, m_workspace->currentId(), safeMode(),
                            m_workspace->viewById(viewId).value("query").toString()});
    connect(feed, &MultiFeed::placed, this,
            [this, viewId](const QVariantList &posts) { addFeedPosts(viewId, posts); });
    connect(feed, &MultiFeed::updated, this,
            [this, viewId](const QVariantList &posts) { updateFeedPosts(viewId, posts); });
    connect(feed, &MultiFeed::changed, this, [this, viewId] {
        if (viewId == m_viewId)
            showFeed();
    });
    return feed;
}

void ExploreSearch::addFeedPosts(const QString &viewId, const QVariantList &posts)
{
    if (!m_workspace)
        return;
    m_workspace->appendViewPosts(viewId, posts);
    if (viewId != m_viewId)
        return;
    const QVariantList fresh = mergePage(posts, m_ids).fresh;
    setPosts(m_posts + fresh);
}

void ExploreSearch::updateFeedPosts(const QString &viewId, const QVariantList &posts)
{
    if (!m_workspace)
        return;
    m_workspace->updateViewPosts(viewId, posts);
    if (viewId != m_viewId)
        return;
    QVariantList next = m_posts;
    QVariantList replaced;
    for (const QVariant &post : posts) {
        if (const int index = indexOf(post.toMap().value("id").toString()); index >= 0) {
            next.replace(index, post);
            replaced.append(post);
        }
    }
    if (replaced.isEmpty())
        return;
    setPosts(next);
    emit postsUpdated(replaced);
}

void ExploreSearch::showFeed()
{
    const MultiFeed *feed = feedOf(m_viewId);
    if (!feed)
        return;
    m_loading = !feed->firstScreenDone();
    m_paging = feed->placing() && !m_loading;
    m_exhausted = feed->ended();
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
    if (feed->allFailed()) {
        const QVariantList states = feed->booruStates();
        const QString message =
            states.size() == 1 ? feed->failureMessage() : tr("No booru answered");
        if (m_posts.isEmpty()) {
            m_error = message;
            m_errorCode = states.first().toMap().value("code").toString();
            m_retryWhenUsable = m_errorCode == QLatin1String("BOORU_UNAVAILABLE");
        } else {
            m_batchError = message;
        }
    } else if (feed->firstScreenDone()) {
        m_settledKey = m_viewId + QLatin1Char(':') + m_feeds.value(m_viewId).query;
    }
    changed();
    emit booruStatesChanged();
}

void ExploreSearch::dropFeed(const QString &viewId)
{
    MultiFeed *feed = m_feeds.take(viewId).feed;
    if (!feed)
        return;
    feed->cancel();
    feed->disconnect(this);
    feed->deleteLater(); // it may be the caller
    if (viewId != m_viewId)
        return;
    m_loading = false;
    m_paging = false;
    changed();
    emit booruStatesChanged();
}

void ExploreSearch::dropStaleFeeds()
{
    if (!m_workspace)
        return;
    for (const QString &viewId : m_feeds.keys()) {
        const Feed entry = m_feeds.value(viewId);
        const NavigationState &open = m_workspace->navigation();
        const int index = indexOfView(open, viewId);
        if (index < 0 || open.views.at(index).query != entry.query ||
            m_workspace->currentId() != entry.workspaceId || safeMode() != entry.safe)
            dropFeed(viewId);
    }
    updateTagMatches();
}

int ExploreSearch::indexOf(const QString &postId) const
{
    if (postId.isEmpty() || !m_ids.contains(postId))
        return -1;
    for (qsizetype i = 0; i < m_posts.size(); ++i) {
        if (m_posts.at(i).toMap().value("id").toString() == postId)
            return int(i);
    }
    return -1;
}

// ---- filter helpers -------------------------------------------------------------------------

QVariantMap ExploreSearch::filtersOf(const QVariantMap &view) const
{
    return filtersToMap(viewFilters(view));
}

QVariantMap ExploreSearch::defaultFilters() const
{
    return filtersToMap(defaultSearchFilters());
}

QVariantMap ExploreSearch::scopeOf(const QVariantMap &view) const
{
    return searchScope(view.value("query").toString(), viewFilters(view), viewMulti(view),
                       blacklistSwitchedOff(view));
}

QVariantMap ExploreSearch::savedPayload(const QVariantMap &view) const
{
    return savedSearchPayload(view.value("query").toString(), viewFilters(view), viewMulti(view),
                              viewLeftOut(view));
}

bool ExploreSearch::safeFilterEmpty(const QVariantMap &view, bool safeMode) const
{
    return panbooru::core::safeFilterEmpty(viewFilters(view), safeMode);
}

QString ExploreSearch::loneTag(const QString &query) const
{
    return panbooru::core::loneTag(query);
}

QVariantMap ExploreSearch::submittedFilters(const QVariantMap &requested,
                                            const QVariantMap &view) const
{
    return filtersToMap(
        panbooru::core::submittedFilters(requested, viewFilters(view), newRandomSeed()));
}

QVariantMap ExploreSearch::tagActionFilters(const QVariantMap &view, bool keep) const
{
    return filtersToMap(panbooru::core::tagActionFilters(viewFilters(view), keep));
}

// ---- tag blacklist --------------------------------------------------------------------------

QVariantMap ExploreSearch::blacklistIndicator(const QVariantMap &view) const
{
    const Filters f = viewFilters(view);
    const QString viewId = view.value("id").toString();
    QString tags =
        m_workspace && !viewId.isEmpty() ? m_workspace->resultTagsFor(viewId) : QString();
    if (tags.isEmpty())
        tags = upstreamQuery(view.value("query").toString(), f);
    const BlacklistIndicator indicator = panbooru::core::blacklistIndicator(
        viewBlacklist(view), tags, ratingRestriction(f), currentBlacklist(), safeMode());
    const int hidden = indicator.state == QLatin1String("on")
                           ? m_hidden.value(hiddenKey(viewId, f.booru, tags), -1)
                           : -1;
    return {{"state", indicator.state},
            {"leftOut", indicator.leftOut},
            {"skipped", indicator.skipped},
            {"hidden", hidden}};
}

void ExploreSearch::countHidden(const QString &viewId, const QString &tags, const Filters &filters,
                                const BlacklistList &sent, double pageTotal)
{
    const QString key = hiddenKey(viewId, filters.booru, tags);
    m_hidden.remove(key); // a new search counts again
    if (!m_source || pageTotal <= 0)
        return; // no total to compare with
    const QStringList ratings = ratingRestriction(filters);
    if (panbooru::core::searchBlacklistTerms(tags, ratings, sent, safeMode()).terms.isEmpty())
        return; // nothing was left out
    const int token = m_source->countPosts(
        tags, ratings.isEmpty() ? QVariant() : QVariant(ratings), filters.booru);
    m_counts.insert(token, {key, pageTotal});
}

void ExploreSearch::forgetHidden(const QString &viewId)
{
    const QString prefix = viewId + QLatin1Char('\n');
    bool changedAny = false;
    for (auto it = m_hidden.begin(); it != m_hidden.end();) {
        if (it.key().startsWith(prefix)) {
            it = m_hidden.erase(it);
            changedAny = true;
        } else {
            ++it;
        }
    }
    for (auto it = m_counts.begin(); it != m_counts.end();) {
        if (it->key.startsWith(prefix)) {
            if (m_source)
                m_source->cancel(it.key());
            it = m_counts.erase(it);
        } else {
            ++it;
        }
    }
    if (changedAny) {
        ++m_blacklistRevision;
        emit blacklistChanged();
    }
}

void ExploreSearch::onCountFinished(int token, bool ok, double totalWithout)
{
    const auto it = m_counts.constFind(token);
    if (it == m_counts.constEnd())
        return;
    const PendingCount pending = *it;
    m_counts.erase(it);
    if (!ok)
        return; // no number; the label just says "Blacklist on"
    m_hidden.insert(pending.key, int(qMax(0.0, totalWithout - pending.pageTotal)));
    ++m_blacklistRevision;
    emit blacklistChanged();
}

QVariantMap ExploreSearch::toggledApplied(const QVariantMap &view) const
{
    const ViewBlacklist current = viewBlacklist(view);
    const QString query = view.value("query").toString();
    // "Blacklist off" searches with the blacklist again: a new search, with the current list.
    if (current.off)
        return appliedMap(query, viewFilters(view), currentBlacklist());
    return appliedMap(query, viewFilters(view), current.list, true);
}
