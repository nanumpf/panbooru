#include "workspacecontroller.h"

#include "appcontext.h"

#include "apibridge.h"
#include "backend/source/booruregistry.h"
#include "backendaccess.h"
#include "core/exploresearch.h"
#include "core/numberformat.h"
#include "core/postkey.h"
#include "core/progress.h"
#include "core/safemode.h"

#include <QCoreApplication>
#include <algorithm>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>

using namespace panbooru::core;

namespace
{


const QString kGoneNotice = QStringLiteral("That workspace no longer exists.");

QStringList viewIds(const NavigationState &state)
{
    QStringList ids;
    for (const ExplorationView &view : state.views)
        ids.append(view.id);
    return ids;
}

/// What a sidebar row shows. Comparing this instead of whole views keeps scroll updates cheap.
struct RowSignature {
    QString query;
    QString sort;
    ViewMode mode;
    std::optional<QString> postId;
    std::optional<qint64> total;
    std::optional<qint64> furthest;
    qsizetype postCount;
    bool active;
    QString booru;
    bool multi;
    bool operator==(const RowSignature &) const = default;
};

RowSignature signatureOf(const ExplorationView &view, const QString &activeId)
{
    return {view.query,        view.applied ? view.applied->sort : QStringLiteral("Newest"),
            view.mode,         view.postId,
            view.total,        view.furthest,
            view.posts.size(), view.id == activeId,
            view.booru,        view.multi};
}

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

} // namespace

// --- WorkspaceViewsModel ----------------------------------------------------------------------

int WorkspaceViewsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_state.views.size());
}

QHash<int, QByteArray> WorkspaceViewsModel::roleNames() const
{
    return {{IdRole, "id"},
            {QueryRole, "query"},
            {TitleRole, "title"},
            {SortRole, "sort"},
            {ActiveRole, "active"},
            {ModeRole, "mode"},
            {PostIdRole, "postId"},
            {TotalRole, "total"},
            {FurthestRole, "furthest"},
            {PostCountRole, "postCount"},
            {ProgressPercentRole, "progressPercent"},
            {ProgressKnownRole, "progressKnown"},
            {ProgressTitleRole, "progressTitle"},
            {ScrollRole, "scroll"},
            {BooruRole, "booru"},
            {MultiRole, "multi"}};
}

QVariant WorkspaceViewsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_state.views.size())
        return {};
    const ExplorationView &view = m_state.views.at(index.row());
    switch (role) {
    case IdRole:
        return view.id;
    case QueryRole:
        return view.query;
    case TitleRole:
        return view.query.trimmed().isEmpty() ? QStringLiteral("New search") : view.query.trimmed();
    case SortRole:
        return view.applied ? view.applied->sort : QStringLiteral("Newest");
    case ActiveRole:
        return view.id == m_state.activeId;
    case ModeRole:
        return viewModeName(view.mode);
    case PostIdRole:
        return view.postId ? QVariant(*view.postId) : QVariant(QString());
    case TotalRole:
        return view.total ? QVariant(double(*view.total)) : QVariant(0);
    case FurthestRole:
        return view.furthest ? QVariant(double(*view.furthest)) : QVariant(0);
    case PostCountRole:
        return int(view.posts.size());
    case ProgressPercentRole: {
        const auto progress = progressOf(view);
        return progress ? progress->percent : -1;
    }
    case ProgressKnownRole: {
        const auto progress = progressOf(view);
        return progress && progress->known;
    }
    case ProgressTitleRole: {
        const auto progress = progressOf(view);
        if (!progress)
            return QString();
        // Not the ported `title`: the UI never shows its "·" separator.
        const ProgressText text = progressText(*progress);
        return text.hasTotal ? QStringLiteral("%1 of %2 viewed (%3%)")
                                   .arg(text.count, text.total)
                                   .arg(progress->percent)
                             : text.title;
    }
    case ScrollRole:
        return view.scroll;
    case BooruRole:
        return booruOrGelbooru(view.booru);
    case MultiRole:
        return view.multi;
    }
    return {};
}

/// The row that moved when `to` is `from` with exactly one id relocated: `{source, destination}`
/// in beginMoveRows terms, or nothing.
static std::optional<std::pair<int, int>> singleMove(const QStringList &from, const QStringList &to)
{
    if (from.size() != to.size() || from == to)
        return std::nullopt;
    int first = 0;
    while (from.at(first) == to.at(first))
        ++first;
    int last = int(from.size()) - 1;
    while (from.at(last) == to.at(last))
        --last;
    // Moved down: from[first] now sits at `last`.
    if (to.at(last) == from.at(first) && from.mid(first + 1, last - first) == to.mid(first, last - first))
        return std::pair{first, last + 1};
    // Moved up: from[last] now sits at `first`.
    if (to.at(first) == from.at(last) && from.mid(first, last - first) == to.mid(first + 1, last - first))
        return std::pair{last, first};
    return std::nullopt;
}

/// The row where `longer` has the one id that `shorter` lacks, when they otherwise agree in
/// order: an insertion (or, swapped, a removal) of a single row.
static std::optional<int> singleExtra(const QStringList &shorter, const QStringList &longer)
{
    if (longer.size() != shorter.size() + 1)
        return std::nullopt;
    int row = 0;
    while (row < shorter.size() && shorter.at(row) == longer.at(row))
        ++row;
    if (shorter.mid(row) != longer.mid(row + 1))
        return std::nullopt;
    return row;
}

void WorkspaceViewsModel::sync(const NavigationState &state)
{
    const QStringList oldIds = viewIds(m_state);
    const QStringList newIds = viewIds(state);
    if (const auto move = singleMove(oldIds, newIds)) {
        // Keep the delegates (a drag in progress holds one): move the row, then diff as usual.
        beginMoveRows({}, move->first, move->first, {}, move->second);
        const int to = move->second > move->first ? move->second - 1 : move->second;
        m_state.views.move(move->first, to);
        endMoveRows();
    } else if (const auto inserted = singleExtra(oldIds, newIds)) {
        // Single rows come and go in place: a reset would rebuild every row and scroll the
        // sidebar list back to the top.
        beginInsertRows({}, *inserted, *inserted);
        m_state.views.insert(*inserted, state.views.at(*inserted));
        endInsertRows();
    } else if (const auto removed = singleExtra(newIds, oldIds)) {
        beginRemoveRows({}, *removed, *removed);
        m_state.views.removeAt(*removed);
        endRemoveRows();
    } else if (newIds != oldIds) {
        beginResetModel();
        m_state = state;
        endResetModel();
        return;
    }
    const NavigationState old = m_state;
    m_state = state;
    for (int row = 0; row < state.views.size(); ++row) {
        if (signatureOf(state.views.at(row), state.activeId) !=
            signatureOf(old.views.at(row), old.activeId))
            emit dataChanged(index(row), index(row));
        else if (state.views.at(row).scroll != old.views.at(row).scroll)
            emit dataChanged(index(row), index(row), {ScrollRole});
    }
}

// --- WorkspaceController: construction ---------------------------------------------------------

WorkspaceController::WorkspaceController(panbooru::backend::Backend *backend, QObject *parent)
    : QObject(parent), m_backend(backend)
{
    m_model.setParent(this);
    m_writeTimer.setSingleShot(true);
    connect(&m_writeTimer, &QTimer::timeout, this, [this] { send(); });
    m_model.sync(m_nav);
    m_activeMap = viewMap(activeView(m_nav));
    if (QCoreApplication::instance())
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
                &WorkspaceController::closeForQuit);
}

WorkspaceController::~WorkspaceController() = default;

WorkspaceController *WorkspaceController::create(QQmlEngine *engine, QJSEngine *)
{
    // One per app context, not per engine: the open workspace survives QML reloads.
    WorkspaceController *controller = panbooru::app::AppContext::of(engine)->workspace();
    QJSEngine::setObjectOwnership(controller, QJSEngine::CppOwnership);
    return controller;
}

void WorkspaceController::rememberLast(const QString &id)
{
    QSettings settings;
    if (id.isEmpty())
        settings.remove(QStringLiteral("workspace/last"));
    else
        settings.setValue(QStringLiteral("workspace/last"), id);
}

QString WorkspaceController::lastWorkspace() const
{
    return QSettings().value(QStringLiteral("workspace/last")).toString();
}

int WorkspaceController::closedCount() const
{
    return m_memory ? int(m_memory->closed.size()) : 0;
}

// --- session protocol
// -----------------------------------------------------------------------------

panbooru::backend::WorkspaceService *WorkspaceController::service() const
{
    return m_backend->service<panbooru::backend::WorkspaceService>();
}

panbooru::backend::Reply WorkspaceController::on(ReplyHandler handler)
{
    return panbooru::app::replyOn(this, std::move(handler));
}

void WorkspaceController::setPhase(const QString &phase)
{
    if (m_phase == phase)
        return;
    m_phase = phase;
    emit phaseChanged();
}

void WorkspaceController::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void WorkspaceController::setError(const QString &error)
{
    if (m_error == error)
        return;
    m_error = error;
    emit pickerChanged();
}

void WorkspaceController::setNotice(const QString &notice)
{
    if (m_notice == notice)
        return;
    m_notice = notice;
    emit pickerChanged();
}

void WorkspaceController::setSaveFailed(bool failed)
{
    if (m_saveFailed == failed)
        return;
    m_saveFailed = failed;
    emit saveFailedChanged();
}

void WorkspaceController::start()
{
    if (m_started)
        return;
    m_started = true;
    const QString last = lastWorkspace();
    if (last.isEmpty()) {
        showPicker();
        return;
    }
    open(last, [this](bool entered) {
        if (!entered)
            showPicker();
    });
}

void WorkspaceController::showPicker(const QString &notice)
{
    setNotice(notice);
    setError({});
    // Show the picker once the list is known; a failed listing still shows it, with the error.
    fetchWorkspaces([this] {
        if (!m_holding)
            setPhase(QStringLiteral("picker"));
    });
}

void WorkspaceController::refreshWorkspaces()
{
    fetchWorkspaces({});
}

void WorkspaceController::fetchWorkspaces(std::function<void()> done)
{
    service()->list(on([this, done = std::move(done)](const Reply &reply) {
             if (!reply.ok) {
                 setError(reply.message);
             } else {
                 QVariantList list;
                 for (const QJsonValue &item : reply.data.toObject().value("workspaces").toArray())
                     list.append(item.toObject().toVariantMap());
                 m_workspaces = list;
                 emit workspacesChanged();
             }
             if (done)
                 done();
         }));
}

QString WorkspaceController::defaultWorkspaceName() const
{
    QStringList taken;
    for (const QVariant &item : m_workspaces)
        taken.append(item.toMap().value("name").toString());
    return panbooru::core::defaultWorkspaceName(taken);
}

void WorkspaceController::open(const QString &id, std::function<void(bool)> done)
{
    service()->open(id, on([this, id, done = std::move(done)](const Reply &reply) {
        if (!reply.ok) {
            const bool gone = reply.code == QLatin1String("NOT_FOUND");
            setError(gone ? kGoneNotice : reply.message);
            if (gone && lastWorkspace() == id)
                rememberLast({});
            done(false);
            return;
        }
        enter(reply.data.toObject());
        done(true);
    }));
}

void WorkspaceController::openWorkspace(const QString &id)
{
    setBusy(true);
    setError({});
    open(id, [this](bool entered) {
        setBusy(false);
        if (!entered)
            refreshWorkspaces();
    });
}

void WorkspaceController::createWorkspace(const QString &name, bool safeMode)
{
    setBusy(true);
    setError({});
    service()->create(name, safeMode, on([this](const Reply &reply) {
        setBusy(false);
        if (!reply.ok) {
            setError(reply.message);
            return;
        }
        enter(reply.data.toObject());
    }));
}

void WorkspaceController::renameWorkspace(const QString &id, const QString &name)
{
    service()->rename(id, name, on([this, id](const Reply &reply) {
        if (!reply.ok) {
            setError(reply.message);
            return;
        }
        if (m_currentId == id) {
            m_currentName = reply.data.toObject().value("name").toString();
            emit workspaceChanged();
        }
        refreshWorkspaces();
    }));
}

void WorkspaceController::deleteWorkspace(const QString &id)
{
    service()->remove(id, on([this](const Reply &reply) {
        if (!reply.ok)
            setError(reply.message);
        refreshWorkspaces();
    }));
}

void WorkspaceController::switchWorkspace()
{
    send([this] {
        if (!m_currentId.isEmpty())
            service()->close();
        releaseHold();
        // Leave "ready" first: a view announced while ready is one to search (ExplorePage).
        setPhase(QStringLiteral("picker"));
        showWorkspace(std::nullopt);
        emit workspaceLeft();
        showPicker();
    });
}

void WorkspaceController::enter(const QJsonObject &workspace)
{
    releaseHold();
    m_epoch++;
    m_closedForQuit = false;
    const auto server = parseCheckpoint(workspace.value("checkpoint"));
    m_memory = server ? *server : emptyCheckpoint();
    m_viewsStale = false;
    ++m_memoryRev;
    const qint64 updatedAt = qint64(workspace.value("updatedAt").toDouble());
    m_seenAt = updatedAt;
    m_dirtyAt = updatedAt;
    m_writtenAt = updatedAt;
    m_holding = true;
    m_currentId = workspace.value("id").toString();
    m_currentName = workspace.value("name").toString();
    m_safeMode = workspace.value("safeMode").toBool();
    setNotice({});
    setError({});
    setSaveFailed(false); // of the workspace held before
    rememberLast(m_currentId);
    emit workspaceChanged();
    showWorkspace(m_memory);
    setPhase(QStringLiteral("ready"));
    emit workspaceEntered();
}

void WorkspaceController::releaseHold()
{
    m_holding = false;
    m_epoch++;
    m_writeTimer.stop();
    m_memory.reset();
    m_viewsStale = false;
    ++m_memoryRev;
    m_heldBack.reset();
    m_resultPages.clear();
    m_filledResults.clear();
    m_resultTags.clear();
    rememberLast({});
    const bool had = !m_currentId.isEmpty();
    m_currentId.clear();
    m_currentName.clear();
    m_safeMode = false;
    if (had)
        emit workspaceChanged();
    emit closedChanged();
    finishWaiters();
}

void WorkspaceController::lose()
{
    releaseHold();
    setPhase(QStringLiteral("picker")); // before the blank view, as in switchWorkspace()
    showWorkspace(std::nullopt);
    emit workspaceLeft();
    emit notice(kGoneNotice);
    showPicker(kGoneNotice);
}

void WorkspaceController::scheduleWrite(int delayMs)
{
    if (m_writeTimer.isActive())
        return;
    m_writeTimer.start(delayMs);
}

void WorkspaceController::flushCheckpoint()
{
    send();
}

void WorkspaceController::finishWaiters()
{
    const auto waiters = std::exchange(m_waiters, {});
    for (const auto &waiter : waiters)
        waiter();
}

void WorkspaceController::send(std::function<void()> done)
{
    if (done)
        m_waiters.append(std::move(done));
    m_writeTimer.stop();
    if (!m_holding || m_currentId.isEmpty() || !m_memory) {
        finishWaiters();
        return;
    }
    if (m_writing) {
        m_flushAgain = true;
        return;
    }
    if (m_dirtyAt <= m_writtenAt) {
        finishWaiters();
        return;
    }
    const qint64 updatedAt = std::max(m_dirtyAt, m_seenAt);
    const quint64 epoch = m_epoch;
    m_writing = true;
    // Building, sanitizing and serializing the checkpoint walks every view's posts: for a large
    // workspace that is a frame-dropping stall, so it runs on a pool thread from copies (the
    // views are implicitly shared, so taking them is cheap).
    const auto base = m_memory;
    const bool stale = m_viewsStale;
    const QList<ExplorationView> views = m_nav.views;
    const QString activeId = m_nav.activeId;
    const quint64 memoryRev = m_memoryRev;
    const quint64 viewsRev = m_viewsRev;
    QPointer<WorkspaceController> self(this);
    // `this` travels to the worker only to come back: it is used after the `self` check, on this
    // thread.
    QThreadPool::globalInstance()->start([=, this] {
        auto next = std::make_shared<WorkspaceCheckpoint>(
            stale ? patchCheckpoint(base, checkpointFromViews(views, activeId)) : *base);
        auto text = std::make_shared<QString>();
        const auto refused = panbooru::backend::WorkspaceService::prepareCheckpoint(
            checkpointToJson(*next), text.get());
        QMetaObject::invokeMethod(
            self.data(),
            [=, this] {
                if (!self)
                    return;
                // Adopt what was built unless the checkpoint changed in the meantime.
                if (epoch == m_epoch && memoryRev == m_memoryRev && viewsRev == m_viewsRev) {
                    m_memory = *next;
                    m_viewsStale = false;
                }
                if (refused)
                    written(*refused, updatedAt, epoch);
                else
                    store(*text, updatedAt, epoch);
            },
            Qt::QueuedConnection);
    });
}

void WorkspaceController::store(const QString &text, qint64 updatedAt, quint64 epoch)
{
    if (epoch != m_epoch || !m_holding) {
        written(panbooru::backend::Result::success(), updatedAt, epoch);
        return;
    }
    service()->writeCheckpointText(m_currentId, updatedAt, text,
                                   on([this, epoch, updatedAt](const Reply &reply) {
                                       written(reply, updatedAt, epoch);
                                   }));
}

void WorkspaceController::written(const panbooru::backend::Result &reply, qint64 updatedAt,
                                  quint64 epoch)
{
    m_writing = false;
    if (epoch == m_epoch && m_holding) {
        if (reply.ok) {
            setSaveFailed(false);
            m_writtenAt = std::max(m_writtenAt, updatedAt);
            m_seenAt = std::max(
                m_seenAt, qint64(reply.data.toObject().value("updatedAt").toDouble()));
            if (m_dirtyAt > m_writtenAt)
                scheduleWrite();
        } else if (reply.code == QLatin1String("PAYLOAD_TOO_LARGE")) {
            // Retrying the same body cannot succeed. The next change tries again.
            if (!m_saveFailed)
                emit notice(QStringLiteral("This workspace has too many posts loaded to be saved. "
                                           "Search again in its longest views to make room."));
            setSaveFailed(true);
        } else if (reply.code == QLatin1String("NOT_FOUND")) {
            lose();
            return;
        } else {
            scheduleWrite(kRetryMs);
        }
    }
    if (m_flushAgain) {
        m_flushAgain = false;
        send();
        return;
    }
    finishWaiters();
}

void WorkspaceController::closeForQuit()
{
    if (m_closedForQuit || !m_holding || m_currentId.isEmpty())
        return;
    m_closedForQuit = true;
    // Quitting: write what is pending now, on the DB thread, before the backend shuts down. An
    // over-large checkpoint is dropped (the previous one stays).
    syncMemory();
    if (m_memory && m_dirtyAt > m_writtenAt)
        service()->writeCheckpointNow(m_currentId, std::max(m_dirtyAt, m_seenAt),
                                      checkpointToJson(*m_memory));
    service()->close();
    // Nothing is written after this.
    m_holding = false;
    m_writeTimer.stop();
}

// --- navigation state --------------------------------------------------------------------------

void WorkspaceController::emitState(bool newHistory)
{
    m_model.sync(m_nav);
    emit viewsChanged();
    const int backLength = panbooru::core::backLength(m_nav);
    const int forwardLength = panbooru::core::forwardLength(m_nav);
    const int forwardSkipped = int(m_nav.future.size()) - forwardLength;
    if (backLength != m_backLength || forwardLength != m_forwardLength ||
        forwardSkipped != m_forwardSkipped) {
        m_backLength = backLength;
        m_forwardLength = forwardLength;
        m_forwardSkipped = forwardSkipped;
        emit reachChanged();
    }
    if (newHistory || m_nav.past != m_announcedPast || m_nav.future != m_announcedFuture) {
        m_announcedPast = m_nav.past;
        m_announcedFuture = m_nav.future;
        emit historyChanged();
    }
    const QVariantMap map = viewMap(activeView(m_nav));
    if (map != m_activeMap) {
        m_activeMap = map;
        emit activeViewChanged();
    }
}

void WorkspaceController::touch()
{
    if (!m_holding)
        return;
    m_dirtyAt = std::max(nowMs(), m_dirtyAt + 1);
    scheduleWrite();
}

void WorkspaceController::patchMemory(const QJsonObject &patch)
{
    // A patch replaces only the keys it has, so views still waiting in m_nav stay valid to add.
    m_memory = patchCheckpoint(m_memory, patch);
    ++m_memoryRev;
    touch();
}

void WorkspaceController::syncMemory()
{
    if (!m_viewsStale || !m_memory)
        return;
    m_memory = patchCheckpoint(m_memory, checkpointFromViews(m_nav.views, m_nav.activeId));
    m_viewsStale = false;
    ++m_memoryRev;
}

void WorkspaceController::persist()
{
    if (m_applyingShared)
        return;
    trackProgress();
    // The views reach m_memory when the checkpoint is written (`send`) or read (`syncMemory`).
    m_viewsStale = true;
    ++m_viewsRev;
    touch();
    emitState();
}

void WorkspaceController::apply(const NavigationState &next)
{
    m_nav = next;
    persist();
}

void WorkspaceController::applyRestored(const NavigationState &next)
{
    // Counted before `activeViewChanged`, which it goes with. A step that only shows another view
    // changes no search.
    const ExplorationView &shown = activeView(next);
    const int before = indexOfView(m_nav, shown.id);
    if (before < 0 || m_nav.views.at(before).query != shown.query ||
        m_nav.views.at(before).applied != shown.applied)
        ++m_searchesRestored;
    apply(next);
}

void WorkspaceController::rememberHashes(const QList<panbooru::core::CheckpointView> &views)
{
    if (!m_backend)
        return;
    // Thread-safe; lets a restored post of another booru be recognized as saved without a search.
    panbooru::backend::PostHashes &hashes = m_backend->postHashes();
    for (const auto &view : views)
        for (const QJsonValue &value : view.posts) {
            const QJsonObject post = value.toObject();
            const QString md5 = post.value("md5").toString();
            if (md5.isEmpty())
                continue;
            // A Multi-Booru tile is looked up and saved by its acted copy, and its file may have
            // been saved under any other copy's key.
            QStringList keys{post.value("id").toString()};
            const auto add = [&keys](const QString &key) {
                if (!key.isEmpty() && !keys.contains(key))
                    keys.append(key);
            };
            add(post.value("actId").toString());
            for (const QJsonValue &copy : post.value("copies").toArray())
                add(copy.toObject().value("id").toString());
            for (const QString &key : std::as_const(keys))
                hashes.remember(key, md5);
        }
}

void WorkspaceController::showWorkspace(const std::optional<WorkspaceCheckpoint> &checkpoint)
{
    const bool empty = !checkpoint || checkpoint->views.isEmpty();
    if (!empty)
        rememberHashes(checkpoint->views);
    m_applyingShared = true;
    const int side = m_nav.side;
    m_nav = empty ? createNavigation()
                  : restoreNavigation(explorationViews(checkpoint->views), checkpoint->activeId);
    if (empty)
        placeNewViews({});
    m_nav.side = side;
    m_applyingShared = false;
    emitState(true);
    emit closedChanged();
    // A new workspace starts with one blank view. Keep it so a reload finds it.
    if (empty && checkpoint)
        persist();
}

void WorkspaceController::trackProgress()
{
    for (ExplorationView &view : m_nav.views) {
        if (const auto viewed = viewedPostId(view))
            view.lastViewedId = viewed;
        if (m_heldBack && m_heldBack->viewId == view.id) {
            if (positionOf(view) == m_heldBack->position)
                continue;
            m_heldBack.reset();
        }
        const qint64 furthest = trackedFurthest(view, m_tracking.contains(view.id));
        const qint64 before = view.furthest.value_or(0);
        if (furthest == before)
            continue;
        if (before > 0 && furthest - before >= kProgressJump)
            emit progressMoved(view.id, int(before), int(furthest));
        view.furthest = furthest;
    }
}

void WorkspaceController::updateView(const QString &viewId,
                                     const std::function<void(ExplorationView &)> &change)
{
    for (ExplorationView &view : m_nav.views)
        if (view.id == viewId)
            change(view);
}

QVariantMap WorkspaceController::viewMap(const ExplorationView &view) const
{
    QVariantMap map;
    map.insert("id", view.id);
    map.insert("query", view.query);
    map.insert("sort", view.applied ? view.applied->sort : QStringLiteral("Newest"));
    map.insert("mode", viewModeName(view.mode));
    map.insert("postId", view.postId ? QVariant(*view.postId) : QVariant());
    map.insert("scroll", view.scroll);
    map.insert("scrollAnchor", view.scrollAnchor
                                   ? QVariant(QVariantMap{{"id", view.scrollAnchor->id},
                                                          {"offset", view.scrollAnchor->offset}})
                                   : QVariant());
    map.insert("furthest", view.furthest ? double(*view.furthest) : 0.0);
    map.insert("total", view.total ? double(*view.total) : 0.0);
    map.insert("lastViewedId", view.lastViewedId.value_or(QString()));
    map.insert("postCount", int(view.posts.size()));
    map.insert("position", double(positionOf(view)));
    map.insert("applied",
               view.applied ? QVariant(appliedToJson(*view.applied).toVariantMap()) : QVariant());
    map.insert("booru", booruOrGelbooru(view.booru));
    map.insert("multi", view.multi);
    map.insert("leftOut", view.leftOut);
    return map;
}

QVariantMap WorkspaceController::viewById(const QString &id) const
{
    const int index = indexOfView(m_nav, id);
    return index < 0 ? QVariantMap() : viewMap(m_nav.views.at(index));
}

// --- navigation actions ------------------------------------------------------------------------

QString WorkspaceController::defaultBooru() const
{
    const auto *registry =
        m_backend ? m_backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    return registry ? storedBooru(registry->defaultBooru(m_safeMode)) : QString();
}

void WorkspaceController::placeNewViews(const QStringList &before)
{
    const QString booru = defaultBooru();
    for (ExplorationView &view : m_nav.views)
        if (!before.contains(view.id))
            view.booru = booru;
}

void WorkspaceController::startSearch()
{
    newView(QString());
}

QString WorkspaceController::newView(const QString &query, bool background, const QString &booru)
{
    const QStringList before = viewIds(m_nav);
    apply(panbooru::core::newView(m_nav, query, background,
                                  storedBooru(booru.isEmpty() ? defaultBooru() : booru)));
    for (const ExplorationView &view : m_nav.views)
        if (!before.contains(view.id))
            return view.id;
    return {};
}

QString WorkspaceController::openSavedSearch(const QVariantMap &exploration)
{
    const QString query = exploration.value("query").toString();
    const QString id = newView(query, false, exploration.value("booru").toString());
    if (id.isEmpty())
        return {};
    if (exploration.value("multi").toBool()) {
        setViewLeftOut(id, exploration.value("leftOut").toStringList());
        setViewMulti(id, true);
    }
    const SearchFilters filters =
        submittedFilters(exploration, viewFilters(viewById(id)), newRandomSeed());
    setApplied(id, appliedMap(query, filters,
                              m_backend ? m_backend->blacklist() : BlacklistList{}));
    return id;
}

void WorkspaceController::copySearch(const QString &from, const QString &to)
{
    const QVariantMap source = viewById(from);
    const QVariantMap view = viewById(to);
    if (source.isEmpty() || view.isEmpty() || !source.value("applied").toMap().contains("query"))
        return;
    setApplied(to, appliedMap(view.value("query").toString(), viewFilters(source),
                              m_backend ? m_backend->blacklist() : BlacklistList{},
                              blacklistSwitchedOff(source)));
}

QString WorkspaceController::newPostView(const QString &postKey, bool background)
{
    const PostKey post = PostKey::parse(postKey);
    if (post.id.isEmpty())
        return {};
    return newView(QStringLiteral("id:") + post.id, background, booruOrGelbooru(post.booru));
}

QString WorkspaceController::branchTag(const QString &tag)
{
    const bool multi = activeView(m_nav).multi;
    const QStringList leftOut = activeView(m_nav).leftOut;
    const QString id = newView(tag, true, booruOrGelbooru(activeView(m_nav).booru));
    if (multi || !leftOut.isEmpty()) {
        updateView(id, [&](ExplorationView &view) {
            view.multi = multi;
            view.leftOut = leftOut;
        });
        persist();
    }
    return id;
}

void WorkspaceController::chooseView(const QString &id)
{
    if (indexOfView(m_nav, id) < 0)
        return;
    apply(panbooru::core::chooseView(m_nav, id));
}

void WorkspaceController::moveView(const QString &id, int to)
{
    const int from = indexOfView(m_nav, id);
    if (from < 0)
        return;
    to = std::clamp(to, 0, int(m_nav.views.size()) - 1);
    if (to == from)
        return;
    m_nav.views.move(from, to);
    persist();
}

void WorkspaceController::removeView(const QString &id)
{
    if (indexOfView(m_nav, id) < 0)
        return;
    emit viewClosing(id);
    const int index = indexOfView(m_nav, id);
    if (index < 0)
        return;
    ClosedCheckpoint entry;
    entry.kind = ClosedCheckpoint::Kind::View;
    entry.view = toCheckpointView(m_nav.views.at(index));
    pushClosed(entry);
    const QStringList before = viewIds(m_nav);
    m_nav = closeView(m_nav, id);
    placeNewViews(before); // closing the last view opens a blank one
    persist();
}

void WorkspaceController::pushClosed(const ClosedCheckpoint &entry)
{
    if (!m_memory)
        return;
    WorkspaceCheckpoint next = *m_memory;
    next.closed.prepend(entry);
    while (next.closed.size() > kClosedLimit)
        next.closed.removeLast();
    patchMemory({{"closed", checkpointToJson(next).value("closed")}});
    emit closedChanged();
}

QVariantMap WorkspaceController::reopenClosed()
{
    if (!m_memory || m_memory->closed.isEmpty())
        return {{"kind", "none"}};
    WorkspaceCheckpoint next = *m_memory;
    const ClosedCheckpoint entry = next.closed.takeFirst();
    patchMemory({{"closed", checkpointToJson(next).value("closed")}});
    emit closedChanged();
    if (entry.kind == ClosedCheckpoint::Kind::Album) {
        emit closedAlbumReopened(entry.album.id);
        return {{"kind", "album"}, {"id", entry.album.id}};
    }
    if (indexOfView(m_nav, entry.view.id) < 0) {
        rememberHashes({entry.view});
        m_nav.views.prepend(explorationViews({entry.view}).first());
    }
    chooseView(entry.view.id);
    return {{"kind", "view"}, {"id", entry.view.id}};
}

void WorkspaceController::replaceTag(const QString &tag)
{
    apply(panbooru::core::replaceTag(m_nav, tag));
}

void WorkspaceController::appendTag(const QString &tag)
{
    apply(panbooru::core::appendTag(m_nav, tag));
}

void WorkspaceController::back()
{
    applyRestored(panbooru::core::back(m_nav));
}

void WorkspaceController::forward()
{
    applyRestored(panbooru::core::forward(m_nav));
}

void WorkspaceController::dropForward(int count)
{
    const int skipped = std::min(count, m_forwardSkipped);
    if (skipped <= 0)
        return;
    NavigationState next = m_nav;
    next.future.remove(0, skipped);
    apply(next);
}

void WorkspaceController::showPost(const QString &postId)
{
    apply(openPost(m_nav, postId));
}

void WorkspaceController::hideViewer()
{
    apply(closeViewer(m_nav));
}

void WorkspaceController::setApplied(const QString &viewId, const QVariantMap &applied)
{
    const auto parsed = appliedFromJson(QJsonObject::fromVariantMap(applied));
    if (!parsed)
        return;
    updateView(viewId, [&](ExplorationView &view) { view.applied = parsed; });
    persist();
}

namespace
{

/// The view loses the posts and what hangs on them (a view's source of posts changed); its query,
/// filters and posted days stay.
void dropResults(ExplorationView &view)
{
    view.posts = QJsonArray();
    view.mode = ViewMode::Gallery;
    view.postId.reset();
    view.scroll = 0;
    view.scrollAnchor.reset();
    view.furthest.reset();
    view.total.reset();
    view.lastViewedId.reset();
}

} // namespace

void WorkspaceController::forgetResults(const QString &viewId)
{
    m_resultPages.remove(viewId);
    m_filledResults.remove(viewId);
    m_resultTags.remove(viewId);
    if (m_heldBack && m_heldBack->viewId == viewId)
        m_heldBack.reset();
}

void WorkspaceController::setViewBooru(const QString &viewId, const QString &booru)
{
    const int index = indexOfView(m_nav, viewId);
    const QString next = storedBooru(booru);
    if (index < 0 || booru.isEmpty() || m_nav.views.at(index).booru == next)
        return;
    updateView(viewId, [&](ExplorationView &view) {
        view.booru = next;
        // Post ids of the old booru go; the query, its filters and posted days stay.
        if (view.applied) {
            view.applied->fromId.reset();
            view.applied->toId.reset();
        }
        dropResults(view);
    });
    forgetResults(viewId);
    persist();
    emit viewBooruChanged(viewId);
    emit postsChanged(viewId);
}

void WorkspaceController::setViewMulti(const QString &viewId, bool multi)
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0 || m_nav.views.at(index).multi == multi)
        return;
    changeMultiState(viewId, [&](ExplorationView &view) { view.multi = multi; });
}

void WorkspaceController::setViewLeftOut(const QString &viewId, const QStringList &boorus)
{
    const int index = indexOfView(m_nav, viewId);
    const QStringList next = normalizedBoorus(boorus);
    if (index < 0 || m_nav.views.at(index).leftOut == next)
        return;
    changeMultiState(viewId, [&](ExplorationView &view) { view.leftOut = next; });
}

void WorkspaceController::changeMultiState(const QString &viewId,
                                           const std::function<void(ExplorationView &)> &change)
{
    updateView(viewId, [&](ExplorationView &view) {
        change(view);
        // The posts came from the old set of boorus, and resolved posted days are post ids of one
        // booru: both go, as with `setViewBooru`; the query, filters and posted days stay.
        if (view.applied) {
            view.applied->fromId.reset();
            view.applied->toId.reset();
        }
        dropResults(view);
    });
    forgetResults(viewId);
    persist();
    emit viewMultiChanged(viewId);
    emit postsChanged(viewId);
}

// --- progress ----------------------------------------------------------------------------------

void WorkspaceController::setProgressTracking(const QString &viewId, bool on)
{
    if (viewId.isEmpty() || m_tracking.contains(viewId) == on)
        return;
    if (on)
        m_tracking.insert(viewId);
    else
        m_tracking.remove(viewId);
}

void WorkspaceController::markProgress(const QString &viewId, int position)
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0 || !m_tracking.contains(viewId))
        return;
    const qint64 before = m_nav.views.at(index).furthest.value_or(0);
    if (position <= before)
        return;
    m_nav.views[index].furthest = position;
    if (before > 0 && position - before >= kProgressJump)
        emit progressMoved(viewId, int(before), position);
    persist();
}

void WorkspaceController::setProgress(const QString &viewId, int position)
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0)
        return;
    const ExplorationView &view = m_nav.views.at(index);
    const qint64 before = view.furthest.value_or(0);
    if (position < 1 || position == before)
        return;
    const qint64 current = positionOf(view);
    m_nav.views[index].furthest = position;
    if (before > 0)
        emit progressMoved(viewId, int(before), position);
    if (current > position)
        m_heldBack = HeldBack{viewId, current};
    persist();
}

void WorkspaceController::undoProgress(const QString &viewId, int to)
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0)
        return;
    m_heldBack = HeldBack{viewId, positionOf(m_nav.views.at(index))};
    m_nav.views[index].furthest = to;
    persist();
}

void WorkspaceController::rememberTotal(const QString &viewId, double total)
{
    if (!(total > 0) || std::floor(total) != total)
        return;
    const int index = indexOfView(m_nav, viewId);
    if (index < 0 || m_nav.views.at(index).total == qint64(total))
        return;
    m_nav.views[index].total = qint64(total);
    persist();
}

void WorkspaceController::resetProgress(const QString &viewId)
{
    updateView(viewId, [](ExplorationView &view) {
        view.furthest.reset();
        view.total.reset();
        view.lastViewedId.reset();
    });
    emitState();
}

QVariantMap WorkspaceController::progressFor(const QString &viewId) const
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0)
        return {};
    const auto progress = progressOf(m_nav.views.at(index));
    if (!progress)
        return {};
    const ProgressText text = progressText(*progress);
    const auto left = progressLeft(*progress);
    return {{"furthest", double(progress->furthest)},
            {"total", double(progress->total)},
            {"known", progress->known},
            {"percent", progress->percent},
            {"count", text.count},
            {"totalText", text.hasTotal ? QVariant(text.total) : QVariant()},
            {"left", left ? QVariant(double(*left)) : QVariant()},
            {"leftText", left ? QVariant(formatCount(double(*left))) : QVariant()},
            // Not the ported `reviewedTitle`: the UI never shows its "·" separator.
            {"title", left ? QStringLiteral("%1 of %2 reviewed, %3 left")
                                 .arg(text.count, formatCount(double(progress->total)),
                                      formatCount(double(*left)))
                           : reviewedTitle(*progress)}};
}

void WorkspaceController::rememberGalleryScroll(double scroll, const QString &anchorId,
                                                double anchorOffset)
{
    rememberViewScroll(m_nav.activeId, scroll, anchorId, anchorOffset);
}

void WorkspaceController::rememberViewScroll(const QString &viewId, double scroll,
                                             const QString &anchorId, double anchorOffset)
{
    if (indexOfView(m_nav, viewId) < 0)
        return;
    updateView(viewId, [&](ExplorationView &view) {
        view.scroll = scroll;
        if (anchorId.isEmpty())
            view.scrollAnchor.reset();
        else
            view.scrollAnchor = ScrollAnchor{anchorId, anchorOffset};
    });
    persist();
}

// --- posts -------------------------------------------------------------------------------------

QJsonObject WorkspaceController::postToJson(const QVariant &post)
{
    return QJsonObject::fromVariantMap(post.toMap());
}

bool WorkspaceController::visible(const QJsonObject &post) const
{
    return !m_safeMode || isSafeRating(post.value("rating").toString());
}

QJsonArray WorkspaceController::visiblePosts(const QJsonArray &posts) const
{
    if (!m_safeMode)
        return posts;
    QJsonArray out;
    for (const QJsonValue &post : posts)
        if (visible(post.toObject()))
            out.append(post);
    return out;
}

QVariantList WorkspaceController::postsFor(const QString &viewId) const
{
    const int index = indexOfView(m_nav, viewId);
    return index < 0 ? QVariantList() : visiblePosts(m_nav.views.at(index).posts).toVariantList();
}

int WorkspaceController::postCount(const QString &viewId) const
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0)
        return 0;
    return int(m_safeMode ? visiblePosts(m_nav.views.at(index).posts).size()
                          : m_nav.views.at(index).posts.size());
}

QVariantMap WorkspaceController::postAt(const QString &viewId, int row) const
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0 || row < 0)
        return {};
    const QJsonArray &all = m_nav.views.at(index).posts;
    if (!m_safeMode)
        return row < all.size() ? all.at(row).toObject().toVariantMap() : QVariantMap();
    int seen = 0;
    for (const QJsonValue &post : all) {
        const QJsonObject object = post.toObject();
        if (!visible(object))
            continue;
        if (seen++ == row)
            return object.toVariantMap();
    }
    return {};
}

void WorkspaceController::storePosts(const QVariantList &posts)
{
    QJsonArray array;
    for (const QVariant &post : posts) {
        const QJsonObject object = postToJson(post);
        if (visible(object))
            array.append(object);
    }
    const QString id = m_nav.activeId;
    updateView(id, [&](ExplorationView &view) { view.posts = array; });
    persist();
    emit postsChanged(id);
}

void WorkspaceController::storeViewPosts(const QString &viewId, const QVariantList &posts)
{
    QJsonArray array;
    for (const QVariant &post : posts) {
        const QJsonObject object = postToJson(post);
        if (visible(object))
            array.append(object);
    }
    updateView(viewId, [&](ExplorationView &view) {
        if (view.posts.isEmpty())
            view.posts = array;
    });
    persist();
    emit postsChanged(viewId);
}

void WorkspaceController::appendPosts(const QVariantList &posts)
{
    appendViewPosts(QString(m_nav.activeId), posts); // a copy: the active view may change
}

void WorkspaceController::appendViewPosts(const QString &viewId, const QVariantList &posts)
{
    bool changed = false;
    updateView(viewId, [&](ExplorationView &view) {
        QSet<QString> seen;
        for (const QJsonValue &post : view.posts)
            seen.insert(post.toObject().value("id").toString());
        for (const QVariant &post : posts) {
            const QJsonObject object = postToJson(post);
            const QString postId = object.value("id").toString();
            if (postId.isEmpty() || seen.contains(postId) || !visible(object))
                continue;
            seen.insert(postId);
            view.posts.append(object);
            changed = true;
        }
    });
    persist();
    if (changed)
        emit postsChanged(viewId);
}

void WorkspaceController::updateViewPosts(const QString &viewId, const QVariantList &posts)
{
    QHash<QString, QJsonObject> byId;
    for (const QVariant &post : posts) {
        const QJsonObject object = postToJson(post);
        if (visible(object))
            byId.insert(object.value("id").toString(), object);
    }
    bool changed = false;
    updateView(viewId, [&](ExplorationView &view) {
        for (qsizetype i = 0; i < view.posts.size() && !byId.isEmpty(); ++i) {
            const QJsonObject before = view.posts.at(i).toObject();
            const auto it = byId.find(before.value("id").toString());
            if (it == byId.end())
                continue;
            // The same file: a size learned by `rememberPostFileSize` still holds.
            if (before.contains("fileSize") && !it->contains("fileSize"))
                it->insert("fileSize", before.value("fileSize"));
            view.posts.replace(i, *it);
            byId.erase(it);
            changed = true;
        }
    });
    if (!changed)
        return;
    persist();
    emit postsChanged(viewId);
}

void WorkspaceController::clearViewPosts(const QString &viewId)
{
    const int index = indexOfView(m_nav, viewId);
    if (index < 0 || m_nav.views.at(index).posts.isEmpty())
        return;
    updateView(viewId, [](ExplorationView &view) { view.posts = QJsonArray(); });
    persist();
    emit postsChanged(viewId);
}

void WorkspaceController::rememberPostFileSize(const QString &postId, double fileSize)
{
    if (!std::isfinite(fileSize) || fileSize < 0)
        return;
    bool changed = false;
    for (ExplorationView &view : m_nav.views) {
        for (qsizetype i = 0; i < view.posts.size(); ++i) {
            QJsonObject post = view.posts.at(i).toObject();
            if (post.value("id").toString() != postId)
                continue;
            if (post.value("fileSize").toDouble(-1) == fileSize && post.contains("fileSize"))
                break;
            post.insert("fileSize", fileSize);
            view.posts.replace(i, post);
            changed = true;
            break;
        }
    }
    if (changed)
        persist();
}

int WorkspaceController::resultPage(const QString &viewId, int loadedCount, int pageSize) const
{
    const int fromLoaded = pageSize > 0 ? loadedCount / pageSize : 0;
    return std::max(m_resultPages.value(viewId, 0), fromLoaded);
}

void WorkspaceController::rememberResultPage(const QString &viewId, int page)
{
    m_resultPages.insert(viewId, page);
}

bool WorkspaceController::resultsFilled(const QString &viewId) const
{
    return m_filledResults.contains(viewId);
}

void WorkspaceController::rememberResultsFilled(const QString &viewId, bool filled)
{
    if (filled)
        m_filledResults.insert(viewId);
    else
        m_filledResults.remove(viewId);
}

QString WorkspaceController::resultTagsFor(const QString &viewId) const
{
    return m_resultTags.value(viewId);
}

void WorkspaceController::rememberResultTags(const QString &viewId, const QString &tags)
{
    m_resultTags.insert(viewId, tags);
}

// --- temporary albums --------------------------------------------------------------------------

QVariantMap WorkspaceController::temporaryAlbumFor(const QString &id) const
{
    const auto album = temporaryAlbum(m_memory, id);
    return album ? temporaryAlbumToJson(*album).toVariantMap() : QVariantMap();
}

void WorkspaceController::rememberTemporaryAlbum(const QVariantMap &album)
{
    const QJsonObject json = QJsonObject::fromVariantMap(album);
    const QString id = json.value("id").toString();
    if (id.isEmpty() || !m_memory)
        return;
    QJsonArray albums;
    bool replaced = false;
    for (const TemporaryAlbumEntry &entry : m_memory->temporaryAlbums) {
        if (entry.id == id) {
            albums.append(json);
            replaced = true;
        } else {
            albums.append(temporaryAlbumToJson(entry));
        }
    }
    if (!replaced)
        albums.append(json);
    patchMemory({{"temporaryAlbums", albums}});
}

void WorkspaceController::retainTemporaryAlbums(const QStringList &ids)
{
    if (!m_memory)
        return;
    m_memory = panbooru::core::retainTemporaryAlbums(m_memory, ids);
    ++m_memoryRev;
    touch();
}

void WorkspaceController::closeTemporaryAlbum(const QString &id)
{
    ClosedCheckpoint entry;
    entry.kind = ClosedCheckpoint::Kind::Album;
    const auto saved = temporaryAlbum(m_memory, id);
    entry.album = saved ? *saved : blankAlbum(id);
    pushClosed(entry);
}
