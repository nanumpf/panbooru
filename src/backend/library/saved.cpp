#include "backend/library/saved.h"

#include "backend/library/collectionsql.h"
#include "backend/library/sqlutil.h"

#include <QJsonDocument>
#include <QSqlRecord>
#include <QUuid>

#include <algorithm>

namespace panbooru::backend::collection
{
namespace
{

const char *const kSelect =
    "select id, name, type, query, rating, media, sort, posted_from, posted_to, created_at, "
    "updated_at, cover_saved, cover_primary, cover_support_1, cover_support_2, cover_support_3, "
    "cover_auto_stopped, cover_unsafe, booru, multi, left_out, cover_tags from saved_searches";

/// Empty strings must bind as '' (a null QString binds as SQL NULL).
QString text(const QString &value)
{
    return value.isNull() ? QString(QLatin1String("")) : value;
}

QString jsonList(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list)
        array.append(item);
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QJsonArray toArray(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list)
        array.append(item);
    return array;
}

CoverColumns readCover(const QSqlQuery &q)
{
    CoverColumns cover;
    cover.saved = q.value(11).toInt() == 1;
    cover.autoStopped = q.value(16).toInt() == 1;
    for (int i = 0; i < 4; ++i)
        cover.slotIds[i] = q.value(12 + i).isNull() ? QString() : q.value(12 + i).toString();
    return cover;
}

/// The `left_out` column: sorted, comma-separated; empty without Multi-Booru.
QString leftOutColumn(const AppliedSearch &applied)
{
    if (!applied.multi)
        return QString(QLatin1String(""));
    QStringList left = applied.leftOut;
    left.sort();
    return text(left.join(QLatin1Char(',')));
}

/// The `cover_tags` column (null in rows from before it).
QHash<QString, CoverPost> coverPosts(const QString &stored)
{
    QHash<QString, CoverPost> posts;
    const QJsonObject object = QJsonDocument::fromJson(stored.toUtf8()).object();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject post = it->toObject();
        CoverPost entry;
        for (const QJsonValue &tag : post.value("tags").toArray())
            entry.tags.append(tag.toString());
        entry.rating = post.value("rating").toString();
        posts.insert(it.key(), entry);
    }
    return posts;
}

QString coverPostsJson(const QHash<QString, CoverPost> &posts)
{
    QJsonObject object;
    for (auto it = posts.begin(); it != posts.end(); ++it)
        object.insert(it.key(),
                      QJsonObject{{"tags", toArray(it->tags)}, {"rating", it->rating}});
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QJsonObject present(QSqlDatabase &db, const DataPaths &paths, const QSqlQuery &q, bool safe,
                    const core::BlacklistList &blacklist)
{
    const QStringList rating = readStoredList(q.value(4).toString(), ratingChoices());
    const QStringList media = readStoredList(q.value(5).toString(), mediaChoices());
    const QString sortStored = q.value(6).toString();
    const QString sort = sortChoices().contains(sortStored) ? sortStored : QStringLiteral("Newest");
    const QString typeStored = q.value(2).toString();
    const QString type = savedSearchTypes().contains(typeStored) ? typeStored
                                                                 : QStringLiteral("search");
    CoverColumns cover = readCover(q);
    if (safe && (q.value(17).toInt() == 1 || !cover.saved)) {
        // Saved while it showed a post that isn't General: a safe workspace sees no cover. One the
        // app filled in is not judged at all: the page samples the search there instead.
        cover.saved = false;
        cover.slotIds = {};
    }
    QStringList stored;
    for (const QString &slot : cover.slotIds)
        if (!slot.isNull())
            stored.append(slot);
    CoverContext context = buildCoverContext(db, paths, stored, {}, blacklist,
                                             coverPosts(q.value(21).toString()));
    if (safe)
        context.previews.clear(); // a gone post's rating is gone too
    const QString postedFrom = q.value(7).toString();
    const QString postedTo = q.value(8).toString();
    const QString booru = core::booruOrGelbooru(q.value(18).toString());
    const bool multi = q.value(19).toInt() == 1;
    const QStringList leftOut =
        multi ? core::normalizedBoorus(q.value(20).toString().split(QLatin1Char(','),
                                                                     Qt::SkipEmptyParts))
              : QStringList();
    return {{"id", q.value(0).toString()},
            {"name", q.value(1).toString()},
            {"type", type},
            {"bookmarkLabel", bookmarkLabel(type)},
            {"query", q.value(3).toString()},
            {"rating", toArray(rating)},
            {"media", toArray(media)},
            {"sort", sort},
            {"postedFrom", postedFrom},
            {"postedTo", postedTo},
            {"booru", booru},
            {"multi", multi},
            {"leftOut", toArray(leftOut)},
            {"createdAt", double(q.value(9).toLongLong())},
            {"updatedAt", double(q.value(10).toLongLong())},
            {"cover", presentCover(cover, QStringLiteral("applied-query"), {}, context)},
            {"exploration", QJsonObject{{"action", "new-view"},
                                        {"reuse", false},
                                        {"background", false},
                                        {"placement", "top"},
                                        {"recordHistory", true},
                                        {"query", q.value(3).toString()},
                                        {"rating", toArray(rating)},
                                        {"media", toArray(media)},
                                        {"sort", sort},
                                        {"postedFrom", postedFrom},
                                        {"postedTo", postedTo},
                                        {"booru", booru},
                                        {"multi", multi},
                                        {"leftOut", toArray(leftOut)}}}};
}

QSqlQuery findApplied(QSqlDatabase &db, const AppliedSearch &applied)
{
    QSqlQuery q = exec(db,
                       QString::fromLatin1(kSelect) +
                           " where query = ? and rating = ? and media = ? and sort = ? and "
                           "posted_from = ? and posted_to = ? and booru = ? and multi = ? and "
                           "left_out = ?",
                       {text(applied.query), jsonList(applied.rating), jsonList(applied.media),
                        applied.sort, text(applied.postedFrom), text(applied.postedTo),
                        applied.booru, applied.multi ? 1 : 0, leftOutColumn(applied)});
    return q;
}

Result conflict(const QString &matchId)
{
    Result r = Result::error("CONFLICT", "A saved search already matches this applied query");
    r.extra.insert("matchId", matchId);
    return r;
}

Result notFound()
{
    return Result::notFound(QStringLiteral("Saved search was not found"));
}

} // namespace

QJsonArray listSavedSearches(QSqlDatabase &db, const DataPaths &paths, const QString &q,
                             const QString &type, bool safe,
                             const core::BlacklistList &blacklist)
{
    releaseUnreferencedCoverPreviews(db, paths);
    QSqlQuery rows = exec(db, QString::fromLatin1(kSelect) +
                                  " order by updated_at desc, created_at desc, id");
    const QString needle = q.trimmed().toLower();
    QJsonArray out;
    while (rows.next()) {
        if (!type.isEmpty() && rows.value(2).toString() != type)
            continue;
        if (!needle.isEmpty() && !rows.value(1).toString().toLower().contains(needle))
            continue;
        out.append(present(db, paths, rows, safe, blacklist));
    }
    return out;
}

std::optional<QJsonObject> readSavedSearch(QSqlDatabase &db, const DataPaths &paths,
                                           const QString &id, bool safe,
                                           const core::BlacklistList &blacklist)
{
    QSqlQuery q = exec(db, QString::fromLatin1(kSelect) + " where id = ?", {id});
    if (!q.next())
        return std::nullopt;
    return present(db, paths, q, safe, blacklist);
}

std::optional<CoverColumns> savedSearchCover(QSqlDatabase &db, const QString &id)
{
    QSqlQuery q = exec(db, QString::fromLatin1(kSelect) + " where id = ?", {id});
    if (!q.next())
        return std::nullopt;
    return readCover(q);
}

Result matchSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                        bool safe, const core::BlacklistList &blacklist)
{
    QSqlQuery q = findApplied(db, applied);
    if (!q.next())
        return Result::success(QJsonValue(QJsonValue::Null));
    return Result::success(present(db, paths, q, safe, blacklist));
}

Result createSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                         const QString &type, const QString &nameIn, qint64 now, bool safe,
                         const core::BlacklistList &blacklist)
{
    QString name = nameIn;
    if (name.isNull())
        name = applied.query.isEmpty() ? QStringLiteral("All posts") : applied.query;
    if (name.trimmed().isEmpty() || name.size() > nameLimit)
        return Result::badRequest(QStringLiteral("Saved search name is invalid"));
    {
        QSqlQuery existing = findApplied(db, applied);
        if (existing.next())
            return conflict(existing.value(0).toString());
    }
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery insert(db);
    insert.prepare("insert into saved_searches (id, name, type, query, rating, media, sort, "
                   "posted_from, posted_to, booru, multi, left_out, cover_saved, created_at, "
                   "updated_at) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?)");
    for (const QVariant &v :
         QVariantList{id, name, type.isEmpty() ? QStringLiteral("search") : type,
                      text(applied.query), jsonList(applied.rating), jsonList(applied.media),
                      applied.sort, text(applied.postedFrom), text(applied.postedTo),
                      applied.booru, applied.multi ? 1 : 0, leftOutColumn(applied), now, now})
        insert.addBindValue(v);
    if (!insert.exec()) {
        qWarning("saved search insert failed: %s", qPrintable(insert.lastError().text()));
        QSqlQuery match = findApplied(db, applied);
        if (match.next())
            return conflict(match.value(0).toString());
        return Result::notStored();
    }
    const auto saved = readSavedSearch(db, paths, id, safe, blacklist);
    if (!saved)
        return Result::notStored();
    return Result::success(*saved);
}

Result updateSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                         const QString &nameIn, const QString &typeIn, qint64 now, bool safe,
                         const core::BlacklistList &blacklist)
{
    QSqlQuery current = exec(db, "select name, type from saved_searches where id = ?", {id});
    if (!current.next())
        return notFound();
    if (nameIn.isNull() && typeIn.isEmpty())
        return Result::badRequest(QStringLiteral("Saved search update is invalid"));
    QString name = current.value(0).toString();
    if (!nameIn.isNull()) {
        const QString trimmed = nameIn.trimmed();
        if (trimmed.isEmpty() || trimmed.size() > nameLimit)
            return Result::badRequest(QStringLiteral("Saved search update is invalid"));
        name = trimmed;
    }
    const QString type = typeIn.isEmpty() ? current.value(1).toString() : typeIn;
    if (failed(exec(db, "update saved_searches set name = ?, type = ?, updated_at = ? where id = ?",
                    {name, type, now, id})))
        return Result::notStored();
    const auto saved = readSavedSearch(db, paths, id, safe, blacklist);
    return saved ? Result::success(*saved) : notFound();
}

Result deleteSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    QSqlQuery q = exec(db, "delete from saved_searches where id = ?", {id});
    if (failed(q))
        return Result::notStored();
    if (q.numRowsAffected() <= 0)
        return notFound();
    releaseUnreferencedCoverPreviews(db, paths);
    return Result::success(QJsonObject{{"removed", true}});
}

Result saveSavedSearchCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                            const std::array<QString, 4> &slotIds, qint64 now, bool coverUnsafe,
                            bool safe, const core::BlacklistList &blacklist,
                            const QHash<QString, CoverPost> &posts)
{
    QSqlQuery current = exec(db, "select cover_tags from saved_searches where id = ?", {id});
    if (!current.next())
        return notFound();
    // A slot kept from before has no post here: what was stored for it stays.
    const QHash<QString, CoverPost> before = coverPosts(current.value(0).toString());
    current.finish();
    QHash<QString, CoverPost> kept;
    for (const QString &slot : slotIds) {
        if (posts.contains(slot))
            kept.insert(slot, posts.value(slot));
        else if (before.contains(slot))
            kept.insert(slot, before.value(slot));
    }
    {
        library::Transaction tx(db);
        if (!writeManualCover(db, CoverTable::SavedSearches, id, slotIds, now) ||
            failed(exec(db, "update saved_searches set cover_unsafe = ?, cover_tags = ? where id = ?",
                        {coverUnsafe ? 1 : 0, coverPostsJson(kept), id})) ||
            !tx.commit())
            return Result::notStored();
    }
    const auto saved = readSavedSearch(db, paths, id, safe, blacklist);
    return saved ? Result::success(*saved) : notFound();
}

bool wantsSampledCover(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    const auto cover = savedSearchCover(db, id);
    if (!cover || cover->saved)
        return false;
    QStringList stored;
    for (const QString &slot : cover->slotIds)
        if (!slot.isNull())
            stored.append(slot);
    const QSet<QString> known = knownItems(db, stored);
    return stored.isEmpty() || std::any_of(stored.cbegin(), stored.cend(), [&](const QString &slot) {
               return !known.contains(slot) && coverPreviewFile(paths, slot).isEmpty();
           });
}

bool writeSampledCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                       const std::array<QString, 4> &slotIds,
                       const QHash<QString, CoverPost> &posts)
{
    if (!wantsSampledCover(db, paths, id))
        return false;
    return !failed(exec(db,
                        "update saved_searches set cover_primary = ?, cover_support_1 = ?, "
                        "cover_support_2 = ?, cover_support_3 = ?, cover_auto_stopped = 1, "
                        "cover_tags = ? where id = ?",
                        {nullable(slotIds[0]), nullable(slotIds[1]), nullable(slotIds[2]),
                         nullable(slotIds[3]), coverPostsJson(posts), id}));
}

} // namespace panbooru::backend::collection
