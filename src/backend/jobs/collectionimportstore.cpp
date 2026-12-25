#include "collectionimportstore.h"

#include "backend/library/safesql.h"
#include "backend/library/sqlutil.h"
#include "backend/source/gelboorunormalize.h"
#include "core/booruquery.h"
#include "core/exploresearch.h"
#include "core/postedwindow.h"
#include "core/postkey.h"
#include "core/safemode.h"

#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUuid>
#include <cmath>

namespace panbooru::backend::jobs
{

using library::run;
using library::scalar;
using library::Transaction;

namespace
{
const char *const kSelect =
    "select id, operation, destination_kind, destination_album_id, source_kind, source_album_id, "
    "query, rating, media, sort, posted_from, posted_to, from_id, to_id, random_seed, excluded_ids, "
    "page_cursor, added_count, examined_count, total, state, phase, error, blacklist, booru, safe "
    "from collection_imports";

ImportRow rowFrom(QSqlQuery &q)
{
    ImportRow r;
    int i = 0;
    r.id = q.value(i++).toString();
    r.operation = q.value(i++).toString();
    r.destinationKind = q.value(i++).toString();
    r.destinationAlbumId = q.value(i++).toString();
    r.sourceKind = q.value(i++).toString();
    r.sourceAlbumId = q.value(i++).toString();
    r.query = q.value(i++).toString();
    r.rating = q.value(i++).toString();
    r.media = q.value(i++).toString();
    r.sort = q.value(i++).toString();
    r.postedFrom = q.value(i++).toString();
    r.postedTo = q.value(i++).toString();
    if (!q.value(i).isNull())
        r.fromId = q.value(i).toLongLong();
    ++i;
    if (!q.value(i).isNull())
        r.toId = q.value(i).toLongLong();
    ++i;
    r.randomSeed = q.value(i++).toLongLong();
    r.excludedIds = q.value(i++).toString();
    r.pageCursor = q.value(i++).toInt();
    r.addedCount = q.value(i++).toInt();
    r.examinedCount = q.value(i++).toInt();
    if (!q.value(i).isNull())
        r.total = q.value(i).toLongLong();
    ++i;
    r.state = q.value(i++).toString();
    r.phase = q.value(i++).toString();
    r.error = q.value(i++).toString();
    r.blacklist = q.value(i++).toString();
    r.booru = core::booruOrGelbooru(q.value(i++).toString());
    r.safe = q.value(i++).toBool();
    return r;
}

QVariant nullable(const QString &s)
{
    return s.isEmpty() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(s);
}

QString nonNull(const QString &s)
{
    return s.isNull() ? QStringLiteral("") : s;
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

/// Set in a stored blacklist whose import pages by today's upstreamTerms from its first page on.
/// Imports queued before OR groups were read as alternatives lack it (restartChangedWalks).
const QLatin1String kOrGroupsRead("orGroups");

CreateResult reject(const QString &code, const QString &message)
{
    CreateResult r;
    r.code = code;
    r.message = message;
    return r;
}

QString jsonText(const QStringList &list)
{
    QJsonArray a;
    for (const QString &s : list)
        a.append(s);
    return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}

QString compactJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QStringList parseStringList(const QString &text, bool *ok = nullptr)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (ok)
        *ok = err.error == QJsonParseError::NoError && doc.isArray();
    QStringList out;
    for (const QJsonValue &v : doc.array())
        if (v.isString())
            out.append(v.toString());
    return out;
}

/// With `safe`, only albums marked "Show in safe mode" exist (docs/SAFE-MODE-PLAN.md).
bool albumExists(QSqlDatabase &db, const QString &id, bool safe = false)
{
    return library::exists(db,
                           safe ? QStringLiteral("select 1 from albums where id = ? and show_in_safe_mode = 1")
                                : QStringLiteral("select 1 from albums where id = ?"),
                           {id});
}

QString destinationName(QSqlDatabase &db, const ImportRow &row)
{
    if (row.gelbooruFavorites())
        return QStringLiteral("Gelbooru favorites");
    if (row.destinationKind == QLatin1String("favorite"))
        return QStringLiteral("Favorites");
    const QString name = scalar(db, QStringLiteral("select name from albums where id = ?"),
                                {row.destinationAlbumId})
                             .toString();
    return name.isEmpty() ? QStringLiteral("Album") : name;
}

QString readId(const QJsonValue &v)
{
    if (!v.isString())
        return {};
    const QString id = v.toString().trimmed();
    return id.isEmpty() || id.size() > 200 ? QString() : id;
}


QString sortTag(const QString &sort, qint64 seed)
{
    if (sort == QLatin1String("Oldest"))
        return QStringLiteral("sort:id:asc");
    if (sort == QLatin1String("Highest score"))
        return QStringLiteral("sort:score");
    if (sort == QLatin1String("Random"))
        return QStringLiteral("sort:random:%1").arg(seed);
    return {};
}

bool memberExists(QSqlDatabase &db, const library::PostMetadata &metadata, const ImportRow &row)
{
    // The item the save will use: also one of the same file from another booru.
    const QString item = library::existingItem(db, metadata);
    if (item.isEmpty())
        return false;
    if (row.destinationKind == QLatin1String("favorite"))
        return library::exists(db, QStringLiteral("select 1 from favorites where item_id = ?"), {item});
    return library::exists(db, QStringLiteral("select 1 from album_items where album_id = ? and item_id = ?"),
                           {row.destinationAlbumId, item});
}

/// SQL: a failed import that a newer attempt replaced: the same operation on the same posts and
/// destination. One with other filters did not do its work, so the failure stays.
QString supersededSql()
{
    return QStringLiteral("(state = 'failed' and exists ("
                          "select 1 from collection_imports as newer "
                          "where newer.operation = collection_imports.operation "
                          "and newer.source_kind = collection_imports.source_kind "
                          "and ifnull(newer.source_album_id, '') = ifnull(collection_imports.source_album_id, '') "
                          "and newer.query = collection_imports.query "
                          "and newer.rating = collection_imports.rating "
                          "and newer.media = collection_imports.media "
                          "and newer.posted_from = collection_imports.posted_from "
                          "and newer.posted_to = collection_imports.posted_to "
                          "and newer.excluded_ids = collection_imports.excluded_ids "
                          "and newer.safe = collection_imports.safe "
                          "and newer.booru = collection_imports.booru "
                          "and newer.destination_kind = collection_imports.destination_kind "
                          "and ifnull(newer.destination_album_id, '') = ifnull(collection_imports.destination_album_id, '') "
                          "and newer.created_at > collection_imports.created_at "
                          "and newer.state in ('queued', 'leased', 'paused', 'succeeded')))");
}

int changes(QSqlQuery &q)
{
    return q.numRowsAffected();
}

int update(QSqlDatabase &db, const QString &sql, const QVariantList &args)
{
    QSqlQuery q(db);
    run(db, sql, args, &q);
    return changes(q);
}
} // namespace

QString mediaTag(const QStringList &selected)
{
    return core::mediaTag(selected);
}

std::optional<ImportRow> readImport(QSqlDatabase &db, const QString &id)
{
    QSqlQuery q(db);
    if (!run(db, QString::fromLatin1(kSelect) + QStringLiteral(" where id = ?"), {id}, &q) || !q.next())
        return std::nullopt;
    return rowFrom(q);
}

QString ownerMessage(const QString &error)
{
    // SourceService::unusableReason, and CollectionImportService's own.
    static const QRegularExpression own(QStringLiteral(
        "^[^/]+ (is switched off|was removed|needs its user id and API key|can't run this search|"
        "rejected the request(\\. Check the API key\\.)?)\\z"));
    return own.match(error).hasMatch() ? error : QString();
}

QJsonObject importView(QSqlDatabase &db, const ImportRow &row)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), row.id);
    o.insert(QStringLiteral("state"), row.state);
    o.insert(QStringLiteral("operation"), row.operation);
    o.insert(QStringLiteral("source"),
             row.gelbooruFavorites() ? QStringLiteral("gelbooru-favorites") : QStringLiteral("query"));
    o.insert(QStringLiteral("destinationName"), destinationName(db, row));
    o.insert(QStringLiteral("destinationKind"), row.destinationKind);
    o.insert(QStringLiteral("albumId"), row.destinationKind == QLatin1String("album")
                                            ? QJsonValue(row.destinationAlbumId)
                                            : QJsonValue(QJsonValue::Null));
    o.insert(QStringLiteral("addedCount"), row.addedCount);
    if (row.gelbooruFavorites())
        o.insert(QStringLiteral("examined"),
                 row.total ? qint64(std::min<qint64>(row.examinedCount, *row.total))
                           : qint64(row.examinedCount));
    else
        o.insert(QStringLiteral("examined"), QJsonValue::Null);
    o.insert(QStringLiteral("total"), row.total ? QJsonValue(*row.total) : QJsonValue::Null);
    if (!row.gelbooruFavorites())
        o.insert(QStringLiteral("stage"), QJsonValue::Null);
    else
        o.insert(QStringLiteral("stage"), row.phase == QLatin1String("save")
                                              ? QStringLiteral("saving")
                                              : (row.phase == QLatin1String("info") ? QStringLiteral("details")
                                                                                    : QStringLiteral("listing")));
    o.insert(QStringLiteral("error"), row.error.isEmpty() ? QJsonValue::Null : QJsonValue(row.error));
    o.insert(QStringLiteral("message"), ownerMessage(row.error));
    return o;
}

bool importVisible(QSqlDatabase &db, const ImportRow &row, bool safe)
{
    if (!safe)
        return true;
    if (row.destinationKind == QLatin1String("album") && !albumExists(db, row.destinationAlbumId, true))
        return false;
    if (row.sourceKind == QLatin1String("album") && !albumExists(db, row.sourceAlbumId, true))
        return false;
    return true;
}

std::optional<QJsonObject> readImportView(QSqlDatabase &db, const QString &id, bool safe)
{
    const auto row = readImport(db, id);
    if (!row || !importVisible(db, *row, safe))
        return std::nullopt;
    return importView(db, *row);
}

QJsonArray listImports(QSqlDatabase &db, bool safe)
{
    QSqlQuery q(db);
    QList<ImportRow> rows;
    if (run(db,
            QString::fromLatin1(kSelect) +
                QStringLiteral(" where state in ('queued', 'leased', 'paused', 'failed') and not ") +
                supersededSql() + QStringLiteral(" order by created_at, id"),
            {}, &q))
        while (q.next())
            rows.append(rowFrom(q));
    q.finish();
    QJsonArray out;
    for (const ImportRow &r : rows)
        if (importVisible(db, r, safe))
            out.append(importView(db, r));
    return out;
}

CreateResult createImport(QSqlDatabase &db, const QJsonObject &draft, std::optional<qint64> fromId,
                          std::optional<qint64> toId, qint64 now, bool safe,
                          const core::BlacklistList &blacklist)
{
    QString operation = QStringLiteral("add");
    if (draft.contains(QStringLiteral("operation"))) {
        const QJsonValue v = draft.value(QStringLiteral("operation"));
        if (v.isString() && v.toString() == QLatin1String("remove"))
            operation = QStringLiteral("remove");
        else if (!(v.isString() && v.toString() == QLatin1String("add")))
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Import operation is invalid"));
    }
    const QString destination = draft.value(QStringLiteral("destination")).toString();
    if (destination != QLatin1String("favorite") && destination != QLatin1String("album"))
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Import destination is invalid"));
    const QString source = draft.value(QStringLiteral("source")).toString();
    static const QStringList sources{"gelbooru", "favorites", "album", "saved-search"};
    if (!sources.contains(source))
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Import source is invalid"));
    const bool dateAdded = draft.value(QStringLiteral("sort")).toString() == QLatin1String("Date added");
    if (dateAdded && source != QLatin1String("favorites") && source != QLatin1String("album"))
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Sort is invalid"));

    QJsonObject appliedBody;
    appliedBody.insert(QStringLiteral("query"),
                       draft.contains(QStringLiteral("query")) ? draft.value(QStringLiteral("query"))
                                                               : QJsonValue(QString()));
    if (draft.contains(QStringLiteral("rating")))
        appliedBody.insert(QStringLiteral("rating"), draft.value(QStringLiteral("rating")));
    if (draft.contains(QStringLiteral("media")))
        appliedBody.insert(QStringLiteral("media"), draft.value(QStringLiteral("media")));
    if (dateAdded)
        appliedBody.insert(QStringLiteral("sort"), QStringLiteral("Newest"));
    else if (draft.contains(QStringLiteral("sort")))
        appliedBody.insert(QStringLiteral("sort"), draft.value(QStringLiteral("sort")));
    if (draft.contains(QStringLiteral("postedFrom")))
        appliedBody.insert(QStringLiteral("postedFrom"), draft.value(QStringLiteral("postedFrom")));
    if (draft.contains(QStringLiteral("postedTo")))
        appliedBody.insert(QStringLiteral("postedTo"), draft.value(QStringLiteral("postedTo")));
    const collection::AppliedParse applied = collection::readAppliedSearch(appliedBody);
    if (!applied.ok)
        return reject(QStringLiteral("BAD_REQUEST"), applied.message);

    QStringList excluded;
    const QJsonValue excludedValue = draft.value(QStringLiteral("excludedIds"));
    if (!excludedValue.isUndefined()) {
        if (!excludedValue.isArray())
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Excluded posts are invalid"));
        for (const QJsonValue &v : excludedValue.toArray()) {
            const QString id = readId(v);
            if (id.isEmpty())
                return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Excluded posts are invalid"));
            if (!excluded.contains(id))
                excluded.append(id);
        }
        if (excluded.size() > 10'000)
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Excluded posts are invalid"));
    }

    // The blacklist is fixed now: a resumed import sends the same terms
    // (docs/features/tag-blacklist.md). Only remote searches send it.
    const bool remote =
        source == QLatin1String("gelbooru") || source == QLatin1String("saved-search");
    QString booru = core::kGelbooru;
    if (remote) {
        const std::optional<QString> named =
            core::normalizedBooru(draft.value(QStringLiteral("booru")).toString());
        if (!named)
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Booru is invalid"));
        booru = *named;
        // Keys from the view: only this booru's posts can be in the import.
        excluded = core::idsOnBooru(excluded, booru);
    }

    QString albumId;
    if (destination == QLatin1String("album")) {
        albumId = readId(draft.value(QStringLiteral("albumId")));
        if (albumId.isEmpty())
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Album is invalid"));
        if (!albumExists(db, albumId, safe))
            return reject(QStringLiteral("NOT_FOUND"), QStringLiteral("Album was not found"));
    }
    QString sourceAlbumId;
    if (source == QLatin1String("album")) {
        sourceAlbumId = readId(draft.value(QStringLiteral("sourceAlbumId")));
        if (sourceAlbumId.isEmpty())
            return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Source album is invalid"));
        if (!albumExists(db, sourceAlbumId, safe))
            return reject(QStringLiteral("NOT_FOUND"), QStringLiteral("Album was not found"));
    }

    qint64 seed = 0;
    if (applied.applied.sort == QLatin1String("Random")) {
        const QJsonValue s = draft.value(QStringLiteral("seed"));
        if (s.isDouble() && s.toDouble() == std::floor(s.toDouble()) && s.toDouble() >= 0 &&
            s.toDouble() <= 1'000'000)
            seed = qint64(s.toDouble());
        else
            seed = QRandomGenerator::global()->bounded(10'001);
    }

    QVariant storedBlacklist{QMetaType(QMetaType::QString)};
    if (remote && !blacklist.isEmpty()) {
        QJsonObject stored = core::blacklistToJson(blacklist);
        stored.insert(kOrGroupsRead, true);
        storedBlacklist = compactJson(stored);
    }
    const QString id = newId();
    QSqlQuery insertQuery(db);
    const bool ok = run(
        db,
        QStringLiteral(
            "insert into collection_imports (id, operation, destination_kind, destination_album_id, "
            "source_kind, source_album_id, query, rating, media, sort, posted_from, posted_to, from_id, "
            "to_id, random_seed, excluded_ids, page_cursor, added_count, total, state, error, lease_until, "
            "created_at, updated_at, blacklist, booru, safe) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
            "?, ?, ?, ?, 0, 0, null, 'queued', null, null, ?, ?, ?, ?, ?)"),
        {id, operation, destination, nullable(albumId), source, nullable(sourceAlbumId),
         applied.applied.query, jsonText(applied.applied.rating), jsonText(applied.applied.media),
         dateAdded ? QStringLiteral("Date added") : applied.applied.sort, nonNull(applied.applied.postedFrom),
         nonNull(applied.applied.postedTo), fromId ? QVariant(*fromId) : QVariant(QMetaType(QMetaType::LongLong)),
         toId ? QVariant(*toId) : QVariant(QMetaType(QMetaType::LongLong)), seed, jsonText(excluded), now,
         now, storedBlacklist, booru, safe ? 1 : 0},
        &insertQuery);
    if (!ok)
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Import could not be stored ") + insertQuery.lastError().text());
    dropSuperseded(db);
    CreateResult r;
    r.ok = true;
    r.id = id;
    r.view = readImportView(db, id).value_or(QJsonObject());
    return r;
}

CreateResult createGelbooruFavoriteImport(QSqlDatabase &db, const QString &userValue, qint64 now)
{
    const QString userId = userValue.trimmed();
    static const QRegularExpression digits(QStringLiteral("^\\d{1,20}$"));
    if (!digits.match(userId).hasMatch())
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Gelbooru user id is invalid"));
    if (library::exists(db,
                        QStringLiteral("select 1 from collection_imports where source_kind = "
                                       "'gelbooru-favorites' and query = ? and state in ('queued', "
                                       "'leased', 'paused') limit 1"),
                        {userId}))
        return reject(QStringLiteral("CONFLICT"), QStringLiteral("A favorites import for this account is already running"));
    const QString id = newId();
    if (!run(db,
             QStringLiteral(
                 "insert into collection_imports (id, operation, destination_kind, destination_album_id, "
                 "source_kind, source_album_id, query, rating, media, sort, posted_from, posted_to, "
                 "from_id, to_id, random_seed, excluded_ids, page_cursor, added_count, total, state, "
                 "error, lease_until, created_at, updated_at) values (?, 'add', 'favorite', null, "
                 "'gelbooru-favorites', null, ?, '[]', '[]', 'Newest', '', '', null, null, 0, '[]', 0, 0, "
                 "null, 'queued', null, null, ?, ?)"),
             {id, userId, now, now}))
        return reject(QStringLiteral("BAD_REQUEST"), QStringLiteral("Import could not be stored"));
    dropSuperseded(db);
    CreateResult r;
    r.ok = true;
    r.id = id;
    r.view = readImportView(db, id).value_or(QJsonObject());
    return r;
}

bool pauseImport(QSqlDatabase &db, const QString &id, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'paused', lease_until = null, "
                                 "updated_at = ? where id = ? and state in ('queued', 'leased')"),
                  {now, id}) > 0;
}

int pauseAllImports(QSqlDatabase &db, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'paused', lease_until = null, "
                                 "updated_at = ? where state in ('queued', 'leased')"),
                  {now});
}

bool resumeImport(QSqlDatabase &db, const QString &id, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'queued', lease_until = null, "
                                 "updated_at = ? where id = ? and state = 'paused'"),
                  {now, id}) > 0;
}

int resumeAllImports(QSqlDatabase &db, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'queued', lease_until = null, "
                                 "updated_at = ? where state = 'paused'"),
                  {now});
}

bool cancelImport(QSqlDatabase &db, const QString &id, qint64 now)
{
    const int n = update(db,
                         QStringLiteral("update collection_imports set state = 'cancelled', lease_until = "
                                        "null, updated_at = ? where id = ? and state in ('queued', "
                                        "'leased', 'paused')"),
                         {now, id});
    dropEntries(db);
    return n > 0;
}

int cancelGelbooruFavoriteImports(QSqlDatabase &db, qint64 now)
{
    const int n = update(db,
                         QStringLiteral("update collection_imports set state = 'cancelled', lease_until = "
                                        "null, updated_at = ? where source_kind = 'gelbooru-favorites' and "
                                        "state in ('queued', 'leased', 'paused')"),
                         {now});
    dropEntries(db);
    return n;
}

bool retryImport(QSqlDatabase &db, const QString &id, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'queued', error = null, "
                                 "lease_until = null, updated_at = ? where id = ? and state = 'failed'"),
                  {now, id}) > 0;
}

bool dismissImport(QSqlDatabase &db, const QString &id)
{
    return update(db,
                  QStringLiteral("delete from collection_imports where id = ? and state in ('failed', "
                                 "'cancelled')"),
                  {id}) > 0;
}

int recoverLeased(QSqlDatabase &db)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'queued', lease_until = null "
                                 "where state = 'leased'"),
                  {});
}

void dropSuperseded(QSqlDatabase &db)
{
    run(db, QStringLiteral("delete from collection_imports where ") + supersededSql());
    dropEntries(db);
}

int restartChangedWalks(QSqlDatabase &db)
{
    struct Walk {
        QString id;
        QString query;
        QJsonObject blacklist;
    };
    QList<Walk> walks;
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("select id, query, blacklist from collection_imports where blacklist is not "
                            "null and state in ('queued', 'leased', 'paused', 'failed')"),
             {}, &q))
        return 0;
    while (q.next())
        walks.append({q.value(0).toString(), q.value(1).toString(),
                      QJsonDocument::fromJson(q.value(2).toString().toUtf8()).object()});
    q.finish();

    // Only an excluded tag or a rating among alternatives was read differently.
    static const QRegularExpression changed(QStringLiteral("(^|[\\s{~])(-|rating:)"),
                                            QRegularExpression::CaseInsensitiveOption);
    int restarted = 0;
    for (Walk &w : walks) {
        if (w.blacklist.contains(kOrGroupsRead))
            continue;
        w.blacklist.insert(kOrGroupsRead, true);
        const bool restart = w.query.contains(u'~') && w.query.contains(changed);
        const int n = update(db,
                             restart ? QStringLiteral("update collection_imports set blacklist = ?, "
                                                      "page_cursor = 0, total = null where id = ?")
                                     : QStringLiteral(
                                           "update collection_imports set blacklist = ? where id = ?"),
                             {compactJson(w.blacklist), w.id});
        restarted += restart ? n : 0;
    }
    return restarted;
}

bool hasQueued(QSqlDatabase &db)
{
    return library::exists(db, QStringLiteral("select 1 from collection_imports where state = 'queued' limit 1"));
}

QString importState(QSqlDatabase &db, const QString &id)
{
    return scalar(db, QStringLiteral("select state from collection_imports where id = ?"), {id}).toString();
}

bool markFailed(QSqlDatabase &db, const QString &id, const QString &error, qint64 now)
{
    return update(db,
                  QStringLiteral("update collection_imports set state = 'failed', error = ?, lease_until "
                                 "= null, updated_at = ? where id = ? and state = 'leased'"),
                  {error, now, id}) > 0 ||
           importState(db, id) != QLatin1String("leased");
}

bool albumMissing(QSqlDatabase &db, const ImportRow &row)
{
    return (row.destinationKind == QLatin1String("album") && !albumExists(db, row.destinationAlbumId)) ||
           (row.sourceKind == QLatin1String("album") && !albumExists(db, row.sourceAlbumId));
}

std::optional<ImportRow> claimNext(QSqlDatabase &db, qint64 now, bool &failed)
{
    for (;;) {
        const QString id = scalar(db,
                                  QStringLiteral("select id from collection_imports where state = 'queued' "
                                                 "order by created_at, id limit 1"))
                               .toString();
        if (id.isEmpty())
            return std::nullopt;
        Transaction tx(db); // one whose album is gone is not left claimed
        if (update(db,
                   QStringLiteral("update collection_imports set state = 'leased', lease_until = ?, "
                                  "updated_at = ? where id = ? and state = 'queued'"),
                   {now + kImportLeaseMs, now, id}) != 1)
            return std::nullopt; // could not be stored (a full disk): the same row would come again
        auto row = readImport(db, id);
        const bool missing = row && albumMissing(db, *row);
        if ((missing && !markFailed(db, id, kAlbumMissing, now)) || !tx.commit())
            return std::nullopt;
        if (row && !missing)
            return row;
        failed |= missing;
    }
}

std::optional<collection::AppliedSearch> storedApplied(const ImportRow &row)
{
    bool okRating = false;
    bool okMedia = false;
    QJsonArray rating;
    QJsonArray media;
    for (const QString &s : parseStringList(row.rating, &okRating))
        rating.append(s);
    for (const QString &s : parseStringList(row.media, &okMedia))
        media.append(s);
    if (!okRating || !okMedia)
        return std::nullopt;
    QJsonObject body{{"query", row.query},
                     {"rating", rating},
                     {"media", media},
                     {"sort", row.sort == QLatin1String("Date added") ? QStringLiteral("Newest") : row.sort},
                     {"postedFrom", row.postedFrom},
                     {"postedTo", row.postedTo}};
    const collection::AppliedParse parsed = collection::readAppliedSearch(body);
    if (!parsed.ok)
        return std::nullopt;
    return parsed.applied;
}

QSet<QString> excludedSet(const ImportRow &row)
{
    const QStringList ids = parseStringList(row.excludedIds);
    return QSet<QString>(ids.cbegin(), ids.cend());
}

QString upstreamTags(const ImportRow &row, const collection::AppliedSearch &applied)
{
    QStringList lower;
    for (const QString &r : applied.rating)
        lower.append(r.toLower());
    QString query = applied.query;
    if (row.generalOnly()) {
        query = core::stripRatingTerms(query);
        lower = core::safeRatings(lower);
    }
    core::PostedWindow window;
    window.fromId = row.fromId;
    window.toId = row.toId;
    QStringList parts{query, gelbooru::compileRatingTags(lower)};
    parts += core::postedWindowTags(window);
    parts << sortTag(applied.sort, row.randomSeed) << mediaTag(applied.media);
    if (!row.blacklist.isEmpty()) {
        const core::BlacklistList list =
            core::blacklistFromJson(QJsonDocument::fromJson(row.blacklist.toUtf8()).object());
        // The rating filter restricts only when it leaves some rating out (as compiled above).
        const QStringList restriction =
            gelbooru::compileRatingTags(lower).isEmpty() ? QStringList() : lower;
        parts += core::upstreamTerms(list, query, restriction, row.generalOnly()).terms;
    }
    parts.removeAll(QString());
    return parts.join(u' ').trimmed();
}

boorusearch::BooruSearch booruUpstream(const ImportRow &row,
                                       const collection::AppliedSearch &applied,
                                       const core::BooruProfile &profile)
{
    const core::BlacklistList list =
        row.blacklist.isEmpty()
            ? core::BlacklistList()
            : core::blacklistFromJson(QJsonDocument::fromJson(row.blacklist.toUtf8()).object());
    boorusearch::BooruSearch plan =
        boorusearch::booruSearch(applied.query, applied.rating, list, row.generalOnly(), profile);
    if (plan.kind != boorusearch::BooruSearch::Kind::Search)
        return plan;
    core::PostedWindow window;
    window.fromId = row.fromId;
    window.toId = row.toId;
    QStringList extra = core::postedWindowTags(window);
    extra << sortTag(applied.sort, row.randomSeed) << mediaTag(applied.media);
    extra.removeAll(QString());
    // The media terms may be an OR group, which the booru may not have.
    const std::optional<QString> tags = core::translateQuery(extra.join(u' '), profile);
    if (!tags) {
        plan.kind = boorusearch::BooruSearch::Kind::Unsupported;
        return plan;
    }
    plan.tags = QStringList{plan.tags, *tags}.join(u' ').trimmed();
    return plan;
}

int applyPost(QSqlDatabase &db, const ImportRow &row, const library::PostMetadata &metadata,
              const QString &itemId, qint64 now, std::optional<qint64> favoritedAt, PageEffects *effects)
{
    if (row.operation == QLatin1String("remove")) {
        QStringList ids;
        if (!itemId.isEmpty()) {
            ids << itemId;
        } else {
            QSqlQuery q(db);
            run(db, QStringLiteral("select id from saved_items where source = ? and remote_id = ?"),
                {metadata.source, metadata.remoteId}, &q);
            while (q.next())
                ids << q.value(0).toString();
            q.finish();
            // The item the post's heart stands for can be the same file saved from another booru.
            const bool favorite = row.destinationKind == QLatin1String("favorite");
            const QString key = core::PostKey{metadata.source, metadata.remoteId}.toString();
            const QString shown =
                library::itemsForPosts(
                    db, {{key, metadata.md5}},
                    favorite ? QStringLiteral("saved_items.id in (select item_id from favorites)")
                             : QStringLiteral("saved_items.id in (select item_id from album_items "
                                              "where album_id = ?)"),
                    favorite ? QVariantList() : QVariantList{row.destinationAlbumId})
                    .value(key);
            if (!shown.isEmpty() && !ids.contains(shown))
                ids << shown;
        }
        int removed = 0;
        for (const QString &id : ids) {
            // The stored rating can differ from the one the search gave.
            if (row.generalOnly() && !library::isSafeItem(db, id))
                continue;
            QStringList paths;
            const library::MembershipRemoval removal{
                id, row.destinationKind == QLatin1String("favorite") ? QStringLiteral("favorite")
                                                                     : QStringLiteral("album"),
                row.destinationAlbumId};
            // The whole import is one removal, which one undo restores.
            if (library::removeMemberships(db, {removal}, now, &paths, nullptr, row.id))
                ++removed;
            effects->releasedPaths += paths;
        }
        effects->added += removed;
        return removed;
    }
    const bool existed = memberExists(db, metadata, row);
    library::SaveResult saved;
    if (row.destinationKind == QLatin1String("favorite"))
        saved = library::saveFavorite(db, metadata, now, favoritedAt.value_or(now), row.gelbooruFavorites());
    else
        saved = library::saveAlbumMembership(db, metadata, row.destinationAlbumId, now);
    const int n = (!existed && saved.ok) ? 1 : 0;
    // A post that was there already may only be met again: its cancelled download stays cancelled.
    if (n)
        library::restartOriginal(db, saved.itemId, itemId.isEmpty() ? metadata.fileUrl : QString());
    effects->added += n;
    return n;
}

bool canApply(QSqlDatabase &db, const ImportRow &row)
{
    return library::exists(db,
                           QStringLiteral("select 1 from collection_imports where id = ? and page_cursor = ? "
                                          "and state in ('leased', 'paused')"),
                           {row.id, row.pageCursor});
}

bool commitPage(QSqlDatabase &db, const ImportRow &row, const PageCommit &c, qint64 now)
{
    const QVariant total = c.total ? QVariant(*c.total) : QVariant(QMetaType(QMetaType::LongLong));
    const QVariant phase = c.phase.isEmpty() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(c.phase);
    return update(db,
                  QStringLiteral(
                      "update collection_imports set page_cursor = page_cursor + ?, added_count = ?, "
                      "examined_count = ?, total = coalesce(?, total), phase = coalesce(?, phase), "
                      "state = case when state = 'paused' then 'paused' when ? = 1 then 'succeeded' else "
                      "'queued' end, error = null, lease_until = null, updated_at = ? where id = ? and "
                      "page_cursor = ? and state in ('leased', 'paused')"),
                  {c.bump ? 1 : 0, row.addedCount + c.added, c.examined, total, phase, c.done ? 1 : 0, now,
                   row.id, row.pageCursor}) > 0;
}

void putEntries(QSqlDatabase &db, const QString &importId, int firstPosition,
                const QList<ListEntry> &entries)
{
    int position = firstPosition;
    for (const ListEntry &e : entries) {
        run(db,
            QStringLiteral("insert or replace into favorite_import_entries (import_id, position, post_id, "
                           "added_at, metadata, saved) values (?, ?, ?, ?, null, 0)"),
            {importId, position++, e.postId,
             e.addedAt ? QVariant(*e.addedAt) : QVariant(QMetaType(QMetaType::LongLong))});
    }
}

int entryCount(QSqlDatabase &db, const QString &importId, const QString &where)
{
    return scalar(db,
                  QStringLiteral("select count(*) from favorite_import_entries where import_id = ? ") + where,
                  {importId})
        .toInt();
}

namespace
{
QList<ListEntry> readEntries(QSqlDatabase &db, const QString &where, const QString &importId, int limit)
{
    QSqlQuery q(db);
    QList<ListEntry> out;
    if (!run(db,
             QStringLiteral("select position, post_id, added_at, metadata from favorite_import_entries "
                            "where import_id = ? and ") +
                 where + QStringLiteral(" order by position limit ?"),
             {importId, limit}, &q))
        return out;
    while (q.next()) {
        ListEntry e;
        e.position = q.value(0).toInt();
        e.postId = q.value(1).toString();
        if (!q.value(2).isNull())
            e.addedAt = q.value(2).toLongLong();
        e.fetched = !q.value(3).isNull();
        e.metadata = q.value(3).toString();
        out.append(e);
    }
    return out;
}
} // namespace

QList<ListEntry> pendingDetails(QSqlDatabase &db, const QString &importId, int limit)
{
    return readEntries(db, QStringLiteral("metadata is null"), importId, limit);
}

QList<ListEntry> unsavedEntries(QSqlDatabase &db, const QString &importId, int limit,
                                bool withMetadata)
{
    return readEntries(db,
                       withMetadata ? QStringLiteral("saved = 0 and metadata is not null and metadata <> ''")
                                    : QStringLiteral("saved = 0"),
                       importId, limit);
}

void storeEntryMetadata(QSqlDatabase &db, const QString &importId, int position, const QString &metadata)
{
    run(db,
        QStringLiteral("update favorite_import_entries set metadata = ? where import_id = ? and position = ?"),
        {nonNull(metadata), importId, position});
}

void markEntrySaved(QSqlDatabase &db, const QString &importId, int position)
{
    run(db, QStringLiteral("update favorite_import_entries set saved = 1 where import_id = ? and position = ?"),
        {importId, position});
}

void dropEntries(QSqlDatabase &db)
{
    run(db,
        QStringLiteral("delete from favorite_import_entries where import_id not in (select id from "
                       "collection_imports where state in ('queued', 'leased', 'paused', 'failed'))"));
}

std::optional<library::PostMetadata> metadataFromJson(const QString &text)
{
    const QJsonObject s = QJsonDocument::fromJson(text.toUtf8()).object();
    if (!s.value(QLatin1String("remoteId")).isString() || !s.value(QLatin1String("fileUrl")).isString())
        return std::nullopt;
    library::PostMetadata m;
    m.source = s.value(QLatin1String("source")).isString() ? s.value(QLatin1String("source")).toString()
                                                            : QStringLiteral("gelbooru");
    m.remoteId = s.value(QLatin1String("remoteId")).toString();
    for (const QJsonValue &t : s.value(QLatin1String("tags")).toArray())
        if (t.isString())
            m.tags.append(t.toString());
    m.width = s.value(QLatin1String("width")).toDouble(std::nan(""));
    m.height = s.value(QLatin1String("height")).toDouble(std::nan(""));
    m.fileUrl = s.value(QLatin1String("fileUrl")).toString();
    m.previewUrl = s.value(QLatin1String("previewUrl")).toString();
    m.rating = s.value(QLatin1String("rating")).toString();
    const auto number = [&](const char *key) -> std::optional<double> {
        const QJsonValue v = s.value(QLatin1String(key));
        if (v.isDouble() && std::isfinite(v.toDouble()))
            return v.toDouble();
        return std::nullopt;
    };
    m.score = number("score");
    m.fileSize = number("fileSize");
    m.postedAt = number("postedAt");
    if (!std::isfinite(m.width) || !std::isfinite(m.height))
        return std::nullopt;
    return m;
}

RemovedFavorites removeImportedFavorites(QSqlDatabase &db, qint64 now, bool safe)
{
    RemovedFavorites out;
    out.cancelled = cancelGelbooruFavoriteImports(db, now);
    QSqlQuery q(db);
    QList<library::MembershipRemoval> removals;
    QString select = QStringLiteral("select item_id from favorites where imported = 1");
    if (safe)
        select += QStringLiteral(" and ") + library::safeItemSql(QStringLiteral("favorites.item_id"));
    if (run(db, select, {}, &q))
        while (q.next())
            removals.push_back({q.value(0).toString(), QStringLiteral("favorite"), {}});
    q.finish();
    if (!removals.isEmpty()) {
        library::removeMemberships(db, removals, now, &out.releasedPaths);
        out.removed = int(removals.size());
    }
    return out;
}

} // namespace panbooru::backend::jobs
