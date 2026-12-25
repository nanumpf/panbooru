#include "itemservice.h"

#include "backend/library/albumservice.h"
#include "backend/library/coverstate.h"
#include "backend/media/mediaref.h"
#include "itemjson.h"
#include "removal.h"
#include "search.h"
#include "sqlutil.h"
#include "tagrefresh.h"

#include "core/collectionsort.h"
#include "core/postkey.h"
#include "core/safemode.h"
#include "safesql.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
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
    req.copyUrl = body.value(QLatin1String("copyUrl")).toString();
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
            req.itemId = ref.itemId;
            if (!hasRemoteId) {
                req.valid = true;
                return req;
            }
        }
        if (ref.kind == MediaRef::Kind::Remote) {
            // Legacy refs carry the URL; hashed ones were resolved by the caller (withFileUrl).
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
    const core::PostKey key = core::PostKey::parse(
        remote.isString()
            ? remote.toString()
            : (remote.isDouble() ? QString::number(remote.toDouble(), 'f', 0) : QString()));
    m.source = key.booru;
    m.remoteId = key.id;
    m.md5 = body.value(QLatin1String("md5")).toString();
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
    // An item's file is known from the item, or from what it left (resolveSaveRequest).
    if (req.itemId.isEmpty() && !validMetadata(m)) {
        req.error = QStringLiteral("Post metadata is invalid");
        return req;
    }
    req.valid = true;
    req.metadata = m;
    if (req.itemId.isEmpty())
        req.copyUrl = m.fileUrl;
    return req;
}

QJsonObject withPostMd5(const PostHashes &hashes, QJsonObject body)
{
    const QJsonValue remote = body.value(QLatin1String("remoteId"));
    const QString key =
        remote.isDouble() ? QString::number(remote.toDouble(), 'f', 0) : remote.toString();
    const QString md5 = key.isEmpty() ? QString() : hashes.md5(key);
    if (!md5.isEmpty())
        body.insert(QStringLiteral("md5"), md5);
    return body;
}

QList<PostRef> postRefs(const PostHashes &hashes, const QStringList &keys)
{
    QList<PostRef> refs;
    refs.reserve(keys.size());
    for (const QString &key : keys)
        refs.append({key, hashes.md5(key)});
    return refs;
}

bool resolveSaveRequest(QSqlDatabase &db, const SaveRequest &request, PostMetadata *out)
{
    if (!request.valid)
        return false;
    if (request.itemId.isEmpty()) {
        *out = request.metadata;
        return true;
    }
    if (metadataFromItem(db, request.itemId, out))
        return true;
    // Purged since the post was shown: saved from the post, as if it had never been in the library.
    // The item may have been another booru's post of the same file: only the URLs of this one's.
    PostMetadata metadata = request.metadata;
    const RemoteMedia::ItemUrls purged =
        RemoteMedia::purged(db, request.itemId).value(metadata.source);
    metadata.fileUrl = purged.fileUrl;
    if (metadata.previewUrl.isEmpty())
        metadata.previewUrl = purged.previewUrl;
    if (!validMetadata(metadata))
        return false;
    *out = metadata;
    return true;
}

bool isSafeSaveRequest(QSqlDatabase &db, const QJsonValue &body)
{
    const SaveRequest request = parseSaveRequest(body);
    if (!request.valid)
        return false;
    if (!request.itemId.isEmpty() && RemoteMedia::purged(db, request.itemId).isEmpty())
        return isSafeItem(db, request.itemId);
    return core::isSafeRating(request.metadata.rating);
}

ItemService::ItemService(Backend &backend) : Service(backend) {}

void ItemService::addFavorite(const QJsonObject &body, Reply reply)
{
    if (refuseWrite(reply))
        return;
    // A remote post names its file by an opaque ref; the URL behind it is backend-only.
    const QJsonObject post =
        withPostMd5(backend().postHashes(), backend().remoteMedia().withFileUrl(body));
    const SaveRequest save = parseSaveRequest(post);
    if (!save.valid) {
        reply(Result::badRequest(save.error));
        return;
    }
    struct Out {
        SaveResult saved;
        bool resolved = true;
        QString remoteId;
    };
    auto out = std::make_shared<Out>();
    const bool safe = backend().safeMode();
    backend().db().run(
        [save, out, safe, post](QSqlDatabase &db) {
            PostMetadata meta;
            // A safe workspace can only favorite what it can see.
            if ((safe && !isSafeSaveRequest(db, post)) || !resolveSaveRequest(db, save, &meta) ||
                !validMetadata(meta)) {
                out->resolved = false;
                return;
            }
            out->saved = saveFavorite(db, meta, QDateTime::currentMSecsSinceEpoch());
            if (out->saved.ok)
                restartOriginal(db, out->saved.itemId, save.copyUrl);
            out->remoteId = core::PostKey{meta.source, meta.remoteId}.toString();
        },
        this,
        [this, out, reply] {
            if (!out->resolved || !out->saved.ok) {
                reply(out->resolved ? Result::notStored() : invalidPost());
                return;
            }
            emit backend().delta({LibraryDelta::Kind::FavoriteAdded, out->saved.itemId, out->remoteId, {}});
            emit backend().changed(QStringLiteral("favorites"));
            emit backend().changed(QStringLiteral("items"));
            emit backend().changed(QStringLiteral("jobs"));
            reply(Result::success(saveJson(out->saved)));
        });
}

void ItemService::lookupFavorites(const QStringList &remoteIds, Reply reply)
{
    QStringList keys;
    QSet<QString> seen;
    for (const QString &key : remoteIds) {
        if (!seen.contains(key) && keys.size() < 500) {
            seen.insert(key);
            keys.append(key);
        }
    }
    const QList<PostRef> posts = postRefs(backend().postHashes(), keys);
    auto out = std::make_shared<QJsonArray>();
    const bool safe = backend().safeMode();
    backend().db().read(
        [posts, out, safe](QSqlDatabase &db) {
            QString within = QStringLiteral(
                "exists (select 1 from favorites where favorites.item_id = saved_items.id)");
            if (safe)
                within += QStringLiteral(" and ") + safeItemSql(QStringLiteral("saved_items.id"));
            const QHash<QString, QString> items = itemsForPosts(db, posts, within);
            for (const PostRef &post : posts)
                if (const auto it = items.constFind(post.key); it != items.constEnd())
                    out->append(QJsonObject{{QStringLiteral("remoteId"), post.key},
                                            {QStringLiteral("itemId"), *it}});
        },
        this,
        [out, reply] { reply(Result::success(QJsonObject{{QStringLiteral("favorites"), *out}})); });
}

void ItemService::favoriteSuggestions(const QString &pattern, Reply reply)
{
    auto out = std::make_shared<QJsonArray>();
    const bool safe = backend().safeMode();
    backend().db().read(
        [pattern, out, safe](QSqlDatabase &db) {
            for (const TagSuggestion &s : suggestTags(db, SearchSpec::Scope::Favorites, {}, pattern, safe))
                out->append(QJsonObject{{QStringLiteral("name"), s.name},
                                        {QStringLiteral("count"), s.count},
                                        {QStringLiteral("category"), s.category}});
        },
        this,
        [out, reply] { reply(Result::success(QJsonObject{{QStringLiteral("suggestions"), *out}})); });
}

void ItemService::cachedTagCategories(const QStringList &names, Reply reply)
{
    auto out = std::make_shared<QJsonObject>();
    backend().db().read([names, out](QSqlDatabase &db) { *out = library::cachedTagCategories(db, names); },
                        this, [out, reply] {
                            reply(Result::success(QJsonObject{{QStringLiteral("categories"), *out}}));
                        });
}

void ItemService::removeFavorite(const QString &itemId, Reply reply)
{
    removeFavorites({itemId}, std::move(reply));
}

void ItemService::removeFavorites(const QStringList &itemIds, Reply reply)
{
    if (refuseWrite(reply))
        return;
    struct Out {
        QStringList itemIds;
        QStringList remoteIds; ///< Post key of each of `itemIds`.
        bool unstored = false; ///< Nothing was removed though there was something to remove.
    };
    auto out = std::make_shared<Out>();
    const bool safe = backend().safeMode();
    const QString root = backend().paths().root;
    backend().db().run(
        [itemIds, out, safe, root](QSqlDatabase &db) {
            QList<MembershipRemoval> removals;
            for (const QString &id : itemIds)
                if (!safe || isSafeItem(db, id)) // not visible here: reads as not a favorite
                    removals.append({id, QStringLiteral("favorite"), {}});
            if (removals.isEmpty())
                return;
            QStringList released;
            if (!removeMemberships(db, removals, QDateTime::currentMSecsSinceEpoch(), &released,
                                   &out->itemIds))
                for (const MembershipRemoval &r : std::as_const(removals))
                    out->unstored =
                        out->unstored ||
                        exists(db, QStringLiteral("select 1 from favorites where item_id = ?"),
                               {r.itemId});
            releaseFiles(root, released);
            for (const QString &id : std::as_const(out->itemIds)) {
                QSqlQuery q(db);
                QString key;
                if (run(db, QStringLiteral("select source, remote_id from saved_items where id = ?"),
                        {id}, &q) &&
                    q.next())
                    key = core::PostKey{q.value(0).toString(), q.value(1).toString()}.toString();
                out->remoteIds.append(key);
            }
        },
        this,
        [this, out, reply] {
            if (out->itemIds.isEmpty()) {
                reply(out->unstored ? Result::notStored()
                                    : Result::notFound(QStringLiteral("Favorite was not found")));
                return;
            }
            for (qsizetype i = 0; i < out->itemIds.size(); ++i)
                emit backend().delta({LibraryDelta::Kind::FavoriteRemoved, out->itemIds.at(i),
                                      out->remoteIds.at(i), {}});
            emit backend().changed(QStringLiteral("favorites"));
            emit backend().changed(QStringLiteral("items"));
            reply(Result::success(
                QJsonObject{{QStringLiteral("removed"), true},
                            {QStringLiteral("itemIds"), QJsonArray::fromStringList(out->itemIds)}}));
        });
}

void ItemService::currentRemoval(Reply reply)
{
    auto id = std::make_shared<QString>();
    // A backup copies the originals it has listed: an expired removal is purged after it.
    const bool purge = !backend().inMaintenance();
    const DataPaths paths = backend().paths();
    backend().db().run(
        [id, purge, paths](QSqlDatabase &db) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (purge) {
                releaseFiles(paths.root, expireRemovals(db, now));
                collection::releaseUnreferencedCoverPreviews(db, paths); // of a deleted album
            }
            *id = openRemoval(db, now);
        },
        this,
        [id, reply] {
            reply(Result::success(QJsonObject{
                {QStringLiteral("removalId"), id->isEmpty() ? QJsonValue() : QJsonValue(*id)}}));
        });
}

void ItemService::undoRemoval(const QString &actionId, Reply reply)
{
    if (refuseWrite(reply))
        return;
    struct Out {
        UndoResult undo;
        bool unstored = false; ///< The removal is still there to be undone.
        QStringList coverSlots; ///< Of a deleted album that came back.
        QJsonArray previews;
        bool albums = false;
        QStringList albumIds; ///< Albums that got memberships back.
    };
    auto out = std::make_shared<Out>();
    const bool safe = backend().safeMode();
    const QString root = backend().paths().root;
    backend().db().run(
        [actionId, out, safe, root](QSqlDatabase &db) {
            // Which kinds are being restored decides what to announce.
            QSqlQuery q(db);
            run(db,
                QStringLiteral("select 1 from removal_memberships where action_id = ? and kind = 'album'"),
                {actionId}, &q);
            out->albums = q.next();
            q.finish();
            QStringList albumIds;
            if (out->albums) {
                run(db,
                    QStringLiteral("select distinct album_id from removal_memberships "
                                   "where action_id = ? and kind = 'album' and album_id is not null"),
                    {actionId}, &q);
                while (q.next())
                    albumIds.append(q.value(0).toString());
                q.finish();
            }
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            out->undo = library::undoRemoval(db, actionId, now);
            out->unstored =
                !out->undo.restored && !actionId.isEmpty() && openRemoval(db, now) == actionId;
            releaseFiles(root, out->undo.releasedPaths);
            if (out->undo.restored)
                out->albumIds = albumIds;
            if (!out->undo.albumId.isEmpty()) { // a deleted album came back
                out->albums = true;
                if (!out->albumIds.contains(out->undo.albumId))
                    out->albumIds.append(out->undo.albumId);
                run(db,
                    QStringLiteral("select cover_primary, cover_support_1, cover_support_2, "
                                   "cover_support_3 from albums where id = ?"),
                    {out->undo.albumId}, &q);
                if (q.next())
                    for (int i = 0; i < 4; ++i)
                        out->coverSlots.append(q.value(i).isNull() ? QString()
                                                                   : q.value(i).toString());
                q.finish();
            }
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
            if (!out->undo.restored) {
                reply(out->unstored
                          ? Result::notStored()
                          : Result::notFound(QStringLiteral("Removal can no longer be undone")));
                return;
            }
            emit backend().changed(QStringLiteral("favorites"));
            if (out->albums) {
                emit backend().changed(QStringLiteral("albums"));
                // Restored members can change an automatic cover (no-op otherwise).
                if (auto *albums = backend().service<AlbumService>()) {
                    for (const QString &id : out->albumIds)
                        albums->refreshAutomaticCover(id);
                    // Deleting the album released the previews of posts still in the library.
                    if (!out->coverSlots.isEmpty())
                        albums->keepCoverPreviews(out->undo.albumId, out->coverSlots);
                }
            }
            emit backend().changed(QStringLiteral("items"));
            if (out->undo.importEnded)
                emit backend().changed(QStringLiteral("imports"));
            reply(Result::success(QJsonObject{{QStringLiteral("restored"), true},
                                              {QStringLiteral("previews"), out->previews}}));
        });
}

void ItemService::itemsById(const QStringList &ids, Reply reply)
{
    itemsById(ids, SearchBlacklist::Mode::Show, std::move(reply));
}

void ItemService::itemsById(const QStringList &ids, SearchBlacklist::Mode mode, Reply reply)
{
    auto items = std::make_shared<QJsonArray>();
    const bool safe = backend().safeMode();
    const SearchBlacklist blacklist{mode, backend().blacklist()};
    backend().db().read(
        [ids, items, safe, blacklist](QSqlDatabase &db) {
            QList<SavedRow> rows;
            for (const QString &id : ids) {
                if (safe && !isSafeItem(db, id))
                    continue;
                SavedRow row;
                if (loadSavedRow(db, id, &row))
                    rows.append(row);
            }
            *items = presentItems(applyBlacklist(rows, blacklist));
        },
        this,
        [items, reply] { reply(Result::success(QJsonObject{{QStringLiteral("items"), *items}})); });
}

void ItemService::favoritesPage(const QString &query, const QString &sortArg, qint64 seed,
                                SearchBlacklist::Mode mode, Reply reply)
{
    const QString sort = core::collectionSort(sortArg);
    const bool searched = !query.isEmpty();
    auto page = std::make_shared<QJsonObject>();
    refreshSavedTags(backend()); // non-blocking; shows on the next load
    const bool safe = backend().safeMode();
    const SearchBlacklist blacklist{mode, backend().blacklist()};
    backend().db().read(
        [query, sort, seed, searched, page, safe, blacklist](QSqlDatabase &db) {
            SearchSpec spec;
            spec.query = query;
            spec.sort = sort;
            spec.seed = seed;
            spec.safeOnly = safe;
            spec.blacklist = blacklist;
            const SearchResult result = searchItems(db, spec);
            page->insert(QStringLiteral("favorites"), presentItems(result.rows));
            page->insert(QStringLiteral("query"), query);
            page->insert(QStringLiteral("searched"), searched);
            page->insert(QStringLiteral("explanation"), result.explanation);
            page->insert(QStringLiteral("sort"), sort);
        },
        this, [page, reply] { reply(Result::success(*page)); });
}

} // namespace panbooru::backend::library
