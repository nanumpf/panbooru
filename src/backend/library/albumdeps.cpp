#include "backend/library/albumdeps.h"

#include "backend/library/collectionsql.h"
#include "backend/library/itemservice.h"
#include "backend/library/itemstore.h"
#include "backend/library/removal.h"
#include "backend/library/search.h"
#include "backend/library/sqlutil.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>
#include <QUrl>

namespace panbooru::backend::collection
{
namespace
{

QJsonObject parseObject(const QString &text)
{
    return QJsonDocument::fromJson(text.toUtf8()).object();
}

QString resolveStored(const DataPaths &paths, const QString &relativePath)
{
    if (relativePath.isEmpty() || relativePath.startsWith(QLatin1Char('/')) ||
        relativePath.contains(QLatin1String("..")))
        return {};
    for (const QString &base : {paths.root, paths.originals()}) {
        const QString candidate = base + QLatin1Char('/') + relativePath;
        if (QFileInfo::exists(candidate))
            return candidate;
    }
    return {};
}

AlbumItemSaver &saverHook()
{
    static AlbumItemSaver saver;
    return saver;
}

} // namespace

SearchedPosts searchAlbumPosts(QSqlDatabase &db, const QString &albumId, const QString &query,
                               const QString &sort, qint64 seed, bool safe,
                               const library::SearchBlacklist &blacklist)
{
    library::SearchSpec spec;
    spec.scope = library::SearchSpec::Scope::Album;
    spec.albumId = albumId;
    spec.query = query;
    spec.sort = sort;
    spec.seed = seed;
    spec.safeOnly = safe;
    spec.blacklist = blacklist;
    const library::SearchResult found = library::searchItems(db, spec);
    return {library::presentItems(found.rows), found.explanation};
}

QJsonArray albumPostsJson(QSqlDatabase &db, const QString &albumId, bool safe,
                          const core::BlacklistList &blacklist)
{
    return searchAlbumPosts(db, albumId, {}, QStringLiteral("Date added"), 0, safe,
                            {library::SearchBlacklist::Mode::Blur, blacklist})
        .posts;
}

QJsonArray suggestAlbumTags(QSqlDatabase &db, const QString &albumId, const QString &pattern,
                            bool safe)
{
    QJsonArray out;
    for (const library::TagSuggestion &tag :
         library::suggestTags(db, library::SearchSpec::Scope::Album, albumId, pattern, safe))
        out.append(QJsonObject{{"name", tag.name}, {"count", tag.count}, {"category", tag.category}});
    return out;
}

bool inAlbum(QSqlDatabase &db, const QString &albumId, const QString &itemId)
{
    return exec(db, "select 1 from album_items where album_id = ? and item_id = ?",
                {albumId, itemId})
        .next();
}

QStringList removeAlbumMemberships(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
                                   const QStringList &itemIds, qint64 now)
{
    QList<library::MembershipRemoval> removals;
    for (const QString &id : itemIds)
        removals.append({id, QStringLiteral("album"), albumId});
    QStringList released;
    QStringList removed;
    library::removeMemberships(db, removals, now, &released, &removed);
    library::releaseFiles(paths.root, released);
    return removed;
}

bool takeBackAlbumMembership(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
                             const QString &itemId, qint64 now)
{
    QStringList released = library::expireRemovals(db, now);
    bool taken = false;
    {
        library::Transaction tx(db);
        taken = exec(db, "delete from album_items where album_id = ? and item_id = ?",
                     {albumId, itemId})
                    .numRowsAffected() > 0;
        if (taken) {
            exec(db, "update albums set updated_at = ? where id = ?", {now, albumId});
            released += library::unheldPaths(db, {itemId});
        }
        if (!tx.commit())
            return false;
    }
    library::releaseFiles(paths.root, released);
    return taken;
}

int releaseUnretainedItems(QSqlDatabase &db, const DataPaths &paths, const QStringList &itemIds)
{
    const QSet<QString> unique(itemIds.begin(), itemIds.end());
    const auto present = [&] {
        int count = 0;
        for (const QString &id : unique)
            if (exec(db, "select 1 from saved_items where id = ?", {id}).next())
                ++count;
        return count;
    };
    const int before = present();
    QStringList released;
    {
        library::Transaction tx(db);
        released = library::unretainedPaths(db, itemIds);
        if (!tx.commit())
            return 0;
    }
    library::releaseFiles(paths.root, released);
    return before - present();
}

QString itemImagePath(QSqlDatabase &db, const DataPaths &paths, const QString &itemId)
{
    QSqlQuery snapshot = exec(db,
                              "select post_snapshots.snapshot from saved_items join "
                              "post_snapshots on post_snapshots.id = saved_items.snapshot_id "
                              "where saved_items.id = ?",
                              {itemId});
    if (snapshot.next()) {
        const QString fileUrl = parseObject(snapshot.value(0).toString()).value("fileUrl").toString();
        QUrl url(fileUrl);
        if (url.isValid() && !fileUrl.isEmpty()) {
            url.setQuery(QString());
            url.setFragment(QString());
            url.setUserInfo(QString());
            QSqlQuery derivative =
                exec(db,
                     "select relative_path from derivatives where source_identity = ? and recipe "
                     "= 'thumb'",
                     {url.toString(QUrl::FullyEncoded)});
            if (derivative.next())
                if (const QString path = resolveStored(paths, derivative.value(0).toString());
                    !path.isEmpty())
                    return path;
        }
    }
    QSqlQuery original = exec(db,
                              "select media_objects.relative_path from saved_items join "
                              "media_objects on media_objects.id = saved_items.media_id where "
                              "saved_items.id = ? and media_objects.state = 'ready'",
                              {itemId});
    if (original.next())
        if (const QString path = resolveStored(paths, original.value(0).toString()); !path.isEmpty())
            return path;
    for (const char *extension : {"webp", "png"}) {
        const QString preview = paths.coverPreviews() + QLatin1Char('/') + itemId +
                                QLatin1Char('.') + QLatin1String(extension);
        if (QFileInfo::exists(preview))
            return preview;
    }
    return {};
}

void setAlbumItemSaver(AlbumItemSaver saver)
{
    saverHook() = std::move(saver);
}

AlbumSave saveAlbumItem(QSqlDatabase &db, const QJsonObject &body, const QString &albumId,
                        qint64 now)
{
    if (saverHook())
        return saverHook()(db, body, albumId, now);
    const library::SaveRequest request = library::parseSaveRequest(body);
    if (request.valid && !request.itemId.isEmpty()) {
        // A library item: join the album as it is (no re-save, so no dedupe by metadata hash).
        QSqlQuery item = exec(db,
                              "select coalesce(media_objects.state, '') from saved_items left join "
                              "media_objects on media_objects.id = saved_items.media_id where "
                              "saved_items.id = ?",
                              {request.itemId});
        if (item.next()) {
            const bool ready = item.value(0).toString() == QLatin1String("ready");
            QSqlQuery inserted = exec(db,
                                      "insert into album_items (album_id, item_id, added_at) values "
                                      "(?, ?, ?) on conflict (album_id, item_id) do nothing",
                                      {albumId, request.itemId, now});
            if (failed(inserted))
                return {Result::notStored(), false};
            const bool added = inserted.numRowsAffected() > 0;
            if (added)
                exec(db, "update albums set updated_at = ? where id = ?", {now, albumId});
            library::restartOriginal(db, request.itemId, request.copyUrl);
            return {Result::success(QJsonObject{{"itemId", request.itemId},
                                                {"membership", "album"},
                                                {"original", ready ? "ready" : "queued"}}),
                    added};
        }
        // Purged since the post was shown: saved again below.
    }
    library::PostMetadata metadata;
    if (!library::resolveSaveRequest(db, request, &metadata) || !library::validMetadata(metadata))
        return {Result::badRequest(QStringLiteral("Post metadata is invalid")), false};
    const library::SaveResult saved = library::saveAlbumMembership(db, metadata, albumId, now);
    if (!saved.ok)
        return {Result::notStored(), false};
    library::restartOriginal(db, saved.itemId, request.copyUrl);
    return {Result::success(QJsonObject{{"itemId", saved.itemId},
                                        {"membership", saved.membership},
                                        {"original", saved.original}}),
            saved.added};
}

} // namespace panbooru::backend::collection
