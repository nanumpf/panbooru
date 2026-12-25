#include "searchdownloadstore.h"

#include "backend/library/sqlutil.h"
#include "core/postkey.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QUuid>

namespace panbooru::backend::downloads
{

using library::run;
using library::scalar;

namespace
{
const char *const kColumns = "id, name, folder, search, tags, from_id, to_id, excluded_ids, options, "
                             "safe, state, phase, cursor, total, error";

QString json(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QJsonObject object(const QVariant &v)
{
    return QJsonDocument::fromJson(v.toString().toUtf8()).object();
}

QVariant optional(std::optional<qint64> v)
{
    return v ? QVariant(*v) : QVariant(QMetaType(QMetaType::LongLong));
}

std::optional<qint64> optionalOf(const QVariant &v)
{
    if (v.isNull())
        return std::nullopt;
    return v.toLongLong();
}

DownloadRow rowFrom(const QSqlQuery &q)
{
    DownloadRow r;
    r.id = q.value(0).toString();
    r.name = q.value(1).toString();
    r.folder = q.value(2).toString();
    r.search = object(q.value(3));
    r.tags = q.value(4).toString();
    r.fromId = optionalOf(q.value(5));
    r.toId = optionalOf(q.value(6));
    for (const QJsonValue &v : QJsonDocument::fromJson(q.value(7).toString().toUtf8()).array())
        r.excluded.insert(v.toString());
    r.options = object(q.value(8));
    r.safe = q.value(9).toInt() != 0;
    r.state = q.value(10).toString();
    r.phase = q.value(11).toString();
    r.cursor = optionalOf(q.value(12));
    r.total = optionalOf(q.value(13));
    r.error = q.value(14).toString();
    return r;
}

QJsonObject postJson(const core::DownloadedPost &p)
{
    QJsonObject tags;
    for (const auto &category : p.tags)
        tags.insert(category.first, QJsonArray::fromStringList(category.second));
    QJsonObject o{{"source", p.source}, {"rating", p.rating}, {"score", p.score},
                  {"width", p.width},   {"height", p.height}, {"tags", tags}};
    if (p.embedded)
        o.insert(QStringLiteral("embedded"), true);
    return o;
}
} // namespace

int DownloadRow::limit() const
{
    return qMax(0, options.value(QStringLiteral("limit")).toInt());
}

bool DownloadRow::videos() const
{
    return options.value(QStringLiteral("videos")).toBool(true);
}

QString DownloadRow::templateText() const
{
    const QString t = options.value(QStringLiteral("template")).toString();
    return t.isEmpty() ? QStringLiteral("{id}.{ext}") : t;
}

QStringList DownloadRow::sidecarKinds() const
{
    QStringList out;
    for (const QJsonValue &v : options.value(QStringLiteral("sidecars")).toArray())
        if (core::sidecarKinds().contains(v.toString()) && !out.contains(v.toString()))
            out << v.toString();
    return out;
}

bool DownloadRow::embed() const
{
    return options.value(QStringLiteral("embed")).toBool(false);
}

QString DownloadRow::booru() const
{
    return core::booruOrGelbooru(search.value(QStringLiteral("booru")).toString());
}

QString insertDownload(QSqlDatabase &db, const NewDownload &d, qint64 now)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool ok = run(
        db,
        QStringLiteral("insert into search_downloads (id, name, folder, search, tags, from_id, to_id, "
                       "excluded_ids, options, safe, state, created_at, updated_at) "
                       "values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'queued', ?, ?)"),
        {id, d.name, d.folder, json(d.search), d.tags, optional(d.fromId), optional(d.toId),
         QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(d.excludedIds)).toJson(QJsonDocument::Compact)),
         json(d.options), d.safe ? 1 : 0, now, now});
    return ok ? id : QString();
}

std::optional<DownloadRow> readDownload(QSqlDatabase &db, const QString &id)
{
    QSqlQuery q(db);
    if (!run(db, QStringLiteral("select %1 from search_downloads where id = ?").arg(QLatin1String(kColumns)),
             {id}, &q) ||
        !q.next())
        return std::nullopt;
    return rowFrom(q);
}

int recoverRunning(QSqlDatabase &db)
{
    QSqlQuery q(db);
    run(db, QStringLiteral("update search_downloads set state = 'queued' where state = 'running'"), {}, &q);
    return q.numRowsAffected();
}

bool hasQueued(QSqlDatabase &db, const QSet<QString> &skip)
{
    QSqlQuery q(db);
    run(db, QStringLiteral("select id from search_downloads where state = 'queued'"), {}, &q);
    while (q.next())
        if (!skip.contains(q.value(0).toString()))
            return true;
    return false;
}

bool isRunning(QSqlDatabase &db, const QString &id)
{
    return library::exists(
        db, QStringLiteral("select 1 from search_downloads where id = ? and state = 'running'"), {id});
}

std::optional<DownloadRow> claimNextDownload(QSqlDatabase &db, qint64 now, const QSet<QString> &skip)
{
    QSqlQuery q(db);
    run(db, QStringLiteral("select id from search_downloads where state = 'queued' order by created_at, rowid"), {},
        &q);
    QString id;
    while (id.isEmpty() && q.next())
        if (const QString next = q.value(0).toString(); !skip.contains(next))
            id = next;
    if (id.isEmpty())
        return std::nullopt;
    if (!setState(db, id, QStringLiteral("queued"), QStringLiteral("running"), {}, now))
        return std::nullopt;
    return readDownload(db, id);
}

bool isRecorded(QSqlDatabase &db, const QString &downloadId, qint64 postId)
{
    return library::exists(db,
                           QStringLiteral("select 1 from search_download_files where download_id = ? and "
                                          "post_id = ? and state in ('written', 'skipped')"),
                           {downloadId, postId});
}

QSet<QString> recordedNames(QSqlDatabase &db, const QString &downloadId)
{
    QSet<QString> out;
    QSqlQuery q(db);
    run(db, QStringLiteral("select file from search_download_files where download_id = ? and file is not null"),
        {downloadId}, &q);
    while (q.next())
        out.insert(q.value(0).toString().toCaseFolded());
    return out;
}

bool recordWritten(QSqlDatabase &db, const QString &downloadId, const core::DownloadedPost &post, qint64 now)
{
    Q_UNUSED(now);
    return run(
        db,
        QStringLiteral("insert or replace into search_download_files (download_id, post_id, state, file, "
                       "sidecars, size, md5, sha256, mime, post, error) "
                       "values (?, ?, 'written', ?, ?, ?, ?, ?, ?, ?, null)"),
        {downloadId, post.id.toLongLong(), post.file,
         QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(post.sidecars)).toJson(QJsonDocument::Compact)),
         post.size, post.md5, post.sha256, post.mime, json(postJson(post))});
}

bool recordSkipped(QSqlDatabase &db, const QString &downloadId, qint64 postId, const QJsonObject &post,
                   const QString &error, qint64 now)
{
    Q_UNUSED(now);
    return run(
        db,
        QStringLiteral("insert or replace into search_download_files (download_id, post_id, state, post, error) "
                       "values (?, ?, 'skipped', ?, ?)"),
        {downloadId, postId, json(post), error});
}

bool commitBatch(QSqlDatabase &db, const QString &downloadId, qint64 cursor, std::optional<qint64> total,
                 bool done, qint64 now)
{
    QSqlQuery q(db);
    run(db,
        QStringLiteral("update search_downloads set cursor = ?, total = coalesce(?, total), state = ?, "
                       "updated_at = ? where id = ? and state = 'running'"),
        {cursor, optional(total), done ? QStringLiteral("done") : QStringLiteral("running"), now, downloadId},
        &q);
    return q.numRowsAffected() > 0;
}

bool setState(QSqlDatabase &db, const QString &id, const QString &from, const QString &to,
              const QString &error, qint64 now)
{
    const QStringList states = from.split(u'|', Qt::SkipEmptyParts);
    if (states.isEmpty())
        return false;
    QStringList marks;
    QVariantList args{to, error.isEmpty() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(error), now, id};
    for (const QString &s : states) {
        marks << QStringLiteral("?");
        args << s;
    }
    QSqlQuery q(db);
    run(db,
        QStringLiteral("update search_downloads set state = ?, error = ?, updated_at = ? where id = ? and "
                       "state in (%1)")
            .arg(marks.join(u',')),
        args, &q);
    return q.numRowsAffected() > 0;
}

int queueSkipped(QSqlDatabase &db, const QString &id, qint64 now)
{
    library::Transaction tx(db);
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("update search_download_files set state = 'retry', error = null where download_id = ? "
                            "and state = 'skipped'"),
             {id}, &q))
        return -1;
    const int count = q.numRowsAffected();
    if (count > 0 &&
        !run(db,
             QStringLiteral("update search_downloads set state = 'queued', phase = 'skipped', error = null, "
                            "updated_at = ? where id = ?"),
             {now, id}))
        return -1;
    q.finish();
    return tx.commit() ? count : -1;
}

int beginRetryPass(QSqlDatabase &db, const QString &id, qint64 now)
{
    if (!isRunning(db, id))
        return 0;
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("update search_download_files set state = 'retry', error = null where download_id = ? "
                            "and state = 'skipped'"),
             {id}, &q))
        return -1;
    const int count = q.numRowsAffected();
    if (count > 0 &&
        !run(db, QStringLiteral("update search_downloads set phase = 'skipped', updated_at = ? where id = ?"),
             {now, id}))
        return -1;
    return count;
}

QList<qint64> retryPostIds(QSqlDatabase &db, const QString &id, int limit)
{
    QList<qint64> out;
    QSqlQuery q(db);
    run(db,
        QStringLiteral("select post_id from search_download_files where download_id = ? and state = 'retry' "
                       "order by post_id limit ?"),
        {id, limit}, &q);
    while (q.next())
        out.append(q.value(0).toLongLong());
    return out;
}

void endSkippedPhase(QSqlDatabase &db, const QString &id, qint64 now)
{
    run(db, QStringLiteral("update search_downloads set phase = 'walk', updated_at = ? where id = ?"), {now, id});
}

bool deleteDownload(QSqlDatabase &db, const QString &id)
{
    library::Transaction tx(db);
    return run(db, QStringLiteral("delete from search_download_files where download_id = ?"), {id}) &&
           run(db, QStringLiteral("delete from search_downloads where id = ?"), {id}) && tx.commit();
}

QJsonObject downloadView(QSqlDatabase &db, const DownloadRow &row)
{
    QSqlQuery q(db);
    run(db,
        QStringLiteral("select coalesce(sum(state = 'written'), 0), coalesce(sum(state = 'skipped'), 0), "
                       "coalesce(sum(case when state = 'written' then size else 0 end), 0) "
                       "from search_download_files where download_id = ?"),
        {row.id}, &q);
    qint64 written = 0;
    qint64 skipped = 0;
    qint64 bytes = 0;
    if (q.next()) {
        written = q.value(0).toLongLong();
        skipped = q.value(1).toLongLong();
        bytes = q.value(2).toLongLong();
    }
    QJsonObject v{{"id", row.id},
                  {"name", row.name},
                  {"folderName", QFileInfo(row.folder).fileName()},
                  {"state", row.state},
                  {"phase", row.phase},
                  {"error", row.error},
                  {"written", written},
                  {"skipped", skipped},
                  {"bytes", bytes}};
    std::optional<qint64> total = row.total;
    if (row.limit() > 0)
        total = total ? qMin<qint64>(*total, row.limit()) : qint64(row.limit());
    if (total)
        v.insert(QStringLiteral("total"), *total);
    return v;
}

QJsonArray listDownloads(QSqlDatabase &db, bool safe)
{
    QJsonArray out;
    QSqlQuery q(db);
    run(db,
        QStringLiteral("select %1 from search_downloads %2 order by created_at desc, rowid desc")
            .arg(QLatin1String(kColumns), safe ? QStringLiteral("where safe = 1") : QString()),
        {}, &q);
    QList<DownloadRow> rows;
    while (q.next())
        rows.append(rowFrom(q));
    for (const DownloadRow &r : rows)
        out.append(downloadView(db, r));
    return out;
}

core::DownloadManifest manifestFor(QSqlDatabase &db, const DownloadRow &row)
{
    core::DownloadManifest m;
    m.name = row.name;
    m.search = row.search;
    QSqlQuery q(db);
    run(db,
        QStringLiteral("select post_id, file, sidecars, size, md5, sha256, mime, post from search_download_files "
                       "where download_id = ? and state = 'written' order by post_id desc"),
        {row.id}, &q);
    while (q.next()) {
        const QJsonObject post = object(q.value(7));
        QJsonObject doc{{"format", QString::fromLatin1(core::kDownloadManifestFormat)}};
        QJsonObject p = post;
        p.insert(QStringLiteral("id"), QString::number(q.value(0).toLongLong()));
        p.insert(QStringLiteral("file"), q.value(1).toString());
        p.insert(QStringLiteral("sidecars"), QJsonDocument::fromJson(q.value(2).toString().toUtf8()).array());
        p.insert(QStringLiteral("size"), q.value(3).toLongLong());
        p.insert(QStringLiteral("md5"), q.value(4).toString());
        p.insert(QStringLiteral("sha256"), q.value(5).toString());
        p.insert(QStringLiteral("mime"), q.value(6).toString());
        doc.insert(QStringLiteral("posts"), QJsonArray{p});
        // One parser for the post shape: the manifest's own.
        if (const auto parsed = core::parseDownloadManifest(QJsonDocument(doc).toJson()))
            m.posts += parsed->posts;
    }
    return m;
}

} // namespace panbooru::backend::downloads
