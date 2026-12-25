#include "backend/library/album.h"

#include "backend/library/albumdeps.h"
#include "backend/library/collectionsql.h"
#include "backend/library/itemstore.h"
#include "backend/library/removal.h"
#include "backend/library/safesql.h"
#include "backend/library/saved.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QSqlRecord>
#include <QUuid>

#include <algorithm>

namespace panbooru::backend::collection
{
namespace
{

const char *const kSelect =
    "select id, name, created_at, updated_at, pinned, pin_order, temporary_open, "
    "temporary_opened_at, cover_saved, cover_primary, cover_support_1, cover_support_2, "
    "cover_support_3, cover_auto_stopped, show_in_safe_mode from albums";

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
    bool showInSafeMode = false;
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
    row.showInSafeMode = q.value(14).toInt() == 1;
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


/// Albums (optionally one), sorted newest update first. With `safe`, only albums marked "Show in
/// safe mode", and counts, first items and stored cover slots only see General members.
QJsonArray loadAlbums(QSqlDatabase &db, const DataPaths &paths, const QString &onlyId, bool safe,
                      const core::BlacklistList &blacklist)
{
    const QString visible = safe ? QStringLiteral(" show_in_safe_mode = 1 ") : QString();
    QSqlQuery rowsQuery =
        onlyId.isNull()
            ? exec(db, QString::fromLatin1(kSelect) + (safe ? " where" + visible : QString()) +
                           " order by updated_at desc, id")
            : exec(db, QString::fromLatin1(kSelect) + " where id = ?" +
                           (safe ? " and" + visible : QString()) + " order by updated_at desc, id",
                   {onlyId});
    QList<AlbumRow> rows;
    while (rowsQuery.next())
        rows.append(readRow(rowsQuery));

    // Members a safe workspace may see.
    const QString safeMember =
        safe ? QStringLiteral(" and ") + library::safeItemSql(QStringLiteral("album_items.item_id"))
             : QString();
    QHash<QString, int> counts;
    QSqlQuery countQuery =
        onlyId.isNull()
            ? exec(db, "select album_id, count(*) from album_items where 1 = 1" + safeMember +
                           " group by album_id")
            : exec(db, "select album_id, count(*) from album_items where album_id = ?" +
                           safeMember + " group by album_id",
                   {onlyId});
    while (countQuery.next())
        counts.insert(countQuery.value(0).toString(), countQuery.value(1).toInt());

    QHash<QString, QStringList> firstItems;
    QSqlQuery firstQuery =
        onlyId.isNull()
            ? exec(db, "select album_items.album_id, album_items.item_id from album_items join "
                       "saved_items on saved_items.id = album_items.item_id where 1 = 1" +
                           safeMember + " order by album_items.added_at, saved_items.id")
            : exec(db, "select album_items.album_id, album_items.item_id from album_items join "
                       "saved_items on saved_items.id = album_items.item_id where "
                       "album_items.album_id = ?" +
                           safeMember + " order by album_items.added_at, saved_items.id",
                   {onlyId});
    while (firstQuery.next()) {
        QStringList &list = firstItems[firstQuery.value(0).toString()];
        if (list.size() < 4)
            list.append(firstQuery.value(1).toString());
    }

    if (safe) {
        // A stored slot showing an unsafe (or no longer saved) item reads as empty; when none
        // survives, the cover falls back to the safe first items.
        QStringList stored;
        for (const AlbumRow &row : rows)
            for (const QString &slot : row.cover.slotIds)
                if (!slot.isNull())
                    stored.append(slot);
        const QSet<QString> safeSlots = library::safeItemIds(db, stored);
        for (AlbumRow &row : rows) {
            bool any = false;
            for (QString &slot : row.cover.slotIds) {
                if (!slot.isNull() && !safeSlots.contains(slot))
                    slot = QString();
                any = any || !slot.isNull();
            }
            if (!any)
                row.cover.saved = false;
        }
    }

    QStringList allStored;
    QStringList allFirst;
    for (const AlbumRow &row : rows)
        for (const QString &slot : row.cover.slotIds)
            if (!slot.isNull())
                allStored.append(slot);
    for (const QStringList &list : firstItems)
        allFirst += list;
    const CoverContext context = buildCoverContext(db, paths, allStored, allFirst, blacklist);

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
            {"showInSafeMode", row.showInSafeMode},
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

Result placement(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe,
                 const core::BlacklistList &blacklist)
{
    const QJsonObject collection = listAlbumCollection(db, paths, safe, blacklist);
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

Result albumResult(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe,
                   const core::BlacklistList &blacklist)
{
    const auto album = readAlbum(db, paths, id, safe, blacklist);
    return album ? Result::success(*album) : missing();
}

} // namespace

/// In a safe workspace only albums marked "Show in safe mode" exist (docs/SAFE-MODE-PLAN.md).
bool albumExists(QSqlDatabase &db, const QString &id, bool safe)
{
    return exec(db,
                safe ? "select 1 from albums where id = ? and show_in_safe_mode = 1"
                     : "select 1 from albums where id = ?",
                {id})
        .next();
}

QJsonObject listAlbumCollection(QSqlDatabase &db, const DataPaths &paths, bool safe,
                                const core::BlacklistList &blacklist)
{
    releaseUnreferencedCoverPreviews(db, paths);
    const QJsonArray albums = loadAlbums(db, paths, QString(), safe, blacklist);
    return {{"albums", albums}, {"albumSidebar", sidebarFor(albums)}};
}

std::optional<QJsonObject> readAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                                     bool safe, const core::BlacklistList &blacklist)
{
    if (id.isEmpty())
        return std::nullopt; // loadAlbums would read every album
    const QJsonArray albums = loadAlbums(db, paths, id, safe, blacklist);
    if (albums.isEmpty())
        return std::nullopt;
    return albums.first().toObject();
}

Result createAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &nameIn, qint64 now,
                   bool safe, const core::BlacklistList &blacklist)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty() || name.size() > albumNameLimit)
        return Result::badRequest(QStringLiteral("Album name is invalid"));
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    // Made in a safe workspace, the album is meant to be seen there.
    if (failed(exec(db,
                    "insert into albums (id, name, created_at, updated_at, show_in_safe_mode) "
                    "values (?, ?, ?, ?, ?)",
                    {id, name, now, now, safe ? 1 : 0})))
        return Result::notStored();
    return albumResult(db, paths, id, safe, blacklist);
}

Result renameAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                   const QString &nameIn, qint64 now, bool safe,
                   const core::BlacklistList &blacklist)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty() || name.size() > albumNameLimit)
        return Result::badRequest(QStringLiteral("Album name is invalid"));
    if (!albumExists(db, id, safe))
        return missing();
    if (failed(exec(db, "update albums set name = ?, updated_at = ? where id = ?", {name, now, id})))
        return Result::notStored();
    return albumResult(db, paths, id, safe, blacklist);
}

Result pinAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool pinned,
                std::optional<int> position, bool keepOpen, qint64 now, bool safe,
                const core::BlacklistList &blacklist)
{
    if (position && (*position < 0 || *position > 1'000'000'000))
        return Result::badRequest(QStringLiteral("Pin state is invalid"));
    if (!albumExists(db, id, safe))
        return missing();

    bool stored = db.transaction();
    const auto write = [&db, &stored](const QString &sql, const QVariantList &binds) {
        stored = stored && !failed(exec(db, sql, binds));
    };
    if (pinned) {
        QStringList ids;
        QSqlQuery others = exec(db,
                                "select id, show_in_safe_mode from albums where pinned = 1 and "
                                "id != ? order by pin_order, id",
                                {id});
        QStringList shown; // the pinned albums the caller sees, in order
        while (others.next()) {
            ids.append(others.value(0).toString());
            if (!safe || others.value(1).toInt() == 1)
                shown.append(ids.last());
        }
        // `position` counts the albums the caller sees; hidden ones keep their place.
        const qsizetype wanted = position ? std::min<qsizetype>(*position, shown.size()) : 0;
        const qsizetype index = wanted < shown.size() ? ids.indexOf(shown.at(wanted))
                                : shown.isEmpty()     ? ids.size()
                                                      : ids.indexOf(shown.last()) + 1;
        ids.insert(index, id);
        for (qsizetype order = 0; order < ids.size(); ++order)
            write("update albums set pinned = 1, pin_order = ?, temporary_open = 0, "
                  "temporary_opened_at = null where id = ?",
                  {qint64(order), ids[order]});
    } else {
        write("update albums set pinned = 0, pin_order = null where id = ?", {id});
        if (keepOpen)
            write("update albums set temporary_open = 1, temporary_opened_at = ? where id = ?",
                  {now, id});
        QSqlQuery remaining = exec(db, "select id from albums where pinned = 1 order by pin_order, id");
        QStringList ids;
        while (remaining.next())
            ids.append(remaining.value(0).toString());
        for (qsizetype order = 0; order < ids.size(); ++order)
            write("update albums set pin_order = ? where id = ?", {qint64(order), ids[order]});
    }
    if (!stored || !db.commit()) {
        db.rollback();
        return Result::notStored();
    }
    return placement(db, paths, id, safe, blacklist);
}

Result openTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, qint64 now,
                          bool safe, const core::BlacklistList &blacklist)
{
    const auto row = albumRow(db, id);
    if (!row || (safe && !row->showInSafeMode))
        return missing();
    if (!row->pinned && !row->temporary &&
        failed(exec(db, "update albums set temporary_open = 1, temporary_opened_at = ? where id = ?",
                    {now, id})))
        return Result::notStored();
    return placement(db, paths, id, safe, blacklist);
}

Result closeTemporaryAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe,
                           const core::BlacklistList &blacklist)
{
    if (!albumExists(db, id, safe))
        return missing();
    if (failed(exec(db,
                    "update albums set temporary_open = 0, temporary_opened_at = null where id = ?",
                    {id})))
        return Result::notStored();
    return placement(db, paths, id, safe, blacklist);
}

Result saveAlbumCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                      const std::array<QString, 4> &slotIdsIn, qint64 now, bool safe,
                      const core::BlacklistList &blacklist, std::array<QString, 4> *written)
{
    const auto row = albumRow(db, id);
    if (!row || (safe && !row->showInSafeMode))
        return missing();
    std::array<QString, 4> slotIds = slotIdsIn;
    // A picture on the cover stays there when its post leaves the album (docs/spec, "Album fan"),
    // so the editor sends it back with the others.
    QStringList allowed = albumMemberIds(db, id);
    for (const QString &slot : row->cover.slotIds)
        if (!slot.isNull())
            allowed.append(slot);
    if (safe) {
        // The editor only saw safe pictures: a cleared slot that holds a hidden one keeps it.
        const QSet<QString> visible = library::safeItemIds(db, allowed);
        for (int i = 0; i < 4; ++i) {
            if (!slotIds[i].isNull() && !visible.contains(slotIds[i]))
                return Result::badRequest(QStringLiteral("Cover image is not in this album"));
            const QString &stored = row->cover.slotIds[i];
            if (slotIds[i].isNull() && !stored.isNull() && !visible.contains(stored))
                slotIds[i] = stored;
        }
    }
    for (const QString &slot : slotIds)
        if (!slot.isNull() && !allowed.contains(slot))
            return Result::badRequest(QStringLiteral("Cover image is not in this album"));
    if (!writeManualCover(db, CoverTable::Albums, id, slotIds, now))
        return Result::notStored();
    if (written)
        *written = slotIds;
    return albumResult(db, paths, id, safe, blacklist);
}

Result setAlbumShownInSafeMode(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                               bool show, qint64 now, bool safe,
                               const core::BlacklistList &blacklist)
{
    if (safe)
        return Result::error("SAFE_MODE",
                             QStringLiteral("Albums can't be marked in a safe workspace"));
    if (!albumExists(db, id, false))
        return missing();
    if (failed(exec(db, "update albums set show_in_safe_mode = ?, updated_at = ? where id = ?",
                    {show ? 1 : 0, now, id})))
        return Result::notStored();
    return albumResult(db, paths, id, false, blacklist);
}

Result deleteAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe)
{
    if (!albumExists(db, id, safe))
        return missing();
    // The album row and its memberships become the open removal: Undo puts them back for a
    // while, and items that belong nowhere else are purged only when that hold ends.
    QJsonObject row;
    {
        QSqlQuery q = exec(db, "select * from albums where id = ?", {id});
        if (q.next()) {
            const QSqlRecord record = q.record();
            for (int i = 0; i < record.count(); ++i)
                row.insert(record.fieldName(i), QJsonValue::fromVariant(q.value(i)));
        }
    }
    QList<library::HeldMembership> held;
    {
        QSqlQuery q = exec(db, "select item_id, added_at from album_items where album_id = ?", {id});
        while (q.next()) {
            library::HeldMembership m;
            m.itemId = q.value(0).toString();
            m.kind = QStringLiteral("album");
            m.albumId = id;
            m.addedAt = q.value(1).toLongLong();
            held.append(m);
        }
    }
    db.transaction();
    const bool deleted =
        !failed(exec(db, "delete from album_items where album_id = ?", {id})) &&
        !failed(exec(db, "delete from albums where id = ?", {id}));
    const QStringList released =
        library::recordHold(db, held, QDateTime::currentMSecsSinceEpoch(), row);
    if (!deleted || !db.commit()) {
        db.rollback();
        return Result::internal(QStringLiteral("The album could not be deleted"));
    }
    library::releaseFiles(paths.root, released);
    releaseUnreferencedCoverPreviews(db, paths);
    return Result::success(QJsonObject{{"removed", true}});
}

Result discardAlbum(QSqlDatabase &db, const DataPaths &paths, const QString &id, bool safe)
{
    if (!albumExists(db, id, safe))
        return missing();
    const QStringList items = albumMemberIds(db, id);
    db.transaction();
    const bool deleted =
        !failed(exec(db, "delete from album_items where album_id = ?", {id})) &&
        !failed(exec(db, "delete from albums where id = ?", {id}));
    const QStringList released = library::unheldPaths(db, items);
    if (!deleted || !db.commit()) {
        db.rollback();
        return Result::internal(QStringLiteral("The album could not be deleted"));
    }
    library::releaseFiles(paths.root, released);
    return Result::success(QJsonObject{{"removed", true}});
}

Result albumMemberships(QSqlDatabase &db, const QString &itemIdIn, const library::PostRef &post,
                        bool safe)
{
    if (itemIdIn.isEmpty() && post.key.isEmpty())
        return Result::badRequest(QStringLiteral("Post is invalid"));
    const QString visible = safe ? QStringLiteral(" and albums.show_in_safe_mode = 1 and ") +
                                       library::safeItemSql(QStringLiteral("album_items.item_id"))
                                 : QString();
    QString itemId = itemIdIn;
    if (itemId.isEmpty()) {
        // The post's own item, else the same file saved from another booru; one in an album.
        itemId = library::itemsForPosts(
                     db, {post},
                     QStringLiteral("exists (select 1 from album_items join albums on albums.id = "
                                    "album_items.album_id where album_items.item_id = "
                                    "saved_items.id") +
                         visible + QLatin1Char(')'))
                     .value(post.key);
    }
    QSqlQuery q = exec(db,
                       "select album_items.album_id, album_items.item_id from album_items join "
                       "albums on albums.id = album_items.album_id where album_items.item_id = ?" +
                           visible,
                       {itemId});
    QJsonArray memberships;
    while (q.next())
        memberships.append(QJsonObject{{"albumId", q.value(0).toString()},
                                       {"itemId", q.value(1).toString()}});
    return Result::success(QJsonObject{{"memberships", memberships}});
}

Result albumLookup(QSqlDatabase &db, const QString &albumId, const QList<library::PostRef> &postsIn,
                   bool safe)
{
    if (albumId.isEmpty())
        return Result::badRequest(QStringLiteral("Album is invalid"));
    if (safe && !albumExists(db, albumId, true))
        return Result::success(QJsonObject{{"members", QJsonArray()}});
    QList<library::PostRef> posts;
    QSet<QString> seen;
    for (const library::PostRef &post : postsIn)
        if (!seen.contains(post.key) && posts.size() < 500) {
            seen.insert(post.key);
            posts.append(post);
        }
    QString within = QStringLiteral("exists (select 1 from album_items where album_items.item_id = "
                                    "saved_items.id and album_items.album_id = ?)");
    if (safe)
        within += QStringLiteral(" and ") + library::safeItemSql(QStringLiteral("saved_items.id"));
    const QHash<QString, QString> items = library::itemsForPosts(db, posts, within, {albumId});
    QJsonArray members;
    for (const library::PostRef &post : posts)
        if (items.contains(post.key))
            members.append(post.key);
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

} // namespace panbooru::backend::collection
