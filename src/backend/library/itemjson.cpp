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
                          "cast(post_snapshots.snapshot as blob), %1, media_objects.state, jobs.state, jobs.error, "
                          "saved_items.md5")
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
    row.snapshot = QJsonDocument::fromJson(q.value(3).toByteArray()).object();
    row.addedAt = q.value(4).isNull() ? -1 : q.value(4).toLongLong();
    row.mediaState = q.value(5).toString();
    row.jobState = q.value(6).toString();
    row.jobError = q.value(7).toString();
    row.md5 = q.value(8).toString();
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

QSet<QString> blacklistedItems(QSqlDatabase &db, const QSet<QString> &itemIds,
                               const core::BlacklistList &blacklist)
{
    QSet<QString> out;
    if (blacklist.isEmpty())
        return out;
    const core::BlacklistMatcher matcher(blacklist);
    for (const QString &id : itemIds) {
        SavedRow row;
        if (!loadSavedRow(db, id, &row))
            continue;
        QStringList tags;
        for (const QJsonValue &tag : row.snapshot.value(QLatin1String("tags")).toArray())
            tags.append(tag.toString());
        if (!matcher.match(tags, row.snapshot.value(QLatin1String("rating")).toString()).isEmpty())
            out.insert(id);
    }
    return out;
}

QString urlPath(const QString &fileUrl, bool *isUrl)
{
    const QUrl url(fileUrl, QUrl::StrictMode);
    const bool ok = url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty();
    if (isUrl)
        *isUrl = ok;
    return ok ? url.path(QUrl::FullyEncoded) : fileUrl;
}

static bool isVideoPath(const QString &path)
{
    static const QRegularExpression re(QStringLiteral("\\.(mp4|webm|mkv|mov|m4v|ogv)$"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(path).hasMatch();
}

bool isVideoFile(const QString &fileUrl)
{
    bool ok = false;
    const QString path = urlPath(fileUrl, &ok);
    return ok && isVideoPath(path);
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

QJsonObject itemToJson(const SavedRow &row)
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
    if (!row.md5.isEmpty())
        out.insert(QStringLiteral("md5"), row.md5);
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
    bool isUrl = false;
    const QString path = urlPath(fileUrl, &isUrl);
    out.insert(QStringLiteral("kind"),
               isUrl && isVideoPath(path) ? QStringLiteral("video") : QStringLiteral("image"));
    out.insert(QStringLiteral("mediaType"), core::mediaTypeForPath(path));
    out.insert(QStringLiteral("blacklisted"), !row.blacklistTag.isEmpty());
    out.insert(QStringLiteral("blacklistTag"), row.blacklistTag);
    return out;
}

} // namespace panbooru::backend::library
