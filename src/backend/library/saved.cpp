#include "backend/library/saved.h"

#include "backend/library/collectionsql.h"

#include <QJsonDocument>
#include <QSqlRecord>
#include <QUuid>

namespace panbooru::backend::collection
{
namespace
{

const char *const kSelect =
    "select id, name, type, query, rating, media, sort, posted_from, posted_to, created_at, "
    "updated_at, cover_saved, cover_primary, cover_support_1, cover_support_2, cover_support_3, "
    "cover_auto_stopped, cover_unsafe, booru from saved_searches";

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

/// The `booru` column. A saved search has no column of its own for Multi-Booru, so it rides on
/// this one: a single-booru search stores the booru id alone, as before; a Multi-Booru one adds
/// `|multi` and, when boorus are left out, `|left=<id>,<id>` (sorted). Host names never hold `|`,
/// and the unique index and duplicate detection see the whole text.
QString booruColumn(const AppliedSearch &applied)
{
    if (!applied.multi)
        return applied.booru;
    QString out = applied.booru + QLatin1String("|multi");
    if (!applied.leftOut.isEmpty()) {
        QStringList left = applied.leftOut;
        left.sort();
        out += QLatin1String("|left=") + left.join(QLatin1Char(','));
    }
    return out;
}

struct BooruColumn {
    QString booru;
    bool multi = false;
    QStringList leftOut;
};

BooruColumn readBooruColumn(const QString &stored)
{
    const QStringList parts = stored.split(QLatin1Char('|'));
    BooruColumn out;
    out.booru = core::booruOrGelbooru(parts.value(0));
    for (qsizetype i = 1; i < parts.size(); ++i) {
        if (parts.at(i) == QLatin1String("multi"))
            out.multi = true;
        else if (parts.at(i).startsWith(QLatin1String("left=")))
            out.leftOut = core::normalizedBoorus(
                parts.at(i).mid(5).split(QLatin1Char(','), Qt::SkipEmptyParts));
    }
    if (!out.multi)
        out.leftOut.clear();
    return out;
}

QJsonObject present(QSqlDatabase &db, const DataPaths &paths, const QSqlQuery &q, bool safe)
{
    const QStringList rating = readStoredList(q.value(4).toString(), ratingChoices());
    const QStringList media = readStoredList(q.value(5).toString(), mediaChoices());
    const QString sortStored = q.value(6).toString();
    const QString sort = sortChoices().contains(sortStored) ? sortStored : QStringLiteral("Newest");
    const QString typeStored = q.value(2).toString();
    const QString type = savedSearchTypes().contains(typeStored) ? typeStored
                                                                 : QStringLiteral("search");
    CoverColumns cover = readCover(q);
    if (safe && q.value(17).toInt() == 1) {
        // Saved while it showed a post that isn't General: a safe workspace sees no cover.
        cover.saved = false;
        cover.slotIds = {};
    }
    QStringList stored;
    for (const QString &slot : cover.slotIds)
        if (!slot.isNull())
            stored.append(slot);
    const CoverContext context = buildCoverContext(db, paths, stored, {});
    const QString postedFrom = q.value(7).toString();
    const QString postedTo = q.value(8).toString();
    const BooruColumn column = readBooruColumn(q.value(18).toString());
    const QString booru = column.booru;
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
            {"multi", column.multi},
            {"leftOut", toArray(column.leftOut)},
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
                                        {"multi", column.multi},
                                        {"leftOut", toArray(column.leftOut)}}}};
}

QSqlQuery findApplied(QSqlDatabase &db, const AppliedSearch &applied)
{
    QSqlQuery q = exec(db,
                       QString::fromLatin1(kSelect) +
                           " where query = ? and rating = ? and media = ? and sort = ? and "
                           "posted_from = ? and posted_to = ? and booru = ?",
                       {text(applied.query), jsonList(applied.rating), jsonList(applied.media),
                        applied.sort, text(applied.postedFrom), text(applied.postedTo),
                        booruColumn(applied)});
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
                             const QString &type, bool safe)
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
        out.append(present(db, paths, rows, safe));
    }
    return out;
}

std::optional<QJsonObject> readSavedSearch(QSqlDatabase &db, const DataPaths &paths,
                                           const QString &id, bool safe)
{
    QSqlQuery q = exec(db, QString::fromLatin1(kSelect) + " where id = ?", {id});
    if (!q.next())
        return std::nullopt;
    return present(db, paths, q, safe);
}

std::optional<CoverColumns> savedSearchCover(QSqlDatabase &db, const QString &id)
{
    QSqlQuery q = exec(db, QString::fromLatin1(kSelect) + " where id = ?", {id});
    if (!q.next())
        return std::nullopt;
    return readCover(q);
}

Result matchSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                        bool safe)
{
    QSqlQuery q = findApplied(db, applied);
    if (!q.next())
        return Result::success(QJsonValue(QJsonValue::Null));
    return Result::success(present(db, paths, q, safe));
}

Result createSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                         const QString &type, const QString &nameIn, qint64 now, bool safe)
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
                   "posted_from, posted_to, booru, cover_saved, created_at, updated_at) values (?, "
                   "?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?)");
    for (const QVariant &v :
         QVariantList{id, name, type.isEmpty() ? QStringLiteral("search") : type,
                      text(applied.query), jsonList(applied.rating), jsonList(applied.media),
                      applied.sort, text(applied.postedFrom), text(applied.postedTo),
                      booruColumn(applied), now, now})
        insert.addBindValue(v);
    if (!insert.exec()) {
        qWarning("saved search insert failed: %s", qPrintable(insert.lastError().text()));
        QSqlQuery match = findApplied(db, applied);
        if (match.next())
            return conflict(match.value(0).toString());
        return Result::internal("Saved search was not stored");
    }
    const auto saved = readSavedSearch(db, paths, id, safe);
    if (!saved)
        return Result::internal("Saved search was not stored");
    return Result::success(*saved);
}

Result updateSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                         const QString &nameIn, const QString &typeIn, qint64 now, bool safe)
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
    exec(db, "update saved_searches set name = ?, type = ?, updated_at = ? where id = ?",
         {name, type, now, id});
    const auto saved = readSavedSearch(db, paths, id, safe);
    return saved ? Result::success(*saved) : notFound();
}

Result deleteSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id)
{
    QSqlQuery q = exec(db, "delete from saved_searches where id = ?", {id});
    if (q.numRowsAffected() <= 0)
        return notFound();
    releaseUnreferencedCoverPreviews(db, paths);
    return Result::success(QJsonObject{{"removed", true}});
}

Result saveSavedSearchCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                            const std::array<QString, 4> &slotIds, qint64 now, bool coverUnsafe,
                            bool safe)
{
    if (!exec(db, "select 1 from saved_searches where id = ?", {id}).next())
        return notFound();
    writeManualCover(db, CoverTable::SavedSearches, id, slotIds, now);
    exec(db, "update saved_searches set cover_unsafe = ? where id = ?", {coverUnsafe ? 1 : 0, id});
    const auto saved = readSavedSearch(db, paths, id, safe);
    return saved ? Result::success(*saved) : notFound();
}

} // namespace panbooru::backend::collection
