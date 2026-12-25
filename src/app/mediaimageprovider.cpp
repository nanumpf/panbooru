#include "mediaimageprovider.h"

#include "backend/backend.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/mediaref.h"

#include <QCache>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QRandomGenerator>
#include <QQuickTextureFactory>
#include <QSet>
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
/// How long one request keeps waiting out the fetcher's rate-limit backoff (its cap is 5 min).
constexpr qint64 kMaxRateLimitWaitMs = 5 * 60 * 1000;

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
    } else if (path.startsWith(QLatin1String("library/cover-previews/"))) {
        p.ref = MediaRef::cover(path.mid(23));
        p.ok = path.size() > 23;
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

/// The size a decode of an image of `natural` size produces for `requested` (see decodeFile).
QSize decodeTarget(const QSize &natural, const QSize &requested)
{
    QSize target = natural;
    if (requested.width() > 0 || requested.height() > 0) {
        const QSize bound(requested.width() > 0 ? requested.width() : natural.width(),
                          requested.height() > 0 ? requested.height() : natural.height());
        if (natural.width() > bound.width() || natural.height() > bound.height())
            target = natural.scaled(bound, Qt::KeepAspectRatio);
    }
    if (target.width() > kMaxDecodedSide || target.height() > kMaxDecodedSide)
        target = target.scaled(kMaxDecodedSide, kMaxDecodedSide, Qt::KeepAspectRatio);
    return target;
}

struct Decoded {
    QImage image;
    QSize natural; ///< invalid when the reader could not tell
    QString error;
};

Decoded decodeFile(const QString &path, const QSize &requested)
{
    Decoded out;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    out.natural = reader.size();
    if (out.natural.isValid()) {
        const QSize target = decodeTarget(out.natural, requested);
        if (target != out.natural)
            reader.setScaledSize(target);
    }
    out.image = reader.read();
    // The scene graph uploads RGB32 and premultiplied ARGB32 as they are; anything else it
    // converts on the render thread. Convert here, on the pool, instead.
    if (!out.image.isNull() && out.image.format() != QImage::Format_RGB32
        && out.image.format() != QImage::Format_ARGB32_Premultiplied)
        out.image.convertTo(out.image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                        : QImage::Format_RGB32);
    if (out.image.isNull())
        out.error = QStringLiteral("decode failed: %1").arg(reader.errorString());
    return out;
}

/// Decoded viewer images (originals, samples) by media, whatever size QML asks for: an entry
/// serves any request whose decode would come out the same. Filled by the viewer's own loads and
/// by `MediaImageProvider::preload`, so stepping to a neighbor needs no download and no decode.
class ViewerCache
{
public:
    static ViewerCache &instance()
    {
        static ViewerCache cache;
        return cache;
    }
    static QString key(const Parsed &p) { return p.ref + QLatin1Char('|') + QString::number(int(p.recipe)); }

    QImage get(const QString &k, const QSize &requested)
    {
        QMutexLocker lock(&m_mutex);
        const Entry *e = m_cache.object(k);
        return e && e->serves(requested) ? e->image : QImage();
    }
    bool has(const QString &k, const QSize &requested)
    {
        QMutexLocker lock(&m_mutex);
        const Entry *e = m_cache.object(k);
        return e && e->serves(requested);
    }
    void put(const QString &k, const Decoded &d, const QSize &requested, quint64 generation)
    {
        QMutexLocker lock(&m_mutex);
        if (generation != m_generation || d.image.isNull())
            return;
        m_cache.insert(k, new Entry{d.image, d.natural, requested},
                       int(std::max<qint64>(1, d.image.sizeInBytes() / 1024)));
    }
    /// True if `k` was not being preloaded yet; the caller then owns it until `release`.
    bool claim(const QString &k)
    {
        QMutexLocker lock(&m_mutex);
        if (m_inFlight.contains(k))
            return false;
        m_inFlight.insert(k);
        return true;
    }
    void release(const QString &k)
    {
        QMutexLocker lock(&m_mutex);
        m_inFlight.remove(k);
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
    QThreadPool &pool() { return m_pool; }

private:
    struct Entry {
        QImage image;
        QSize natural;
        QSize requested;
        bool serves(const QSize &r) const
        {
            if (r == requested)
                return true;
            return natural.isValid() && decodeTarget(natural, r) == decodeTarget(natural, requested);
        }
    };
    // 1 GiB: an original decodes at up to 8192 px a side on a 2x display (256 MiB); samples are
    // a few MiB. Holds the current post and its decoded neighbors (two ahead, one behind).
    ViewerCache() : m_cache(1024 * 1024) { m_pool.setMaxThreadCount(2); }
    QMutex m_mutex;
    quint64 m_generation = 0;
    QCache<QString, Entry> m_cache;
    QSet<QString> m_inFlight;
    QThreadPool m_pool;
};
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
        moveToThread(backend->thread());
        if (!m_parsed.ok) {
            fail(QStringLiteral("path not allowed"));
            return;
        }
        m_viewerGeneration = ViewerCache::instance().generation();
        const QImage viewerHit =
            ViewerCache::instance().get(ViewerCache::key(m_parsed), m_requested);
        if (!viewerHit.isNull()) {
            m_image = viewerHit;
            QMetaObject::invokeMethod(this, [this] { finish(); }, Qt::QueuedConnection);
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
        // Qt calls this on its reader thread; the service belongs to the GUI thread.
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (m_request && m_backend)
                    if (auto *svc = m_backend->service<DerivativeService>())
                        svc->cancel(m_request);
                fail(QStringLiteral("cancelled"));
            },
            Qt::QueuedConnection);
    }

private:
    void start(int attempt)
    {
        if (m_flag->load() || m_finished)
            return;
        auto *svc = m_backend ? m_backend->service<DerivativeService>() : nullptr;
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
            // Rate limited: the fetcher refuses every media request until its backoff is over,
            // so a fixed one-second retry would land inside it and the tile would give up. Come
            // back when the wait is over instead (spread a little, so a screen of tiles does not
            // return in one burst). A tile that leaves the screen is cancelled meanwhile.
            if (r.code == QLatin1String("RATE_LIMITED") && m_rateLimitWaitedMs < kMaxRateLimitWaitMs) {
                const qint64 wait = std::clamp<qint64>(r.retryAfterMs, 250, 60 * 1000) +
                                    QRandomGenerator::global()->bounded(250);
                m_rateLimitWaitedMs += wait;
                QTimer::singleShot(int(wait), this, [this, attempt] { start(attempt); });
                return;
            }
            // Retry once after 1 s on other transient failures (spec), then report the failure.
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
        // Recipe images (thumbs, backdrops) by exact size; full images in the viewer cache.
        const bool recipe = m_parsed.recipe != Recipe::None;
        const QString key = sizeKey(m_id, m_requested);
        const QString viewerKey = ViewerCache::key(m_parsed);
        const quint64 generation = m_generation;
        const quint64 viewerGeneration = m_viewerGeneration;
        // Newest request first: the tile that just scrolled in is the one on screen.
        const int priority = m_sequence->fetch_add(1);
        QObject *hub = m_hub;
        m_pool->start(
            [self, flag, hub, path, requested, recipe, key, viewerKey, generation,
             viewerGeneration] {
                if (flag->load())
                    return;
                const Decoded d = decodeFile(path, requested);
                if (!d.image.isNull()) {
                    if (recipe)
                        DecodedCache::instance().put(key, d.image, generation);
                    else
                        ViewerCache::instance().put(viewerKey, d, requested, viewerGeneration);
                }
                QMetaObject::invokeMethod(
                    hub,
                    [self, image = d.image, error = d.error] {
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

    /// Null once the backend is gone: calls queued to this response (at quit, a cancel) can still
    /// run after it. Read on the GUI thread only.
    QPointer<panbooru::backend::Backend> m_backend;
    QObject *m_hub;
    QThreadPool *m_pool;
    std::atomic<int> *m_sequence;
    QString m_id;
    QSize m_requested;
    Parsed m_parsed;
    QImage m_image;
    QString m_error;
    quint64 m_request = 0;
    qint64 m_rateLimitWaitedMs = 0; ///< time spent waiting out rate limits so far
    std::shared_ptr<std::atomic_bool> m_flag = std::make_shared<std::atomic_bool>(false);
    bool m_finished = false;
    quint64 m_generation = 0; ///< DecodedCache generation when the request started
    quint64 m_viewerGeneration = 0; ///< ViewerCache generation when the request started
};
} // namespace

MediaImageProvider::MediaImageProvider(panbooru::backend::Backend *backend)
    : m_backend(backend), m_hub(new Hub)
{
}

void MediaImageProvider::clearCache()
{
    DecodedCache::instance().clear();
    ViewerCache::instance().clear();
}

void MediaImageProvider::preload(panbooru::backend::Backend *backend, const QString &id,
                                 const QSize &requestedSize, bool decode)
{
    auto *svc = backend ? backend->service<DerivativeService>() : nullptr;
    const Parsed parsed = parse(id);
    if (!svc || !parsed.ok)
        return;
    auto &cache = ViewerCache::instance();
    const QString key = ViewerCache::key(parsed);
    DerivativeService::Request req;
    req.ref = parsed.ref;
    req.recipe = parsed.recipe;
    req.priority = -1; // after anything on screen
    if (!decode) {
        // The service answers at once when the file is already on disk.
        svc->request(req, svc, [](const DerivativeService::Result &) {});
        return;
    }
    if (cache.has(key, requestedSize) || !cache.claim(key))
        return;
    const quint64 generation = cache.generation();
    svc->request(req, svc, [key, requestedSize, generation](const DerivativeService::Result &r) {
        auto &cache = ViewerCache::instance();
        if (!r.ok) {
            cache.release(key);
            return;
        }
        cache.pool().start([key, path = r.path, requestedSize, generation] {
            auto &cache = ViewerCache::instance();
            cache.put(key, decodeFile(path, requestedSize), requestedSize, generation);
            cache.release(key);
        });
    });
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
