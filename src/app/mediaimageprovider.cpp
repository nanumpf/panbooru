#include "mediaimageprovider.h"

#include "net/apiclient.h"
#include "backend/log.h"

#include <QBuffer>
#include <QCache>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QQuickTextureFactory>
#include <QRunnable>
#include <QThreadPool>
#include <QTimer>

namespace
{

constexpr int kMaxDecodedSide = 8192;

/// Decoded images by (path, bound), so scrolling back does not re-decode. Cost is KiB; thumbnails
/// only (originals are large and rarely revisited).
class DecodedCache
{
public:
    static DecodedCache &instance()
    {
        static DecodedCache cache;
        return cache;
    }
    static QString key(const QString &id, const QSize &size)
    {
        return id + QLatin1Char('|') + QString::number(size.width()) + QLatin1Char('x') +
               QString::number(size.height());
    }
    static bool cacheable(const QString &id) { return id.contains(QLatin1String("recipe=thumb")); }
    QImage get(const QString &k)
    {
        QMutexLocker lock(&m_mutex);
        const QImage *image = m_cache.object(k);
        return image ? *image : QImage();
    }
    void put(const QString &k, const QImage &image)
    {
        QMutexLocker lock(&m_mutex);
        m_cache.insert(k, new QImage(image), int(image.sizeInBytes() / 1024));
    }

private:
    DecodedCache() : m_cache(96 * 1024) {} // 96 MiB
    QMutex m_mutex;
    QCache<QString, QImage> m_cache;
};

class MediaResponse : public QQuickImageResponse
{
public:
    MediaResponse(panbooru::net::ApiClient *client, QString id, QSize requested)
        : m_id(std::move(id)), m_requested(requested)
    {
        // Network objects live on the client's (GUI) thread.
        if (DecodedCache::cacheable(m_id)) {
            const QImage hit = DecodedCache::instance().get(DecodedCache::key(m_id, m_requested));
            if (!hit.isNull()) {
                m_image = hit;
                QMetaObject::invokeMethod(
                    this, [this]() { emit finished(); }, Qt::QueuedConnection);
                return;
            }
        }
        QMetaObject::invokeMethod(
            client, [this, client]() { start(client, 0); }, Qt::QueuedConnection);
    }

    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(m_image);
    }
    QString errorString() const override { return m_error; }

    void cancel() override
    {
        m_cancelled = true;
        if (m_reply)
            QMetaObject::invokeMethod(m_reply.data(), &QNetworkReply::abort, Qt::QueuedConnection);
    }

private:
    void start(panbooru::net::ApiClient *client, int attempt)
    {
        if (m_cancelled) {
            fail(QStringLiteral("cancelled"));
            return;
        }
        if (!(m_id.startsWith(QLatin1String("media/")) ||
              m_id.startsWith(QLatin1String("library/originals/")))) {
            fail(QStringLiteral("path not allowed"));
            return;
        }
        QNetworkRequest req = client->buildRequest(QStringLiteral("/api/") + m_id, 60000);
        req.setRawHeader("Accept", "image/*,*/*");
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
        m_reply = client->network()->get(req);
        QObject::connect(m_reply, &QNetworkReply::finished, m_reply, [this, client, attempt]() {
            QNetworkReply *reply = m_reply;
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (m_cancelled) {
                fail(QStringLiteral("cancelled"));
                return;
            }
            if (status == 200 || status == 206) {
                decode(reply->readAll());
                return;
            }
            // Retry once after 1 s on transient failures (spec: retry once, then retry state).
            const bool transient = status == 0 || status >= 500 || status == 429;
            if (transient && attempt == 0) {
                QTimer::singleShot(1000, client, [this, client]() { start(client, 1); });
                return;
            }
            fail(QStringLiteral("HTTP %1").arg(status));
        });
    }

    void decode(QByteArray bytes)
    {
        QThreadPool::globalInstance()->start([this, bytes = std::move(bytes)]() mutable {
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer);
            reader.setAutoTransform(true);
            QSize size = reader.size();
            if (size.isValid()) {
                QSize target = size;
                if (m_requested.width() > 0 || m_requested.height() > 0) {
                    QSize bound(m_requested.width() > 0 ? m_requested.width() : size.width(),
                                m_requested.height() > 0 ? m_requested.height() : size.height());
                    if (size.width() > bound.width() || size.height() > bound.height())
                        target = size.scaled(bound, Qt::KeepAspectRatio);
                }
                if (target.width() > kMaxDecodedSide || target.height() > kMaxDecodedSide)
                    target = target.scaled(kMaxDecodedSide, kMaxDecodedSide, Qt::KeepAspectRatio);
                if (target != size)
                    reader.setScaledSize(target);
            }
            QImage image = reader.read();
            if (image.isNull()) {
                fail(QStringLiteral("decode failed: %1").arg(reader.errorString()));
                return;
            }
            if (DecodedCache::cacheable(m_id))
                DecodedCache::instance().put(DecodedCache::key(m_id, m_requested), image);
            m_image = std::move(image);
            emit finished();
        });
    }

    void fail(const QString &message)
    {
        m_error = message;
        emit finished();
    }

    QString m_id;
    QSize m_requested;
    QImage m_image;
    QString m_error;
    QPointer<QNetworkReply> m_reply;
    std::atomic_bool m_cancelled{false};
};

} // namespace

MediaImageProvider::MediaImageProvider(panbooru::net::ApiClient *client) : m_client(client) {}

QQuickImageResponse *MediaImageProvider::requestImageResponse(const QString &id,
                                                              const QSize &requestedSize)
{
    return new MediaResponse(m_client, id, requestedSize);
}
