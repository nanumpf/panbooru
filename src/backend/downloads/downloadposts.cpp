#include "downloadposts.h"

#include "backend/jobs/originalstore.h"
#include "backend/source/gelboorunormalize.h"

#include <QHash>
#include <QJsonArray>

namespace panbooru::backend::downloads
{

namespace
{
QList<QJsonObject> rawPosts(const QJsonValue &json)
{
    QList<QJsonObject> out;
    const QJsonValue post = json.toObject().value(QStringLiteral("post"));
    if (post.isArray()) {
        for (const QJsonValue &v : post.toArray())
            if (v.isObject())
                out.append(v.toObject());
    } else if (post.isObject()) {
        out.append(post.toObject());
    }
    return out;
}

QString idText(const QJsonValue &v)
{
    return v.isDouble() ? QString::number(v.toInteger()) : v.toString();
}
} // namespace

QList<DownloadPost> downloadPosts(const QJsonValue &json)
{
    QHash<QString, QString> md5;
    for (const QJsonObject &raw : rawPosts(json))
        md5.insert(idText(raw.value(QStringLiteral("id"))), raw.value(QStringLiteral("md5")).toString().toLower());
    QList<DownloadPost> out;
    for (const gelbooru::Post &p : gelbooru::normalizePosts(json)) {
        bool ok = false;
        const qint64 id = p.id.toLongLong(&ok);
        const QString hash = md5.value(p.id);
        if (!ok || hash.isEmpty() || p.fileUrl.isEmpty())
            continue;
        DownloadPost d;
        d.id = id;
        d.md5 = hash;
        d.fileUrl = p.fileUrl;
        d.ext = OriginalStore::extensionFor(p.fileUrl.toString(QUrl::FullyEncoded), QString());
        d.rating = p.json.value(QStringLiteral("rating")).toString();
        d.score = p.json.value(QStringLiteral("score")).toDouble();
        d.width = p.json.value(QStringLiteral("width")).toDouble();
        d.height = p.json.value(QStringLiteral("height")).toDouble();
        for (const QJsonValue &t : p.json.value(QStringLiteral("tags")).toArray())
            d.tags << t.toString();
        out.append(d);
    }
    return out;
}

QList<qint64> replyPostIds(const QJsonValue &json)
{
    QList<qint64> out;
    for (const QJsonObject &raw : rawPosts(json)) {
        bool ok = false;
        const qint64 id = idText(raw.value(QStringLiteral("id"))).toLongLong(&ok);
        if (ok)
            out.append(id);
    }
    return out;
}

} // namespace panbooru::backend::downloads
