#pragma once

#include "backend/backend.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <functional>

/// What the album and saved-search services need from the rest of the library. Everything here is
/// declared once and implemented in `albumdeps.cpp` as a small SQL fallback, so the services are
/// testable alone. The integrator rewires the bodies (or the hooks) to the shared item JSON,
/// local search, removal and retention code. All functions run on the DbThread connection.
namespace panbooru::backend::collection
{

struct SearchedPosts {
    QJsonArray posts;
    QString explanation; ///< Non-empty when the query could not be applied.
};

/// The library post JSON of docs/api/collections.md ("Library post") for every member of an album,
/// ordered by `sort` (a `core::collectionSort` name) and filtered by a tag query.
SearchedPosts searchAlbumPosts(QSqlDatabase &db, const QString &albumId, const QString &query,
                               const QString &sort);

/// All members in "Date added" order, unfiltered (cover editor candidates).
QJsonArray albumPostsJson(QSqlDatabase &db, const QString &albumId);

/// `[{name, count}]`: tags of the album's posts starting with `pattern`, by count then name.
QJsonArray suggestAlbumTags(QSqlDatabase &db, const QString &albumId, const QString &pattern);

/// The last removal that can still be undone (`removal_actions` not yet expired), or null.
QString currentRemovalId(QSqlDatabase &db, qint64 now);

/// Removes one album membership as an undoable action: replaces the open `removal_actions` row,
/// holds the membership in `removal_memberships`, releases items nothing retains any more.
/// False when the membership does not exist.
bool removeAlbumMembership(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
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

/// Saves post metadata (the request body) as an item and adds it to `albumId`. The default only
/// accepts `{itemId}` of an item that is already saved; the library-items service installs the real
/// one (`ensureItem` + original job). Runs on the DbThread connection.
using AlbumItemSaver = std::function<AlbumSave(QSqlDatabase &, const QJsonObject &body,
                                               const QString &albumId, qint64 now)>;
void setAlbumItemSaver(AlbumItemSaver saver);
AlbumSave saveAlbumItem(QSqlDatabase &db, const QJsonObject &body, const QString &albumId,
                        qint64 now);

} // namespace panbooru::backend::collection
