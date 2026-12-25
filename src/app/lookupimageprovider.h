#pragma once

#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <memory>

namespace panbooru::backend
{
class Backend;
}

/// Serves `image://lookup/<n>`: the picture of the running image lookup (ImageLookupService), and
/// only that one. It keeps a copy for the image loader's thread, gone when the lookup is.
/// AppContext::attach installs one per engine.
class LookupImageProvider : public QQuickImageProvider
{
public:
    explicit LookupImageProvider(panbooru::backend::Backend *backend);
    ~LookupImageProvider() override;
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    /// The URL of `picture`, "" for a null one.
    static QString urlFor(const QImage &picture);

private:
    struct Shown {
        QMutex mutex;
        QImage picture;
    };
    std::shared_ptr<Shown> m_shown = std::make_shared<Shown>();
    std::unique_ptr<QObject> m_watcher; ///< Lives on the GUI thread, follows the service.
};
