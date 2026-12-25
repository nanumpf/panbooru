#pragma once

#include "backend/workspaces/workspaceservice.h"

#include <QAbstractListModel>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>
#include <optional>

#include "core/navigation.h"
#include "core/workspace.h"
#include "backend/backend.h"

/// Sidebar model of the open views (see `WorkspaceController::views`).
class WorkspaceViewsModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        QueryRole,
        TitleRole,
        SortRole,
        ActiveRole,
        ModeRole,
        PostIdRole,
        TotalRole,
        FurthestRole,
        PostCountRole,
        ProgressPercentRole,
        ProgressKnownRole,
        ProgressTitleRole,
        ScrollRole,
        BooruRole,
        MultiRole,
    };
    explicit WorkspaceViewsModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Make the model match `state`: dataChanged when only contents changed, a reset otherwise.
    void sync(const panbooru::core::NavigationState &state);

private:
    panbooru::core::NavigationState m_state;
};

/// The `Workspace` QML singleton: exploration state plus the server lease protocol. It replaces
/// `explore.svelte.ts` and `workspace-session.svelte.ts` of the web client.
///
/// A *workspace* is a named set of open searches ("views"), temporary albums and recently closed
/// views, stored on the server (`/api/workspaces`). One client holds a workspace at a time (a
/// opened in the backend (one process owns the library); every change is written back as a
/// checkpoint, debounced 750 ms, and flushed synchronously on quit.
///
/// ## Phases
/// `phase` is "booting" (before `start()` finishes), "picker" (choose, create, rename, delete a
/// workspace; `pickerNotice` says why, `error` the last failure) or "ready" (a workspace is held;
/// the views below are live). Call `Workspace.start()` once when the shell is up; it reopens the
/// last workspace of this installation, otherwise shows the picker.
///
/// ## Properties (read-only unless noted)
/// - `phase`: "booting" | "picker" | "ready"
/// - `workspaces`: list of `{id, name, safeMode, updatedAt, lastAccessedAt}`
/// - `currentId`, `currentName`: the open workspace ("" when none)
/// - `safeMode`: the open workspace is a safe workspace (docs/SAFE-MODE-PLAN.md); false when none.
///   Fixed when the workspace is created, never writable. While true, the post lists below also
///   drop every post whose `rating` isn't General (a backstop; the backend already filters)
/// - `pickerNotice`: why the picker shows (for example after the open workspace disappeared)
/// - `error`: last failed picker action; `saveFailed`: checkpoint too large to store (`notice` says
///   so once, when it starts); `busy`
/// - `views`: QAbstractListModel for the sidebar, one row per open view, in sidebar order.
///   Roles: `id, query, title, sort, active, mode ("gallery"|"viewer"), postId, total, furthest,
///   postCount, progressPercent (-1 = none), progressKnown, progressTitle, scroll, booru, multi`
/// - `activeId`, `activeView`: the active view as a map `{id, query, sort, mode, postId, scroll,
///   scrollAnchor: {id, offset}|null, furthest, total, lastViewedId, postCount, position,
///   applied|null, booru, multi, leftOut[]}`
///   (no posts; use `postsFor`). `position` is the 1-based viewer position, 0 in the gallery.
/// - `viewCount`, `canGoBack`, `canGoForward`, `historyLength` (steps remembered), `backLength`, `closedCount`
///
/// ## Booru
/// Each view searches one booru (`booru`, a core::PostKey::booru id; "gelbooru" for views from
/// before boorus), kept on the view apart from its applied search and never changed on its own:
/// a view whose booru is off or gone keeps it, and its searches answer BOORU_UNAVAILABLE. New
/// views take the default booru of the held workspace (BooruRegistry::defaultBooru), views opened
/// from a view (`branchTag`) that view's, restored and reopened views their own.
/// `setViewBooru(viewId, booru)` moves a view to another booru: query, filters and posted days
/// stay; the post ids of the old booru (resolved posted days, posts, viewer post, scroll anchor,
/// progress, result paging) go. It starts no search; the caller does.
///
/// ## Multi-Booru
/// A view also remembers whether it searches every usable booru at once (`multi`, off for new
/// views and for views from before it) and the boorus left out of that search (`leftOut`, booru
/// ids; kept while `multi` is off). Views opened from a view (`branchTag`) copy both.
/// `setViewMulti(viewId, multi)` and `setViewLeftOut(viewId, boorus)` change them like
/// `setViewBooru`: query, filters and posted days stay, posts and what depends on them go, no
/// search starts. `viewMultiChanged(viewId)` follows either, and `postsChanged` too.
///
/// ## Navigation (all return nothing unless noted; every change is checkpointed)
/// - `startSearch()`: new blank active view (front of the list), `newView(query, background,
///   booru)` returns its id (`booru` empty: the default booru); a background view opens after the
///   active one without activating it
/// - `openSavedSearch(exploration)`: a new active view with a saved search (`data.exploration` of
///   `SavedSearchesController::open`), set up as a newly submitted search: the current blacklist,
///   and a fresh seed for Random. Returns its id; starts no search
/// - `chooseView(id)`, `removeView(id)` (pushes it on the closed stack), `reopenClosed()` returns
///   `{kind: "view"|"album"|"none", id}`; reopened views come back active, an album entry is only
///   reported (emit `closedAlbumReopened`) so the albums page can reopen it on the server.
///   `moveView(id, to)` moves a view to sidebar row `to` (clamped); the model moves the row
///   rather than resetting, so a delegate being dragged survives
/// - `replaceTag(tag)`, `appendTag(tag)`: change the active view's query, history entry added;
///   `back()`, `forward()` bring the earlier query back with its filters, order and blacklist
///   (the booru and Multi-Booru state stay) and count `searchesRestored` up when that changed the
///   search; the caller searches it. `branchTag(tag)` opens a background view and returns its id (empty
///   when nothing was created) on the active view's booru. A new search resets mode, post, scroll
///   and result paging
/// - `showPost(postId)`, `hideViewer()`
/// - `setApplied(viewId, appliedMap)`: record the filters a search ran with
///   (`{query, rating[], media[], sort, seed?, postedFrom?, postedTo?, fromId?, toId?}`)
/// - Progress: `setProgressTracking(viewId, on)` (the frontier only advances while on: the page
///   turns it on while an album is armed for the view), `markProgress(viewId, pos)`, `setProgress(viewId, pos)`, `undoProgress(viewId, to)`,
///   `rememberTotal(viewId, total)`, `resetProgress(viewId)`, `progressFor(viewId)` returns
///   `{furthest, total, known, percent, count, totalText, left, leftText, title}` or an empty map. Moves of 24 or
///   more positions emit `progressMoved(viewId, from, to)` so the UI can offer Undo
/// - `rememberGalleryScroll(scroll, anchorId, anchorOffset)` for the active view,
///   `rememberViewScroll(viewId, ...)` for any (nothing when it is closed)
///
/// ## Posts (kept per view; maps with the fields of the web client's ExplorationPost:
/// `id, remoteId?, addedAt?, width, height, tags[], mediaRef, rating?, score?, fileSize?,
/// postedAt?, kind?, mediaType?`)
/// - `postsFor(viewId)`, `postCount(viewId)`, `postAt(viewId, index)`
/// - `storePosts(posts)` replaces the active view's posts; `storeViewPosts(viewId, posts)` fills a
///   view that is still empty; `appendPosts(posts)` adds unseen ids to the active view;
///   `rememberPostFileSize(postId, bytes)`
/// - For a Multi-Booru feed, which belongs to one view whichever is active (C++ only):
///   `appendViewPosts(viewId, posts)`, `updateViewPosts(viewId, posts)` (replaces the stored post
///   with the same id in place; unknown ids are ignored), `clearViewPosts(viewId)`
/// - Result paging, session only: `resultPage(viewId, loadedCount, pageSize)`,
///   `rememberResultPage`, `resultsFilled`, `rememberResultsFilled`, `resultTagsFor`,
///   `rememberResultTags`
///
/// ## Temporary albums
/// `temporaryAlbumFor(id)` returns the saved `{id, query, sort, scroll, scrollAnchor, postId,
/// mode}` or an empty map; `rememberTemporaryAlbum(map)`, `retainTemporaryAlbums(ids)`,
/// `closeTemporaryAlbum(id)` (moves its saved state to the closed stack).
///
/// ## Workspace management (picker)
/// `start()`, `showPicker()`, `refreshWorkspaces()`, `openWorkspace(id)`,
/// `createWorkspace(name, safeMode = true)` (safe mode is chosen here only), `renameWorkspace(id,
/// name)` (name only), `deleteWorkspace(id)`,
/// `switchWorkspace()` (flush, close, back to the picker), `flushCheckpoint()`,
/// `defaultWorkspaceName()`.
///
/// ## Signals
/// `phaseChanged`, `workspacesChanged`, `viewsChanged` (any open-view change), `activeViewChanged`
/// (the active view's map changed), `postsChanged(viewId)`, `viewBooruChanged(viewId)`,
/// `notice(message)` (transient text for a toast), `progressMoved`, `closedAlbumReopened(albumId)`,
/// `workspaceEntered`, `workspaceLeft`.
class WorkspaceController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Workspace)
    QML_SINGLETON

    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(QVariantList workspaces READ workspaces NOTIFY workspacesChanged)
    Q_PROPERTY(QString currentId READ currentId NOTIFY workspaceChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY workspaceChanged)
    Q_PROPERTY(bool safeMode READ safeMode NOTIFY workspaceChanged)
    Q_PROPERTY(QString pickerNotice READ pickerNotice NOTIFY pickerChanged)
    Q_PROPERTY(QString error READ error NOTIFY pickerChanged)
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY saveFailedChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QAbstractItemModel *views READ views CONSTANT)
    Q_PROPERTY(QString activeId READ activeId NOTIFY activeViewChanged)
    Q_PROPERTY(QVariantMap activeView READ activeViewMap NOTIFY activeViewChanged)
    /// Counts the back() and forward() steps that changed the active view's search.
    Q_PROPERTY(int searchesRestored READ searchesRestored NOTIFY activeViewChanged)
    Q_PROPERTY(int viewCount READ viewCount NOTIFY viewsChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY reachChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY reachChanged)
    /// `historyLength` without the newest steps that lead nowhere (their view is closed).
    Q_PROPERTY(int backLength READ backLength NOTIFY reachChanged)
    /// How many of the next forward steps lead nowhere; forward() passes over them.
    Q_PROPERTY(int forwardSkipped READ forwardSkipped NOTIFY reachChanged)
    Q_PROPERTY(int historyLength READ historyLength NOTIFY historyChanged)
    Q_PROPERTY(int closedCount READ closedCount NOTIFY closedChanged)

public:
    explicit WorkspaceController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    ~WorkspaceController() override;

    static WorkspaceController *create(QQmlEngine *engine, QJSEngine *);

    static constexpr int kRetryMs = 15'000; ///< after a failed checkpoint write
    static constexpr int kCheckpointDebounceMs = 750;
    static constexpr int kProgressJump = 24;

    QString phase() const { return m_phase; }
    QVariantList workspaces() const { return m_workspaces; }
    QString currentId() const { return m_currentId; }
    QString currentName() const { return m_currentName; }
    bool safeMode() const { return m_safeMode; }
    QString pickerNotice() const { return m_notice; }
    QString error() const { return m_error; }
    bool saveFailed() const { return m_saveFailed; }
    bool busy() const { return m_busy; }
    QAbstractItemModel *views() { return &m_model; }
    QString activeId() const { return m_nav.activeId; }
    QVariantMap activeViewMap() const { return m_activeMap; }
    int searchesRestored() const { return m_searchesRestored; }
    int viewCount() const { return int(m_nav.views.size()); }
    bool canGoBack() const { return m_backLength > 0; }
    bool canGoForward() const { return m_forwardLength > 0; }
    int backLength() const { return m_backLength; }
    int forwardSkipped() const { return m_forwardSkipped; }
    int historyLength() const { return int(m_nav.past.size()); }
    int closedCount() const;

    // --- workspace management ---
    Q_INVOKABLE void start();
    Q_INVOKABLE void showPicker(const QString &notice = {});
    Q_INVOKABLE void refreshWorkspaces();
    Q_INVOKABLE void openWorkspace(const QString &id);
    Q_INVOKABLE void createWorkspace(const QString &name, bool safeMode = true);
    Q_INVOKABLE void renameWorkspace(const QString &id, const QString &name);
    Q_INVOKABLE void deleteWorkspace(const QString &id);
    Q_INVOKABLE void switchWorkspace();
    Q_INVOKABLE void flushCheckpoint();
    Q_INVOKABLE QString defaultWorkspaceName() const;

    // --- navigation ---
    Q_INVOKABLE void startSearch();
    Q_INVOKABLE QString newView(const QString &query, bool background = false,
                                const QString &booru = {});
    Q_INVOKABLE QString openSavedSearch(const QVariantMap &exploration);
    /// Gives view `to` the filters, order, posted days and blacklist switch of `from`, whose query
    /// it has; it is searched as a new search, with the current blacklist.
    Q_INVOKABLE void copySearch(const QString &from, const QString &to);
    /// A new view searching for one post (`id:<id>`) on its booru; `postKey` is a
    /// core::PostKey text (`123`, `rule34.xxx:123`). Returns the view id, "" for an empty key.
    Q_INVOKABLE QString newPostView(const QString &postKey, bool background = false);
    Q_INVOKABLE void chooseView(const QString &id);
    Q_INVOKABLE void removeView(const QString &id);
    Q_INVOKABLE void moveView(const QString &id, int to);
    Q_INVOKABLE QVariantMap reopenClosed();
    Q_INVOKABLE void replaceTag(const QString &tag);
    Q_INVOKABLE void appendTag(const QString &tag);
    Q_INVOKABLE QString branchTag(const QString &tag);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    /// Forgets the next `count` forward steps (at most `forwardSkipped`), which lead nowhere.
    Q_INVOKABLE void dropForward(int count);
    Q_INVOKABLE void showPost(const QString &postId);
    Q_INVOKABLE void hideViewer();
    Q_INVOKABLE void setApplied(const QString &viewId, const QVariantMap &applied);
    Q_INVOKABLE void setViewBooru(const QString &viewId, const QString &booru);
    Q_INVOKABLE void setViewMulti(const QString &viewId, bool multi);
    /// Unknown text is dropped; the rest is normalized (panbooru::core::normalizedBoorus).
    Q_INVOKABLE void setViewLeftOut(const QString &viewId, const QStringList &boorus);
    Q_INVOKABLE QVariantMap viewById(const QString &id) const;

    // --- progress and scroll ---
    Q_INVOKABLE void setProgressTracking(const QString &viewId, bool on);
    Q_INVOKABLE void markProgress(const QString &viewId, int position);
    Q_INVOKABLE void setProgress(const QString &viewId, int position);
    Q_INVOKABLE void undoProgress(const QString &viewId, int to);
    Q_INVOKABLE void rememberTotal(const QString &viewId, double total);
    Q_INVOKABLE void resetProgress(const QString &viewId);
    Q_INVOKABLE QVariantMap progressFor(const QString &viewId) const;
    Q_INVOKABLE void rememberViewScroll(const QString &viewId, double scroll,
                                        const QString &anchorId = {}, double anchorOffset = 0);
    Q_INVOKABLE void rememberGalleryScroll(double scroll, const QString &anchorId = {},
                                           double anchorOffset = 0);

    // --- posts ---
    Q_INVOKABLE QVariantList postsFor(const QString &viewId) const;
    Q_INVOKABLE int postCount(const QString &viewId) const;
    Q_INVOKABLE QVariantMap postAt(const QString &viewId, int index) const;
    Q_INVOKABLE void storePosts(const QVariantList &posts);
    Q_INVOKABLE void storeViewPosts(const QString &viewId, const QVariantList &posts);
    Q_INVOKABLE void appendPosts(const QVariantList &posts);
    void appendViewPosts(const QString &viewId, const QVariantList &posts);
    void updateViewPosts(const QString &viewId, const QVariantList &posts);
    void clearViewPosts(const QString &viewId);
    Q_INVOKABLE void rememberPostFileSize(const QString &postId, double fileSize);
    Q_INVOKABLE int resultPage(const QString &viewId, int loadedCount, int pageSize) const;
    Q_INVOKABLE void rememberResultPage(const QString &viewId, int page);
    Q_INVOKABLE bool resultsFilled(const QString &viewId) const;
    Q_INVOKABLE void rememberResultsFilled(const QString &viewId, bool filled);
    Q_INVOKABLE QString resultTagsFor(const QString &viewId) const;
    Q_INVOKABLE void rememberResultTags(const QString &viewId, const QString &tags);

    // --- temporary albums ---
    Q_INVOKABLE QVariantMap temporaryAlbumFor(const QString &id) const;
    Q_INVOKABLE void rememberTemporaryAlbum(const QVariantMap &album);
    Q_INVOKABLE void retainTemporaryAlbums(const QStringList &ids);
    Q_INVOKABLE void closeTemporaryAlbum(const QString &id);

    // --- C++ access (tests, other controllers) ---
    const panbooru::core::NavigationState &navigation() const { return m_nav; }
    /// Writes the pending checkpoint synchronously and closes the workspace. Called from
    /// `aboutToQuit`; safe to call twice.
    void closeForQuit();

signals:
    void phaseChanged();
    void workspacesChanged();
    void workspaceChanged();
    void pickerChanged();
    void saveFailedChanged();
    void busyChanged();
    void viewsChanged();
    void activeViewChanged();
    /// Only when the history itself changed (a new query, back, forward, another workspace).
    void historyChanged();
    /// How far back() and forward() can go changed, also by closing or choosing a view.
    void reachChanged();
    void closedChanged();
    void postsChanged(const QString &viewId);
    /// `removeView` is about to close the view: the last chance to store something in it.
    void viewClosing(const QString &viewId);
    /// `setViewBooru` moved the view to another booru.
    void viewBooruChanged(const QString &viewId);
    /// `setViewMulti` or `setViewLeftOut` changed something.
    void viewMultiChanged(const QString &viewId);
    void notice(const QString &message);
    void progressMoved(const QString &viewId, int from, int to);
    void closedAlbumReopened(const QString &albumId);
    void workspaceEntered();
    void workspaceLeft();

private:
    using Reply = panbooru::backend::Result;
    using ReplyHandler = std::function<void(const Reply &)>;

    // session
    panbooru::backend::WorkspaceService *service() const;
    /// `handler` runs on this object's thread, not at all once it is gone.
    panbooru::backend::Reply on(ReplyHandler handler);
    void setPhase(const QString &phase);
    void setSaveFailed(bool failed);
    void setBusy(bool busy);
    void setError(const QString &error);
    void setNotice(const QString &notice);
    void fetchWorkspaces(std::function<void()> done);
    void open(const QString &id, std::function<void(bool)> done);
    void enter(const QJsonObject &workspace);
    void releaseHold();
    void lose();
    void scheduleWrite(int delayMs = kCheckpointDebounceMs);
    void send(std::function<void()> done = {});
    void finishWaiters();
    void touch();
    void patchMemory(const QJsonObject &patch);
    /// Brings `m_memory`'s views up to date with `m_nav` (they are patched in lazily: building and
    /// sanitizing every view's posts takes too long to do on each navigation change).
    void syncMemory();
    /// Sends a checkpoint built and checked off the GUI thread (`send`), for `updatedAt`.
    void store(const QString &text, qint64 updatedAt, quint64 epoch);
    void written(const panbooru::backend::Result &reply, qint64 updatedAt, quint64 epoch);
    void rememberLast(const QString &id);
    QString lastWorkspace() const;

    // state
    void apply(const panbooru::core::NavigationState &next);
    /// `apply` for back() and forward().
    void applyRestored(const panbooru::core::NavigationState &next);
    /// Changes the Multi-Booru state of a view: drops its posts and result paging, checkpoints,
    /// announces `viewMultiChanged` and `postsChanged`.
    void changeMultiState(const QString &viewId,
                          const std::function<void(panbooru::core::ExplorationView &)> &change);
    /// Forgets the session-only result paging of a view and a held-back page of it.
    void forgetResults(const QString &viewId);
    /// The booru new views take: the registry's default for this workspace, else Gelbooru. As
    /// stored on a view (empty for Gelbooru).
    QString defaultBooru() const;
    /// Puts the views of `m_nav` that `before` lacks (blank views made by core navigation) on
    /// the default booru.
    void placeNewViews(const QStringList &before);
    void rememberHashes(const QList<panbooru::core::CheckpointView> &views);
    void showWorkspace(const std::optional<panbooru::core::WorkspaceCheckpoint> &checkpoint);
    void persist();
    void trackProgress();
    /// `newHistory`: announce the history even when it looks the same (another workspace).
    void emitState(bool newHistory = false);
    void pushClosed(const panbooru::core::ClosedCheckpoint &entry);
    QVariantMap viewMap(const panbooru::core::ExplorationView &view) const;
    void updateView(const QString &viewId,
                    const std::function<void(panbooru::core::ExplorationView &)> &change);
    static QJsonObject postToJson(const QVariant &post);
    /// False when safe mode is on and the post's rating isn't General.
    bool visible(const QJsonObject &post) const;
    QJsonArray visiblePosts(const QJsonArray &posts) const;

    panbooru::backend::Backend *m_backend;
    WorkspaceViewsModel m_model;
    panbooru::core::NavigationState m_nav = panbooru::core::createNavigation();
    QVariantMap m_activeMap;
    int m_searchesRestored = 0;
    int m_backLength = 0;
    int m_forwardSkipped = 0;
    int m_forwardLength = 0;
    /// The history `historyChanged` last announced.
    QList<panbooru::core::HistoryEntry> m_announcedPast;
    QList<panbooru::core::HistoryEntry> m_announcedFuture;

    QString m_phase = QStringLiteral("booting");
    QVariantList m_workspaces;
    QString m_currentId;
    QString m_currentName;
    bool m_safeMode = false;
    QString m_notice;
    QString m_error;
    bool m_saveFailed = false;
    bool m_busy = false;
    bool m_started = false;

    std::optional<panbooru::core::WorkspaceCheckpoint> m_memory;
    bool m_viewsStale = false; ///< m_nav.views has changes that m_memory's views lack
    quint64 m_viewsRev = 0;    ///< bumps on every change to m_nav that m_memory must follow
    quint64 m_memoryRev = 0;   ///< bumps on every direct change to m_memory
    qint64 m_seenAt = 0;
    qint64 m_dirtyAt = 0;
    qint64 m_writtenAt = 0;
    bool m_holding = false;
    bool m_writing = false;
    bool m_flushAgain = false;
    bool m_applyingShared = false;
    quint64 m_epoch = 0; ///< bumps on every enter/close so late replies are ignored
    QTimer m_writeTimer;
    bool m_closedForQuit = false;
    QList<std::function<void()>> m_waiters;

    struct HeldBack {
        QString viewId;
        qint64 position = 0;
    };
    std::optional<HeldBack> m_heldBack;
    /// Views whose frontier advances: those with an armed album (set from QML).
    QSet<QString> m_tracking;
    QHash<QString, int> m_resultPages;
    QSet<QString> m_filledResults;
    QHash<QString, QString> m_resultTags;
};
