#include "removal.h"

#include "backend/media/remotemedia.h"
#include "sqlutil.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QSet>
#include <QUuid>

namespace panbooru::backend::library
{

QString openRemoval(QSqlDatabase &db, qint64 now)
{
    return scalar(db, QStringLiteral("select id from removal_actions where expires_at > ?"), {now})
        .toString();
}

static QStringList itemIdsOf(QSqlDatabase &db, const QString &sql, const QVariantList &args = {})
{
    QStringList ids;
    QSqlQuery q(db);
    if (run(db, sql, args, &q))
        while (q.next())
            ids.append(q.value(0).toString());
    return ids;
}

QStringList expireRemovals(QSqlDatabase &db, qint64 now)
{
    const QStringList expired = itemIdsOf(
        db,
        QStringLiteral("select removal_memberships.item_id from removal_memberships "
                       "join removal_actions on removal_actions.id = removal_memberships.action_id "
                       "where removal_actions.expires_at <= ?"),
        {now});
    Transaction tx(db);
    run(db, QStringLiteral("delete from removal_actions where expires_at <= ?"), {now});
    const QStringList paths = unretainedPaths(db, expired);
    return tx.commit() ? paths : QStringList(); // not purged: the files are still in use
}

void extendRemovals(QSqlDatabase &db, qint64 since, qint64 now)
{
    if (now > since)
        run(db,
            QStringLiteral("update removal_actions set expires_at = expires_at + ? "
                           "where expires_at > ?"),
            {now - since, since});
}

/// Whether a newer removal took the undo of the import `importId` before.
static bool undoLost(QSqlDatabase &db, const QString &importId)
{
    return exists(db,
                  QStringLiteral("select 1 from collection_imports where id = ? and undo_lost = 1"),
                  {importId});
}

/// Whether the open removal was made after the import `importId` was. A removal that is an import's
/// too was made when that import was, not when its first post went.
static bool newerRemovalOpen(QSqlDatabase &db, const QString &importId, qint64 now)
{
    return exists(db,
                  QStringLiteral("select 1 from removal_actions "
                                 "join collection_imports as this on this.id = ? "
                                 "left join collection_imports as other on other.id = removal_actions.id "
                                 "where removal_actions.expires_at > ? and "
                                 "coalesce(other.created_at, removal_actions.removed_at) > this.created_at"),
                  {importId, now});
}

QStringList recordHold(QSqlDatabase &db, const QList<HeldMembership> &entries, qint64 now,
                       const QJsonObject &album, const QString &actionId)
{
    const bool extends =
        !actionId.isEmpty() &&
        exists(db, QStringLiteral("select 1 from removal_actions where id = ?"), {actionId});
    if (!extends && !actionId.isEmpty() &&
        (undoLost(db, actionId) || newerRemovalOpen(db, actionId, now))) {
        run(db, QStringLiteral("update collection_imports set undo_lost = 1 where id = ?"), {actionId});
        QStringList items;
        for (const HeldMembership &e : entries)
            items.append(e.itemId);
        return unheldPaths(db, items);
    }
    QStringList previous;
    if (!extends) {
        previous = itemIdsOf(db, QStringLiteral("select item_id from removal_memberships"));
        // The replaced one can be an import that goes on.
        run(db,
            QStringLiteral("update collection_imports set undo_lost = 1 where id in "
                           "(select id from removal_actions where expires_at > ?)"),
            {now});
        run(db, QStringLiteral("delete from removal_actions"));
    }
    if (!entries.isEmpty() || !album.isEmpty()) {
        const QString id =
            actionId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : actionId;
        if (extends)
            run(db, QStringLiteral("update removal_actions set expires_at = ? where id = ?"),
                {now + kRemovalHoldMs, id});
        else
            run(db,
                QStringLiteral("insert into removal_actions (id, removed_at, expires_at, album) "
                               "values (?, ?, ?, ?)"),
                {id, now, now + kRemovalHoldMs,
                 album.isEmpty() ? QVariant()
                                 : QVariant(QString::fromUtf8(QJsonDocument(album).toJson(QJsonDocument::Compact)))});
        for (const HeldMembership &e : entries) {
            run(db,
                QStringLiteral("insert or ignore into removal_memberships "
                               "(action_id, item_id, kind, album_id, added_at, imported) "
                               "values (?, ?, ?, ?, ?, ?)"),
                {id, e.itemId, e.kind, e.albumId.isEmpty() ? QVariant() : QVariant(e.albumId),
                 e.addedAt, e.imported});
        }
    }
    QSet<QString> held;
    for (const HeldMembership &e : entries)
        held.insert(e.itemId);
    QStringList release;
    for (const QString &id : previous)
        if (!held.contains(id))
            release.append(id);
    return unretainedPaths(db, release);
}

UndoResult undoRemoval(QSqlDatabase &db, const QString &actionId, qint64 now)
{
    UndoResult result;
    result.releasedPaths = expireRemovals(db, now);
    const QVariant expiresAt =
        scalar(db, QStringLiteral("select expires_at from removal_actions where id = ?"), {actionId});
    if (!expiresAt.isValid() || now >= expiresAt.toLongLong())
        return result;

    struct Row {
        QString itemId, kind, albumId;
        qint64 addedAt;
        int imported;
    };
    QList<Row> rows;
    {
        QSqlQuery q(db);
        run(db,
            QStringLiteral("select item_id, kind, album_id, added_at, imported from removal_memberships "
                           "where action_id = ?"),
            {actionId}, &q);
        while (q.next())
            rows.push_back({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                         q.value(3).toLongLong(), q.value(4).toInt()});
    }
    Transaction tx(db);
    // A deleted album comes back first, so its memberships below have somewhere to go.
    const QJsonObject album = QJsonDocument::fromJson(
        scalar(db, QStringLiteral("select album from removal_actions where id = ?"), {actionId})
            .toString().toUtf8()).object();
    const QString albumId = album.value(QStringLiteral("id")).toString();
    if (!albumId.isEmpty() &&
        !exists(db, QStringLiteral("select 1 from albums where id = ?"), {albumId})) {
        QStringList columns;
        {
            QSqlQuery info(db);
            run(db, QStringLiteral("pragma table_info(albums)"), {}, &info);
            while (info.next())
                columns.append(info.value(1).toString());
        }
        QStringList names;
        QVariantList values;
        for (const QString &column : std::as_const(columns)) {
            if (!album.contains(column))
                continue;
            names.append(column);
            values.append(album.value(column).toVariant());
        }
        const QString sql = QStringLiteral("insert into albums (%1) values (%2)")
                                .arg(names.join(QStringLiteral(", ")),
                                     QStringList(names.size(), QStringLiteral("?")).join(QStringLiteral(", ")));
        if (!run(db, sql, values))
            return result;
        result.albumId = albumId;
    }
    QSet<QString> restored;
    for (const Row &row : rows) {
        if (!exists(db, QStringLiteral("select 1 from saved_items where id = ?"), {row.itemId}))
            continue; // purged by a later removal
        if (row.kind == QLatin1String("favorite")) {
            run(db,
                QStringLiteral("insert into favorites (item_id, favorited_at, imported) values (?, ?, ?) "
                               "on conflict (item_id) do nothing"),
                {row.itemId, row.addedAt, row.imported});
        } else if (!row.albumId.isEmpty()) {
            if (!exists(db, QStringLiteral("select 1 from albums where id = ?"), {row.albumId}))
                continue; // the album was deleted meanwhile
            run(db,
                QStringLiteral("insert into album_items (album_id, item_id, added_at) values (?, ?, ?) "
                               "on conflict (album_id, item_id) do nothing"),
                {row.albumId, row.itemId, row.addedAt});
        } else {
            continue;
        }
        restored.insert(row.itemId);
    }
    run(db, QStringLiteral("delete from removal_actions where id = ?"), {actionId});
    // A page of the import that is on its way is dropped then (jobs::canApply).
    QSqlQuery cancel(db);
    const bool ended =
        run(db,
            QStringLiteral("update collection_imports set state = 'cancelled', lease_until = null, "
                           "updated_at = ? where id = ? and operation = 'remove' and state in "
                           "('queued', 'leased', 'paused', 'failed')"),
            {now, actionId}, &cancel) &&
        cancel.numRowsAffected() > 0;
    cancel.finish();
    if (ended)
        run(db, QStringLiteral("delete from favorite_import_entries where import_id = ?"), {actionId});
    if (!tx.commit())
        return result;
    result.restored = true;
    result.importEnded = ended;
    result.itemIds = QStringList(restored.cbegin(), restored.cend());
    result.itemIds.sort();
    return result;
}

QStringList unretainedPaths(QSqlDatabase &db, const QStringList &itemIds)
{
    QStringList paths;
    QSet<QString> seen;
    for (const QString &itemId : itemIds) {
        if (seen.contains(itemId))
            continue;
        seen.insert(itemId);
        if (exists(db, QStringLiteral("select 1 from favorites where item_id = ?"), {itemId}) ||
            exists(db, QStringLiteral("select 1 from album_items where item_id = ?"), {itemId}))
            continue;
        QSqlQuery q(db);
        if (!run(db,
                 QStringLiteral("select saved_items.media_id, post_snapshots.snapshot, "
                                "saved_items.source from "
                                "saved_items left join post_snapshots on "
                                "post_snapshots.id = saved_items.snapshot_id "
                                "where saved_items.id = ?"),
                 {itemId}, &q) ||
            !q.next())
            continue;
        const QVariant mediaId = q.value(0);
        const QJsonObject snapshot =
            QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
        const QString booru = q.value(2).toString();
        q.finish();
        // Explore may still show the post by its item ref.
        RemoteMedia::rememberItem(db, itemId, booru,
                                  {snapshot.value(QLatin1String("fileUrl")).toString(),
                                   snapshot.value(QLatin1String("previewUrl")).toString()},
                                  QDateTime::currentMSecsSinceEpoch());
        run(db, QStringLiteral("delete from jobs where item_id = ?"), {itemId});
        run(db, QStringLiteral("delete from album_items where item_id = ?"), {itemId});
        run(db, QStringLiteral("delete from favorites where item_id = ?"), {itemId});
        run(db, QStringLiteral("delete from post_notes where item_id = ?"), {itemId});
        run(db, QStringLiteral("delete from post_snapshots where item_id = ?"), {itemId});
        run(db, QStringLiteral("update saved_items set media_id = null where id = ?"), {itemId});
        run(db, QStringLiteral("delete from saved_items where id = ?"), {itemId});
        if (mediaId.isNull())
            continue;
        if (exists(db, QStringLiteral("select 1 from saved_items where media_id = ?"), {mediaId}))
            continue;
        const QString path =
            scalar(db, QStringLiteral("select relative_path from media_objects where id = ?"), {mediaId})
                .toString();
        run(db, QStringLiteral("delete from media_objects where id = ?"), {mediaId});
        if (!path.isEmpty() && !path.startsWith(u'/') && !path.contains(QLatin1String("..")))
            paths.append(path);
    }
    return paths;
}

QStringList unheldPaths(QSqlDatabase &db, const QStringList &itemIds)
{
    QStringList unheld = itemIds;
    unheld.removeIf([&db](const QString &id) {
        return exists(db, QStringLiteral("select 1 from removal_memberships where item_id = ?"), {id});
    });
    return unretainedPaths(db, unheld);
}

void releaseFiles(const QString &root, const QStringList &relativePaths)
{
    for (const QString &path : relativePaths) {
        if (path.isEmpty() || path.startsWith(u'/') || path.contains(QLatin1String("..")))
            continue;
        QFile::remove(QDir(root).filePath(path));
    }
}

} // namespace panbooru::backend::library
