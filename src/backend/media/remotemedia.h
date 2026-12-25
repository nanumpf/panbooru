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
/// resolves synchronously. Thread-safe.
class RemoteMedia
{
public:
    static constexpr qint64 kRetentionMs = 90LL * 24 * 60 * 60 * 1000;

    explicit RemoteMedia(store::DbThread &db) : m_db(db) {}

    /// Ref for `url`, remembered in memory and persisted (asynchronously, on the DB thread).
    QString remember(const QUrl &url);
    /// `remember`, for the file of post `postKey` (core::PostKey). A post whose file is saved is
    /// shown by its library item, so a later save names no ref: `withFileUrl` finds the URL here.
    QString rememberPost(const QString &postKey, const QUrl &fileUrl);
    /// The URL behind `ref`: remembered refs, and legacy refs that carried the URL itself.
    /// Invalid for unknown or non-remote refs.
    QUrl url(const QString &ref) const;
    /// `body` with `fileUrl` and `previewUrl` filled from its remote `mediaRef` and `previewRef`
    /// when it has none, and `copyUrl` set to the file of the post its `remoteId` names (absent when
    /// unknown). For save requests.
    QJsonObject withFileUrl(QJsonObject body) const;

    /// On the DB thread: loads the URLs of `refs` into memory and marks them as seen now.
    void load(QSqlDatabase &db, const QStringList &refs, qint64 now);
    /// On the DB thread: forgets refs not seen since `now - kRetentionMs`.
    static void prune(QSqlDatabase &db, qint64 now);

private:
    store::DbThread &m_db;
    mutable QMutex m_mutex;
    QHash<QString, QUrl> m_urls;
    QHash<QString, QUrl> m_posts; ///< File URL by post key; this session only.
};

} // namespace panbooru::backend
