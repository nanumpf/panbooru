#include "mediaimageprovider.h"

#include "backend/backend.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/mediaref.h"

#include <QCache>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QQuickTextureFactory>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <memory>

using panbooru::backend::DerivativeService;
using panbooru::backend::MediaRef;
using panbooru::backend::Recipe;

namespace
{
constexpr int kMaxDecodedSide = 8192;

/// Decoded recipe images by (id, bound), so scrolling back does not decode again.
class DecodedCache
{
public:
    static DecodedCache &instance()
    {
        static DecodedCache cache;
        return cache;
    }
    QImage get(const QString &k)
    {
        QMutexLocker lock(&m_mutex);
        const QImage *image = m_cache.object(k);
        return image ? *image : QImage();
    }
    /// `generation` is `generation()` from when the request started; a decode that began before
    /// the last `clear()` is not cached.
    void put(const QString &k, const QImage &image, quint64 generation)
    {
        QMutexLocker lock(&m_mutex);
        if (generation != m_generation)
            return;
        m_cache.insert(k, new QImage(image), int(image.sizeInBytes() / 1024));
    }
    quint64 generation()
    {
        QMutexLocker lock(&m_mutex);
        return m_generation;
    }
    void clear()
    {
        QMutexLocker lock(&m_mutex);
        m_cache.clear();
        ++m_generation;
    }

private:
    // 128 MiB: a gallery tile decodes at most about 640x640 (GalleryTile's quantized decode
    // size at 2x), 1.6 MiB at 4 bytes a pixel, so this holds two to three screens of tiles to
    // scroll back to; typical tiles are far smaller.
    DecodedCache() : m_cache(128 * 1024) {}
    QMutex m_mutex;
    quint64 m_generation = 0;
    QCache<QString, QImage> m_cache;
};

struct Parsed {
    QString ref;
    Recipe recipe = Recipe::None;
    bool ok = false;
};

Parsed parse(const QString &id)
{
    Parsed p;
    const int q = id.indexOf(QLatin1Char('?'));
    const QString path = QUrl::fromPercentEncoding((q < 0 ? id : id.left(q)).toUtf8());
    const QString query = q < 0 ? QString() : id.mid(q + 1);
    if (path.startsWith(QLatin1String("media/"))) {
        p.ref = path.mid(6);
        p.ok = !p.ref.isEmpty();
    } else if (path.startsWith(QLatin1String("library/originals/"))) {
        p.ref = MediaRef::item(path.mid(18));
        p.ok = path.size() > 18;
    }
    for (const QString &part : query.split(QLatin1Char('&'), Qt::SkipEmptyParts))
        if (part.startsWith(QLatin1String("recipe=")))
            p.recipe = panbooru::backend::recipeFromQuery(part.mid(7));
    return p;
}

QString sizeKey(const QString &id, const QSize &s)
{
    return id + QLatin1Char('|') + QString::number(s.width()) + QLatin1Char('x') +
           QString::number(s.height());
}
} // namespace

/// Lives as long as the provider; carries results from pool threads back to the GUI thread.
class MediaImageProvider::Hub : public QObject
{
public:
    QThreadPool pool;
    std::atomic<int> sequence{0};
    Hub() { pool.setMaxThreadCount(std::max(2, QThread::idealThreadCount() - 1)); }
};

namespace
{
class MediaResponse : public QQuickImageResponse
{
public:
    MediaResponse(panbooru::backend::Backend *backend, QObject *hub, QThreadPool *pool,
                  std::atomic<int> *sequence, QString id, QSize requested)
        : m_backend(backend), m_hub(hub), m_pool(pool), m_sequence(sequence), m_id(std::move(id)),
          m_requested(requested), m_parsed(parse(m_id))
    {
        // The service and QML live on the backend (GUI) thread; the reader may call us elsewhere.
        moveToThread(m_backend->thread());
        if (!m_parsed.ok) {
            fail(QStringLiteral("path not allowed"));
            return;
        }
        if (m_parsed.recipe != Recipe::None) {
            m_generation = DecodedCache::instance().generation();
            const QImage hit = DecodedCache::instance().get(sizeKey(m_id, m_requested));
            if (!hit.isNull()) {
                m_image = hit;
                QMetaObject::invokeMethod(this, [this] { finish(); }, Qt::QueuedConnection);
                return;
            }
        }
        QMetaObject::invokeMethod(this, [this] { start(0); }, Qt::QueuedConnection);
    }

    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(m_image);
    }
    QString errorString() const override { return m_error; }

    void cancel() override
    {
        m_flag->store(true);
        if (m_request)
            if (auto *svc = m_backend->service<DerivativeService>())
                svc->cancel(m_request);
        QMetaObject::invokeMethod(this, [this] { fail(QStringLiteral("cancelled")); },
                                  Qt::QueuedConnection);
    }

private:
    void start(int attempt)
    {
        if (m_flag->load() || m_finished)
            return;
        auto *svc = m_backend->service<DerivativeService>();
        if (!svc) {
            fail(QStringLiteral("media service unavailable"));
            return;
        }
        DerivativeService::Request req;
        req.ref = m_parsed.ref;
        req.recipe = m_parsed.recipe;
        m_request = svc->request(req, this, [this, attempt](const DerivativeService::Result &r) {
            m_request = 0;
            if (m_flag->load() || m_finished)
                return;
            if (r.ok) {
                decode(r.path);
                return;
            }
            // Retry once after 1 s on transient failures (spec), then report the failure.
            if (r.retryable && attempt == 0) {
                QTimer::singleShot(1000, this, [this] { start(1); });
                return;
            }
            fail(r.code + QLatin1String(": ") + r.error);
        });
    }

    void decode(const QString &path)
    {
        QPointer<MediaResponse> self(this);
        const auto flag = m_flag;
        const QSize requested = m_requested;
        const bool cache = m_parsed.recipe != Recipe::None;
        const QString key = sizeKey(m_id, m_requested);
        const quint64 generation = m_generation;
        // Newest request first: the tile that just scrolled in is the one on screen.
        const int priority = m_sequence->fetch_add(1);
        QObject *hub = m_hub;
        m_pool->start(
            [self, flag, hub, path, requested, cache, key, generation] {
                if (flag->load())
                    return;
                QImageReader reader(path);
                reader.setAutoTransform(true);
                QSize size = reader.size();
                if (size.isValid()) {
                    QSize target = size;
                    if (requested.width() > 0 || requested.height() > 0) {
                        const QSize bound(requested.width() > 0 ? requested.width() : size.width(),
                                          requested.height() > 0 ? requested.height() : size.height());
                        if (size.width() > bound.width() || size.height() > bound.height())
                            target = size.scaled(bound, Qt::KeepAspectRatio);
                    }
                    if (target.width() > kMaxDecodedSide || target.height() > kMaxDecodedSide)
                        target = target.scaled(kMaxDecodedSide, kMaxDecodedSide, Qt::KeepAspectRatio);
                    if (target != size)
                        reader.setScaledSize(target);
                }
                QImage image = reader.read();
                // The scene graph uploads RGB32 and premultiplied ARGB32 as they are; anything else
                // it converts on the render thread. Convert here, on the pool, instead.
                if (!image.isNull() && image.format() != QImage::Format_RGB32
                    && image.format() != QImage::Format_ARGB32_Premultiplied)
                    image.convertTo(image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                            : QImage::Format_RGB32);
                const QString error = image.isNull()
                                          ? QStringLiteral("decode failed: %1").arg(reader.errorString())
                                          : QString();
                if (!image.isNull() && cache)
                    DecodedCache::instance().put(key, image, generation);
                QMetaObject::invokeMethod(
                    hub,
                    [self, image, error] {
                        if (!self || self->m_finished)
                            return;
                        self->m_image = image;
                        if (!error.isEmpty())
                            self->m_error = error;
                        self->finish();
                    },
                    Qt::QueuedConnection);
            },
            priority);
    }

    void fail(const QString &message)
    {
        if (m_finished)
            return;
        m_error = message;
        finish();
    }
    void finish()
    {
        if (m_finished)
            return;
        m_finished = true;
        emit finished();
    }

    panbooru::backend::Backend *m_backend;
    QObject *m_hub;
    QThreadPool *m_pool;
    std::atomic<int> *m_sequence;
    QString m_id;
    QSize m_requested;
    Parsed m_parsed;
    QImage m_image;
    QString m_error;
    quint64 m_request = 0;
    std::shared_ptr<std::atomic_bool> m_flag = std::make_shared<std::atomic_bool>(false);
    bool m_finished = false;
    quint64 m_generation = 0; ///< DecodedCache generation when the request started
};
} // namespace

MediaImageProvider::MediaImageProvider(panbooru::backend::Backend *backend)
    : m_backend(backend), m_hub(new Hub)
{
}

void MediaImageProvider::clearCache()
{
    DecodedCache::instance().clear();
}

MediaImageProvider::~MediaImageProvider()
{
    m_hub->pool.waitForDone(2000);
    delete m_hub;
}

QQuickImageResponse *MediaImageProvider::requestImageResponse(const QString &id,
                                                              const QSize &requestedSize)
{
    return new MediaResponse(m_backend, m_hub, &m_hub->pool, &m_hub->sequence, id, requestedSize);
}
