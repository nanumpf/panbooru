#pragma once

#include "backend/backend.h"
#include "itemstore.h"
#include "search.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>
#include <memory>

namespace panbooru::backend::library
{

/// A parsed "save this post" request body. Accepted shapes (all keep the legacy field names):
///   {remoteId, tags[], width, height, rating?, score?, fileSize?, postedAt?, mediaRef | fileUrl,
///    previewUrl?, md5?}      a post from exploration. `remoteId` is a post key (core::PostKey);
///                            `md5` is set by the backend (withPostMd5). `mediaRef` is the remote
///                            ref ("r:...") the source service handed out; or send `fileUrl`
///                            explicitly (wins).
///   {itemId} or {mediaRef: "i:<id>"}   an item already in the library (e.g. add it to an album).
///                            With `remoteId` and the other post fields it can still be saved
///                            when the item was purged meanwhile.
/// The body is the normalized post snapshot of the source service (SourceService::search);
/// nothing here talks to the network.
struct SaveRequest {
    bool valid = false;
    QString error;
    QString itemId;          ///< Set for library-item requests; resolve with `resolveSaveRequest`.
    PostMetadata metadata;   ///< Set for post requests; without `fileUrl` next to an `itemId`.
    /// File URL of the post the request names, also when that post is shown by its library item
    /// (`RemoteMedia::withFileUrl`); "" when unknown.
    QString copyUrl;
};

SaveRequest parseSaveRequest(const QJsonValue &body);

/// `body` with `md5` set to what `hashes` knows of the post its `remoteId` names (unchanged when
/// nothing is known).
QJsonObject withPostMd5(const PostHashes &hashes, QJsonObject body);
/// `keys` with the md5 `hashes` knows of each.
QList<PostRef> postRefs(const PostHashes &hashes, const QStringList &keys);

/// On the DB thread: yields the metadata to save (for item requests, read from the stored
/// snapshot, or for a purged item from the request and the URLs known of its file on the request's
/// booru). False when the item is unknown or its snapshot unusable.
bool resolveSaveRequest(QSqlDatabase &db, const SaveRequest &request, PostMetadata *out);

/// Safe mode (docs/SAFE-MODE-PLAN.md): true when the post a save request names is rated General
/// (the stored item for library-item requests, the request's own rating otherwise, also for a
/// purged item). False for an invalid request.
bool isSafeSaveRequest(QSqlDatabase &db, const QJsonValue &body);

/// Favorites, favorites lookup/suggestions, undoable removals and the Favorites page.
///
/// Emits `Backend::changed("favorites")` and `changed("items")` after mutations (and "albums" when
/// an undo restored album memberships, "jobs" when a save queued a download).
///
/// For other services: `saveAlbumMembership`, `removeMemberships` (itemstore.h), `searchItems`
/// (search.h), `itemToJson` (itemjson.h) and the removal functions (removal.h) are plain functions
/// to call on the DB thread.
class ItemService : public Service
{
    Q_OBJECT
public:
    explicit ItemService(Backend &backend);
    ~ItemService() override = default;

    /// Favorites a post (a SaveRequest body, see parseSaveRequest):
    /// `{itemId, membership: "favorite", original}`. BAD_REQUEST for invalid metadata, an unknown
    /// item, or (safe mode) a post that is not General.
    void addFavorite(const QJsonObject &post, Reply reply);
    /// `{favorites: [{remoteId, itemId}]}` for the posts among `remoteIds` (post keys) that are
    /// favorites (deduplicated, at most 500 looked up): the favorite of exactly that post, else
    /// one of the same file saved from another booru (itemsForPosts).
    void lookupFavorites(const QStringList &remoteIds, Reply reply);
    /// `{suggestions: [{name, count, category}]}`: tags of favorites matching the typed term.
    void favoriteSuggestions(const QString &pattern, Reply reply);
    /// `{categories: {name: category}}` from the local tag cache only ("unknown" when absent).
    void cachedTagCategories(const QStringList &names, Reply reply);
    /// Unfavorites library item `itemId` (undoable), as `removeFavorites`. NOT_FOUND when it is not a
    /// favorite (or not visible in safe mode).
    void removeFavorite(const QString &itemId, Reply reply);
    /// Unfavorites several items as one removal, which one undo restores:
    /// `{removed: true, itemIds: [those that were favorites]}`. NOT_FOUND when none was.
    void removeFavorites(const QStringList &itemIds, Reply reply);
    /// `{removalId: string|null}`: the open removal the global Undo can still restore. Purges one
    /// whose hold ended, except while the backend is in maintenance.
    void currentRemoval(Reply reply);
    /// Restores removal `removalId`: `{restored: true, previews: [src]}`. NOT_FOUND when it is
    /// unknown, used or expired. A remove import that made it and is not done ends with it.
    void undoRemoval(const QString &removalId, Reply reply);
    /// The Favorites page: `{favorites, query, searched, explanation, sort}`. `searched` is true
    /// for a non-empty query; `sort` is normalized (core::collectionSort). `seed` picks the Random
    /// order; the other sorts ignore it.
    /// `blacklist`: Blur marks matching posts (`blacklisted`, `blacklistTag`), Hide leaves them
    /// out, Show changes nothing; the list is the current `Backend::blacklist()`.
    void favoritesPage(const QString &query, const QString &sort, qint64 seed,
                       SearchBlacklist::Mode blacklist, Reply reply);
    /// `{items: [post]}` for the given library item ids (the shape of the pages' posts), for
    /// patching a view after a LibraryDelta. Unknown or hidden ids are left out.
    void itemsById(const QStringList &ids, Reply reply);
    /// Same, with the tag blacklist applied as a collection view does (Hide leaves matches out).
    void itemsById(const QStringList &ids, SearchBlacklist::Mode blacklist, Reply reply);
};

} // namespace panbooru::backend::library
