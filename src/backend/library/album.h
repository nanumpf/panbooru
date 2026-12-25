#pragma once

#include "backend/backend.h"
#include "backend/library/collectioninput.h"
#include "backend/library/coverstate.h"
#include "backend/library/itemstore.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>

#include <array>
#include <optional>

/// Album persistence and presentation (port of the album half of `collections.ts`). Every
/// function runs on the DbThread connection and returns the legacy JSON shapes documented in
/// docs/library-shapes.md. Failures carry error codes (BAD_REQUEST, NOT_FOUND, SAFE_MODE).
namespace panbooru::backend::collection
{

/// Every function takes `safe`: the held workspace is in safe mode (docs/SAFE-MODE-PLAN.md). Then
/// only albums marked "Show in safe mode" exist (others read as not found), and counts, covers,
/// first items and memberships only see General members.

/// `{albums: [...], albumSidebar: {temporary: [...], pinned: [...]}}`.
/// `blacklist` (the current effective tag blacklist) marks cover faces `blacklisted`, here and in
/// the album maps the writes below reply with; leave it empty where covers are not shown.
QJsonObject listAlbumCollection(QSqlDatabase &db, const DataPaths &paths, bool safe,
                                const core::BlacklistList &blacklist = {});
std::optional<QJsonObject> readAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                                     bool safe, const core::BlacklistList &blacklist = {});
/// True when the album exists and, with `safe`, is marked "Show in safe mode".
bool albumExists(QSqlDatabase &db, const QString &id, bool safe);

/// An album made in a safe workspace is marked "Show in safe mode".
Result createAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &name, qint64 now,
                   bool safe, const core::BlacklistList &blacklist);
Result renameAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                   const QString &name, qint64 now, bool safe,
                   const core::BlacklistList &blacklist);
/// Replies `{album, albumSidebar}`. With `safe`, `position` counts only the pinned albums a safe
/// workspace sees; none pins first.
Result pinAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool pinned,
                std::optional<int> position, bool keepOpen, qint64 now, bool safe,
                const core::BlacklistList &blacklist);
Result openTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, qint64 now,
                          bool safe, const core::BlacklistList &blacklist);
Result closeTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe,
                           const core::BlacklistList &blacklist);
/// Manual cover; every set slot must be a member or already on the cover, which keeps a picture whose
/// post left the album (with `safe`, a General post either way). With `safe`, a cleared slot that
/// holds a hidden picture keeps it. `written` receives the slots stored.
Result saveAlbumCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now, bool safe,
                      const core::BlacklistList &blacklist,
                      std::array<QString, 4> *written = nullptr);
/// Refused (SAFE_MODE) in a safe workspace.
Result setAlbumShownInSafeMode(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                               bool show, qint64 now, bool safe,
                               const core::BlacklistList &blacklist);
/// Deletes the album and its memberships, then releases items nothing else retains. Not undoable
/// (the legacy server did not hold album deletes either).
Result deleteAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe);
/// Takes back an album that was only just created: no removal of its own, and the open one stays.
Result discardAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe);

/// `?remoteId=` or `?itemId=` -> `{memberships: [{albumId, itemId}]}`. A post's memberships are
/// those of its item in an album (library::itemsForPosts: that post's, else the same file's).
Result albumMemberships(QSqlDatabase &db, const QString &itemId, const library::PostRef &post,
                        bool safe);
/// Which of `posts` are in `albumId` (by the rule of library::itemsForPosts) ->
/// `{members: [post key]}`.
Result albumLookup(QSqlDatabase &db, const QString &albumId, const QList<library::PostRef> &posts,
                   bool safe);

/// Member item ids in membership order (added_at, id). Unfiltered.
QStringList albumMemberIds(QSqlDatabase &db, const QString &albumId);

} // namespace panbooru::backend::collection
