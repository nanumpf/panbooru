#include "remotemedia.h"

#include "backend/library/sqlutil.h"
#include "backend/media/mediaref.h"
#include "store/dbthread.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QSet>
#include <QSqlQuery>

namespace panbooru::backend
{

namespace
{
/// The row with the preview of a purged item; its file is under the item's own ref.
QString purgedPreviewRef(const QString &itemId)
{
    return QStringLiteral("p:") + itemId;
}
} // namespace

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
    QSet<QString> unused;
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("select ref from remote_media where seen_at < ?"));
    q.addBindValue(now - kRetentionMs);
    if (q.exec())
        while (q.next())
            unused.insert(q.value(0).toString());
    if (unused.isEmpty())
        return;
    // Searched as text: parsing every checkpoint would hold up the start. Refs need no escaping.
    if (!q.exec(QStringLiteral("select checkpoint from workspaces")))
        return;
    while (q.next()) {
        const QString checkpoint = q.value(0).toString();
        for (const QLatin1String prefix : {QLatin1String("\"r:"), QLatin1String("\"i:")}) {
            for (qsizetype at = checkpoint.indexOf(prefix); at >= 0;
                 at = checkpoint.indexOf(prefix, at + 1)) {
                const qsizetype end = checkpoint.indexOf(QLatin1Char('"'), at + 1);
                const QString ref = checkpoint.mid(at + 1, end - at - 1);
                unused.remove(ref);
                if (ref.startsWith(QLatin1Char('i')))
                    unused.remove(purgedPreviewRef(ref.mid(2)));
            }
        }
    }
    q.finish();
    library::Transaction tx(db);
    q.prepare(QStringLiteral("delete from remote_media where ref = ?"));
    for (const QString &ref : std::as_const(unused)) {
        q.addBindValue(ref);
        q.exec();
    }
    tx.commit();
}

void RemoteMedia::rememberPurged(QSqlDatabase &db, const QString &itemId, const PurgedItem &item,
                                 qint64 now)
{
    if (item.fileUrl.isEmpty())
        return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("insert or replace into remote_media (ref, url, seen_at) "
                             "values (?, ?, ?)"));
    const auto keep = [&](const QString &ref, const QString &url) {
        q.addBindValue(ref);
        q.addBindValue(url);
        q.addBindValue(now);
        q.exec();
    };
    keep(MediaRef::item(itemId), item.fileUrl);
    if (!item.previewUrl.isEmpty())
        keep(purgedPreviewRef(itemId), item.previewUrl);
}

RemoteMedia::PurgedItem RemoteMedia::purged(QSqlDatabase &db, const QString &itemId)
{
    const auto urlOf = [&db](const QString &ref) {
        return library::scalar(db, QStringLiteral("select url from remote_media where ref = ?"),
                               {ref})
            .toString();
    };
    return {urlOf(MediaRef::item(itemId)), urlOf(purgedPreviewRef(itemId))};
}

} // namespace panbooru::backend
