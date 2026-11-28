#include "tags.h"

#include "sqlutil.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace panbooru::backend::library
{

void refreshTagCategories(QSqlDatabase &db, const QString &source, const QList<TagCategory> &tags,
                          qint64 now)
{
    Transaction tx(db);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("insert into source_tags (source, name, category, count, fetched_at) "
                             "values (?, ?, ?, ?, ?) "
                             "on conflict (source, name) do update set category = excluded.category, "
                             "count = excluded.count, fetched_at = excluded.fetched_at"));
    for (const TagCategory &tag : tags) {
        if (tag.name.isEmpty())
            continue;
        q.addBindValue(source);
        q.addBindValue(tag.name);
        q.addBindValue(tag.category);
        q.addBindValue(tag.count);
        q.addBindValue(now);
        q.exec();
    }
    tx.commit();
}

QList<CachedTag> readCachedTags(QSqlDatabase &db, const QString &source, const QStringList &names)
{
    QList<CachedTag> out;
    constexpr int kChunk = 200;
    for (int start = 0; start < names.size(); start += kChunk) {
        const QStringList chunk = names.mid(start, kChunk);
        QSqlQuery q(db);
        q.prepare(QStringLiteral("select name, category, count, fetched_at from source_tags "
                                 "where source = ? and name in (%1)")
                      .arg(QStringList(chunk.size(), QStringLiteral("?")).join(QLatin1Char(','))));
        q.addBindValue(source);
        for (const QString &name : chunk)
            q.addBindValue(name);
        if (!q.exec())
            continue;
        while (q.next()) {
            CachedTag tag;
            tag.name = q.value(0).toString();
            tag.category = q.value(1).toString();
            tag.count = q.value(2).toInt();
            tag.fetchedAt = q.value(3).toLongLong();
            out.append(tag);
        }
    }
    return out;
}

QStringList savedTagNames(QSqlDatabase &db, const QString &source)
{
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("select snapshot from post_snapshots where source = ?"));
    q.addBindValue(source);
    QSet<QString> names;
    if (q.exec()) {
        while (q.next()) {
            const QJsonObject snap = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
            for (const QJsonValue &tag : snap.value(QLatin1String("tags")).toArray())
                if (tag.isString() && !tag.toString().isEmpty())
                    names.insert(tag.toString());
        }
    }
    QStringList out(names.cbegin(), names.cend());
    out.sort();
    return out;
}

} // namespace panbooru::backend::library
