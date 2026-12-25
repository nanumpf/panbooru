#include "remotemedia.h"

#include "backend/media/mediaref.h"
#include "store/dbthread.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QSqlQuery>

namespace panbooru::backend
{

QString RemoteMedia::remember(const QUrl &url)
{
    const QString ref = MediaRef::remote(url);
    {
        QMutexLocker lock(&m_mutex);
        const auto it = m_urls.constFind(ref);
        if (it != m_urls.constEnd() && *it == url)
            return ref; // already persisted this session
        m_urls.insert(ref, url);
    }
    const QString text = QString::fromLatin1(url.toEncoded());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_db.run([ref, text, now](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("insert into remote_media (ref, url, seen_at) values (?, ?, ?) "
                                 "on conflict (ref) do update set url = excluded.url, "
                                 "seen_at = excluded.seen_at"));
        q.addBindValue(ref);
        q.addBindValue(text);
        q.addBindValue(now);
        q.exec();
    });
    return ref;
}

QString RemoteMedia::rememberPost(const QString &postKey, const QUrl &fileUrl)
{
    if (!postKey.isEmpty()) {
        QMutexLocker lock(&m_mutex);
        m_posts.insert(postKey, fileUrl);
    }
    return remember(fileUrl);
}

QUrl RemoteMedia::url(const QString &ref) const
{
    const MediaRef parsed = MediaRef::parse(ref);
    if (parsed.kind != MediaRef::Kind::Remote)
        return {};
    if (parsed.url.isValid())
        return parsed.url; // legacy ref
    QMutexLocker lock(&m_mutex);
    return m_urls.value(ref);
}

QJsonObject RemoteMedia::withFileUrl(QJsonObject body) const
{
    const auto fill = [&](const char *urlKey, const char *refKey) {
        if (!body.value(QLatin1String(urlKey)).toString().isEmpty())
            return;
        const QUrl u = url(body.value(QLatin1String(refKey)).toString());
        if (u.isValid())
            body.insert(QLatin1String(urlKey), QString::fromLatin1(u.toEncoded()));
    };
    fill("fileUrl", "mediaRef");
    // Without it a saved video has no poster: its thumbnail comes from the upstream preview only.
    fill("previewUrl", "previewRef");
    const QJsonValue remote = body.value(QLatin1String("remoteId"));
    const QString key =
        remote.isDouble() ? QString::number(remote.toDouble(), 'f', 0) : remote.toString();
    QMutexLocker lock(&m_mutex);
    if (const auto it = m_posts.constFind(key); it != m_posts.cend())
        body.insert(QStringLiteral("copyUrl"), QString::fromLatin1(it->toEncoded()));
    else
        body.remove(QStringLiteral("copyUrl"));
    return body;
}

void RemoteMedia::load(QSqlDatabase &db, const QStringList &refs, qint64 now)
{
    QSqlQuery select(db);
    select.prepare(QStringLiteral("select url from remote_media where ref = ?"));
    QSqlQuery touch(db);
    touch.prepare(QStringLiteral("update remote_media set seen_at = ? where ref = ?"));
    for (const QString &ref : refs) {
        if (MediaRef::parse(ref).kind != MediaRef::Kind::Remote)
            continue;
        select.addBindValue(ref);
        if (!select.exec() || !select.next())
            continue;
        const QUrl u = QUrl::fromEncoded(select.value(0).toString().toLatin1());
        select.finish();
        if (!u.isValid())
            continue;
        {
            QMutexLocker lock(&m_mutex);
            m_urls.insert(ref, u);
        }
        touch.addBindValue(now);
        touch.addBindValue(ref);
        touch.exec();
    }
}

void RemoteMedia::prune(QSqlDatabase &db, qint64 now)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("delete from remote_media where seen_at < ?"));
    q.addBindValue(now - kRetentionMs);
    q.exec();
}

} // namespace panbooru::backend
