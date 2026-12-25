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
#include <QSignalSpy>
#include <QTemporaryDir>

#include <algorithm>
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

// Resizing the gallery (Gallery.qml, GalleryTiles): real Panbooru QML, offscreen, with an empty
// scratch library behind the AppContext.
class TstGalleryResize : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
    QQuickItem *m_gallery = nullptr;

    static QVariantList posts(int from, int to)
    {
        QVariantList out;
        for (int i = from; i < to; ++i)
            out.append(QVariantMap{{"id", QString::number(i)},
                                   {"width", 400 + (i * 137) % 900},
                                   {"height", 400 + (i * 71) % 700},
                                   {"tags", QStringList()},
                                   {"mediaRef", QStringLiteral("m%1").arg(i)}});
        return out;
    }

    QQuickItem *flick() const { return m_gallery->property("flick").value<QQuickItem *>(); }
    double contentY() const { return flick()->property("contentY").toDouble(); }
    QVariant call(const char *method, const QVariant &arg)
    {
        QVariant out;
        QMetaObject::invokeMethod(m_gallery, method, Q_RETURN_ARG(QVariant, out), Q_ARG(QVariant, arg));
        return out;
    }
    QQuickItem *tileItem(int id)
    {
        return call("tileItem", QString::number(id)).value<QQuickItem *>();
    }
    QVariantMap tileRect(int id) { return call("tileRect", QString::number(id)).toMap(); }
    /// Draws a frame, which lays out first.
    void frame() { m_window->grabWindow(); }

    /// Every post the layout has in view has a tile of its own, where the layout says.
    void checkView()
    {
        int seen = 0;
        for (int id = 0; id < 600; ++id) {
            const QVariantMap r = tileRect(id);
            if (r.isEmpty() || r["top"].toDouble() + r["height"].toDouble() <= 0 ||
                r["top"].toDouble() >= m_gallery->height())
                continue;
            ++seen;
            QQuickItem *tile = tileItem(id);
            QVERIFY2(tile && tile->isVisible(), qPrintable(QString::number(id)));
            QCOMPARE(tile->property("post").toMap()["id"].toString(), QString::number(id));
            const QPointF at = tile->mapToItem(m_gallery, {0, 0});
            QVERIFY(qAbs(at.x() - r["left"].toDouble()) < 0.01);
            QVERIFY(qAbs(at.y() - r["top"].toDouble()) < 0.01);
            QCOMPARE(tile->width(), r["width"].toDouble());
            QCOMPARE(tile->height(), r["height"].toDouble());
        }
        QVERIFY(seen > 5);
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

    void init()
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport Panbooru\n"
                          "Window { width: 1400; height: 900; visible: true\n"
                          "  property alias gallery: gallery\n"
                          "  Gallery { id: gallery; width: 1400; height: 900; rowHeight: 190\n"
                          "    property real scrolledBy: 0\n"
                          "    onScrolled: (top, dy) => scrolledBy += Math.abs(dy)\n"
                          "    source: 'album'; headerHeight: 60; exhausted: true } }",
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        m_window.reset(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_gallery = m_window->property("gallery").value<QQuickItem *>();
        m_gallery->setProperty("posts", posts(0, 600));
        frame();
    }

    // The posts above the view move to other rows with every step; the tiles in view stay with
    // their posts, and every frame is complete.
    void tilesKeepTheirPosts()
    {
        call("scrollToIndex", 300);
        frame();
        checkView();
        QQuickItem *tile = tileItem(300);
        QVERIFY(tile);
        for (int width = 1397; width > 1100; width -= 9) {
            m_gallery->setWidth(width);
            frame();
            QCOMPARE(tileItem(300), tile);
            checkView();
        }
        for (int height = 190; height >= 110; height -= 8) {
            m_gallery->setProperty("rowHeight", height);
            frame();
            checkView();
        }
    }

    // What is at the top stays there with its row, and a drag back ends exactly where it began. None of it
    // counts as scrolling (which would hide the search row).
    void resizeKeepsThePlace()
    {
        call("scrollToIndex", 300);
        flick()->setProperty("contentY", contentY() + 37);
        frame();
        const double start = contentY();
        const QVariantMap anchor = [&] {
            QVariant out;
            QMetaObject::invokeMethod(m_gallery, "captureAnchor", Q_RETURN_ARG(QVariant, out));
            return out.toMap();
        }();
        const int id = anchor["id"].toInt();
        const double top = tileRect(id)["top"].toDouble();
        m_gallery->setProperty("scrolledBy", 0);
        const double right = tileRect(id + 1)["left"].toDouble();
        for (int width = 1400; width > 1210; width -= 7) {
            m_gallery->setWidth(width);
            frame();
            QCOMPARE(tileRect(id + 1)["top"].toDouble(), tileRect(id)["top"].toDouble());
        }
        QVERIFY(tileRect(id + 1)["left"].toDouble() < right); // the row got smaller, not other posts
        m_gallery->setWidth(1400);
        frame();
        QVERIFY(qAbs(contentY() - start) < 0.01);
        for (int width = 1400; width > 1000; width -= 7) {
            m_gallery->setWidth(width);
            frame();
            const QVariantMap r = tileRect(id);
            // The line (8 px down) still goes through the post's row.
            QVERIFY(r["top"].toDouble() <= 8.01);
            QVERIFY(r["top"].toDouble() + r["height"].toDouble() >= 7.99);
        }
        // Past 15% narrower the rows were filled anew, from that post on.
        QVERIFY(qAbs(tileRect(id)["left"].toDouble() - 26) < 0.01);
        checkView();
        m_gallery->setWidth(1400);
        frame();
        QVERIFY(qAbs(tileRect(id)["top"].toDouble() - top) < 0.01);
        QCOMPARE(m_gallery->property("scrolledBy").toDouble(), 0.0);
    }

    // At the top the header stays in view.
    void resizeAtTheTopStaysThere()
    {
        for (int width = 1400; width > 1000; width -= 50) {
            m_gallery->setWidth(width);
            frame();
            QCOMPARE(contentY(), 0.0);
        }
    }

    // G85: neither does it scroll to where the first post of the list before is in the new one.
    void resizeAtTheTopStaysThereWithAnotherList()
    {
        m_gallery->setWidth(1300);
        frame();
        QCOMPARE(contentY(), 0.0);
        m_gallery->setProperty("posts", QVariantList()); // a new search clears the list first
        frame();
        m_gallery->setProperty("posts", posts(1, 300) + posts(0, 1) + posts(300, 600));
        frame();
        QCOMPARE(contentY(), 0.0);
        m_gallery->setWidth(1250);
        frame();
        QCOMPARE(contentY(), 0.0);
    }

    // Several changes before a frame are one layout.
    void laysOutOncePerFrame()
    {
        auto *rows = m_gallery->property("rows").value<QObject *>();
        QSignalSpy layouts(rows, SIGNAL(containerWidthChanged()));
        for (int width = 1390; width > 1300; width -= 10)
            m_gallery->setWidth(width);
        QCOMPARE(layouts.count(), 0);
        frame();
        QCOMPARE(layouts.count(), 1);
    }

    // Another list: a post in both keeps its tile, and no tile shows one that is gone.
    void tilesFollowTheirPostsToAnotherList()
    {
        QQuickItem *tile = tileItem(12);
        QVERIFY(tile);
        m_gallery->setProperty("posts", posts(5, 600));
        frame();
        QCOMPARE(tileItem(12), tile);
        QCOMPARE(tile->property("postIndex").toInt(), 7);
        QVERIFY(!tileItem(3));
        checkView();
        m_gallery->setProperty("posts", QVariantList());
        frame();
        QVERIFY(!tile->isVisible());
        QCOMPARE(tile->property("postIndex").toInt(), -1);
    }

    // Tab follows the posts, also after tiles were reused; the focused tile outlives scrolling.
    void focusFollowsThePosts()
    {
        const auto inOrder = [&] {
            QList<int> order;
            QQuickItem *parent = tileItem(m_gallery->property("contentY").toDouble() > 10 ? 300 : 0)
                                     ->parentItem();
            for (QQuickItem *child : parent->childItems())
                if (const int index = child->property("postIndex").toInt(); index >= 0)
                    order.append(index);
            return order.size() > 5 && std::is_sorted(order.cbegin(), order.cend());
        };
        frame();
        QVERIFY(inOrder());
        QQuickItem *focused = tileItem(4);
        focused->forceActiveFocus();
        call("scrollToIndex", 300);
        frame();
        QVERIFY(focused->hasActiveFocus());
        QCOMPARE(focused->property("postIndex").toInt(), 4);
        QVERIFY(inOrder());
        call("scrollToIndex", 290);
        flick()->setProperty("contentY", contentY() - 1500);
        frame();
        call("scrollToIndex", 300);
        frame();
        QVERIFY(inOrder());
    }
};

QTEST_MAIN(TstGalleryResize)
#include "tst_galleryresize.moc"
