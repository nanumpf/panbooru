#pragma once

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <QString>

#include <memory>

namespace panbooru::backend
{
class Backend;
}

/// Serves `image://booru/<id>?r=<revision>`: the icon BooruRegistry stored for that booru, decoded
/// as PNG only (the format is pinned; the bytes are the 32 px PNG the backend made itself). It
/// keeps a copy of the stored icons, updated on BooruRegistry::changed, so requests never touch
/// the registry from the image loader's thread; the decode runs there, off the GUI thread. A
/// booru without an icon answers an error (QML shows the letter tile). AppContext::attach
/// installs one per engine; nothing is process-wide.
class BooruIconProvider : public QQuickAsyncImageProvider
{
public:
    explicit BooruIconProvider(panbooru::backend::Backend *backend);
    ~BooruIconProvider() override;
    QQuickImageResponse *requestImageResponse(const QString &id,
                                              const QSize &requestedSize) override;

    /// The URL QML shows `png` of booru `id` by: it changes with the icon, so QML reloads it.
    /// Empty when there is no icon.
    static QString urlFor(const QString &id, const QByteArray &png);

private:
    struct Icons {
        QMutex mutex;
        QHash<QString, QByteArray> png;
    };
    std::shared_ptr<Icons> m_icons = std::make_shared<Icons>();
    std::unique_ptr<QObject> m_watcher; ///< Lives on the GUI thread, follows the registry.
};
