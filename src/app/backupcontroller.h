#pragma once

#include <QQmlParserStatus>

#include "backendaccess.h"

#include "backend/jobs/backup.h"

#include <QObject>
#include <QQmlEngine>
#include <QUrl>
#include <QVariantMap>

/// Backup and restore for the Settings page, over `BackupService` and the restore functions in
/// backend/jobs/backup.h.
///
///   BackupController { id: backups }
///   backups.backup(folderUrl)    // a new Panbooru-backup-... folder inside it
///   backups.inspect(folderUrl)   // checks a backup folder -> `inspected(info)` or `failed`
///   backups.restore(folderUrl)   // records the restore and restarts the app
///
/// A restore replaces the library the app is running on, so it happens on the next start (see
/// `jobs::applyPendingRestore`); `restartNow` quits and starts the app again. `lastRestore`
/// describes the restore done at this start, if any: `{ok, error, folder, replaced, originals}`.
class BackupController : public QObject, public panbooru::app::BackendClient, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY stateChanged)
    Q_PROPERTY(int copied READ copied NOTIFY stateChanged)
    Q_PROPERTY(int total READ total NOTIFY stateChanged)
    Q_PROPERTY(QString lastBackup READ lastBackup NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap lastRestore READ lastRestore CONSTANT)
    Q_PROPERTY(QString defaultFolder READ defaultFolder CONSTANT)
public:
    explicit BackupController(QObject *parent = nullptr);
    explicit BackupController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    /// "" (idle), "backup", "inspect" or "restore".
    QString phase() const { return m_phase; }
    bool busy() const { return !m_phase.isEmpty(); }
    int copied() const { return m_copied; }
    int total() const { return m_total; }
    /// Folder of the backup made from this page, "" before one.
    QString lastBackup() const { return m_lastBackup; }
    QVariantMap lastRestore() const;
    QString defaultFolder() const;

    Q_INVOKABLE void backup(const QUrl &folder);
    Q_INVOKABLE void inspect(const QUrl &folder);
    Q_INVOKABLE void restore(const QUrl &folder);
    Q_INVOKABLE void restartNow();

    /// Set by main before QML loads when a scheduled restore ran at this start.
    static void setStartupRestore(const panbooru::backend::jobs::BackupResult &result);

signals:
    void stateChanged();
    void backedUp(const QString &folder, int originals, double bytes);
    /// `info`: {folder, originals, bytes, createdAt, schemaVersion}.
    void inspected(const QVariantMap &info);
    /// The restore is recorded; `restartNow` performs it.
    void restoreScheduled();
    void failed(const QString &message);

protected:
    void backendChanged() override;

private:
    void setPhase(const QString &phase);
    /// The backup this page started or found running is over.
    void ended(const panbooru::backend::jobs::BackupResult &result);

    QString m_phase;
    int m_copied = 0;
    int m_total = 0;
    QString m_lastBackup;
};
