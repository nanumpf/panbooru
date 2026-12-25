#pragma once

#include <QHash>
#include <QMutex>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QJsonObject>

namespace panbooru::store
{
class DbThread;
}

namespace panbooru::backend
{

/// The upstream URLs behind remote media refs (docs/NATIVE-PLAN.md N5). QML only ever holds
/// `r:<hash>` (MediaRef::remote); this registry maps it back for the media, download and save
/// paths. Refs are remembered when the source service hands them out and when a workspace is
/// opened (its checkpoint's refs are loaded from the `remote_media` table), so every ref QML holds
/// resolves synchronously. The table also keeps the URLs of items purged from the library, which
/// open views and checkpoints may still name by their item ref. Thread-safe.
class RemoteMedia
{
public:
    static constexpr qint64 kRetentionMs = 90LL * 24 * 60 * 60 * 1000;

    explicit RemoteMedia(store::DbThread &db) : m_db(db) {}

    /// Ref for `url`, remembered in memory and persisted (asynchronously, on the DB thread).
    QString remember(const QUrl &url);
    /// The URL behind `ref`: remembered refs, and legacy refs that carried the URL itself.
    /// Invalid for unknown or non-remote refs.
    QUrl url(const QString &ref) const;
    /// `body` with `fileUrl` and `previewUrl` filled from its remote `mediaRef` and `previewRef`
    /// when it has none (save requests).
    QJsonObject withFileUrl(QJsonObject body) const;

    /// On the DB thread: loads the URLs of `refs` into memory and marks them as seen now.
    void load(QSqlDatabase &db, const QStringList &refs, qint64 now);
    /// On the DB thread: forgets refs not seen since `now - kRetentionMs`, except those a stored
    /// checkpoint uses: a workspace may stay closed for longer.
    static void prune(QSqlDatabase &db, qint64 now);

    /// The upstream URLs of an item that was purged from the library ("" when unknown).
    struct PurgedItem {
        QString fileUrl;
        QString previewUrl;
    };
    /// On the DB thread: keeps the URLs of an item that is being purged, as long as other refs.
    static void rememberPurged(QSqlDatabase &db, const QString &itemId, const PurgedItem &item,
                               qint64 now);
    /// On the DB or reader thread. Empty for an item that is still there.
    static PurgedItem purged(QSqlDatabase &db, const QString &itemId);

private:
    store::DbThread &m_db;
    mutable QMutex m_mutex;
    QHash<QString, QUrl> m_urls;
};

} // namespace panbooru::backend
