#include "itemservice.h"

#include "backend/library/albumservice.h"
#include "backend/media/mediaref.h"
#include "itemjson.h"
#include "layout.h"
#include "removal.h"
#include "search.h"
#include "sqlutil.h"
#include "tagrefresh.h"

#include "core/collectionsort.h"
#include "core/safemode.h"
#include "safesql.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QUrl>
#include <cmath>
#include <memory>

namespace panbooru::backend::library
{
namespace
{
double numberOf(const QJsonValue &v)
{
    if (v.isDouble())
        return v.toDouble();
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().trimmed().toDouble(&ok);
        return ok ? d : std::nan("");
    }
    return std::nan("");
}

std::optional<double> optionalNumber(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    if (v.isDouble() && std::isfinite(v.toDouble()))
        return v.toDouble();
    return std::nullopt;
}

Result invalidPost()
{
    return Result::badRequest(QStringLiteral("Post metadata is invalid"));
}

QJsonObject saveJson(const SaveResult &r)
{
    return {{QStringLiteral("itemId"), r.itemId},
            {QStringLiteral("membership"), r.membership},
            {QStringLiteral("original"), r.original}};
}
} // namespace

SaveRequest parseSaveRequest(const QJsonValue &bodyValue)
{
    SaveRequest req;
    if (!bodyValue.isObject()) {
        req.error = QStringLiteral("Post metadata is invalid");
        return req;
    }
    const QJsonObject body = bodyValue.toObject();
    const QString itemId = body.value(QLatin1String("itemId")).toString();
    const QString mediaRef = body.value(QLatin1String("mediaRef")).toString();
    const bool hasRemoteId =
        body.value(QLatin1String("remoteId")).isString() || body.value(QLatin1String("remoteId")).isDouble();
    if (!itemId.isEmpty() && !hasRemoteId) {
        req.valid = true;
        req.itemId = itemId;
        return req;
    }
    QString fileUrl = body.value(QLatin1String("fileUrl")).toString();
    if (!mediaRef.isEmpty() && fileUrl.isEmpty()) {
        const MediaRef ref = MediaRef::parse(mediaRef);
        if (ref.kind == MediaRef::Kind::Item) {
            req.valid = true;
            req.itemId = ref.itemId;
            return req;
        }
        if (ref.kind == MediaRef::Kind::Remote) {
            fileUrl = QString::fromLatin1(ref.url.toEncoded());
        } else if (!hasRemoteId) {
            // A bare library item id (CollectionData.toPost sets mediaRef = id).
            req.valid = true;
            req.itemId = mediaRef;
            return req;
        }
    }
    PostMetadata m;
    const QJsonValue remote = body.value(QLatin1String("remoteId"));
    m.remoteId = remote.isString() ? remote.toString()
                                   : (remote.isDouble() ? QString::number(remote.toDouble(), 'f', 0) : QString());
    for (const QJsonValue &tag : body.value(QLatin1String("tags")).toArray())
        if (tag.isString())
            m.tags.append(tag.toString());
    m.width = numberOf(body.value(QLatin1String("width")));
    m.height = numberOf(body.value(QLatin1String("height")));
    m.fileUrl = fileUrl;
    m.previewUrl = body.value(QLatin1String("previewUrl")).toString();
    m.rating = body.value(QLatin1String("rating")).toString().trimmed();
    m.score = optionalNumber(body, "score");
    m.fileSize = optionalNumber(body, "fileSize");
    if (m.fileSize && *m.fileSize < 0)
        m.fileSize.reset();
    m.postedAt = optionalNumber(body, "postedAt");
    if (!validMetadata(m)) {
        req.error = QStringLiteral("Post metadata is invalid");
        return req;
    }
    req.valid = true;
    req.metadata = m;
    return req;
}

bool resolveSaveRequest(QSqlDatabase &db, const SaveRequest &request, PostMetadata *out)
{
    if (!request.valid)
        return false;
    if (request.itemId.isEmpty()) {
        *out = request.metadata;
        return true;
    }
    return metadataFromItem(db, request.itemId, out);
}

bool isSafeSaveRequest(QSqlDatabase &db, const QJsonValue &body)
{
    const SaveRequest request = parseSaveRequest(body);
    if (!request.valid)
        return false;
    if (!request.itemId.isEmpty())
        return isSafeItem(db, request.itemId);
    return core::isSafeRating(request.metadata.rating);
}

ItemService::ItemService(Backend &backend) : Service(backend)
{
    // `removalId` of the PAGEDATA layout: the open removal the global Undo can still restore.
    registerLayoutProvider(
        QStringLiteral("removal"),
        [this](std::function<void(QJsonObject)> cb) {
            auto out = std::make_shared<QJsonObject>();
            auto released = std::make_shared<QStringList>();
            this->backend().db().run(
                [out, released](QSqlDatabase &db) {
                    *released = expireRemovals(db, QDateTime::currentMSecsSinceEpoch());
                    const QString id = openRemoval(db);
                    out->insert(QStringLiteral("removalId"), id.isEmpty() ? QJsonValue() : QJsonValue(id));
                },
                this,
                [this, out, released, cb = std::move(cb)] {
                    releaseFiles(this->backend().paths().root, *released);
                    cb(*out);
                });
        },
        this);
}

ItemService::~ItemService()
{
    unregisterLayoutProviders(this);
}

void ItemService::registerRoutes(Router &router)
{
    router.add(QStringLiteral("POST"), QStringLiteral("/api/library/favorites"),
               [this](const Request &req, Reply reply) {
                   const SaveRequest save = parseSaveRequest(req.body);
                   if (!save.valid) {
                       reply(Result::badRequest(save.error));
                       return;
                   }
                   struct Out {
                       SaveResult saved;
                       bool resolved = true;
                   };
                   auto out = std::make_shared<Out>();
                   const bool safe = backend().safeMode();
                   const QJsonValue body = req.body;
                   backend().db().run(
                       [save, out, safe, body](QSqlDatabase &db) {
                           PostMetadata meta;
                           // A safe workspace can only favorite what it can see.
                           if ((safe && !isSafeSaveRequest(db, body)) ||
                               !resolveSaveRequest(db, save, &meta)) {
                               out->resolved = false;
                               return;
                           }
                           out->saved = saveFavorite(db, meta, QDateTime::currentMSecsSinceEpoch());
                       },
                       this,
                       [this, out, reply] {
                           if (!out->resolved || !out->saved.ok) {
                               reply(invalidPost());
                               return;
                           }
                           emit backend().changed(QStringLiteral("favorites"));
                           emit backend().changed(QStringLiteral("items"));
                           emit backend().changed(QStringLiteral("jobs"));
                           reply(Result::success(saveJson(out->saved)));
                       });
               });

    router.add(QStringLiteral("GET"), QStringLiteral("/api/library/favorites/lookup"),
               [this](const Request &req, Reply reply) {
                   QStringList ids;
                   QSet<QString> seen;
                   for (const QString &id : req.query.allQueryItemValues(QStringLiteral("remoteId"), QUrl::FullyDecoded)) {
                       if (!seen.contains(id) && ids.size() < 500) {
                           seen.insert(id);
                           ids.append(id);
                       }
                   }
                   auto out = std::make_shared<QJsonArray>();
                   const bool safe = backend().safeMode();
                   backend().db().run(
                       [ids, out, safe](QSqlDatabase &db) {
                           const QString safeOnly =
                               safe ? QStringLiteral(" and ") + safeItemSql(QStringLiteral("saved_items.id"))
                                    : QString();
                           for (int start = 0; start < ids.size(); start += 200) {
                               const QStringList chunk = ids.mid(start, 200);
                               QSqlQuery q(db);
                               q.prepare(QStringLiteral("select saved_items.remote_id, saved_items.id from favorites "
                                                        "join saved_items on saved_items.id = favorites.item_id "
                                                        "where saved_items.source = 'gelbooru' and "
                                                        "saved_items.remote_id in (%1)%2")
                                             .arg(QStringList(chunk.size(), QStringLiteral("?")).join(u','),
                                                  safeOnly));
                               for (const QString &id : chunk)
                                   q.addBindValue(id);
                               if (!q.exec())
                                   continue;
                               while (q.next())
                                   out->append(QJsonObject{{QStringLiteral("remoteId"), q.value(0).toString()},
                                                           {QStringLiteral("itemId"), q.value(1).toString()}});
                           }
                       },
                       this,
                       [out, reply] {
                           reply(Result::success(QJsonObject{{QStringLiteral("favorites"), *out}}));
                       });
               });

    router.add(QStringLiteral("GET"), QStringLiteral("/api/library/favorites/suggestions"),
               [this](const Request &req, Reply reply) {
                   const QString pattern = req.query.queryItemValue(QStringLiteral("pattern"), QUrl::FullyDecoded);
                   auto out = std::make_shared<QJsonArray>();
                   const bool safe = backend().safeMode();
                   backend().db().run(
                       [pattern, out, safe](QSqlDatabase &db) {
                           for (const TagSuggestion &s :
                                suggestTags(db, SearchSpec::Scope::Favorites, {}, pattern, safe))
                               out->append(QJsonObject{{QStringLiteral("name"), s.name},
                                                       {QStringLiteral("count"), s.count}});
                       },
                       this,
                       [out, reply] {
                           reply(Result::success(QJsonObject{{QStringLiteral("suggestions"), *out}}));
                       });
               });

    router.add(QStringLiteral("DELETE"), QStringLiteral("/api/library/favorites/:id"),
               [this](const Request &req, Reply reply) {
                   const QString itemId = req.params.value(QStringLiteral("id")).toString();
                   auto removed = std::make_shared<bool>(false);
                   auto paths = std::make_shared<QStringList>();
                   const bool safe = backend().safeMode();
                   backend().db().run(
                       [itemId, removed, paths, safe](QSqlDatabase &db) {
                           if (safe && !isSafeItem(db, itemId))
                               return; // not visible here: reads as not a favorite
                           *removed = removeMemberships(
                               db, {{itemId, QStringLiteral("favorite"), {}}},
                               QDateTime::currentMSecsSinceEpoch(), paths.get());
                       },
                       this,
                       [this, removed, paths, reply] {
                           releaseFiles(backend().paths().root, *paths);
                           if (!*removed) {
                               reply(Result::notFound(QStringLiteral("Favorite was not found")));
                               return;
                           }
                           emit backend().changed(QStringLiteral("favorites"));
                           emit backend().changed(QStringLiteral("items"));
                           reply(Result::success(QJsonObject{{QStringLiteral("removed"), true}}));
                       });
               });

    router.add(QStringLiteral("POST"), QStringLiteral("/api/library/removals/:id/undo"),
               [this](const Request &req, Reply reply) {
                   const QString actionId = req.params.value(QStringLiteral("id")).toString();
                   struct Out {
                       UndoResult undo;
                       QJsonArray previews;
                       bool albums = false;
                       QStringList albumIds; ///< Albums that got memberships back.
                   };
                   auto out = std::make_shared<Out>();
                   const bool safe = backend().safeMode();
                   backend().db().run(
                       [actionId, out, safe](QSqlDatabase &db) {
                           // Which kinds are being restored decides what to announce.
                           QSqlQuery q(db);
                           run(db,
                               QStringLiteral("select 1 from removal_memberships where action_id = ? "
                                              "and kind = 'album'"),
                               {actionId}, &q);
                           out->albums = q.next();
                           q.finish();
                           QStringList albumIds;
                           if (out->albums) {
                               run(db,
                                   QStringLiteral("select distinct album_id from removal_memberships "
                                                  "where action_id = ? and kind = 'album' and "
                                                  "album_id is not null"),
                                   {actionId}, &q);
                               while (q.next())
                                   albumIds.append(q.value(0).toString());
                               q.finish();
                           }
                           out->undo = undoRemoval(db, actionId, QDateTime::currentMSecsSinceEpoch());
                           if (out->undo.restored)
                               out->albumIds = albumIds;
                           for (const QString &id : out->undo.itemIds) {
                               if (safe && !isSafeItem(db, id))
                                   continue;
                               SavedRow row;
                               if (loadSavedRow(db, id, &row) && row.mediaState == QLatin1String("ready"))
                                   out->previews.append(QStringLiteral("/api/library/originals/") + id);
                           }
                       },
                       this,
                       [this, out, reply] {
                           releaseFiles(backend().paths().root, out->undo.releasedPaths);
                           if (!out->undo.restored) {
                               reply(Result::notFound(QStringLiteral("Removal can no longer be undone")));
                               return;
                           }
                           emit backend().changed(QStringLiteral("favorites"));
                           if (out->albums) {
                               emit backend().changed(QStringLiteral("albums"));
                               // Restored members can change an automatic cover (no-op otherwise).
                               if (auto *albums = backend().service<AlbumService>())
                                   for (const QString &id : out->albumIds)
                                       albums->refreshAutomaticCover(id);
                           }
                           emit backend().changed(QStringLiteral("items"));
                           reply(Result::success(QJsonObject{{QStringLiteral("restored"), true},
                                                             {QStringLiteral("previews"), out->previews}}));
                       });
               });

    router.add(QStringLiteral("PAGEDATA"), QStringLiteral("/favorites"),
               [this](const Request &req, Reply reply) {
                   const bool searched = req.query.hasQueryItem(QStringLiteral("q"));
                   const QString q = req.query.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded);
                   const QString sort =
                       core::collectionSort(req.query.queryItemValue(QStringLiteral("sort"), QUrl::FullyDecoded));
                   auto page = std::make_shared<QJsonObject>();
                   refreshSavedTags(backend()); // non-blocking; shows on the next load
                   const bool safe = backend().safeMode();
                   backend().db().run(
                       [q, sort, searched, page, safe](QSqlDatabase &db) {
                           SearchSpec spec;
                           spec.query = q;
                           spec.sort = sort;
                           spec.safeOnly = safe;
                           const SearchResult result = searchItems(db, spec);
                           page->insert(QStringLiteral("favorites"), presentItems(db, result.rows));
                           page->insert(QStringLiteral("query"), q);
                           page->insert(QStringLiteral("searched"), searched);
                           page->insert(QStringLiteral("explanation"), result.explanation);
                           page->insert(QStringLiteral("sort"), sort);
                       },
                       this,
                       [page, reply] {
                           collectLayout([page, reply](QJsonObject layout) {
                               reply(Result::success(QJsonObject{{QStringLiteral("layout"), layout},
                                                                 {QStringLiteral("page"), *page}}));
                           });
                       });
               });

    // The settings page has no data of its own; the client reads the layout (`removalId`) here.
    router.add(QStringLiteral("PAGEDATA"), QStringLiteral("/settings"), [](const Request &, Reply reply) {
        collectLayout([reply](QJsonObject layout) {
            reply(Result::success(QJsonObject{{QStringLiteral("layout"), layout},
                                              {QStringLiteral("page"), QJsonObject()}}));
        });
    });
}

} // namespace panbooru::backend::library
