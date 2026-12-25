#include "originalstore.h"

#include "backend/library/safesql.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>

namespace panbooru::backend
{

OriginalStore::OriginalStore(Backend &backend) : Service(backend)
{
    m_hashPool.setMaxThreadCount(1);
}

OriginalStore::~OriginalStore()
{
    stop();
}

void OriginalStore::start()
{
    m_stopping = false;
    hashNextOriginal({});
}

void OriginalStore::stop()
{
    m_stopping = true;
    m_hashPool.waitForDone();
}

void OriginalStore::hashNextOriginal(const QString &afterItemId)
{
    if (m_stopping || backend().inMaintenance())
        return; // the rest waits for the next start
    struct Next {
        QString itemId;
        QString relativePath;
    };
    auto next = std::make_shared<Next>();
    backend().db().read(
        [afterItemId, next](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral(
                "select saved_items.id, media_objects.relative_path from saved_items join "
                "media_objects on media_objects.id = saved_items.media_id where saved_items.md5 is "
                "null and media_objects.state = 'ready' and saved_items.id > ? order by "
                "saved_items.id limit 1"));
            // Not a null string: `id > null` matches nothing.
            q.addBindValue(afterItemId.isEmpty() ? QStringLiteral("") : afterItemId);
            if (q.exec() && q.next())
                *next = {q.value(0).toString(), q.value(1).toString()};
        },
        this,
        [this, next] {
            if (next->itemId.isEmpty() || m_stopping)
                return;
            const QString path = absolutePath(next->relativePath);
            m_hashPool.start([this, itemId = next->itemId, path] {
                QString md5;
                QFile file(path);
                if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
                    QCryptographicHash hash(QCryptographicHash::Md5);
                    QByteArray chunk;
                    bool read = true;
                    while (read && !m_stopping && !file.atEnd()) {
                        chunk = file.read(1 << 20);
                        read = !chunk.isEmpty();
                        hash.addData(chunk);
                    }
                    if (read && file.atEnd() && !m_stopping)
                        md5 = QString::fromLatin1(hash.result().toHex());
                }
                // stop() waits for this worker, so the service is alive while it posts.
                QMetaObject::invokeMethod(
                    this,
                    [this, itemId, md5] {
                        if (md5.isEmpty() || m_stopping || backend().inMaintenance()) {
                            hashNextOriginal(itemId);
                            return;
                        }
                        backend().db().run(
                            [itemId, md5](QSqlDatabase &conn) {
                                QSqlQuery u(conn);
                                u.prepare(
                                    QStringLiteral("update saved_items set md5 = ? where id = "
                                                   "? and md5 is null"));
                                u.addBindValue(md5);
                                u.addBindValue(itemId);
                                u.exec();
                            },
                            this, [this, itemId] { hashNextOriginal(itemId); });
                    },
                    Qt::QueuedConnection);
            });
        });
}

QString OriginalStore::relativePathFor(const QString &sha256, const QString &extension)
{
    const QString sha = sha256.toLower();
    QString path = QStringLiteral("originals/%1/%2/%3").arg(sha.left(2), sha.mid(2, 2), sha);
    if (!extension.isEmpty())
        path += QLatin1Char('.') + extension.toLower();
    return path;
}

bool OriginalStore::isVideoPath(const QString &fileUrlOrPath)
{
    static const QStringList video = {"mp4", "webm", "mkv", "mov", "m4v", "ogv"};
    return video.contains(QFileInfo(QUrl(fileUrlOrPath).path()).suffix().toLower());
}

bool OriginalStore::isAnimatedPath(const QString &fileUrlOrPath)
{
    static const QStringList animated = {"gif", "webp", "apng"};
    return animated.contains(QFileInfo(QUrl(fileUrlOrPath).path()).suffix().toLower());
}

QString OriginalStore::extensionFor(const QString &fileUrl, const QString &mime)
{
    static const QStringList known = {"jpg", "jpeg", "png", "gif", "webp", "avif", "bmp", "heic",
                                      "mp4", "webm", "mkv", "mov", "m4v",  "ogv",  "apng"};
    const QString fromUrl = QFileInfo(QUrl(fileUrl).path()).suffix().toLower();
    if (known.contains(fromUrl))
        return fromUrl;
    const QString fromMime = QMimeDatabase().mimeTypeForName(mime).preferredSuffix().toLower();
    if (!fromMime.isEmpty() && fromMime.size() <= 5)
        return fromMime;
    return QStringLiteral("bin");
}

QString OriginalStore::sniffMediaMime(const QString &path)
{
    QMimeDatabase db;
    const QString mime = db.mimeTypeForFile(path, QMimeDatabase::MatchContent).name().toLower();
    if (mime.startsWith(QLatin1String("image/")) || mime.startsWith(QLatin1String("video/")))
        return mime;
    // WebM and some containers sniff as generic types; trust the name only for those.
    if (mime.isEmpty() || mime == QLatin1String("application/octet-stream") ||
        mime.startsWith(QLatin1String("application/x-")) || mime == QLatin1String("application/ogg")) {
        const QString byName = db.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name().toLower();
        if (byName.startsWith(QLatin1String("video/")) || byName.startsWith(QLatin1String("image/")))
            return byName;
    }
    return {};
}

QString OriginalStore::absolutePath(const QString &relativePath) const
{
    if (relativePath.isEmpty() || relativePath.contains(QLatin1String("..")) ||
        relativePath.startsWith(QLatin1Char('/')))
        return {};
    return backend().paths().root + QLatin1Char('/') + relativePath;
}

QString OriginalStore::promoteFile(const QString &tmpPath, const QString &sha256,
                                   const QString &extension, QString *error) const
{
    return promoteFile(backend().paths().root, tmpPath, sha256, extension, error);
}

QString OriginalStore::promoteFile(const QString &root, const QString &tmpPath,
                                   const QString &sha256, const QString &extension, QString *error)
{
    const QString relative = relativePathFor(sha256, extension);
    const QString finalPath = root + QLatin1Char('/') + relative;
    if (!QDir().mkpath(QFileInfo(finalPath).absolutePath())) {
        if (error)
            *error = QStringLiteral("Cannot create the originals folder");
        return {};
    }
    if (QFileInfo::exists(finalPath)) {
        QFile::remove(tmpPath); // same content hash: already stored
        return relative;
    }
    if (!QFile::rename(tmpPath, finalPath)) {
        if (error)
            *error = QStringLiteral("Cannot move the original into place");
        return {};
    }
    return relative;
}

bool OriginalStore::recordOriginal(QSqlDatabase &conn, const QString &itemId, const QString &sha256,
                                   const QString &relativePath, const QString &mime, qint64 size,
                                   QString *error)
{
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        conn.rollback();
        return false;
    };
    if (!conn.transaction())
        return fail(conn.lastError().text());
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("select id from saved_items where id = ?"));
    q.addBindValue(itemId);
    if (!q.exec() || !q.next())
        return fail(QStringLiteral("saved item was not found"));
    q.prepare(QStringLiteral("select id from media_objects where content_hash = ?"));
    q.addBindValue(sha256);
    q.exec();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QString mediaId;
    if (q.next()) {
        mediaId = q.value(0).toString();
        QSqlQuery u(conn);
        u.prepare(QStringLiteral("update media_objects set relative_path = ?, mime = ?, byte_size = ?, "
                                 "verified_at = ?, state = 'ready' where id = ?"));
        u.addBindValue(relativePath);
        u.addBindValue(mime);
        u.addBindValue(size);
        u.addBindValue(now);
        u.addBindValue(mediaId);
        if (!u.exec())
            return fail(u.lastError().text());
    } else {
        mediaId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QSqlQuery u(conn);
        u.prepare(QStringLiteral("insert into media_objects (id, content_hash, relative_path, mime, "
                                 "byte_size, verified_at, state) values (?, ?, ?, ?, ?, ?, 'ready')"));
        u.addBindValue(mediaId);
        u.addBindValue(sha256);
        u.addBindValue(relativePath);
        u.addBindValue(mime);
        u.addBindValue(size);
        u.addBindValue(now);
        if (!u.exec())
            return fail(u.lastError().text());
    }
    QSqlQuery link(conn);
    link.prepare(QStringLiteral("update saved_items set media_id = ? where id = ?"));
    link.addBindValue(mediaId);
    link.addBindValue(itemId);
    if (!link.exec())
        return fail(link.lastError().text());
    if (!conn.commit())
        return fail(conn.lastError().text());
    return true;
}

void OriginalStore::dropUnrecorded(QSqlDatabase &conn, const QString &root, const QString &sha256,
                                   const QString &relativePath)
{
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("select 1 from media_objects where content_hash = ? or relative_path = ?"));
    q.addBindValue(sha256);
    q.addBindValue(relativePath);
    if (q.exec() && !q.next())
        QFile::remove(root + QLatin1Char('/') + relativePath);
}

OriginalInfo OriginalStore::readInfo(QSqlDatabase &conn, const QString &root, const QString &itemId)
{
    OriginalInfo info;
    QSqlQuery q(conn);
    q.prepare(QStringLiteral(
        "select si.id, si.source, si.remote_id, si.saved_at, ps.snapshot, mo.state, mo.relative_path, "
        "mo.content_hash, mo.mime, mo.byte_size from saved_items si "
        "join post_snapshots ps on ps.id = si.snapshot_id "
        "left join media_objects mo on mo.id = si.media_id where si.id = ?"));
    q.addBindValue(itemId);
    if (!q.exec() || !q.next())
        return info;
    info.found = true;
    info.itemId = q.value(0).toString();
    info.source = q.value(1).toString();
    info.remoteId = q.value(2).toString();
    info.savedAt = q.value(3).toLongLong();
    info.snapshot = q.value(4).toString();
    const QJsonObject snap = QJsonDocument::fromJson(info.snapshot.toUtf8()).object();
    info.fileUrl = snap.value("fileUrl").toString();
    info.previewUrl = snap.value("previewUrl").toString();
    const QString relative = q.value(6).toString();
    info.contentHash = q.value(7).toString();
    info.mime = q.value(8).toString();
    info.byteSize = q.value(9).toLongLong();
    if (q.value(5).toString() == QLatin1String("ready") && !relative.isEmpty() &&
        !relative.contains(QLatin1String("..")) && !relative.startsWith(QLatin1Char('/'))) {
        const QString path = root + QLatin1Char('/') + relative;
        if (QFileInfo::exists(path)) {
            info.ready = true;
            info.absolutePath = path;
        }
    }
    return info;
}

void OriginalStore::resolve(const QString &itemId, QObject *context,
                            std::function<void(const OriginalInfo &)> done)
{
    auto out = std::make_shared<OriginalInfo>();
    const QString root = backend().paths().root;
    // Safe mode (docs/SAFE-MODE-PLAN.md): an item that is not rated General reads as not found.
    const bool safe = backend().safeMode();
    backend().db().read(
        [=](QSqlDatabase &conn) {
            if (safe && !library::isSafeItem(conn, itemId))
                return;
            *out = readInfo(conn, root, itemId);
        },
        context,
                       [out, done = std::move(done)] { done(*out); });
}

void OriginalStore::info(const QString &itemId, Reply reply)
{
    resolve(itemId, this, [reply = std::move(reply)](const OriginalInfo &info) {
        if (!info.found) {
            reply(Result::notFound(QStringLiteral("Original was not found")));
            return;
        }
        reply(Result::success(QJsonObject{{"itemId", info.itemId},
                                          {"original", info.ready ? "ready" : "queued"},
                                          {"mime", info.mime},
                                          {"byteSize", double(info.byteSize)},
                                          {"contentHash", info.contentHash}}));
    });
}

} // namespace panbooru::backend
