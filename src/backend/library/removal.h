#pragma once

#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

namespace panbooru::backend::library
{

/// Undoable removals (favorite or album membership, or a whole album). At most one removal is open at a time: a new
/// one replaces the previous, and its items that no longer belong anywhere are purged then. A removal made in
/// parts (a remove import, post by post) passes the same `actionId` each time, which extends its hold instead.
/// A removal made after such an import started stays the open one: what the import removes from then on
/// can't be undone, also once that removal is undone or expired (`collection_imports.undo_lost`).
/// `removal_memberships` rows (kind "favorite" | "album", album_id) are the shared record: the
/// collections service writes the same rows when it deletes an album or removes an album item
/// (via `recordHold`), and `undoRemoval` restores both kinds directly in SQL.
///
/// `recordHold` and `unretainedPaths` open no transaction: wrap the calls in one (`Transaction`)
/// where atomicity matters. Paths returned are `media_objects.relative_path` values (relative to
/// DataPaths::root); hand them to `releaseFiles` only once the outermost transaction committed: after
/// a failed commit the rows still name the files. Do so on the database thread: a removal can hold
/// thousands of files.

constexpr qint64 kRemovalHoldMs = 60'000; ///< Without the time a backup runs (`extendRemovals`).

struct HeldMembership {
    QString itemId;
    QString kind;    ///< "favorite" | "album"
    QString albumId; ///< empty for favorites
    qint64 addedAt = 0;
    int imported = 0;
};

/// The id of the removal that can still be undone at `now`, or an empty string.
QString openRemoval(QSqlDatabase &db, qint64 now);

/// Drops removals whose hold ended and purges items nothing references any more. Returns files to
/// release, none when the purge could not be stored. Runs in its own transaction.
QStringList expireRemovals(QSqlDatabase &db, qint64 now);

/// A backup that refused every undo ran from `since` to `now`: the removal that was open then is held
/// for that much longer.
void extendRemovals(QSqlDatabase &db, qint64 since, qint64 now);

/// Records `entries` as THE open removal (replacing the previous one). `album`: the row of a
/// deleted album (column -> value), put back first on undo. `actionId`: the removal's id (empty: a
/// new one); when that removal is the open one, `entries` join it and its time to undo starts
/// again. When `actionId` is an import and the open removal was made after it, or a newer removal
/// replaced the import's before, nothing is recorded and the items of `entries` that nothing else
/// keeps are purged. Returns files to release.
QStringList recordHold(QSqlDatabase &db, const QList<HeldMembership> &entries, qint64 now,
                       const QJsonObject &album = {}, const QString &actionId = {});

struct UndoResult {
    bool restored = false;
    QStringList itemIds;    ///< Items whose memberships were put back.
    QString albumId;        ///< A deleted album that was put back.
    QStringList releasedPaths; ///< Files freed while expiring other removals.
    bool importEnded = false;  ///< The remove import that made the removal was still going.
};

/// Puts the memberships of removal `actionId` back. Fails (restored=false) when the removal is
/// unknown or expired. Memberships whose item was purged or whose album is gone are skipped.
/// A remove import's removal has the import's id: one that is not done is cancelled with it, or it
/// would go on and remove the rest.
UndoResult undoRemoval(QSqlDatabase &db, const QString &actionId, qint64 now);

/// Purges items that are in no favorite and no album: jobs, snapshot and item rows, and the media
/// row when nothing else uses it. Their upstream URLs stay known (RemoteMedia::rememberItem).
/// Returns the media files to delete.
QStringList unretainedPaths(QSqlDatabase &db, const QStringList &itemIds);

/// As `unretainedPaths`, for memberships that are taken back without a removal of their own: items
/// the open removal holds stay, so that its undo still finds them.
QStringList unheldPaths(QSqlDatabase &db, const QStringList &itemIds);

/// Deletes the files (relative paths; absolute or `..` paths are ignored) under `root`.
void releaseFiles(const QString &root, const QStringList &relativePaths);

} // namespace panbooru::backend::library
