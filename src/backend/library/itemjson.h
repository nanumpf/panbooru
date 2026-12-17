#pragma once

#include <QHash>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <memory>

namespace panbooru::backend::library
{

/// One saved item as read for a listing: the item columns, its parsed snapshot, and the little
/// the availability check needs. Build it with `savedItemSelect()` + `savedRowFromQuery()`.
struct SavedRow {
    QString id;
    QString source;        ///< saved_items.source: the booru
    QString remoteId;      ///< saved_items.remote_id: the booru's bare id
    QJsonObject snapshot;  ///< Parsed post_snapshots.snapshot (empty when it was unreadable).
    qint64 addedAt = -1;   ///< favorites.favorited_at / album_items.added_at; < 0 when not listed.
    QString mediaState;    ///< media_objects.state, empty when the original has no media row.
    QString jobState;      ///< jobs.state of the original download, empty when none.
    QString jobError;      ///< jobs.error of that job.
    /// Tag blacklist (docs/features/tag-blacklist.md): the first blacklisted tag (or
    /// `rating:x`) the post matches, set by library searches in Blur mode
    /// (core::BlacklistMatcher). Empty when the post is not blurred.
    QString blacklistTag;
};

/// Column list (and the joins that go with it) for `SavedRow`. The caller supplies the FROM part
/// that provides `saved_items` and `post_snapshots`; use `savedItemJoins()` to append the status
/// joins. Column order is fixed; `savedRowFromQuery` reads it.
///
///   select <savedItemSelect("favorites.favorited_at")>
///   from favorites join saved_items ... join post_snapshots ... <savedItemJoins()> where ...
QString savedItemSelect(const QString &addedAtColumn);
QString savedItemJoins();
SavedRow savedRowFromQuery(QSqlQuery &query);

/// Loads one row by item id (addedAt stays -1). Returns false when the item does not exist.
bool loadSavedRow(QSqlDatabase &db, const QString &itemId, SavedRow *out);

/// Caches tag categories (`source_tags`) while a list is being presented.
class ItemJsonContext
{
public:
    explicit ItemJsonContext(QSqlDatabase &db);
    QString category(const QString &source, const QString &name);

private:
    QSqlDatabase m_db;
    std::unique_ptr<QSqlQuery> m_query;
    QHash<QString, QString> m_cache;
};

/// THE library item as the UI consumes it, in every list (favorites, album contents, saved
/// searches' local results, collection import previews). Keys, in this order:
///
///   id            library item id (saved_items.id)
///   remoteId      the post key (core::PostKey): the bare id on Gelbooru, `<booru>:<id>`
///                 elsewhere
///   rating?       "general" | "sensitive" | "questionable" | "explicit", omitted when unknown
///   score?, fileSize?, postedAt?   numbers, omitted when the snapshot lacks them
///   addedAt?      when it joined the favorites/album being listed (ms); omitted when not listed
///   tags          ONE space-separated string
///   tagList       [{name, category}] (category from source_tags, "unknown" when not cached)
///   src           legacy path "/api/library/originals/<id>" (QML appends ?recipe=thumb etc.)
///   mediaRef      "i:<id>" (MediaRef::item): the opaque ref `Api.image` and the media service resolve
///   width, height 0 when unknown
///   availability  "ready" | "queued" | "unavailable"
///   kind          "image" | "video"
///   mediaType     MIME type from the file extension, "" for ordinary images
///   blacklisted   true when the post is to be drawn blurred (tag blacklist, Blur mode)
///   blacklistTag  the matching tag or "rating:x" (row.blacklistTag), "" when not blacklisted
///
/// No upstream URL ever appears in the output. Pass a shared `ItemJsonContext` when presenting
/// many rows so tag categories are looked up once each.
QJsonObject itemToJson(const SavedRow &row, ItemJsonContext &context);
/// Convenience for a single row.
QJsonObject itemToJson(QSqlDatabase &db, const SavedRow &row);

/// "https://host/a/b.mp4?x" -> true for the video extensions (mp4 webm mkv mov m4v ogv), judged
/// on the URL path only. A string that is not an absolute URL is not a video.
bool isVideoFile(const QString &fileUrl);
/// gif, webp or apng by path.
bool isAnimatedFile(const QString &fileUrl);
/// URL path (percent-encoded form) of an absolute URL; `fallback` when the string is not one.
QString urlPath(const QString &fileUrl, bool *isUrl = nullptr);

} // namespace panbooru::backend::library
