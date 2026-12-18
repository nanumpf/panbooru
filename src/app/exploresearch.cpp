#include "exploresearch.h"

#include "core/posteddate.h"
#include "backend/source/booruregistry.h"
#include "core/postedwindow.h"
#include "sourcecontroller.h"
#include "workspacecontroller.h"

#include <QDateTime>
#include <QRandomGenerator>

#include <utility>

using namespace panbooru::core;

/// One shared posted-window lookup on one booru. `done` with no `result` never stays in the
/// cache.
struct ExploreSearch::WindowEntry {
    QString key;
    bool done = false;
    std::optional<SearchFilters> result; // only fromId / toId are meaningful
    QString code;                        // the backend's code when the lookup failed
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
}

ExploreSearch::~ExploreSearch()
{
    cancelSearches();
}

void ExploreSearch::setSource(SourceController *source)
{
    if (m_source == source)
        return;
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
                       const QString &, const QString &code, int fetched) {
                    onSearchFinished(token, ok, posts, total, code, fetched);
                });
        connect(m_source, &SourceController::dateBoundsFinished, this,
                &ExploreSearch::onDateBoundsFinished);
        connect(m_source, &SourceController::countFinished, this,
                &ExploreSearch::onCountFinished);
        if (panbooru::backend::Backend *backend = m_source->appBackend()) {
            m_backendConnection = connect(
                backend, &panbooru::backend::Backend::changed, this, [this](const QString &kind) {
                    if (kind == QLatin1String("safeMode"))
                        boorusChanged();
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
    if (m_workspace)
        disconnect(m_workspace, nullptr, this, nullptr);
    m_workspace = workspace;
    if (m_workspace) {
        connect(m_workspace, &WorkspaceController::viewBooruChanged, this,
                &ExploreSearch::viewBooruChanged);
        // Multi-Booru state changed: what is out was asked for the old state, as with the booru.
        connect(m_workspace, &WorkspaceController::viewMultiChanged, this,
                &ExploreSearch::viewBooruChanged);
    }
    emit workspaceChanged();
}

void ExploreSearch::viewBooruChanged(const QString &viewId)
{
    forgetHidden(viewId);
    if (viewId != m_viewId && (!m_workspace || viewId != m_workspace->activeId()))
        return;
    // Whatever is out was asked of the old booru: its replies must not land in the view.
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
    changed();
}

void ExploreSearch::setReady(bool ready)
{
    if (m_ready == ready)
        return;
    m_ready = ready;
    emit readyChanged();
}

void ExploreSearch::setPosts(const QVariantList &posts)
{
    m_posts = posts;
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
                                     const QString &code, int fetched)
{
    const auto it = m_searches.find(token);
    if (it == m_searches.end())
        return;
    const PageHandler handler = std::move(it.value());
    m_searches.erase(it);
    handler(ok, posts, total, code, fetched < 0 ? int(posts.size()) : fetched);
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
    m_emptyTimer.stop();
}

void ExploreSearch::resolveWindow(const Filters &f, WindowHandler handler)
{
    if (!f.dated()) {
        handler(true, Filters{}, QString());
        return;
    }
    if (f.resolved()) {
        Filters window;
        window.fromId = f.fromId;
        window.toId = f.toId;
        handler(true, window, QString());
        return;
    }
    const QString key = windowKey(f);
    std::shared_ptr<WindowEntry> entry = m_windows.value(key);
    if (!entry && m_source) {
        entry = std::make_shared<WindowEntry>();
        entry->key = key;
        m_windows.insert(key, entry);
        m_bounds.insert(m_source->dateBounds(f.postedFrom, f.postedTo, f.booru), entry);
    }
    if (!entry) {
        handler(false, Filters{}, QString());
        return;
    }
    if (entry->done)
        handler(entry->result.has_value(), entry->result.value_or(Filters{}), entry->code);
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
        entry->code = code;
        if (m_windows.value(entry->key) == entry)
            m_windows.remove(entry->key);
    }
    const QList<WindowHandler> waiters = std::exchange(entry->waiters, {});
    for (const WindowHandler &waiter : waiters)
        waiter(entry->result.has_value(), entry->result.value_or(Filters{}), entry->code);
}

void ExploreSearch::stageDates(const QString &from, const QString &to)
{
    if (!shouldPrefetchWindow(from, to))
        return;
    Filters f;
    f.postedFrom = from;
    f.postedTo = to;
    // Staged in the search row of the active view: on its booru.
    if (m_workspace)
        f.booru = viewBooru(m_workspace->activeViewMap());
    resolveWindow(f, [](bool, const Filters &, const QString &) {});
}

// ---- searching ------------------------------------------------------------------------------

void ExploreSearch::restart(const QString &viewId, const QString &query, const QVariantMap &filters)
{
    // A new search: it takes the current blacklist and keeps it (docs/features/tag-blacklist.md).
    const Filters requested = filtersFromMap(filters);
    restartWith(viewId, query, filters,
                appliedMap(query, filtersOnBooru(requested, booruOf(viewId, requested.booru)),
                           currentBlacklist()));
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
    // The view's fixed blacklist. A view with no applied search for this query (a new or
    // branched view) is searched for the first time: it takes the current list now.
    ViewBlacklist blacklist;
    if (m_workspace) {
        QVariantMap view = m_workspace->viewById(viewId);
        view.insert("query", query);
        blacklist = viewBlacklist(view);
        if (!blacklist.applied) {
            blacklist.list = currentBlacklist();
            blacklist.applied = true;
            m_workspace->setApplied(viewId, appliedMap(query, f, blacklist.list));
        }
    }
    forgetHidden(viewId);
    const int id = ++m_requestId;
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
                         bool resolved, const Filters &window, const QString &code) {
        if (!self || id != m_requestId)
            return;
        m_resolvingDates = false;
        if (!resolved) {
            m_error = tr("Posted dates could not be resolved");
            m_errorCode = code;
            m_retryWhenUsable = code == QLatin1String("BOORU_UNAVAILABLE");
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
        if (f.dated() && window.resolved() && m_workspace)
            m_workspace->setApplied(viewId, appliedMap(query, full, blacklist.list, blacklist.off));
        const QString tags = upstreamQuery(query, full);
        if (m_workspace) {
            m_workspace->rememberResultTags(viewId, tags);
            m_workspace->rememberResultPage(viewId, 0);
            m_workspace->rememberResultsFilled(viewId, false);
        }
        fetchPage(tags, 0, full, blacklist.sent(),
                  [this, id, viewId, query, tags, full, blacklist](
                      bool ok, const QVariantList &list, double total, const QString &code,
                      int fetched) {
                      if (id != m_requestId)
                          return;
                      m_loading = false;
                      if (!ok) {
                          m_error = tr("Search failed");
                          m_errorCode = code;
                          m_retryWhenUsable = code == QLatin1String("BOORU_UNAVAILABLE");
                          changed();
                          return;
                      }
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
    m_emptyTimer.stop();
    m_emptyPages = 0;
    m_viewId = viewId;
    m_paging = false;
    m_loading = false;
    m_error.clear();
    m_errorCode.clear();
    m_batchError.clear();
    const QVariantList stored = m_workspace ? m_workspace->postsFor(viewId) : QVariantList();
    m_ids.clear();
    for (const QVariant &post : stored)
        m_ids.insert(post.toMap().value("id").toString());
    setPosts(stored);
    m_exhausted = !stored.isEmpty() && m_workspace && m_workspace->resultsFilled(viewId);
    const double known = m_workspace ? m_workspace->viewById(viewId).value("total").toDouble() : 0;
    m_total = stored.isEmpty() ? -1 : known > 0 ? known : -1;
    changed();
    return !stored.isEmpty();
}

void ExploreSearch::loadMore()
{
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

void ExploreSearch::fetchMore()
{
    if (!m_workspace)
        return;
    const int id = m_requestId;
    const QString viewId = m_workspace->activeId();
    const QVariantMap view = m_workspace->activeViewMap();
    const Filters f = viewFilters(view);
    const int page = m_workspace->resultPage(viewId, int(m_posts.size()), explorePageSize);
    QString tags = m_workspace->resultTagsFor(viewId);
    if (tags.isEmpty())
        tags = upstreamQuery(view.value("query").toString(), f);
    m_paging = true;
    m_batchError.clear();
    changed();
    const BlacklistList blacklist = viewBlacklist(view).sent();
    fetchPage(tags, page, f, blacklist,
              [this, id, viewId, page](bool ok, const QVariantList &list, double total,
                                       const QString &, int fetched) {
        if (id != m_requestId)
            return;
        m_paging = false;
        m_lastPageAt = nowMs();
        if (!ok) {
            m_batchError = tr("Could not load more results");
            changed();
            return;
        }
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
        if (list.isEmpty() && !merge.filled)
            followEmptyPage();
    });
}

void ExploreSearch::followEmptyPage()
{
    if (++m_emptyPages <= kMaxEmptyPages)
        m_emptyTimer.start();
}

void ExploreSearch::boorusChanged()
{
    if (!m_retryWhenUsable || m_errorCode != QLatin1String("BOORU_UNAVAILABLE") || m_loading ||
        !m_workspace || !m_source || m_workspace->activeId() != m_viewId)
        return;
    panbooru::backend::Backend *backend = m_source->appBackend();
    auto *registry = backend ? backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    if (!registry || !registry->usable(booruOf(m_viewId, {}), backend->safeMode()))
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
    } else {
        m_batchError.clear();
        changed();
        loadMore();
    }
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
    return searchScope(view.value("query").toString(), viewFilters(view));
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
    // Same range as Math.floor(Math.random() * 10001).
    const double seed = double(QRandomGenerator::global()->bounded(10001));
    return filtersToMap(panbooru::core::submittedFilters(requested, viewFilters(view), seed));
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
