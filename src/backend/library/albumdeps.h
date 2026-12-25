#pragma once

#include "backend/backend.h"
#include "backend/library/search.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <functional>

/// What the album and saved-search services need from the rest of the library, implemented in
/// `albumdeps.cpp` over the shared item JSON (itemjson.h), local search (search.h), removals
/// (removal.h) and saves (itemservice.h / itemstore.h). All functions run on the DbThread connection.
namespace panbooru::backend::collection
{

struct SearchedPosts {
    QJsonArray posts;
    QString explanation; ///< Non-empty when the query could not be applied.
};

/// The library post JSON of docs/library-shapes.md ("Library post") for every member of an album,
/// ordered by `sort` (a `core::collectionSort` name; `seed` for Random) and filtered by a tag query. `safe`: only
/// General posts (docs/SAFE-MODE-PLAN.md). `blacklist` as in `SearchSpec` (default: none).
SearchedPosts searchAlbumPosts(QSqlDatabase &db, const QString &albumId, const QString &query,
                               const QString &sort, qint64 seed, bool safe,
                               const library::SearchBlacklist &blacklist = {});

/// All members in "Date added" order (cover editor candidates), those on `blacklist` marked; with
/// `safe`, General ones only.
QJsonArray albumPostsJson(QSqlDatabase &db, const QString &albumId, bool safe,
                          const core::BlacklistList &blacklist);

/// `[{name, count}]`: tags of the album's posts starting with `pattern`, by count then name.
QJsonArray suggestAlbumTags(QSqlDatabase &db, const QString &albumId, const QString &pattern,
                            bool safe);

/// Whether the item is in the album.
bool inAlbum(QSqlDatabase &db, const QString &albumId, const QString &itemId);

/// Removes album memberships as one undoable action: replaces the open `removal_actions` row,
/// holds the memberships in `removal_memberships`, releases items nothing retains any more.
/// Returns the items that were in the album.
QStringList removeAlbumMemberships(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
                                   const QStringList &itemIds, qint64 now);

/// Takes a post out of the album without a removal: the open one stays as it is, there is nothing
/// to undo, and the post is released at once when nothing else keeps it. False when it was not in
/// the album.
bool takeBackAlbumMembership(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
                             const QString &itemId, qint64 now);

/// Deletes saved items (and their media files) that no favorite or album retains. Returns the
/// number of items released.
int releaseUnretainedItems(QSqlDatabase &db, const DataPaths &paths, const QStringList &itemIds);

/// A readable local image for cover work: thumbnail derivative, else the stored original, else the
/// cover preview. Empty when none exists.
QString itemImagePath(QSqlDatabase &db, const DataPaths &paths, const QString &itemId);

/// Outcome of saving a post into an album (`POST /albums/:id/items`).
struct AlbumSave {
    Result result;
    bool added = false; ///< True when the membership row was new.
};

/// Saves post metadata (the request body, any shape `parseSaveRequest` accepts) as an item and adds
/// it to `albumId` (queues the original download). `setAlbumItemSaver` replaces the default (tests).
using AlbumItemSaver = std::function<AlbumSave(QSqlDatabase &, const QJsonObject &body,
                                               const QString &albumId, qint64 now)>;
void setAlbumItemSaver(AlbumItemSaver saver);
AlbumSave saveAlbumItem(QSqlDatabase &db, const QJsonObject &body, const QString &albumId,
                        qint64 now);

} // namespace panbooru::backend::collection
