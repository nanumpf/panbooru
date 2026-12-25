#include "lookupimageprovider.h"

#include "backend/backend.h"
#include "backend/lookup/imagelookupservice.h"

#include <QPointer>

using panbooru::backend::ImageLookupService;

LookupImageProvider::LookupImageProvider(panbooru::backend::Backend *backend)
    : QQuickImageProvider(QQuickImageProvider::Image)
{
    auto *service = backend ? backend->service<ImageLookupService>() : nullptr;
    if (!service)
        return;
    m_watcher = std::make_unique<QObject>();
    QObject::connect(service, &ImageLookupService::changed, m_watcher.get(),
                     [shown = m_shown, service = QPointer(service)] {
                         QMutexLocker lock(&shown->mutex);
                         shown->picture = service ? service->status().picture : QImage();
                     });
}

LookupImageProvider::~LookupImageProvider() = default;

QString LookupImageProvider::urlFor(const QImage &picture)
{
    return picture.isNull() ? QString()
                            : QStringLiteral("image://lookup/%1").arg(picture.cacheKey());
}

QImage LookupImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QImage picture;
    {
        QMutexLocker lock(&m_shown->mutex);
        picture = m_shown->picture;
    }
    if (picture.isNull() || QString::number(picture.cacheKey()) != id)
        return {};
    if (size)
        *size = picture.size();
    if (requestedSize.width() > 0 && requestedSize.height() > 0 &&
        (picture.width() > requestedSize.width() || picture.height() > requestedSize.height()))
        return picture.scaled(requestedSize, Qt::KeepAspectRatioByExpanding,
                              Qt::SmoothTransformation);
    return picture;
}
