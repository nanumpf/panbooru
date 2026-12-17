#include "itemjson.h"

#include "backend/media/mediaref.h"
#include "core/playable.h"
#include "core/postkey.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#include <cmath>

namespace panbooru::backend::library
{

QString savedItemSelect(const QString &addedAtColumn)
{
    return QStringLiteral("saved_items.id, saved_items.source, saved_items.remote_id, "
                          "post_snapshots.snapshot, %1, media_objects.state, jobs.state, jobs.error")
        .arg(addedAtColumn.isEmpty() ? QStringLiteral("null") : addedAtColumn);
}

QString savedItemJoins()
{
    return QStringLiteral("left join media_objects on media_objects.id = saved_items.media_id "
                          "left join jobs on jobs.item_id = saved_items.id and jobs.kind = 'original'");
}

SavedRow savedRowFromQuery(QSqlQuery &q)
{
    SavedRow row;
    row.id = q.value(0).toString();
    row.source = q.value(1).toString();
    row.remoteId = q.value(2).toString();
    row.snapshot = QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object();
    row.addedAt = q.value(4).isNull() ? -1 : q.value(4).toLongLong();
    row.mediaState = q.value(5).toString();
    row.jobState = q.value(6).toString();
    row.jobError = q.value(7).toString();
    return row;
}

bool loadSavedRow(QSqlDatabase &db, const QString &itemId, SavedRow *out)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select %1 from saved_items "
                             "join post_snapshots on post_snapshots.id = saved_items.snapshot_id %2 "
                             "where saved_items.id = ?")
                  .arg(savedItemSelect({}), savedItemJoins()));
    q.addBindValue(itemId);
    if (!q.exec() || !q.next())
        return false;
    *out = savedRowFromQuery(q);
    return true;
}

ItemJsonContext::ItemJsonContext(QSqlDatabase &db) : m_db(db) {}

QString ItemJsonContext::category(const QString &source, const QString &name)
{
    const QString key = source + QLatin1Char('\0') + name;
    const auto hit = m_cache.constFind(key);
    if (hit != m_cache.constEnd())
        return *hit;
    if (!m_query) {
        m_query = std::make_unique<QSqlQuery>(m_db);
        m_query->prepare(QStringLiteral("select category from source_tags where source = ? and name = ?"));
    }
    m_query->addBindValue(source);
    m_query->addBindValue(name);
    QString category = QStringLiteral("unknown");
    if (m_query->exec() && m_query->next())
        category = m_query->value(0).toString();
    m_query->finish();
    m_cache.insert(key, category);
    return category;
}

QString urlPath(const QString &fileUrl, bool *isUrl)
{
    const QUrl url(fileUrl, QUrl::StrictMode);
    const bool ok = url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty();
    if (isUrl)
        *isUrl = ok;
    return ok ? url.path(QUrl::FullyEncoded) : fileUrl;
}

bool isVideoFile(const QString &fileUrl)
{
    static const QRegularExpression re(QStringLiteral("\\.(mp4|webm|mkv|mov|m4v|ogv)$"),
                                       QRegularExpression::CaseInsensitiveOption);
    bool ok = false;
    const QString path = urlPath(fileUrl, &ok);
    return ok && re.match(path).hasMatch();
}

bool isAnimatedFile(const QString &fileUrl)
{
    static const QRegularExpression re(QStringLiteral("\\.(gif|webp|apng)$"),
                                       QRegularExpression::CaseInsensitiveOption);
    bool ok = false;
    const QString path = urlPath(fileUrl, &ok);
    return ok && re.match(path).hasMatch();
}

static std::optional<double> finiteNumber(const QJsonValue &v)
{
    if (!v.isDouble())
        return std::nullopt;
    const double d = v.toDouble();
    return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
}

QJsonObject itemToJson(const SavedRow &row, ItemJsonContext &context)
{
    const QJsonObject &snap = row.snapshot;
    QStringList names;
    for (const QJsonValue &tag : snap.value(QLatin1String("tags")).toArray())
        if (tag.isString())
            names.append(tag.toString());
    const QString fileUrl = snap.value(QLatin1String("fileUrl")).isString()
                                ? snap.value(QLatin1String("fileUrl")).toString()
                                : QString();
    const QString rating = snap.value(QLatin1String("rating")).isString()
                               ? snap.value(QLatin1String("rating")).toString()
                               : QString();

    QJsonObject out;
    out.insert(QStringLiteral("id"), row.id);
    out.insert(QStringLiteral("remoteId"), core::PostKey{row.source, row.remoteId}.toString());
    if (!rating.isEmpty())
        out.insert(QStringLiteral("rating"), rating);
    if (auto score = finiteNumber(snap.value(QLatin1String("score"))))
        out.insert(QStringLiteral("score"), *score);
    if (auto size = finiteNumber(snap.value(QLatin1String("fileSize"))); size && *size >= 0)
        out.insert(QStringLiteral("fileSize"), *size);
    if (auto posted = finiteNumber(snap.value(QLatin1String("postedAt"))))
        out.insert(QStringLiteral("postedAt"), *posted);
    if (row.addedAt >= 0)
        out.insert(QStringLiteral("addedAt"), double(row.addedAt));
    out.insert(QStringLiteral("tags"), names.join(QLatin1Char(' ')));
    QJsonArray tagList;
    for (const QString &name : names)
        tagList.append(QJsonObject{{QStringLiteral("name"), name},
                                   {QStringLiteral("category"), context.category(row.source, name)}});
    out.insert(QStringLiteral("tagList"), tagList);
    out.insert(QStringLiteral("src"), QStringLiteral("/api/library/originals/") + row.id);
    out.insert(QStringLiteral("mediaRef"), MediaRef::item(row.id));
    out.insert(QStringLiteral("width"), snap.value(QLatin1String("width")).toDouble(0));
    out.insert(QStringLiteral("height"), snap.value(QLatin1String("height")).toDouble(0));

    QString availability = QStringLiteral("queued");
    if (row.mediaState == QLatin1String("ready"))
        availability = QStringLiteral("ready");
    else if (row.jobState == QLatin1String("failed") && row.jobError == QLatin1String("unavailable"))
        availability = QStringLiteral("unavailable");
    out.insert(QStringLiteral("availability"), availability);
    out.insert(QStringLiteral("kind"),
               isVideoFile(fileUrl) ? QStringLiteral("video") : QStringLiteral("image"));
    out.insert(QStringLiteral("mediaType"), core::mediaTypeForPath(urlPath(fileUrl)));
    out.insert(QStringLiteral("blacklisted"), !row.blacklistTag.isEmpty());
    out.insert(QStringLiteral("blacklistTag"), row.blacklistTag);
    return out;
}

QJsonObject itemToJson(QSqlDatabase &db, const SavedRow &row)
{
    ItemJsonContext context(db);
    return itemToJson(row, context);
}

} // namespace panbooru::backend::library
