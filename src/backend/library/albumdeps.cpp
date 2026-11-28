#include "backend/library/albumdeps.h"

#include "backend/library/collectionsql.h"
#include "core/collectionsort.h"
#include "core/playable.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUuid>

#include <algorithm>

namespace panbooru::backend::collection
{
namespace
{

QJsonObject parseObject(const QString &text)
{
    return QJsonDocument::fromJson(text.toUtf8()).object();
}

bool isVideoUrl(const QString &fileUrl)
{
    static const QRegularExpression video(QStringLiteral(R"(\.(mp4|webm|mkv|mov|m4v|ogv)$)"),
                                          QRegularExpression::CaseInsensitiveOption);
    const QUrl url(fileUrl);
    return url.isValid() && video.match(url.path()).hasMatch();
}

QString availability(QSqlDatabase &db, const QString &itemId)
{
    QSqlQuery media = exec(db,
                           "select media_objects.state from saved_items join media_objects on "
                           "media_objects.id = saved_items.media_id where saved_items.id = ?",
                           {itemId});
    if (media.next() && media.value(0).toString() == QLatin1String("ready"))
        return QStringLiteral("ready");
    QSqlQuery job = exec(db, "select state, error from jobs where item_id = ? and kind = 'original'",
                         {itemId});
    if (job.next() && job.value(0).toString() == QLatin1String("failed") &&
        job.value(1).toString() == QLatin1String("unavailable"))
        return QStringLiteral("unavailable");
    return QStringLiteral("queued");
}

struct PostRow {
    QString id;
    QString source;
    QString remoteId;
    QString snapshot;
    qint64 addedAt = 0;
};

QJsonObject postJson(QSqlDatabase &db, const PostRow &row)
{
    const QJsonObject snapshot = parseObject(row.snapshot);
    QStringList names;
    for (const QJsonValue &tag : snapshot.value("tags").toArray())
        if (tag.isString())
            names.append(tag.toString());
    QJsonArray tagList;
    for (const QString &name : names) {
        QSqlQuery q = exec(db, "select category from source_tags where source = ? and name = ?",
                           {row.source, name});
        tagList.append(QJsonObject{{"name", name},
                                   {"category", q.next() ? q.value(0).toString()
                                                         : QStringLiteral("unknown")}});
    }
    const QString fileUrl = snapshot.value("fileUrl").toString();
    QJsonObject post{{"id", row.id},
                     {"remoteId", row.remoteId},
                     {"addedAt", double(row.addedAt)},
                     {"tags", names.join(QLatin1Char(' '))},
                     {"tagList", tagList},
                     {"src", QStringLiteral("/api/library/originals/") + row.id},
                     {"width", snapshot.value("width").toDouble(0)},
                     {"height", snapshot.value("height").toDouble(0)},
                     {"availability", availability(db, row.id)},
                     {"kind", isVideoUrl(fileUrl) ? QStringLiteral("video")
                                                  : QStringLiteral("image")},
                     {"mediaType", core::mediaTypeForPath(QUrl(fileUrl).path())}};
    const QString rating = snapshot.value("rating").toString();
    if (!rating.isEmpty())
        post.insert("rating", rating);
    if (snapshot.value("score").isDouble())
        post.insert("score", snapshot.value("score"));
    if (snapshot.value("fileSize").isDouble() && snapshot.value("fileSize").toDouble() >= 0)
        post.insert("fileSize", snapshot.value("fileSize"));
    if (snapshot.value("postedAt").isDouble())
        post.insert("postedAt", snapshot.value("postedAt"));
    return post;
}

QList<PostRow> albumRows(QSqlDatabase &db, const QString &albumId, const QString &sort)
{
    const QString order = core::collectionOrder(sort, QStringLiteral("album_items.added_at"));
    QSqlQuery q = exec(db,
                       "select saved_items.id, saved_items.source, saved_items.remote_id, "
                       "post_snapshots.snapshot, album_items.added_at from album_items "
                       "join saved_items on saved_items.id = album_items.item_id "
                       "join post_snapshots on post_snapshots.id = saved_items.snapshot_id "
                       "where album_items.album_id = ? order by " +
                           order,
                       {albumId});
    QList<PostRow> rows;
    while (q.next())
        rows.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                     q.value(3).toString(), q.value(4).toLongLong()});
    return rows;
}

QStringList tagNames(const QString &snapshot)
{
    QStringList names;
    for (const QJsonValue &tag : parseObject(snapshot).value("tags").toArray())
        if (tag.isString())
            names.append(tag.toString());
    return names;
}

/// Fallback tag query: whitespace-separated tags, `-tag` excludes, `*` is a wildcard.
bool matchesQuery(const QStringList &tags, const QStringList &terms)
{
    for (QString term : terms) {
        bool negate = false;
        if (term.startsWith(QLatin1Char('-')) && term.size() > 1) {
            negate = true;
            term.remove(0, 1);
        }
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(term),
                                    QRegularExpression::CaseInsensitiveOption);
        const bool found = std::any_of(tags.begin(), tags.end(), [&](const QString &tag) {
            return re.match(tag).hasMatch();
        });
        if (found == negate)
            return false;
    }
    return true;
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

/// Frees saved items nothing retains. Returns the stored paths of media files that went with them.
QStringList releaseRows(QSqlDatabase &db, const QStringList &itemIds, int *released)
{
    QStringList paths;
    for (const QString &itemId : QSet<QString>(itemIds.begin(), itemIds.end())) {
        if (exec(db, "select 1 from favorites where item_id = ?", {itemId}).next() ||
            exec(db, "select 1 from album_items where item_id = ?", {itemId}).next())
            continue;
        QSqlQuery item = exec(db, "select media_id from saved_items where id = ?", {itemId});
        if (!item.next())
            continue;
        const QString mediaId = item.value(0).toString();
        exec(db, "delete from jobs where item_id = ?", {itemId});
        exec(db, "delete from post_snapshots where item_id = ?", {itemId});
        exec(db, "update saved_items set media_id = null where id = ?", {itemId});
        exec(db, "delete from saved_items where id = ?", {itemId});
        if (released)
            ++*released;
        if (mediaId.isEmpty() ||
            exec(db, "select 1 from saved_items where media_id = ?", {mediaId}).next())
            continue;
        QSqlQuery media = exec(db, "select relative_path from media_objects where id = ?", {mediaId});
        const QString path = media.next() ? media.value(0).toString() : QString();
        exec(db, "delete from media_objects where id = ?", {mediaId});
        if (!path.isEmpty())
            paths.append(path);
    }
    return paths;
}

} // namespace

SearchedPosts searchAlbumPosts(QSqlDatabase &db, const QString &albumId, const QString &query,
                               const QString &sort)
{
    const QStringList terms = query.split(QRegularExpression(QStringLiteral(R"(\s+)")),
                                          Qt::SkipEmptyParts);
    SearchedPosts out;
    for (const PostRow &row : albumRows(db, albumId, sort)) {
        if (!terms.isEmpty() && !matchesQuery(tagNames(row.snapshot), terms))
            continue;
        out.posts.append(postJson(db, row));
    }
    return out;
}

QJsonArray albumPostsJson(QSqlDatabase &db, const QString &albumId)
{
    return searchAlbumPosts(db, albumId, {}, QStringLiteral("Date added")).posts;
}

QJsonArray suggestAlbumTags(QSqlDatabase &db, const QString &albumId, const QString &pattern)
{
    const QString prefix = pattern.trimmed().toLower();
    if (prefix.isEmpty())
        return {};
    QHash<QString, int> counts;
    for (const PostRow &row : albumRows(db, albumId, QStringLiteral("Date added"))) {
        const QStringList names = tagNames(row.snapshot);
        for (const QString &tag : QSet<QString>(names.begin(), names.end()))
            if (tag.toLower().startsWith(prefix))
                ++counts[tag];
    }
    QList<QPair<QString, int>> sorted;
    for (auto it = counts.begin(); it != counts.end(); ++it)
        sorted.append({it.key(), it.value()});
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second
                                    : QString::localeAwareCompare(a.first, b.first) < 0;
    });
    QJsonArray out;
    for (const auto &entry : sorted)
        out.append(QJsonObject{{"name", entry.first}, {"count", entry.second}});
    return out;
}

QString currentRemovalId(QSqlDatabase &db, qint64 now)
{
    QSqlQuery q = exec(db,
                       "select id from removal_actions where expires_at > ? order by removed_at "
                       "desc limit 1",
                       {now});
    return q.next() ? q.value(0).toString() : QString();
}

bool removeAlbumMembership(QSqlDatabase &db, const DataPaths &paths, const QString &albumId,
                           const QString &itemId, qint64 now)
{
    constexpr qint64 holdMs = 60'000;
    QStringList filePaths;
    bool removed = false;
    db.transaction();
    QSqlQuery row = exec(db, "select added_at from album_items where album_id = ? and item_id = ?",
                         {albumId, itemId});
    if (row.next()) {
        const qint64 addedAt = row.value(0).toLongLong();
        QStringList previous;
        QSqlQuery held = exec(db, "select item_id from removal_memberships");
        while (held.next())
            previous.append(held.value(0).toString());
        exec(db, "delete from album_items where album_id = ? and item_id = ?", {albumId, itemId});
        exec(db, "update albums set updated_at = ? where id = ?", {now, albumId});
        exec(db, "delete from removal_actions");
        const QString actionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        exec(db, "insert into removal_actions (id, removed_at, expires_at) values (?, ?, ?)",
             {actionId, now, now + holdMs});
        exec(db,
             "insert into removal_memberships (action_id, item_id, kind, album_id, added_at, "
             "imported) values (?, ?, 'album', ?, ?, 0)",
             {actionId, itemId, albumId, addedAt});
        previous.removeAll(itemId);
        filePaths = releaseRows(db, previous, nullptr);
        removed = true;
    }
    db.commit();
    for (const QString &relative : filePaths)
        if (const QString path = resolveStored(paths, relative); !path.isEmpty())
            QFile::remove(path);
    return removed;
}

int releaseUnretainedItems(QSqlDatabase &db, const DataPaths &paths, const QStringList &itemIds)
{
    int released = 0;
    db.transaction();
    const QStringList filePaths = releaseRows(db, itemIds, &released);
    db.commit();
    for (const QString &relative : filePaths)
        if (const QString path = resolveStored(paths, relative); !path.isEmpty())
            QFile::remove(path);
    return released;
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
    const QString itemId = body.value("itemId").toString();
    QSqlQuery item = exec(db,
                          "select saved_items.id, coalesce(media_objects.state, '') from "
                          "saved_items left join media_objects on media_objects.id = "
                          "saved_items.media_id where saved_items.id = ?",
                          {itemId});
    if (itemId.isEmpty() || !item.next())
        return {Result::badRequest(QStringLiteral("Post metadata is invalid")), false};
    const bool ready = item.value(1).toString() == QLatin1String("ready");
    QSqlQuery inserted = exec(db,
                              "insert into album_items (album_id, item_id, added_at) values (?, ?, "
                              "?) on conflict (album_id, item_id) do nothing",
                              {albumId, itemId, now});
    const bool added = inserted.numRowsAffected() > 0;
    if (added)
        exec(db, "update albums set updated_at = ? where id = ?", {now, albumId});
    return {Result::success(QJsonObject{{"itemId", itemId},
                                        {"membership", "album"},
                                        {"original", ready ? "ready" : "queued"}}),
            added};
}

} // namespace panbooru::backend::collection
