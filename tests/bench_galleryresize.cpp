#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <atomic>
#include <cstdio>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// What one step of a resize costs the gallery (Gallery.qml): dragging the sidebar edge or the
// thumbnail size slider changes the layout width or the row height many times a second, and each
// step must lay out and draw inside a frame (8.3 ms at 120 Hz) for the grid to follow the drag.
// Real Panbooru QML, offscreen; thumbnails are blank.

/// Thumbnail decodes so far: a resize that draws from the image cache decodes none.
static std::atomic<int> decodes{0};

class BlankImages : public QQuickImageProvider
{
public:
    BlankImages() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *size, const QSize &requested) override
    {
        ++decodes;
        QImage image(requested.isValid() ? requested : QSize(1, 1), QImage::Format_RGB32);
        image.fill(Qt::black);
        if (size)
            *size = image.size();
        return image;
    }
};

class BenchGalleryResize : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
    QObject *m_gallery = nullptr;

    static QVariantList posts(int count)
    {
        QVariantList out;
        for (int i = 0; i < count; ++i)
            out.append(QVariantMap{{"id", QString::number(i)},
                                   {"width", 400 + (i * 137) % 900},
                                   {"height", 400 + (i * 71) % 700},
                                   {"tags", QStringList{"a", "b"}},
                                   {"mediaRef", QStringLiteral("m%1").arg(i)}});
        return out;
    }

    /// One step: apply the change, lay out (called here, so the step is measured however the
    /// gallery schedules it; a second call finds nothing to do), draw a frame. Returns ms per step over `steps` steps.
    double measure(const char *property, double from, double step, int steps)
    {
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < steps; ++i) {
            if (QByteArray(property) == "width")
                m_window->setWidth(int(from + step * i));
            else
                m_gallery->setProperty(property, from + step * i);
            QMetaObject::invokeMethod(m_gallery, "_relayout");
            QCoreApplication::processEvents();
            m_window->grabWindow();
        }
        return timer.nsecsElapsed() / 1e6 / steps;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        panbooru::backend::DataPaths paths;
        paths.root = m_dir.filePath("data");
        paths.cache = m_dir.filePath("cache");
        QDir().mkpath(paths.root);
        m_backend = std::make_unique<panbooru::backend::Backend>(paths);
        QString error;
        QVERIFY2(m_backend->open(&error), qPrintable(error));
        m_bridge = std::make_unique<ApiBridge>(m_backend.get());
        m_context = std::make_unique<panbooru::app::AppContext>(m_backend.get(), m_bridge.get());
        m_engine = std::make_unique<QQmlEngine>();
        m_engine->addImageProvider("api", new BlankImages);
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());

        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport Panbooru\n"
                          "Window { width: 1400; height: 1000; visible: true\n"
                          "  property alias gallery: gallery\n"
                          "  Gallery { id: gallery; anchors.fill: parent; rowHeight: 190\n"
                          "    source: 'album' } }",
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        m_window.reset(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_gallery = m_window->property("gallery").value<QObject *>();
        m_gallery->setProperty("posts", posts(2000));
        QTest::qWait(300);
    }

    void cleanupTestCase()
    {
        m_window.reset();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    void resize()
    {
        measure("width", 1400, -3, 5); // warm up
        QTest::qWait(200);
        decodes = 0;
        const double width = measure("width", 1400, -3, 100);
        QTest::qWait(200);
        const double widthDecodes = decodes / 100.0;
        decodes = 0;
        const double rows = measure("rowHeight", 190, 1, 100);
        QTest::qWait(200);
        const double rowDecodes = decodes / 100.0;
        std::printf("galleryresize width step %6.2f ms   row height step %6.2f ms   (budget 8.3)\n",
                    width, rows);
        std::printf("galleryresize thumbnail decodes per step: width %5.1f   row height %5.1f\n",
                    widthDecodes, rowDecodes);
    }
};

QTEST_MAIN(BenchGalleryResize)
#include "bench_galleryresize.moc"
