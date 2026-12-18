#include "booruiconprovider.h"

#include "backend/backend.h"
#include "backend/source/booruregistry.h"

#include <QCryptographicHash>
#include <QImage>
#include <QPointer>
#include <QUrl>

namespace
{

/// A response whose image is ready when it is made; `finished` is queued so the caller has
/// connected first.
class Response : public QQuickImageResponse
{
public:
    explicit Response(QImage image) : m_image(std::move(image))
    {
        QMetaObject::invokeMethod(this, &QQuickImageResponse::finished, Qt::QueuedConnection);
    }
    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(m_image);
    }
    QString errorString() const override
    {
        return m_image.isNull() ? QStringLiteral("No icon") : QString();
    }

private:
    QImage m_image;
};

} // namespace

BooruIconProvider::BooruIconProvider(panbooru::backend::Backend *backend)
{
    auto *registry = backend ? backend->service<panbooru::backend::BooruRegistry>() : nullptr;
    if (!registry)
        return;
    m_watcher = std::make_unique<QObject>();
    const auto copy = [icons = m_icons, registry = QPointer(registry)] {
        if (!registry)
            return;
        QHash<QString, QByteArray> png;
        for (const auto &e : registry->entries())
            if (!e.iconPng.isEmpty())
                png.insert(e.profile.id, e.iconPng);
        QMutexLocker lock(&icons->mutex);
        icons->png = std::move(png);
    };
    QObject::connect(registry, &panbooru::backend::BooruRegistry::changed, m_watcher.get(), copy);
    copy();
}

BooruIconProvider::~BooruIconProvider() = default;

QString BooruIconProvider::urlFor(const QString &id, const QByteArray &png)
{
    if (png.isEmpty())
        return {};
    const QByteArray revision =
        QCryptographicHash::hash(png, QCryptographicHash::Md5).toHex().left(12);
    return QStringLiteral("image://booru/") + QString::fromUtf8(QUrl::toPercentEncoding(id)) +
           QStringLiteral("?r=") + QString::fromLatin1(revision);
}

QQuickImageResponse *BooruIconProvider::requestImageResponse(const QString &id,
                                                             const QSize &requestedSize)
{
    const QString booru = QUrl::fromPercentEncoding(id.section(QLatin1Char('?'), 0, 0).toUtf8());
    QByteArray png;
    {
        QMutexLocker lock(&m_icons->mutex);
        png = m_icons->png.value(booru);
    }
    QImage image;
    if (!png.isEmpty() && image.loadFromData(png, "PNG") && requestedSize.isValid() &&
        !requestedSize.isEmpty())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return new Response(std::move(image));
}
