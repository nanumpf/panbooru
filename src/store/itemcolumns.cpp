#include "itemcolumns.h"

#include "core/postkey.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <utility>

namespace panbooru::store
{
namespace
{
bool fail(QSqlQuery &q, QString *error)
{
    if (error)
        *error = q.lastError().text();
    return false;
}

std::optional<qint64> numericId(const QString &remoteId)
{
    static const QRegularExpression digits(QStringLiteral("^[0-9]{1,18}$"));
    if (!digits.match(remoteId).hasMatch())
        return std::nullopt;
    return remoteId.toLongLong();
}
} // namespace

QString md5FromFileUrl(const QString &fileUrl)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32}$"));
    const QUrl url(fileUrl);
    if (url.host() == QLatin1String("import.panbooru.invalid"))
        return {};
    const QString name = url.fileName();
    const qsizetype dot = name.indexOf(u'.');
    const QString base = dot < 0 ? name : name.left(dot);
    return hex.match(base).hasMatch() ? base.toLower() : QString();
}

std::optional<qint64> estimatedPostedAt(QSqlDatabase &db, const QString &remoteId)
{
    const std::optional<qint64> id = numericId(remoteId);
    if (!id)
        return std::nullopt;
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "select max(posted_at) from (select posted_at from saved_items where source = ? and "
        "posted_at is not null and remote_id glob '[0-9]*' and remote_id not glob '*[^0-9]*' and "
        "cast(remote_id as integer) <= ? union all select posted_at from posted_id_samples where "
        "source = ? and id <= ?)"));
    q.addBindValue(core::kGelbooru);
    q.addBindValue(*id);
    q.addBindValue(core::kGelbooru);
    q.addBindValue(*id);
    if (!q.exec() || !q.next() || q.value(0).isNull())
        return std::nullopt;
    return q.value(0).toLongLong();
}

bool fillItemColumns(QSqlDatabase &db, QString *error)
{
    struct Row {
        QString id;
        QString source;
        QString remoteId;
        QVariant md5;
        QVariant postedAt;
    };
    QList<Row> rows;
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral(
                "select saved_items.id, saved_items.source, saved_items.remote_id, "
                "saved_items.md5, saved_items.posted_at, post_snapshots.snapshot from saved_items "
                "left join post_snapshots on post_snapshots.id = saved_items.snapshot_id "
                "where saved_items.md5 is null or saved_items.posted_at is null")))
            return fail(q, error);
        while (q.next()) {
            Row row{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3),
                    q.value(4)};
            const QJsonObject snapshot =
                QJsonDocument::fromJson(q.value(5).toString().toUtf8()).object();
            // Only Gelbooru names its files by md5; other boorus get it from hashing the original.
            if (row.md5.isNull() && row.source == core::kGelbooru) {
                const QString md5 =
                    md5FromFileUrl(snapshot.value(QLatin1String("fileUrl")).toString());
                if (!md5.isEmpty())
                    row.md5 = md5;
            }
            const QJsonValue posted = snapshot.value(QLatin1String("postedAt"));
            if (row.postedAt.isNull() && posted.isDouble() && std::isfinite(posted.toDouble()))
                row.postedAt = qint64(posted.toDouble());
            rows.append(row);
        }
    }

    // Upload dates known by Gelbooru id, as a running maximum for the estimate.
    QList<std::pair<qint64, qint64>> known; // (id, posted_at)
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        q.prepare(
            QStringLiteral("select remote_id, posted_at from saved_items where source = ? and "
                           "posted_at is not null"));
        q.addBindValue(core::kGelbooru);
        if (!q.exec())
            return fail(q, error);
        while (q.next())
            if (const auto id = numericId(q.value(0).toString()))
                known.append({*id, q.value(1).toLongLong()});
        q.prepare(QStringLiteral("select id, posted_at from posted_id_samples where source = ?"));
        q.addBindValue(core::kGelbooru);
        if (!q.exec())
            return fail(q, error);
        while (q.next())
            known.append({q.value(0).toLongLong(), q.value(1).toLongLong()});
    }
    for (const Row &row : std::as_const(rows))
        if (row.source == core::kGelbooru && !row.postedAt.isNull())
            if (const auto id = numericId(row.remoteId))
                known.append({*id, row.postedAt.toLongLong()});
    std::sort(known.begin(), known.end());
    for (qsizetype i = 1; i < known.size(); ++i)
        known[i].second = std::max(known[i].second, known[i - 1].second);

    QSqlQuery update(db);
    update.prepare(QStringLiteral("update saved_items set md5 = coalesce(md5, ?), "
                                  "posted_at = coalesce(posted_at, ?) where id = ?"));
    for (Row &row : rows) {
        if (row.postedAt.isNull() && row.source == core::kGelbooru) {
            if (const auto id = numericId(row.remoteId)) {
                // The last known entry with an id <= this one holds the running maximum.
                const auto after = std::upper_bound(known.cbegin(), known.cend(),
                                                    std::pair<qint64, qint64>{*id, INT64_MAX});
                if (after != known.cbegin())
                    row.postedAt = std::prev(after)->second;
            }
        }
        if (row.md5.isNull() && row.postedAt.isNull())
            continue;
        update.addBindValue(row.md5.isNull() ? QVariant(QMetaType::fromType<QString>()) : row.md5);
        update.addBindValue(row.postedAt.isNull() ? QVariant(QMetaType::fromType<qint64>())
                                                  : row.postedAt);
        update.addBindValue(row.id);
        if (!update.exec())
            return fail(update, error);
    }
    return true;
}

} // namespace panbooru::store
