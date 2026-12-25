#pragma once

#include <QQmlParserStatus>

#include "backendaccess.h"

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "backend/result.h"

#include "tasklogic.h"

/// Original-download jobs plus the aggregate task state, kept current without polling: while
/// `active`, every `Backend::changed("jobs" | "imports" | "downloads" | "tagCheck")` triggers one
/// `JobService::list` (requests that arrive meanwhile coalesce into one follow-up), and
/// "safeMode" starts over from a fresh snapshot.
///
/// Rows (roles): jobId, state ("queued" | "leased" | "failed" | ...), progress (0..1), error
/// (raw text, "" when none), itemId.
/// `tasks` is the TaskLogic view of the whole snapshot (jobs, transfer and imports; see
/// tasklogic.h); `tasksUpdated` fires after each new snapshot. Imports themselves are exposed by
/// `ImportsController` (set its `source` to this model).
///
///   JobsModel { id: jobs; active: true }
///   jobs.retry(id); jobs.dismiss(id); jobs.cancel(id); jobs.pauseAll(); jobs.resumeAll()
class JobsModel : public QAbstractListModel, public panbooru::app::BackendClient, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(QVariantMap tasks READ tasks NOTIFY tasksChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, StateRole, ProgressRole, ErrorRole, ItemIdRole };

    explicit JobsModel(QObject *parent = nullptr);
    explicit JobsModel(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool active() const { return m_active; }
    void setActive(bool active);
    bool paused() const { return m_paused; }
    QVariantMap tasks() const { return m_tasks; }
    TaskLogic *logic() { return &m_logic; }

    /// Fetch a fresh snapshot now (no-op while inactive).
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void retry(const QString &id) { act(id, QStringLiteral("retry")); }
    Q_INVOKABLE void dismiss(const QString &id) { act(id, QStringLiteral("dismiss")); }
    /// Also tells the task logic that the disappearance is not a completion.
    Q_INVOKABLE void cancel(const QString &id);
    /// Tells the task logic that import `id` is ended by something else than its Cancel (undoing
    /// its removal), so its disappearance is not a completion either.
    Q_INVOKABLE void noteImportEnded(const QString &id) { m_logic.noteCancelled(id); }
    /// `action` is "retry" or "dismiss"; applies to every failed original download.
    Q_INVOKABLE void actOnFailed(const QString &action);
    /// `action` ("retry" | "dismiss") on each of `ids` (a group of failed originals).
    Q_INVOKABLE void actOn(const QStringList &ids, const QString &action);
    Q_INVOKABLE void pauseAll();
    Q_INVOKABLE void resumeAll();

signals:
    void activeChanged();
    void countChanged();
    void pausedChanged();
    void tasksChanged();
    /// A new snapshot was applied (`tasks` is current).
    void tasksUpdated(const QVariantMap &tasks);
    /// The safe mode changed: what was shown under the old mode must go.
    void restarted();

protected:
    void backendChanged() override;

private:
    struct Job {
        QString id, state, error, itemId;
        double progress = 0;
    };
    void act(const QString &id, const QString &action);
    /// Calls back into refresh once a job action succeeded.
    std::function<void(const panbooru::backend::Result &)> refreshOnSuccess();
    void apply(const QJsonValue &data);
    /// Safe mode changed: drop the old mode's snapshot and fetch the new one.
    void restart();

    bool m_active = false;
    bool m_inflight = false;
    bool m_dirty = false;
    int m_generation = 0; ///< Bumped to ignore list replies requested before a reset.
    bool m_paused = false;
    QList<Job> m_jobs;
    QVariantMap m_tasks;
    TaskLogic m_logic;
    QMetaObject::Connection m_changedConnection;
};
