#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMutex>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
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

    struct Times
    {
        QList<double> layout; ///< ms for the change and what it posts (bindings)
        QList<double> total;  ///< the same plus the frame: relayout, sync and render
    };

    static double at(QList<double> values, double quantile)
    {
        std::sort(values.begin(), values.end());
        return values.isEmpty() ? 0 : values[qsizetype(quantile * double(values.size() - 1))];
    }

    static void print(const char *name, const Times &t)
    {
        std::printf("galleryresize %-22s change p50 %5.2f p95 %5.2f max %5.2f   "
                    "frame p50 %5.2f p95 %5.2f max %5.2f ms   (budget 8.3)%s\n",
                    name, at(t.layout, 0.5), at(t.layout, 0.95), at(t.layout, 1),
                    at(t.total, 0.5), at(t.total, 0.95), at(t.total, 1),
                    at(t.total, 0.95) > 8.3 ? "   OVER" : "");
    }

    void change(const char *property, double value)
    {
        if (QByteArray(property) == "width")
            m_window->contentItem()->childItems().constFirst()->setWidth(value);
        else
            m_gallery->setProperty(property, value);
    }

    /// One step: apply the change, draw a frame (which lays out first).
    Times measure(const char *property, double from, double step, int steps)
    {
        Times out;
        QElapsedTimer timer;
        for (int i = 0; i < steps; ++i) {
            timer.start();
            change(property, from + step * i);
            QCoreApplication::processEvents();
            out.layout.append(timer.nsecsElapsed() / 1e6);
            m_window->grabWindow();
            out.total.append(timer.nsecsElapsed() / 1e6);
        }
        return out;
    }

    void scrollToMiddle()
    {
        QMetaObject::invokeMethod(m_gallery, "scrollToIndex", Q_ARG(QVariant, 5000));
        QTest::qWait(300);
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
                          "  Gallery { id: gallery; width: 1400; height: parent.height; rowHeight: 190\n"
                          "    source: 'album' } }",
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        m_window.reset(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_gallery = m_window->property("gallery").value<QObject *>();
        m_gallery->setProperty("posts", posts(10000));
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
        for (const bool middle : {false, true}) {
            if (middle)
                scrollToMiddle();
            QTest::qWait(200);
            decodes = 0;
            print(middle ? "width, scrolled" : "width, top", measure("width", 1400, -3, 100));
            QTest::qWait(200);
            const double widthDecodes = decodes / 100.0;
            change("width", 1400);
            QTest::qWait(200);
            decodes = 0;
            print(middle ? "row height, scrolled" : "row height, top",
                  measure("rowHeight", 190, 1, 100));
            QTest::qWait(200);
            const double rowDecodes = decodes / 100.0;
            print(middle ? "smaller rows, scrolled" : "smaller rows, top",
                  measure("rowHeight", 290, -1.8, 100));
            change("rowHeight", 190);
            QTest::qWait(200);
            std::printf("galleryresize thumbnail decodes per step: width %5.1f   row height %5.1f\n",
                        widthDecodes, rowDecodes);
        }
    }

    /// Real frames: a step per frame on the screen's own render loop. Offscreen has none, so run
    /// `QT_QPA_PLATFORM=cocoa build/dev/tests/bench_galleryresize onScreen` (leave the window
    /// uncovered: the system slows down a hidden one).
    void onScreen()
    {
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a screen");
        scrollToMiddle();
        for (const char *property : {"width", "rowHeight"}) {
            const bool width = QByteArray(property) == "width";
            QList<double> intervals;
            QElapsedTimer timer;
            QMutex mutex;
            const auto swapped = connect(
                m_window.get(), &QQuickWindow::frameSwapped, this,
                [&] {
                    const QMutexLocker lock(&mutex);
                    if (timer.isValid())
                        intervals.append(timer.nsecsElapsed() / 1e6);
                    timer.start();
                },
                Qt::DirectConnection);
            int step = 0;
            const auto next = connect(m_window.get(), &QQuickWindow::afterAnimating, this, [&] {
                const int i = step++ % 200;
                const int back = i < 100 ? i : 200 - i;
                change(property, width ? 1400 - 3 * back : 190 + back);
                m_window->update();
            });
            m_window->update();
            QEventLoop loop; // not qWait, which sleeps between passes
            QTimer::singleShot(4000, &loop, &QEventLoop::quit);
            loop.exec();
            disconnect(next);
            disconnect(swapped);
            const QMutexLocker lock(&mutex);
            const double hz = m_window->screen()->refreshRate();
            const auto late = std::count_if(intervals.cbegin(), intervals.cend(),
                                            [&](double ms) { return ms > 1500.0 / hz; });
            std::printf("galleryresize on screen, %-9s %5.1f fps of %.0f   interval p50 %5.2f "
                        "p95 %5.2f p99 %5.2f max %5.2f ms   late %d of %d\n",
                        property, double(intervals.size()) / 4.0, hz, at(intervals, 0.5),
                        at(intervals, 0.95), at(intervals, 0.99), at(intervals, 1), int(late),
                        int(intervals.size()));
        }
    }
};

QTEST_MAIN(BenchGalleryResize)
#include "bench_galleryresize.moc"
