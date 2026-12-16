#pragma once

#include <QQmlParserStatus>

#include "backendaccess.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

#include "jobsmodel.h"

/// Collection imports (from Gallery selections, saved searches, Gelbooru favorites): the live
/// list, the actions on them and the recently finished ones for the task popover.
///
/// The list follows `source` (a JobsModel, which refreshes on `Backend::changed`); an instance
/// without a source can still `start` imports.
/// Rows (roles): importId, state, source, title, stateText, percent (-1 unknown), now, max,
/// detail, failure, failedCount, tone ("running" | "paused" | "failed").
///
///   ImportsController { id: imports; source: jobs
///       onStarted: ...; onStartFailed: message => ... }
///   imports.start(Selection.importRequest(...)); imports.pause(id); imports.pauseAll()
class ImportsController : public QAbstractListModel, public panbooru::app::BackendClient, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    Q_PROPERTY(JobsModel *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    /// Imports that completed while the app ran (views with their final detail plus
    /// `finishedAt`, ms since the epoch), newest first, at most 5, until `clearFinished()`.
    Q_PROPERTY(QVariantList finished READ finished NOTIFY finishedChanged)
public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        StateRole,
        SourceRole,
        TitleRole,
        StateTextRole,
        PercentRole,
        NowRole,
        MaxRole,
        DetailRole,
        FailureRole,
        FailedCountRole,
        ToneRole,
    };

    explicit ImportsController(QObject *parent = nullptr);
    explicit ImportsController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    JobsModel *source() const { return m_source; }
    void setSource(JobsModel *source);
    QVariantList finished() const { return m_finished; }

    /// Creates an import from a request body (see Selection.importRequest).
    Q_INVOKABLE void start(const QVariantMap &body);
    Q_INVOKABLE void pause(const QString &id) { act(id, QStringLiteral("pause")); }
    Q_INVOKABLE void resume(const QString &id) { act(id, QStringLiteral("resume")); }
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE void retry(const QString &id) { act(id, QStringLiteral("retry")); }
    Q_INVOKABLE void dismiss(const QString &id) { act(id, QStringLiteral("dismiss")); }
    /// `action` is one of pause, resume, cancel, retry, dismiss.
    Q_INVOKABLE void act(const QString &id, const QString &action);
    Q_INVOKABLE void pauseAll() { all(QStringLiteral("pause-all")); }
    Q_INVOKABLE void clearFinished();
    Q_INVOKABLE void resumeAll() { all(QStringLiteral("resume-all")); }

signals:
    void sourceChanged();
    void countChanged();
    void finishedChanged();
    void started(const QVariantMap &importView);
    void startFailed(const QString &message);

protected:
    void backendChanged() override;

private:
    void onTasks(const QVariantMap &tasks);
    void noteFinished(const QVariantList &views);
    void all(const QString &action);
    void refreshSource();

    QPointer<JobsModel> m_source;
    QVariantList m_views;
    QVariantList m_finished;
    QMetaObject::Connection m_tasksConnection;
    QMetaObject::Connection m_restartedConnection;
};
