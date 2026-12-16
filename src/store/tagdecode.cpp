#include "tagdecode.h"

#include "core/htmlentities.h"
#include "core/savehash.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariantList>

#include <cmath>
#include <optional>

namespace panbooru::store
{
namespace
{
/// Runs one statement; on failure records the error (first one wins) and returns false.
bool exec(QSqlDatabase &db, const QString &sql, const QVariantList &args, QString *error,
          QSqlQuery *out = nullptr)
{
    QSqlQuery local(db);
    QSqlQuery &q = out ? *out : local;
    q.setForwardOnly(true);
    if (!q.prepare(sql)) {
        if (error && error->isEmpty())
            *error = q.lastError().text();
        return false;
    }
    for (const QVariant &a : args)
        q.addBindValue(a);
    if (!q.exec()) {
        if (error && error->isEmpty())
            *error = q.lastError().text();
        return false;
    }
    return true;
}

QStringList decoded(const QStringList &tags)
{
    QStringList out;
    out.reserve(tags.size());
    for (const QString &t : tags)
        out.append(core::decodeEntities(t));
    return out;
}

std::optional<QStringList> stringList(const QJsonValue &value)
{
    if (!value.isArray())
        return std::nullopt;
    QStringList out;
    for (const QJsonValue &v : value.toArray()) {
        if (!v.isString())
            return std::nullopt;
        out.append(v.toString());
    }
    return out;
}

/// A snapshot (or import entry) JSON text with its `tags` decoded, or nothing when it has no tag
/// to decode. Only the tags array is rewritten, so key order and number formatting stay as they
/// were written; text in an unexpected shape is reserialized whole.
std::optional<QString> decodeSnapshotTags(const QString &text, QStringList *oldTags = nullptr,
                                          QStringList *newTags = nullptr)
{
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject())
        return std::nullopt;
    QJsonObject object = doc.object();
    const auto tags = stringList(object.value(QLatin1String("tags")));
    if (!tags)
        return std::nullopt;
    const QStringList plain = decoded(*tags);
    if (plain == *tags)
        return std::nullopt;
    if (oldTags)
        *oldTags = *tags;
    if (newTags)
        *newTags = plain;
    object.insert(QLatin1String("tags"), QJsonArray::fromStringList(plain));

    static const QRegularExpression array(
        QStringLiteral(R"re("tags"\s*:\s*\[(?:\s*"(?:[^"\\]|\\.)*"\s*,?)*\s*\])re"));
    const QRegularExpressionMatch m = array.match(text);
    if (m.hasMatch()) {
        QString out = text;
        out.replace(m.capturedStart(), m.capturedLength(),
                    QStringLiteral("\"tags\":") + core::jsonStringArray(plain));
        if (QJsonDocument::fromJson(out.toUtf8()).object() == object)
            return out;
    }
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/// Decodes the tags of every post object (one with a `mediaRef`) in a checkpoint value.
bool decodeCheckpointPosts(QJsonValue &value)
{
    bool changed = false;
    if (value.isArray()) {
        QJsonArray a = value.toArray();
        for (qsizetype i = 0; i < a.size(); ++i) {
            QJsonValue v = a.at(i);
            if (decodeCheckpointPosts(v)) {
                a.replace(i, v);
                changed = true;
            }
        }
        if (changed)
            value = a;
    } else if (value.isObject()) {
        QJsonObject o = value.toObject();
        if (o.value(QLatin1String("mediaRef")).isString()) {
            if (const auto tags = stringList(o.value(QLatin1String("tags")))) {
                const QStringList plain = decoded(*tags);
                if (plain != *tags) {
                    o.insert(QLatin1String("tags"), QJsonArray::fromStringList(plain));
                    changed = true;
                }
            }
        }
        for (auto it = o.begin(); it != o.end(); ++it) {
            QJsonValue v = it.value();
            if (decodeCheckpointPosts(v)) {
                it.value() = v;
                changed = true;
            }
        }
        if (changed)
            value = o;
    }
    return changed;
}

struct ItemRow {
    QString id;
    qint64 savedAt = 0;
    QString mediaId;
};

std::optional<ItemRow> item(QSqlDatabase &db, const QString &sql, const QVariantList &args,
                            QString *error)
{
    QSqlQuery q(db);
    if (!exec(db, sql, args, error, &q) || !q.next())
        return std::nullopt;
    return ItemRow{q.value(0).toString(), q.value(1).toLongLong(), q.value(2).toString()};
}

/// Moves everything that refers to item `loser` to `keeper`, then deletes `loser`. The caller has
/// checked that at most one distinct original is involved.
bool mergeInto(QSqlDatabase &db, const ItemRow &loser, const ItemRow &keeper, QString *error)
{
    const QString l = loser.id;
    const QString k = keeper.id;
    bool ok = true;
    const auto run = [&](const QString &sql, const QVariantList &args) {
        if (ok)
            ok = exec(db, sql, args, error);
    };

    // The original: the keeper's own media wins; otherwise the loser's media, else whichever
    // download job exists (the keeper's first).
    bool takeLoserOriginal = false;
    if (keeper.mediaId.isEmpty()) {
        if (!loser.mediaId.isEmpty()) {
            takeLoserOriginal = true;
        } else {
            QSqlQuery q(db);
            ok = exec(db, QStringLiteral("select 1 from jobs where item_id = ?"), {k}, error, &q);
            takeLoserOriginal = ok && !q.next();
        }
    }
    if (takeLoserOriginal) {
        run(QStringLiteral("delete from jobs where item_id = ?"), {k});
        if (!loser.mediaId.isEmpty())
            run(QStringLiteral("update saved_items set media_id = ? where id = ?"),
                {loser.mediaId, k});
        run(QStringLiteral("update jobs set item_id = ?, dedup_key = replace(dedup_key, ?, ?) "
                           "where item_id = ?"),
            {k, l, k, l});
    } else {
        run(QStringLiteral("delete from jobs where item_id = ?"), {l});
    }

    // Memberships keep the earlier date.
    run(QStringLiteral("update favorites set favorited_at = (select min(favorited_at) from "
                       "favorites where item_id in (?, ?)) where item_id = ?"),
        {l, k, k});
    run(QStringLiteral("insert or ignore into favorites (item_id, favorited_at, imported) "
                       "select ?, favorited_at, imported from favorites where item_id = ?"),
        {k, l});
    run(QStringLiteral("delete from favorites where item_id = ?"), {l});
    run(QStringLiteral("update album_items set added_at = min(added_at, (select o.added_at from "
                       "album_items o where o.album_id = album_items.album_id and o.item_id = ?)) "
                       "where item_id = ? and album_id in (select album_id from album_items where "
                       "item_id = ?)"),
        {l, k, l});
    run(QStringLiteral("insert or ignore into album_items (album_id, item_id, added_at) "
                       "select album_id, ?, added_at from album_items where item_id = ?"),
        {k, l});
    run(QStringLiteral("delete from album_items where item_id = ?"), {l});
    run(QStringLiteral("update or ignore removal_memberships set item_id = ? where item_id = ?"),
        {k, l});
    run(QStringLiteral("delete from removal_memberships where item_id = ?"), {l});
    run(QStringLiteral("insert or ignore into post_notes (item_id, notes, fetched_at) "
                       "select ?, notes, fetched_at from post_notes where item_id = ?"),
        {k, l});
    run(QStringLiteral("delete from post_notes where item_id = ?"), {l});

    // Cover slots, and item ids inside JSON (a deleted album's row, workspace checkpoints). Ids
    // are UUIDs, so a plain text replace touches nothing else.
    for (const char *table : {"albums", "saved_searches"})
        for (const char *column :
             {"cover_primary", "cover_support_1", "cover_support_2", "cover_support_3"})
            run(QStringLiteral("update %1 set %2 = ? where %2 = ?")
                    .arg(QLatin1String(table), QLatin1String(column)),
                {k, l});
    run(QStringLiteral(
            "update removal_actions set album = replace(album, ?, ?) where instr(album, ?) > 0"),
        {l, k, l});
    run(QStringLiteral("update workspaces set checkpoint = replace(checkpoint, ?, ?) "
                       "where instr(checkpoint, ?) > 0"),
        {l, k, l});

    // The loser's snapshots stay, as older snapshots of the keeper: fields only a newer save
    // recorded are kept, and the migration cannot be undone.
    run(QStringLiteral("update post_snapshots set item_id = ? where item_id = ?"), {k, l});
    run(QStringLiteral("delete from saved_items where id = ?"), {l});
    return ok;
}

/// Gives item `itemId` the hash `hash`, merging it with the item that already has it.
bool rehash(QSqlDatabase &db, const QString &itemId, const QString &hash, QString *error,
            TagDecodeStats *stats)
{
    const QString select =
        QStringLiteral("select id, saved_at, coalesce(media_id, '') from saved_items ");
    const auto self = item(db, select + QStringLiteral("where id = ?"), {itemId}, error);
    if (!self) // merged away already
        return error->isEmpty();
    const auto other = item(db, select + QStringLiteral("where metadata_hash = ? and id != ?"),
                            {hash, itemId}, error);
    if (!error->isEmpty())
        return false;
    if (other) {
        if (!self->mediaId.isEmpty() && !other->mediaId.isEmpty() &&
            self->mediaId != other->mediaId)
            return true; // two different originals: keep both items
        const bool selfOlder = self->savedAt < other->savedAt ||
                               (self->savedAt == other->savedAt && self->id < other->id);
        const ItemRow &keeper = selfOlder ? *self : *other;
        const ItemRow &loser = selfOlder ? *other : *self;
        if (!mergeInto(db, loser, keeper, error))
            return false;
        ++stats->merged;
        if (!selfOlder)
            return true; // the keeper already has the hash
    }
    if (!exec(db, QStringLiteral("update saved_items set metadata_hash = ? where id = ?"),
              {hash, itemId}, error))
        return false;
    ++stats->hashes;
    return true;
}

bool decodeTagNames(QSqlDatabase &db, const QString &table, QString *error, TagDecodeStats *stats)
{
    QList<std::pair<QString, QString>> rows;
    {
        QSqlQuery q(db);
        if (!exec(db,
                  QStringLiteral("select source, name from %1 where name like '%&%'").arg(table),
                  {}, error, &q))
            return false;
        while (q.next())
            rows.append({q.value(0).toString(), q.value(1).toString()});
    }
    for (const auto &[source, name] : rows) {
        const QString plain = core::decodeEntities(name);
        if (plain == name)
            continue;
        // When the plain name is already there, it came from the tag API: drop the escaped row.
        if (!exec(db,
                  QStringLiteral("update or ignore %1 set name = ? where source = ? and name = ?")
                      .arg(table),
                  {plain, source, name}, error) ||
            !exec(db, QStringLiteral("delete from %1 where source = ? and name = ?").arg(table),
                  {source, name}, error))
            return false;
        ++stats->tagNames;
    }
    return true;
}
} // namespace

bool decodeStoredTags(QSqlDatabase &db, QString *error, TagDecodeStats *stats)
{
    QString err;
    TagDecodeStats local;
    TagDecodeStats &st = stats ? *stats : local;
    st = TagDecodeStats();
    const auto fail = [&]() {
        if (error)
            *error = err;
        return false;
    };

    // 1. Post snapshots, and the hashes of the items they describe.
    struct Snapshot {
        QString id, itemId, text, hash, source, remoteId;
        bool current = false;
    };
    QList<Snapshot> snapshots;
    {
        QSqlQuery q(db);
        if (!exec(db,
                  QStringLiteral("select s.id, s.item_id, s.snapshot, i.metadata_hash, i.source, "
                                 "i.remote_id, s.id = i.snapshot_id from post_snapshots s join "
                                 "saved_items i on i.id = s.item_id where s.snapshot like '%&%' "
                                 "order by i.saved_at, i.id"),
                  {}, &err, &q))
            return fail();
        while (q.next())
            snapshots.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                              q.value(3).toString(), q.value(4).toString(), q.value(5).toString(),
                              q.value(6).toBool()});
    }
    QList<std::pair<QString, QString>> rehashes; // item id, decoded hash
    for (const Snapshot &s : snapshots) {
        QStringList oldTags, newTags;
        const auto text = decodeSnapshotTags(s.text, &oldTags, &newTags);
        if (!text)
            continue;
        if (!exec(db, QStringLiteral("update post_snapshots set snapshot = ? where id = ?"),
                  {*text, s.id}, &err))
            return fail();
        ++st.snapshots;
        if (!s.current)
            continue;
        const QJsonObject o = QJsonDocument::fromJson(s.text.toUtf8()).object();
        const QJsonValue w = o.value(QLatin1String("width"));
        const QJsonValue h = o.value(QLatin1String("height"));
        const QJsonValue url = o.value(QLatin1String("fileUrl"));
        if (!w.isDouble() || !h.isDouble() || !std::isfinite(w.toDouble()) ||
            !std::isfinite(h.toDouble()) || !url.isString())
            continue;
        const auto hashOf = [&](const QStringList &tags) {
            return core::metadataHash(s.source, s.remoteId, tags, w.toDouble(), h.toDouble(),
                                      url.toString());
        };
        if (hashOf(oldTags) != s.hash)
            continue; // not a hash this snapshot produced: leave it
        rehashes.append({s.itemId, hashOf(newTags)});
    }
    for (const auto &[itemId, hash] : rehashes)
        if (!rehash(db, itemId, hash, &err, &st))
            return fail();

    // 2. Pending favorites-import entries (snapshot JSON of posts still to save).
    {
        QList<std::pair<QVariant, QVariant>> keys;
        QStringList texts;
        QSqlQuery q(db);
        if (!exec(
                db,
                QStringLiteral("select import_id, position, metadata from favorite_import_entries "
                               "where metadata like '%&%'"),
                {}, &err, &q))
            return fail();
        while (q.next()) {
            keys.append({q.value(0), q.value(1)});
            texts.append(q.value(2).toString());
        }
        q.finish();
        for (qsizetype i = 0; i < keys.size(); ++i) {
            const auto text = decodeSnapshotTags(texts.at(i));
            if (!text)
                continue;
            if (!exec(db,
                      QStringLiteral("update favorite_import_entries set metadata = ? where "
                                     "import_id = ? and position = ?"),
                      {*text, keys.at(i).first, keys.at(i).second}, &err))
                return fail();
            ++st.snapshots;
        }
    }

    // 3. Posts held in workspace checkpoints.
    {
        QList<std::pair<QString, QString>> rows;
        QSqlQuery q(db);
        if (!exec(
                db,
                QStringLiteral("select id, checkpoint from workspaces where checkpoint like '%&%'"),
                {}, &err, &q))
            return fail();
        while (q.next())
            rows.append({q.value(0).toString(), q.value(1).toString()});
        q.finish();
        for (const auto &[id, text] : rows) {
            QJsonValue value = QJsonDocument::fromJson(text.toUtf8()).object();
            if (!decodeCheckpointPosts(value))
                continue;
            if (!exec(db, QStringLiteral("update workspaces set checkpoint = ? where id = ?"),
                      {QString::fromUtf8(
                           QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact)),
                       id},
                      &err))
                return fail();
        }
    }

    // 4. Cached tag names.
    for (const QString &table : {QStringLiteral("source_tags"), QStringLiteral("tag_safety")})
        if (!decodeTagNames(db, table, &err, &st))
            return fail();
    return true;
}

} // namespace panbooru::store
