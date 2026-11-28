#include "backend/library/album.h"

#include "backend/library/albumdeps.h"
#include "backend/library/collectionsql.h"
#include "backend/library/saved.h"

#include <QHash>
#include <QSqlRecord>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace panbooru::backend::collection
{
namespace
{

const char *const kSelect =
    "select id, name, created_at, updated_at, pinned, pin_order, temporary_open, "
    "temporary_opened_at, cover_saved, cover_primary, cover_support_1, cover_support_2, "
    "cover_support_3, cover_auto_stopped from albums";

struct AlbumRow {
    QString id;
    QString name;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
    bool pinned = false;
    QVariant pinOrder;
    bool temporary = false;
    QVariant temporaryOpenedAt;
    CoverColumns cover;
};

AlbumRow readRow(const QSqlQuery &q)
{
    AlbumRow row;
    row.id = q.value(0).toString();
    row.name = q.value(1).toString();
    row.createdAt = q.value(2).toLongLong();
    row.updatedAt = q.value(3).toLongLong();
    row.pinned = q.value(4).toInt() == 1;
    row.pinOrder = q.value(5);
    row.temporary = q.value(6).toInt() == 1;
    row.temporaryOpenedAt = q.value(7);
    row.cover.saved = q.value(8).toInt() == 1;
    row.cover.autoStopped = q.value(13).toInt() == 1;
    for (int i = 0; i < 4; ++i)
        row.cover.slotIds[i] = q.value(9 + i).isNull() ? QString() : q.value(9 + i).toString();
    return row;
}

QJsonValue numberOrNull(const QVariant &value)
{
    return value.isNull() ? QJsonValue(QJsonValue::Null) : QJsonValue(value.toDouble());
}

std::optional<AlbumRow> albumRow(QSqlDatabase &db, const QString &id)
{
    QSqlQuery q = exec(db, QString::fromLatin1(kSelect) + " where id = ?", {id});
    if (!q.next())
        return std::nullopt;
    return readRow(q);
}

bool albumExists(QSqlDatabase &db, const QString &id)
{
    return exec(db, "select 1 from albums where id = ?", {id}).next();
}

/// Albums (optionally one), sorted newest update first.
QJsonArray loadAlbums(QSqlDatabase &db, const DataPaths &paths, const QString &onlyId)
{
    QSqlQuery rowsQuery = onlyId.isNull()
                              ? exec(db, QString::fromLatin1(kSelect) +
                                             " order by updated_at desc, id")
                              : exec(db, QString::fromLatin1(kSelect) +
                                             " where id = ? order by updated_at desc, id",
                                     {onlyId});
    QList<AlbumRow> rows;
    while (rowsQuery.next())
        rows.append(readRow(rowsQuery));

    QHash<QString, int> counts;
    QSqlQuery countQuery =
        onlyId.isNull()
            ? exec(db, "select album_id, count(*) from album_items group by album_id")
            : exec(db, "select album_id, count(*) from album_items where album_id = ? group by "
                       "album_id",
                   {onlyId});
    while (countQuery.next())
        counts.insert(countQuery.value(0).toString(), countQuery.value(1).toInt());

    QHash<QString, QStringList> firstItems;
    QSqlQuery firstQuery =
        onlyId.isNull()
            ? exec(db, "select album_items.album_id, album_items.item_id from album_items join "
                       "saved_items on saved_items.id = album_items.item_id order by "
                       "album_items.added_at, saved_items.id")
            : exec(db, "select album_items.album_id, album_items.item_id from album_items join "
                       "saved_items on saved_items.id = album_items.item_id where "
                       "album_items.album_id = ? order by album_items.added_at, saved_items.id",
                   {onlyId});
    while (firstQuery.next()) {
        QStringList &list = firstItems[firstQuery.value(0).toString()];
        if (list.size() < 4)
            list.append(firstQuery.value(1).toString());
    }

    QStringList allStored;
    QStringList allFirst;
    for (const AlbumRow &row : rows)
        for (const QString &slot : row.cover.slotIds)
            if (!slot.isNull())
                allStored.append(slot);
    for (const QStringList &list : firstItems)
        allFirst += list;
    const CoverContext context = buildCoverContext(db, paths, allStored, allFirst);

    QJsonArray out;
    for (const AlbumRow &row : rows) {
        out.append(QJsonObject{
            {"id", row.id},
            {"name", row.name},
            {"createdAt", double(row.createdAt)},
            {"updatedAt", double(row.updatedAt)},
            {"itemCount", counts.value(row.id, 0)},
            {"pinned", row.pinned},
            {"pinOrder", row.pinned ? numberOrNull(row.pinOrder) : QJsonValue(QJsonValue::Null)},
            {"temporary", row.temporary},
            {"temporaryOpenedAt", row.temporary ? numberOrNull(row.temporaryOpenedAt)
                                                : QJsonValue(QJsonValue::Null)},
            {"cover", presentCover(row.cover, QStringLiteral("album-membership"),
                                   firstItems.value(row.id), context)}});
    }
    return out;
}

QJsonObject sidebarFor(const QJsonArray &albums)
{
    QList<QJsonObject> temporary;
    QList<QJsonObject> pinned;
    for (const QJsonValue &value : albums) {
        const QJsonObject album = value.toObject();
        if (album.value("temporary").toBool())
            temporary.append(album);
        if (album.value("pinned").toBool())
            pinned.append(album);
    }
    std::sort(temporary.begin(), temporary.end(), [](const QJsonObject &a, const QJsonObject &b) {
        const double left = a.value("temporaryOpenedAt").toDouble();
        const double right = b.value("temporaryOpenedAt").toDouble();
        return left != right ? left > right : a.value("id").toString() < b.value("id").toString();
    });
    std::sort(pinned.begin(), pinned.end(), [](const QJsonObject &a, const QJsonObject &b) {
        const double left = a.value("pinOrder").toDouble();
        const double right = b.value("pinOrder").toDouble();
        return left != right ? left < right : a.value("id").toString() < b.value("id").toString();
    });
    QJsonArray temporaryIds;
    QJsonArray pinnedIds;
    for (const QJsonObject &album : temporary)
        temporaryIds.append(album.value("id"));
    for (const QJsonObject &album : pinned)
        pinnedIds.append(album.value("id"));
    return {{"temporary", temporaryIds}, {"pinned", pinnedIds}};
}

Result placement(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    const QJsonObject collection = listAlbumCollection(db, paths);
    for (const QJsonValue &value : collection.value("albums").toArray()) {
        if (value.toObject().value("id").toString() == id)
            return Result::success(QJsonObject{{"album", value},
                                               {"albumSidebar", collection.value("albumSidebar")}});
    }
    return Result::notFound(QStringLiteral("Album was not found"));
}

Result missing()
{
    return Result::notFound(QStringLiteral("Album was not found"));
}

Result albumResult(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    const auto album = readAlbum(db, paths, id);
    return album ? Result::success(*album) : missing();
}

} // namespace

QJsonObject listAlbumCollection(QSqlDatabase &db, const DataPaths &paths)
{
    releaseUnreferencedCoverPreviews(db, paths);
    const QJsonArray albums = loadAlbums(db, paths, QString());
    return {{"albums", albums}, {"albumSidebar", sidebarFor(albums)}};
}

std::optional<QJsonObject> readAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    const QJsonArray albums = loadAlbums(db, paths, id);
    if (albums.isEmpty())
        return std::nullopt;
    return albums.first().toObject();
}

Result createAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &nameIn, qint64 now)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty() || name.size() > albumNameLimit)
        return Result::badRequest(QStringLiteral("Album name is invalid"));
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    exec(db, "insert into albums (id, name, created_at, updated_at) values (?, ?, ?, ?)",
         {id, name, now, now});
    return albumResult(db, paths, id);
}

Result renameAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                   const QString &nameIn, qint64 now)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty() || name.size() > albumNameLimit)
        return Result::badRequest(QStringLiteral("Album name is invalid"));
    if (!albumExists(db, id))
        return missing();
    exec(db, "update albums set name = ?, updated_at = ? where id = ?", {name, now, id});
    return albumResult(db, paths, id);
}

Result pinAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, const QJsonValue &body,
                qint64 now)
{
    const QJsonObject object = body.toObject();
    const QJsonValue pinnedValue = object.value("pinned");
    const QJsonValue positionValue = object.value("position");
    const QJsonValue keepOpenValue = object.value("keepOpen");
    const auto invalid = [] { return Result::badRequest(QStringLiteral("Pin state is invalid")); };
    if (!pinnedValue.isBool())
        return invalid();
    if (!positionValue.isUndefined() && !positionValue.isDouble())
        return invalid();
    if (!keepOpenValue.isUndefined() && !keepOpenValue.isBool())
        return invalid();
    if (!albumExists(db, id))
        return missing();
    std::optional<int> position;
    if (positionValue.isDouble()) {
        const double raw = positionValue.toDouble();
        if (raw != std::floor(raw) || raw < 0 || raw > 1e9)
            return invalid();
        position = int(raw);
    }
    const bool pinned = pinnedValue.toBool();
    const bool keepOpen = keepOpenValue.toBool(false);

    db.transaction();
    if (pinned) {
        QStringList ids;
        QSqlQuery others = exec(db,
                                "select id from albums where pinned = 1 and id != ? order by "
                                "pin_order, id",
                                {id});
        while (others.next())
            ids.append(others.value(0).toString());
        const qsizetype index = position ? std::min<qsizetype>(*position, ids.size()) : 0;
        ids.insert(index, id);
        for (qsizetype order = 0; order < ids.size(); ++order)
            exec(db,
                 "update albums set pinned = 1, pin_order = ?, temporary_open = 0, "
                 "temporary_opened_at = null where id = ?",
                 {qint64(order), ids[order]});
    } else {
        exec(db, "update albums set pinned = 0, pin_order = null where id = ?", {id});
        if (keepOpen)
            exec(db, "update albums set temporary_open = 1, temporary_opened_at = ? where id = ?",
                 {now, id});
        QSqlQuery remaining = exec(db, "select id from albums where pinned = 1 order by pin_order, id");
        QStringList ids;
        while (remaining.next())
            ids.append(remaining.value(0).toString());
        for (qsizetype order = 0; order < ids.size(); ++order)
            exec(db, "update albums set pin_order = ? where id = ?", {qint64(order), ids[order]});
    }
    db.commit();
    return placement(db, paths, id);
}

Result openTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, qint64 now)
{
    const auto row = albumRow(db, id);
    if (!row)
        return missing();
    if (!row->pinned && !row->temporary)
        exec(db, "update albums set temporary_open = 1, temporary_opened_at = ? where id = ?",
             {now, id});
    return placement(db, paths, id);
}

Result closeTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    if (!albumExists(db, id))
        return missing();
    exec(db, "update albums set temporary_open = 0, temporary_opened_at = null where id = ?", {id});
    return placement(db, paths, id);
}

Result saveAlbumCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now)
{
    if (!albumExists(db, id))
        return missing();
    const QStringList members = albumMemberIds(db, id);
    for (const QString &slot : slotIds)
        if (!slot.isNull() && !members.contains(slot))
            return Result::badRequest(QStringLiteral("Cover image is not in this album"));
    writeManualCover(db, CoverTable::Albums, id, slotIds, now);
    return albumResult(db, paths, id);
}

Result deleteAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    if (!albumExists(db, id))
        return missing();
    const QStringList members = albumMemberIds(db, id);
    db.transaction();
    exec(db, "delete from album_items where album_id = ?", {id});
    exec(db, "delete from albums where id = ?", {id});
    db.commit();
    releaseUnretainedItems(db, paths, members);
    releaseUnreferencedCoverPreviews(db, paths);
    return Result::success(QJsonObject{{"removed", true}});
}

Result albumMemberships(QSqlDatabase &db, const QString &itemId, const QString &remoteId)
{
    if (itemId.isEmpty() && remoteId.isEmpty())
        return Result::badRequest(QStringLiteral("Post is invalid"));
    const QString where = itemId.isEmpty()
                              ? QStringLiteral("saved_items.source = 'gelbooru' and "
                                               "saved_items.remote_id = ?")
                              : QStringLiteral("saved_items.id = ?");
    QSqlQuery q = exec(db,
                       "select album_items.album_id, album_items.item_id from album_items join "
                       "saved_items on saved_items.id = album_items.item_id where " +
                           where,
                       {itemId.isEmpty() ? remoteId : itemId});
    QJsonArray memberships;
    while (q.next())
        memberships.append(QJsonObject{{"albumId", q.value(0).toString()},
                                       {"itemId", q.value(1).toString()}});
    return Result::success(QJsonObject{{"memberships", memberships}});
}

Result albumLookup(QSqlDatabase &db, const QString &albumId, const QStringList &remoteIdsIn)
{
    if (albumId.isEmpty())
        return Result::badRequest(QStringLiteral("Album is invalid"));
    QStringList remoteIds;
    for (const QString &id : remoteIdsIn)
        if (!remoteIds.contains(id) && remoteIds.size() < 500)
            remoteIds.append(id);
    QJsonArray members;
    for (qsizetype start = 0; start < remoteIds.size(); start += 200) {
        const QStringList chunk = remoteIds.mid(start, 200);
        QVariantList binds{albumId};
        for (const QString &id : chunk)
            binds.append(id);
        QSqlQuery q = exec(db,
                           "select saved_items.remote_id from album_items join saved_items on "
                           "saved_items.id = album_items.item_id where album_items.album_id = ? "
                           "and saved_items.source = 'gelbooru' and saved_items.remote_id in (" +
                               placeholders(chunk.size()) + ")",
                           binds);
        while (q.next())
            members.append(q.value(0).toString());
    }
    return Result::success(QJsonObject{{"members", members}});
}

QStringList albumMemberIds(QSqlDatabase &db, const QString &albumId)
{
    QSqlQuery q = exec(db,
                       "select album_items.item_id from album_items join saved_items on "
                       "saved_items.id = album_items.item_id where album_items.album_id = ? order "
                       "by album_items.added_at, saved_items.id",
                       {albumId});
    QStringList ids;
    while (q.next())
        ids.append(q.value(0).toString());
    return ids;
}

QJsonObject collectionLayoutParts(QSqlDatabase &db, const DataPaths &paths, qint64 now)
{
    const QJsonObject albums = listAlbumCollection(db, paths);
    const QString removal = currentRemovalId(db, now);
    return {{"authenticated", true},
            {"removalId", removal.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(removal)},
            {"albums", albums.value("albums")},
            {"albumSidebar", albums.value("albumSidebar")},
            {"savedSearches", listSavedSearches(db, paths)}};
}

} // namespace panbooru::backend::collection
