#include "remotemedia.h"

#include "backend/library/sqlutil.h"
#include "backend/media/mediaref.h"
#include "store/dbthread.h"

#include <QDateTime>
#include <QMultiHash>
#include <QMutexLocker>
#include <QSqlQuery>

namespace panbooru::backend
{

namespace
{
/// An item's URLs on a booru are in two rows, `i:<item>@<booru>` (file) and `p:<item>@<booru>`
/// (preview).
QString itemRow(QChar kind, const QString &itemId, const QString &booru)
{
    return kind + QLatin1Char(':') + itemId + QLatin1Char('@') + booru;
}

/// The ref by which posts name what the row `ref` is about.
QString shownRef(const QString &ref)
{
    if (ref.startsWith(QLatin1String("r:")))
        return ref;
    return MediaRef::item(ref.mid(2).section(QLatin1Char('@'), 0, 0));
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
    QMultiHash<QString, QString> unused; // rows by the ref a checkpoint would hold
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("select ref from remote_media where seen_at < ?"));
    q.addBindValue(now - kRetentionMs);
    if (q.exec())
        while (q.next())
            unused.insert(shownRef(q.value(0).toString()), q.value(0).toString());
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
                unused.remove(checkpoint.mid(at + 1, end - at - 1));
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

void RemoteMedia::rememberItem(QSqlDatabase &db, const QString &itemId, const QString &booru,
                               const ItemUrls &urls, qint64 now)
{
    if (urls.fileUrl.isEmpty())
        return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("insert or replace into remote_media (ref, url, seen_at) "
                             "values (?, ?, ?)"));
    const auto keep = [&](QChar kind, const QString &url) {
        q.addBindValue(itemRow(kind, itemId, booru));
        q.addBindValue(url);
        q.addBindValue(now);
        q.exec();
    };
    keep(QLatin1Char('i'), urls.fileUrl);
    if (!urls.previewUrl.isEmpty())
        keep(QLatin1Char('p'), urls.previewUrl);
}

QMap<QString, RemoteMedia::ItemUrls> RemoteMedia::purged(QSqlDatabase &db, const QString &itemId)
{
    QMap<QString, ItemUrls> out;
    if (library::exists(db, QStringLiteral("select 1 from saved_items where id = ?"), {itemId}))
        return out;
    const auto read = [&](QChar kind, QString ItemUrls::*url) {
        const QString prefix = itemRow(kind, itemId, QString());
        QString end = prefix;
        end.back() = QChar(end.back().unicode() + 1); // a range, so the primary key is used
        QSqlQuery q(db);
        if (library::run(db,
                         QStringLiteral("select ref, url from remote_media where ref >= ? and ref < ?"),
                         {prefix, end}, &q))
            while (q.next())
                out[q.value(0).toString().mid(prefix.size())].*url = q.value(1).toString();
    };
    read(QLatin1Char('i'), &ItemUrls::fileUrl);
    read(QLatin1Char('p'), &ItemUrls::previewUrl);
    return out;
}

} // namespace panbooru::backend
