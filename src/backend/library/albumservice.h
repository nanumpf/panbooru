#pragma once

#include "backend/backend.h"
#include "backend/library/cover.h"
#include "backend/library/coverworker.h"
#include "backend/library/search.h"

#include <QJsonObject>
#include <QStringList>
#include <functional>

namespace panbooru::backend
{

/// Albums, saved searches and their covers (docs/library-shapes.md for the reply shapes). Emits
/// `Backend::changed("albums"|"saved")`.
///
/// Every call reads safe mode when it arrives (docs/SAFE-MODE-PLAN.md): in a safe workspace only
/// albums marked "Show in safe mode" exist (others are NOT_FOUND) and only General members are
/// counted, listed or used as covers. Writes are refused with UNAVAILABLE during maintenance.
class AlbumService : public Service
{
    Q_OBJECT
public:
    explicit AlbumService(Backend &backend);
    ~AlbumService() override = default;

    // ---- albums ----
    /// `{albums: [album], albumSidebar: {temporary, pinned}}`.
    void listAlbums(Reply reply);
    /// The album map. NOT_FOUND.
    void getAlbum(const QString &id, Reply reply);
    /// `{albums, albumSidebar, albumPosts}`; `albumPosts` maps album id -> library posts in
    /// "Date added" order (cover editor candidates), blacklisted ones marked. The albums grid.
    void albumsPage(Reply reply);
    /// `{album, posts, query, searched, explanation, sort}`: one album's posts matching the tag
    /// `query`, ordered by `sort` (a `core::collectionSort` name). `searched` is true when `query`
    /// is not empty. `seed` picks the Random order; the other sorts ignore it. NOT_FOUND.
    /// `blacklist`: the tag blacklist mode of albums (see `ItemService::favoritesPage`).
    /// Cover faces of every album map carry `blacklisted` (the current list, whatever the mode).
    void albumPage(const QString &id, const QString &query, const QString &sort, qint64 seed,
                   library::SearchBlacklist::Mode blacklist, Reply reply);
    /// `{memberships: [{albumId, itemId}]}` for one post, by library `itemId` or `remoteId` (a
    /// post key).
    void albumMemberships(const QString &itemId, const QString &remoteId, Reply reply);
    /// `{members: [remoteId]}`: which of `remoteIds` (post keys) are in album `albumId`, also
    /// when the same file from another booru is.
    void albumLookup(const QString &albumId, const QStringList &remoteIds, Reply reply);
    /// `{suggestions: [{name, count}]}`: tags of the album's posts starting with `pattern`.
    void albumSuggestions(const QString &id, const QString &pattern, Reply reply);

    /// The new album map (`id`). BAD_REQUEST for an invalid name. In a safe workspace the album is
    /// marked "Show in safe mode".
    void createAlbum(const QString &name, Reply reply);
    void renameAlbum(const QString &id, const QString &name, Reply reply);
    /// `{album, albumSidebar}`. `position` (< 0: none) counts the pinned albums the caller sees;
    /// unpinning with `keepOpen` leaves a temporary sidebar entry.
    void pinAlbum(const QString &id, bool pinned, int position, bool keepOpen, Reply reply);
    /// The album map. SAFE_MODE in a safe workspace.
    void setAlbumShownInSafeMode(const QString &id, bool show, Reply reply);
    /// `{album, albumSidebar}`: opens or closes a temporary sidebar entry.
    void openTemporaryAlbum(const QString &id, Reply reply);
    void closeTemporaryAlbum(const QString &id, Reply reply);
    /// Manual cover: four item ids (empty for an unset slot), each a member. BAD_REQUEST.
    void setAlbumCover(const QString &id, const QStringList &slotIds, Reply reply);
    /// Deletes the album and releases items nothing else retains.
    void deleteAlbum(const QString &id, Reply reply);
    /// Takes back an album that was only just created: as `takeBackAlbumItem`, it opens no removal
    /// and leaves an open one alone.
    void discardAlbum(const QString &id, Reply reply);
    /// Saves `post` (post metadata, any shape the item service's save accepts) and adds it to the
    /// album; queues the original download. NOT_FOUND for a missing album, or for a post that is
    /// not General in a safe workspace.
    void addAlbumItem(const QString &albumId, const QJsonObject &post, Reply reply);
    /// As `removeAlbumItems`. NOT_FOUND when it is not in the album.
    void removeAlbumItem(const QString &albumId, const QString &itemId, Reply reply);
    /// Removes several items as one removal, which one undo restores (the removal id of the item
    /// service): `{removed: true, itemIds: [those that were in the album]}`. NOT_FOUND when none was.
    void removeAlbumItems(const QString &albumId, const QStringList &itemIds, Reply reply);
    /// Takes back an add (the quick undo): no removal of its own, so an open one keeps its hold and
    /// its undo, and the post is released at once when nothing else keeps it. `{removed: true}`.
    /// NOT_FOUND when it is not in the album.
    void takeBackAlbumItem(const QString &albumId, const QString &itemId, Reply reply);

    // ---- saved searches ----
    /// `{savedSearches: [savedSearch]}`, newest first; `q` filters by name, `type` by kind (empty:
    /// all). BAD_REQUEST for an unknown type.
    void listSavedSearches(const QString &q, const QString &type, Reply reply);
    /// The saved search map. NOT_FOUND.
    void getSavedSearch(const QString &id, Reply reply);
    /// Same as getSavedSearch; called when a saved search is opened.
    void openSavedSearch(const QString &id, Reply reply);
    /// The saved search with exactly this applied search (`{query, rating, media, sort,
    /// postedFrom?, postedTo?}`), or null data.
    void matchSavedSearch(const QJsonObject &applied, Reply reply);
    /// Saves `applied`. `type` empty means "search"; `name` null means "use the query".
    /// CONFLICT with `matchId` in `extra` when the same applied search is already saved.
    void createSavedSearch(const QJsonObject &applied, const QString &type, const QString &name,
                           Reply reply);
    /// Renames and/or retypes (null name / empty type: unchanged; not both).
    void updateSavedSearch(const QString &id, const QString &name, const QString &type,
                           Reply reply);
    void deleteSavedSearch(const QString &id, Reply reply);
    /// Manual cover: four remote post (or item) ids, empty for an unset slot. In a safe workspace
    /// a slot that is not known to be General is refused.
    void setSavedSearchCover(const QString &id, const QStringList &slotIds, Reply reply);
    /// The same with `images` (by slot), the pictures of posts that are not in the library: a small
    /// preview of each is stored with the cover.
    struct CoverImage {
        QString mediaRef;
        collection::CoverPost post;
    };
    void setPicturedSavedSearchCover(const QString &id, const QStringList &slotIds,
                                     const QHash<QString, CoverImage> &images, Reply reply);

    /// Fills in the cover of a saved search that has none from its first results; it then stays.
    /// Does nothing in a safe workspace, whose results leave posts out.
    void fillSavedSearchCover(const QString &id, const QList<collection::CoverWorker::Sample> &samples);

    /// Call after a post was added to an album: recalculates the automatic cover (no-op for manual
    /// or stopped covers).
    void refreshAutomaticCover(const QString &albumId);
    /// Call after a deleted album came back: gives the posts on its cover their small previews
    /// again, which outlive the posts.
    void keepCoverPreviews(const QString &albumId, const QStringList &slotIds);
    /// Call when a saved search was opened with fetched results (id + image file or bytes).
    void refreshSavedSearchCover(const QString &id, const QList<cover::Candidate> &results);

    collection::CoverWorker &covers() { return m_covers; }
    /// Tests inject a fixed clock.
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }
    qint64 now() const { return m_clock(); }

private:
    /// Runs `work` on the DbThread, then replies on this thread. A successful result emits
    /// `Backend::changed` for each of `kinds`.
    /// Pure reads: on the DB reader thread, beside writes.
    void readDb(Reply reply, std::function<Result(QSqlDatabase &)> work);
    void runDb(Reply reply, std::function<Result(QSqlDatabase &)> work,
               const QStringList &kinds = {}, std::function<void(const Result &)> after = {});

    collection::CoverWorker m_covers;
    std::function<qint64()> m_clock;
};

} // namespace panbooru::backend
