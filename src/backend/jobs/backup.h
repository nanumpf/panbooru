#pragma once

#include "backend/backend.h"

#include <QJsonObject>
#include <QSettings>
#include <QString>
#include <QThreadPool>
#include <atomic>
#include <functional>

/// Library backup and restore (docs/NATIVE-PLAN.md section 9). This replaces the server's
/// maintenance mode: while a backup runs the backend is in maintenance (`Backend::inMaintenance`),
/// so library writes answer 503 and the job queues start nothing new.
///
/// A backup is a folder `Panbooru-backup-<yyyyMMdd-HHmmss>` inside the chosen folder:
///   library.sqlite      a consistent copy made with SQLite's `VACUUM INTO`
///   originals/<file>    the stored originals, copied byte for byte
///   cover-previews/     the previews of album and saved-search covers: one whose post left the
///                       library can't be made again (backups of older versions have none)
///   backup.json         {format: "panbooru-backup-1", schemaVersion, createdAt, originals, bytes,
///                       coverPreviews}; `originals` and `bytes` leave the previews out
///   settings.json       the interface preferences (QSettings: thumbnail size, viewer options,
///                       shortcuts, ...); restored over the current ones, other keys are kept.
///                       Only the app's own: older backups made on macOS also hold the system's
///                       preferences, which a restore skips
/// Derivatives, credentials and the cache are not part of it: images are
/// regenerated lazily and the user re-enters their Gelbooru credentials once.
///
/// Restoring replaces the library the app runs on, so it happens at startup, before a Backend
/// opens the data directory: the running app validates the backup (`inspectBackup`), records it
/// (`scheduleRestore`) and restarts; `main` then calls `applyPendingRestore`, which moves the
/// current library aside into `Replaced-library-<yyyyMMdd-HHmmss>` and restores into the emptied
/// folder. The app's Settings page drives both through `BackupController`.
namespace panbooru::backend::jobs
{

inline constexpr const char *kBackupFormat = "panbooru-backup-1";

struct BackupResult {
    bool ok = false;
    QString error;
    QString folder; ///< The backup folder created (backup) or read (restore).
    int originals = 0; ///< Copied (backup, restore) or described (inspectBackup; -1 when not).
    qint64 bytes = 0;
    int coverPreviews = 0; ///< As `originals`.
    int schemaVersion = 0;
    qint64 createdAt = 0;  ///< Backup time (ms since epoch), from its description.
    /// applyPendingRestore: where the previous library was moved. After a failed restore only set
    /// when (part of) it could not be moved back.
    QString replaced;
};

class BackupService : public Service
{
    Q_OBJECT
public:
    explicit BackupService(Backend &backend);
    ~BackupService() override;
    void stop() override;

    bool running() const { return m_running; }
    /// Backs the library up into a new folder inside `destination`. Fails at once when a backup
    /// is already running or the backend is in maintenance. `done` runs on `context`'s thread and
    /// is dropped when `context` is deleted first; the backup goes on.
    void backup(const QString &destination, QObject *context, std::function<void(const BackupResult &)> done);

    /// Where interface preferences are read from (default: the app's QSettings). Tests point it
    /// at a file so they never touch the user's preferences.
    void setSettingsSource(std::function<std::unique_ptr<QSettings>()> source)
    {
        m_settings = std::move(source);
    }

    /// (copied, total) originals while a backup runs.
    Q_SIGNAL void progress(int done, int total);
    /// A backup ended, whoever started it. Not emitted when `backup` refused to start one.
    Q_SIGNAL void finished(const panbooru::backend::jobs::BackupResult &result);

private:
    std::function<std::unique_ptr<QSettings>()> m_settings = [] { return std::make_unique<QSettings>(); };
    bool m_running = false;
    QString m_folder;                    ///< The running backup's folder.
    std::atomic<bool> m_complete{false}; ///< Everything in `m_folder` was written.
    std::atomic<bool> m_cancel{false};
    QThreadPool m_pool;
};

/// Restores `backupFolder` (the `Panbooru-backup-...` folder) into the data directory `paths`.
/// The target must be empty: no saved items, albums, favorites, saved searches or workspaces and
/// no originals. Call it BEFORE a Backend is opened on `paths` (it replaces `library.sqlite`).
/// Refuses a backup written by a newer schema than this build knows. Missing or truncated
/// original or cover preview files abort the restore.
/// With `settings`, the backup's interface preferences are written into it as well.
BackupResult restoreBackup(const QString &backupFolder, const DataPaths &paths,
                           QSettings *settings = nullptr);

/// The app's own keys of `settings` as JSON (values converted with QJsonValue::fromVariant). They
/// are known by their prefix, listed in backup.cpp: a preference with a new prefix must be added
/// there, or backups leave it out.
QJsonObject exportSettings(const QSettings &settings);
/// Writes the app's own keys of `values` into `settings` (other keys stay).
void importSettings(QSettings &settings, const QJsonObject &values);

/// Checks that `backupFolder` is a backup this build can restore (description, schema version,
/// database intact) without touching any library. Fills `originals`, `bytes`, `createdAt` and
/// `schemaVersion` from the description. Reads the whole database once (quick_check): call it
/// off the GUI thread for large libraries.
BackupResult inspectBackup(const QString &backupFolder);

/// Records `backupFolder` to be restored into `paths` on the next start. Fails (and records
/// nothing) when `inspectBackup` does.
BackupResult scheduleRestore(const QString &backupFolder, const DataPaths &paths);
/// True when a restore is recorded for `paths`.
bool restorePending(const DataPaths &paths);
/// At startup, before a Backend opens `paths`: performs a scheduled restore. The current library
/// (database, originals, derivatives, cover previews) is moved into a new `Replaced-library-...`
/// folder inside `paths.root` first and put back when the restore fails; `outcome` says which.
/// The schedule is kept until then: a restore the app did not survive is not tried again, the next
/// start puts the previous library back and reports the failure.
/// Returns false (and leaves everything alone) when nothing was scheduled.
bool applyPendingRestore(const DataPaths &paths, BackupResult *outcome = nullptr,
                         QSettings *settings = nullptr);

} // namespace panbooru::backend::jobs
