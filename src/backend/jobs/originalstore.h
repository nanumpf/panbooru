#pragma once

#include "backend/backend.h"

#include <QSqlDatabase>
#include <QThreadPool>
#include <atomic>
#include <functional>

namespace panbooru::backend
{

/// What the library knows about one saved item's media (read on the DB thread).
struct OriginalInfo {
    bool found = false;      ///< The item exists.
    bool ready = false;      ///< The original is on disk and verified.
    QString itemId;
    QString source;
    QString remoteId;
    QString absolutePath;    ///< Only set when `ready`. Never reaches QML.
    QString contentHash;
    QString mime;
    qint64 byteSize = 0;
    QString fileUrl;         ///< Canonical upstream file URL from the snapshot (backend only).
    QString previewUrl;      ///< Upstream thumbnail URL from the snapshot, if any.
    QString snapshot;        ///< Raw snapshot JSON.
    qint64 savedAt = 0;
};

/// Originals on disk: `originals/ab/cd/<sha256>.<ext>` under the data root, with `media_objects`
/// rows (`relative_path` is relative to the root). Owns the layout, the atomic promote of a
/// verified temp file, and the metadata lookup `info` (bytes are read from disk by the app).
///
/// At start it fills `saved_items.md5` of items whose original is stored but whose md5 is unknown
/// (saved before schema 12 under a file name that is not the md5): one file at a time, hashed on
/// its own worker thread, in item id order. A file that cannot be read is passed over until the
/// next start.
class OriginalStore : public Service
{
    Q_OBJECT
public:
    explicit OriginalStore(Backend &backend);
    ~OriginalStore() override;
    void start() override;
    void stop() override;

    /// `{itemId, original: "ready" | "queued", mime, byteSize, contentHash}`. NOT_FOUND, also for
    /// an item a safe workspace does not see.
    void info(const QString &itemId, Reply reply);

    /// "originals/ab/cd/<sha>.<ext>" (lower-case hex, extension without a dot, may be empty).
    /// The importer must use this layout when it hard-links legacy files.
    static QString relativePathFor(const QString &sha256, const QString &extension);
    /// Extension (no dot, lower case) for a file URL and mime; "bin" when neither says.
    static QString extensionFor(const QString &fileUrl, const QString &mime);
    /// Content-sniffed mime of a file ("image/..." or "video/..."), empty for anything else.
    static QString sniffMediaMime(const QString &path);
    static bool isVideoPath(const QString &fileUrlOrPath);
    static bool isAnimatedPath(const QString &fileUrlOrPath);

    /// Moves a verified temp file to its final place (a no-op delete when that file exists).
    /// Returns the relative path, or an empty string and `error`.
    QString promoteFile(const QString &tmpPath, const QString &sha256, const QString &extension,
                        QString *error = nullptr) const;
    /// The same below the data directory `root`, for worker threads that must not reach the
    /// service (it may be deleted at shutdown while they still run).
    static QString promoteFile(const QString &root, const QString &tmpPath, const QString &sha256,
                               const QString &extension, QString *error = nullptr);
    /// Records a promoted original: upserts `media_objects` by content hash and points the item at
    /// it. Runs on the DB thread (`conn` from `DbThread::run`). False if the item does not exist.
    static bool recordOriginal(QSqlDatabase &conn, const QString &itemId, const QString &sha256,
                               const QString &relativePath, const QString &mime, qint64 size,
                               QString *error = nullptr);
    /// Deletes a promoted original no `media_objects` row stands for: its item was purged before it
    /// was recorded, or needed none. Runs on the DB thread, as `recordOriginal`.
    static void dropUnrecorded(QSqlDatabase &conn, const QString &root, const QString &sha256,
                               const QString &relativePath);
    /// Reads one item (DB thread).
    static OriginalInfo readInfo(QSqlDatabase &conn, const QString &root, const QString &itemId);

    /// Async lookup; `done` runs on `context`'s thread. In a safe workspace (`Backend::safeMode()`
    /// when called) an item not rated General reads as not found.
    void resolve(const QString &itemId, QObject *context,
                 std::function<void(const OriginalInfo &)> done);

    QString absolutePath(const QString &relativePath) const;

private:
    /// Hashes the next stored original without md5 whose item id is after `afterItemId`.
    void hashNextOriginal(const QString &afterItemId);

    QThreadPool m_hashPool; ///< One worker; stop() waits for it.
    std::atomic_bool m_stopping{false};
};

} // namespace panbooru::backend
