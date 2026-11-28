#pragma once

#include "backend/backend.h"
#include "backend/library/collectioninput.h"
#include "backend/library/coverstate.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>

#include <array>
#include <optional>

/// Album persistence and presentation (port of the album half of `collections.ts`). Every
/// function runs on the DbThread connection and returns the legacy JSON shapes documented in
/// docs/api/collections.md. Results carry HTTP-style statuses so QML pages branch as before.
namespace panbooru::backend::collection
{

/// `{albums: [...], albumSidebar: {temporary: [...], pinned: [...]}}`.
QJsonObject listAlbumCollection(QSqlDatabase &db, const DataPaths &paths);
std::optional<QJsonObject> readAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id);

Result createAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &name, qint64 now);
Result renameAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                   const QString &name, qint64 now);
/// Body `{pinned, position?, keepOpen?}`. Replies `{album, albumSidebar}`.
Result pinAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                const QJsonValue &body, qint64 now);
Result openTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, qint64 now);
Result closeTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id);
/// Manual cover; every set slot must be a member.
Result saveAlbumCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now);
/// Deletes the album and its memberships, then releases items nothing else retains. Not undoable
/// (the legacy server did not hold album deletes either).
Result deleteAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id);

/// `?remoteId=` or `?itemId=` -> `{memberships: [{albumId, itemId}]}`.
Result albumMemberships(QSqlDatabase &db, const QString &itemId, const QString &remoteId);
/// Which of `remoteIds` are in `albumId` -> `{members: [remoteId]}`.
Result albumLookup(QSqlDatabase &db, const QString &albumId, const QStringList &remoteIds);

/// Member item ids in membership order (added_at, id).
QStringList albumMemberIds(QSqlDatabase &db, const QString &albumId);

/// The data every page-data reply carries as `layout`:
/// `{authenticated, removalId, albums, albumSidebar, savedSearches}`. The shared layout provider
/// (`library/layout.h`) should call this; until it exists the album/saved page-data routes embed it.
QJsonObject collectionLayoutParts(QSqlDatabase &db, const DataPaths &paths, qint64 now);

} // namespace panbooru::backend::collection
