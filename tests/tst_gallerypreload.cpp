#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

/// Stands in for the app's thumbnails.
class BlankImages : public QQuickImageProvider
{
public:
    BlankImages() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        QImage image(1, 1, QImage::Format_RGB32);
        image.fill(Qt::black);
        if (size)
            *size = image.size();
        return image;
    }
};

// When the gallery asks for more posts (Gallery.qml, "infinite scroll"): real Panbooru QML,
// offscreen, with an empty scratch library behind the AppContext.
class TstGalleryPreload : public QObject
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
            out.append(QVariantMap{{"id", QString::number(i)}, {"width", 100}, {"height", 100},
                                   {"tags", QStringList()}, {"mediaRef", ""}});
        return out;
    }
    int calls() const { return m_window->property("calls").toInt(); }
    double contentHeight() const
    {
        return m_gallery->property("flick").value<QQuickItem *>()->property("contentHeight")
            .toDouble();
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
    }

    void cleanupTestCase()
    {
        m_window.reset();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    /// A gallery of one full row and one post in the next, with a page on its way.
    void init()
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport Panbooru\n"
                          "Window { width: 1052; height: 600; visible: true\n"
                          "  property int calls: 0\n"
                          "  property alias gallery: gallery\n"
                          "  Gallery { id: gallery; anchors.fill: parent; rowHeight: 200\n"
                          "    source: 'album'; onLoadMore: ++parent.Window.window.calls } }",
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        m_window.reset(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_gallery = m_window->property("gallery").value<QObject *>();
        m_gallery->setProperty("posts", posts(6));
        QTRY_VERIFY(contentHeight() > 400);
        QTest::qWait(100);
        QCOMPARE(m_gallery->property("rowCount").toInt(), 2);
        m_gallery->setProperty("loading", true);
        m_window->setProperty("calls", 0);
    }

    // A feed's last step can fit into the unfinished row: the height stays, and only the end of
    // the loading says that more can be asked for.
    void asksAgainWhenTheLastRowTookThePosts()
    {
        const double height = contentHeight();
        m_gallery->setProperty("posts", posts(7));
        QTest::qWait(100);
        QCOMPARE(contentHeight(), height);
        QCOMPARE(calls(), 0); // still loading
        m_gallery->setProperty("loading", false);
        QTRY_COMPARE(calls(), 1);
        QTest::qWait(100);
        QCOMPARE(calls(), 1);
    }

    // A page that brought nothing is not followed by another (ExploreSearch limits those itself).
    void asksNothingAfterAPageWithoutPosts()
    {
        m_gallery->setProperty("loading", false);
        QTest::qWait(100);
        QCOMPARE(calls(), 0);
        // Nor does an earlier page with posts count for a later one without.
        m_gallery->setProperty("loading", true);
        m_gallery->setProperty("posts", posts(7));
        m_gallery->setProperty("loading", false);
        QTRY_COMPARE(calls(), 1);
        m_gallery->setProperty("loading", true);
        m_gallery->setProperty("loading", false);
        QTest::qWait(100);
        QCOMPARE(calls(), 1);
    }

    // The check waits for the new rows: enough posts below the screen ask for nothing.
    void asksNothingWhenEnoughArrived()
    {
        m_gallery->setProperty("posts", posts(300));
        m_gallery->setProperty("loading", false);
        QTest::qWait(200);
        QVERIFY(contentHeight() > 600 + m_gallery->property("preloadDistance").toDouble());
        QCOMPARE(calls(), 0);
    }
};

QTEST_MAIN(TstGalleryPreload)
#include "tst_gallerypreload.moc"
