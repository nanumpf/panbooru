#pragma once

#include <QQuickAsyncImageProvider>

namespace panbooru::net
{
class ApiClient;
}

/// Serves `image://api/<path>` by fetching `/api/<path>` through the ApiClient (session cookie,
/// no Origin). Only `media/` and `library/originals/` paths are allowed. Decoding runs on the
/// thread pool and honors `sourceSize` so a full-size original cannot exhaust memory.
class MediaImageProvider : public QQuickAsyncImageProvider
{
public:
    explicit MediaImageProvider(panbooru::net::ApiClient *client);
    QQuickImageResponse *requestImageResponse(const QString &id,
                                              const QSize &requestedSize) override;

private:
    panbooru::net::ApiClient *m_client;
};
