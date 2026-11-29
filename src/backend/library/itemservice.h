#pragma once

#include "backend/backend.h"
#include "itemstore.h"

#include <QJsonValue>
#include <memory>

namespace panbooru::backend::library
{

/// A parsed "save this post" request body. Accepted shapes (all keep the legacy field names):
///   {remoteId, tags[], width, height, rating?, score?, fileSize?, postedAt?, mediaRef | fileUrl,
///    previewUrl?}            a post from exploration. `mediaRef` is the remote ref ("r:...") the
///                            source service handed out; or send `fileUrl` explicitly (wins).
///   {itemId} or {mediaRef: "i:<id>"}   an item already in the library (e.g. add it to an album).
/// The body is the normalized post snapshot of the source service (docs/api/source/search.json);
/// nothing here talks to the network.
struct SaveRequest {
    bool valid = false;
    QString error;
    QString itemId;          ///< Set for library-item requests; resolve with `resolveSaveRequest`.
    PostMetadata metadata;   ///< Set for post requests.
};

SaveRequest parseSaveRequest(const QJsonValue &body);

/// On the DB thread: yields the metadata to save (for item requests, read from the stored
/// snapshot). False when the item is unknown or its snapshot unusable.
bool resolveSaveRequest(QSqlDatabase &db, const SaveRequest &request, PostMetadata *out);

/// Safe mode (docs/SAFE-MODE-PLAN.md): true when the post a save request names is rated General
/// (the stored item for library-item requests, the request's own rating otherwise). False for an
/// invalid request.
bool isSafeSaveRequest(QSqlDatabase &db, const QJsonValue &body);

/// Favorites, favorites lookup/suggestions, undoable removals and the Favorites page data.
///
///   POST   /api/library/favorites                 -> {itemId, membership:"favorite", original}
///   GET    /api/library/favorites/lookup?remoteId= (repeatable) -> {favorites:[{remoteId,itemId}]}
///   GET    /api/library/favorites/suggestions?pattern= -> {suggestions:[{name,count}]}
///   DELETE /api/library/favorites/:id             -> {removed:true}   (404 when not a favorite)
///   POST   /api/library/removals/:id/undo         -> {restored:true, previews:[src]}
///   PAGEDATA /favorites?q=&sort=                  -> {layout, page:{favorites,query,searched,explanation,sort}}
///
/// Emits `Backend::changed("favorites")` and `changed("items")` after mutations (and "albums" when
/// an undo restored album memberships, "jobs" when a save queued a download).
///
/// For other services: `saveAlbumMembership`, `removeMemberships` (itemstore.h), `searchItems`
/// (search.h), `itemToJson` (itemjson.h) and the removal functions (removal.h) are plain functions
/// to call on the DB thread. Providers for the PAGEDATA layout are in layout.h.
class ItemService : public Service
{
    Q_OBJECT
public:
    explicit ItemService(Backend &backend);
    ~ItemService() override;
    void registerRoutes(Router &router) override;
};

} // namespace panbooru::backend::library
