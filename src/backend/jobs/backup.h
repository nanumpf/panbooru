#pragma once

#include "backend/backend.h"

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
///   backup.json         {format: "panbooru-backup-1", schemaVersion, createdAt, originals, bytes}
/// Derivatives, cover previews, credentials and the cache are not part of it: images are
/// regenerated lazily and the user re-enters their Gelbooru credentials once.
///
/// No routes: the UI has no backup page yet, so this is a C++ API for the future menu action.
namespace panbooru::backend::jobs
{

inline constexpr const char *kBackupFormat = "panbooru-backup-1";

struct BackupResult {
    bool ok = false;
    QString error;
    QString folder; ///< The backup folder created (backup) or read (restore).
    int originals = 0;
    qint64 bytes = 0;
    int schemaVersion = 0;
};

class BackupService : public Service
{
    Q_OBJECT
public:
    explicit BackupService(Backend &backend);
    ~BackupService() override;
    void registerRoutes(Router &) override {}
    void stop() override;

    bool running() const { return m_running; }
    /// Backs the library up into a new folder inside `destination`. Fails at once when a backup
    /// is already running or the backend is in maintenance. `done` runs on `context`'s thread.
    void backup(const QString &destination, QObject *context, std::function<void(const BackupResult &)> done);

    /// (copied, total) originals while a backup runs.
    Q_SIGNAL void progress(int done, int total);

private:
    bool m_running = false;
    std::atomic<bool> m_cancel{false};
    QThreadPool m_pool;
};

/// Restores `backupFolder` (the `Panbooru-backup-...` folder) into the data directory `paths`.
/// The target must be empty: no saved items, albums, favorites, saved searches or workspaces and
/// no originals. Call it BEFORE a Backend is opened on `paths` (it replaces `library.sqlite`).
/// Refuses a backup written by a newer schema than this build knows. Missing or truncated
/// original files abort the restore.
BackupResult restoreBackup(const QString &backupFolder, const DataPaths &paths);

} // namespace panbooru::backend::jobs
