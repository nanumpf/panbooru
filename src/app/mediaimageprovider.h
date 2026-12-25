#pragma once

#include <QQuickAsyncImageProvider>

namespace panbooru::backend
{
class Backend;
}

/// Serves `image://api/<path>` from the in-process backend: `media/<ref>?recipe=thumb|sample|
/// display|backdrop`, `library/originals/<itemId>` and `library/cover-previews/<itemId>`. Files come from `DerivativeService`
/// (derivative cache, stored originals, or a policy-checked fetch); decoding runs on a private
/// pool, newest request first, honoring `sourceSize`. A memory LRU sits in front for recipe
/// images, and a size-aware one for viewer images (`preload`). Requests QML no longer wants are cancelled. A rate-limited request waits out the fetcher's
/// backoff (up to 5 min) and tries again; other transient failures retry once after 1 s.
class MediaImageProvider : public QQuickAsyncImageProvider
{
public:
    explicit MediaImageProvider(panbooru::backend::Backend *backend);
    ~MediaImageProvider() override;
    QQuickImageResponse *requestImageResponse(const QString &id,
                                              const QSize &requestedSize) override;
    /// Drop the decoded-image LRU (also images still decoding). Its hits skip the backend, so the
    /// app clears it whenever safe mode changes (docs/SAFE-MODE-PLAN.md §3).
    static void clearCache();
    /// Downloads `image://api/<id>` in the background and, when `decode`, decodes it at
    /// `requestedSize` into the viewer cache, so a later request for it (at any size that decodes
    /// the same) is served at once. For the viewer's neighbors; does nothing if already cached or
    /// under way.
    static void preload(panbooru::backend::Backend *backend, const QString &id,
                        const QSize &requestedSize, bool decode);

private:
    class Hub;
    panbooru::backend::Backend *m_backend;
    Hub *m_hub;
};
