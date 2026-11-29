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

/// Every function takes `safe`: the held workspace is in safe mode (docs/SAFE-MODE-PLAN.md). Then
/// only albums marked "Show in safe mode" exist (others read as not found), and counts, covers,
/// first items and memberships only see General members.

/// `{albums: [...], albumSidebar: {temporary: [...], pinned: [...]}}`.
QJsonObject listAlbumCollection(QSqlDatabase &db, const DataPaths &paths, bool safe);
std::optional<QJsonObject> readAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                                     bool safe);
/// True when the album exists and, with `safe`, is marked "Show in safe mode".
bool albumExists(QSqlDatabase &db, const QString &id, bool safe);

/// An album made in a safe workspace is marked "Show in safe mode".
Result createAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &name, qint64 now,
                   bool safe);
Result renameAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                   const QString &name, qint64 now, bool safe);
/// Body `{pinned, position?, keepOpen?}`. Replies `{album, albumSidebar}`. With `safe`,
/// `position` counts only the pinned albums a safe workspace sees.
Result pinAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                const QJsonValue &body, qint64 now, bool safe);
Result openTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, qint64 now,
                          bool safe);
Result closeTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe);
/// Manual cover; every set slot must be a member (with `safe`, a General member). With `safe`, a
/// cleared slot that holds a hidden member keeps it. `written` receives the slots stored.
Result saveAlbumCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now, bool safe,
                      std::array<QString, 4> *written = nullptr);
/// Body `{showInSafeMode: bool}`. Refused (403 SAFE_MODE) in a safe workspace.
Result setAlbumShownInSafeMode(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                               const QJsonValue &body, qint64 now, bool safe);
/// Deletes the album and its memberships, then releases items nothing else retains. Not undoable
/// (the legacy server did not hold album deletes either).
Result deleteAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe);

/// `?remoteId=` or `?itemId=` -> `{memberships: [{albumId, itemId}]}`.
Result albumMemberships(QSqlDatabase &db, const QString &itemId, const QString &remoteId,
                        bool safe);
/// Which of `remoteIds` are in `albumId` -> `{members: [remoteId]}`.
Result albumLookup(QSqlDatabase &db, const QString &albumId, const QStringList &remoteIds,
                   bool safe);

/// Member item ids in membership order (added_at, id). Unfiltered.
QStringList albumMemberIds(QSqlDatabase &db, const QString &albumId);

/// The layout keys the collections own: `{albums, albumSidebar, savedSearches}`. AlbumService
/// registers them as a layout provider (`library/layout.h`); `authenticated` and `removalId` come
/// from the shared layout and the item service.
QJsonObject collectionLayoutParts(QSqlDatabase &db, const DataPaths &paths, bool safe);

} // namespace panbooru::backend::collection
