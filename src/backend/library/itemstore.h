#pragma once

#include "store/itemcolumns.h"

#include <QHash>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <optional>

namespace panbooru::backend::library
{

/// A post as it is saved: the normalized post plus the file URL the original is fetched from.
/// `fileUrl`/`previewUrl` are upstream URLs: they are stored in the snapshot and read only by the
/// backend (original downloads); they never reach QML. `source` and `remoteId` are the booru and
/// its bare id (`saved_items.source`, `remote_id`), not a post key.
struct PostMetadata {
    QString source = QStringLiteral("gelbooru");
    QString remoteId;
    QStringList tags;
    double width = 0;
    double height = 0;
    QString fileUrl;
    QString previewUrl;
    QString rating;
    std::optional<double> score;
    std::optional<double> fileSize; ///< Original size in bytes.
    std::optional<double> postedAt; ///< Unix milliseconds.
    /// The file's md5 when the booru said it; else, on Gelbooru only, the file name's
    /// (store::md5FromFileUrl). Not part of the hash or the snapshot.
    QString md5;
};

/// A post by key (core::PostKey) and its file's md5 ("" when unknown).
struct PostRef {
    QString key;
    QString md5;
};

/// Item id per key: the item of exactly that post, else the oldest saved item of another booru
/// with that md5 (two posts of one booru with one file stay two posts). Keys with neither are left
/// out. Call on the DB thread.
QHash<QString, QString> itemsForPosts(QSqlDatabase &db, const QList<PostRef> &posts);
/// The same among the items for which the SQL condition `within` (on `saved_items`, with
/// `withinBinds` for its placeholders) holds, e.g. only favorites.
QHash<QString, QString> itemsForPosts(QSqlDatabase &db, const QList<PostRef> &posts,
                                      const QString &within, const QVariantList &withinBinds = {});

/// Fills md5 and posted_at where null (migration 12, legacy and archive imports).
using store::fillItemColumns;

/// Result of a save. Same wire shape as the legacy `{itemId, membership, original}`.
struct SaveResult {
    QString itemId;
    QString membership; ///< "favorite" | "album"
    QString original;   ///< "queued" | "ready"
    bool added = false; ///< Album saves: the membership row was new (cover refresh trigger).
    bool ok = true;
    QString error;
};

/// Hash version stored in `saved_items.hash_version`.
constexpr int kHashVersion = 1;

/// WHATWG-serialized URL without query, fragment and userinfo, or an empty string when
/// `fileUrl` is not an absolute http(s) URL. Matches `new URL(x)` + clearing those parts.
QString canonicalFileUrl(const QString &fileUrl);

/// sha256 hex over JSON.stringify([source, remoteId, sortedTags, width, height, canonicalUrl]),
/// byte-identical with the legacy server so imported libraries dedupe against new saves.
QString metadataHash(const PostMetadata &metadata);

/// The snapshot JSON text stored in `post_snapshots.snapshot` (key order and number formatting as
/// the legacy `JSON.stringify` wrote it).
QString snapshotJson(const PostMetadata &metadata);

/// Whether a post carries enough to be saved (non-empty id, parseable http(s) file URL, finite size).
bool validMetadata(const PostMetadata &metadata);

/// Reads the metadata back out of a stored snapshot of item `itemId`; false when the item or its
/// snapshot is unusable. Used to re-save a library item into another collection by id.
bool metadataFromItem(QSqlDatabase &db, const QString &itemId, PostMetadata *out);

/// Adds `previewUrl` (canonicalized) to the snapshot of item `itemId` when it has none and it
/// differs from the file URL. Repairs items saved before the preview was recorded: a video's
/// poster comes from the upstream thumbnail only. Call on the DB thread; true when written.
bool addMissingPreviewUrl(QSqlDatabase &db, const QString &itemId, const QString &previewUrl);

/// The item a save of `metadata` would use, "" when it would add one: the item with the same
/// metadata hash, else the item of that post (source and id) unless both md5s are known and differ
/// (the booru replaced the file: another item), else, when the post itself isn't saved, the oldest
/// item of another booru with the file's md5. Of several items of the post: one with this md5, else
/// the oldest. Call on the DB thread.
QString existingItem(QSqlDatabase &db, const PostMetadata &metadata);

/// Save as favorite: ensures the item (`existingItem`, adding what an older snapshot of the post lacks),
/// inserts the favorite (ignored when present) and queues the original download job. Runs in its
/// own transaction. Call on the DB thread.
SaveResult saveFavorite(QSqlDatabase &db, const PostMetadata &metadata, qint64 now,
                        std::optional<qint64> favoritedAt = std::nullopt, bool imported = false);

/// Save into an album (membership + `albums.updated_at` when new). The album must exist.
/// Collections owns the cover refresh: when `added`, call its automatic cover update.
SaveResult saveAlbumMembership(QSqlDatabase &db, const PostMetadata &metadata, const QString &albumId,
                               qint64 now);

/// The user saved an item again whose original download was cancelled, dismissed or failed: queues
/// it afresh, from `fileUrl`, the file of the copy being saved (the same file can come from another
/// booru; empty: from where it was asked for last). A download still waiting for another copy takes
/// this one instead, a running one only if it fails. No change when the original is stored. The
/// saves above leave an ended download alone: only call this for a save
/// the user asked for.
void restartOriginal(QSqlDatabase &db, const QString &itemId, const QString &fileUrl);

/// Ensures the item row and the original job without adding any membership (importers).
SaveResult ensureSavedItem(QSqlDatabase &db, const PostMetadata &metadata, qint64 now);

struct MembershipRemoval {
    QString itemId;
    QString kind; ///< "favorite" | "album"
    QString albumId;
};

/// Removes memberships and records them as the single undoable removal (replacing the previous
/// one). Items left in no favorite/album are purged and their now-unreferenced media rows deleted;
/// the relative paths of the files to delete are returned in `releasedPaths` (relative to
/// DataPaths::root; pass them to `releaseFiles`), the items that had their membership in
/// `removedItems`. Calls with the same `actionId` are one removal (recordHold). Returns false when
/// nothing matched or nothing could be stored (the memberships are still there then).
bool removeMemberships(QSqlDatabase &db, const QList<MembershipRemoval> &removals, qint64 now,
                       QStringList *releasedPaths, QStringList *removedItems = nullptr,
                       const QString &actionId = {});

} // namespace panbooru::backend::library
