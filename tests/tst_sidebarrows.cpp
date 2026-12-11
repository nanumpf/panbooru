#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QTemporaryDir>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// Sidebar row geometry and album banner states, from the real Panbooru module (offscreen).
// The engine gets an empty scratch library, as the app's controllers expect an AppContext.
class TstSidebarRows : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    QQuickItem *make(const QByteArray &qml)
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\n" + qml, QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_made.emplace_back(object);
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item)
            qFatal("not an item");
        return item;
    }

    static qreal xIn(QQuickItem *item, QQuickItem *row) { return item->mapToItem(row, QPointF(0, 0)).x(); }

    static QQuickItem *itemProp(QQuickItem *row, const char *name)
    {
        auto *item = row->property(name).value<QQuickItem *>();
        if (!item)
            qFatal("no %s", name);
        return item;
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
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());
    }

    void cleanupTestCase()
    {
        m_made.clear();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    void themeTokens()
    {
        auto *t = make("import Panbooru\nItem { property int a: Theme.sidebarInset; property int b: Theme.navIconX\n"
                       "property int c: Theme.navIconSlot; property int d: Theme.navTextX }");
        QCOMPARE(t->property("a").toInt(), 8);
        QCOMPARE(t->property("b").toInt(), 3);
        QCOMPARE(t->property("c").toInt(), 25);
        QCOMPARE(t->property("d").toInt(), 36);
    }

    void navRowGrid()
    {
        auto *row = make("import Panbooru\nNavRow { width: 221; label: \"Favorites\"; iconName: \"heart\" }");
        auto *icon = itemProp(row, "iconItem");
        auto *label = itemProp(row, "labelItem");
        QCOMPARE(xIn(icon, row) + icon->width() / 2, 3 + 25 / 2.0);
        QCOMPARE(xIn(label, row), 36.0);
        QCOMPARE(row->height(), 33.0);
        // Even padding inside the row's highlight (inset 1 px top and bottom): 8 on every side.
        QCOMPARE(xIn(icon, row), 8.0);
        QCOMPARE(icon->mapToItem(row, QPointF(0, 0)).y() - 1, 8.0);
    }

    // The compact drawer is wider (85% of the window, up to 360); a narrow desktop sidebar is the
    // tightest case.
    void gridHoldsAtCompactWidth()
    {
        auto *row = make("import Panbooru\nNavRow { width: 180; label: \"A very long saved search name\"; "
                         "iconName: \"saved\" }");
        auto *label = itemProp(row, "labelItem");
        QCOMPARE(xIn(label, row), 36.0);
        QVERIFY(xIn(label, row) + label->width() <= row->width());
    }
    // A square cover centred on the icons' line, 3 px from the highlight on every side, the name
    // on the text line; as tall as every other sidebar row.
    void albumRowGrid()
    {
        auto *r = make("import Panbooru\nAlbumRow { width: 221; label: \"Sketches\" }");
        QCOMPARE(r->height(), 33.0);
        auto *cover = itemProp(r, "coverItem");
        QCOMPARE(xIn(cover, r), 3.0);
        QCOMPARE(cover->mapToItem(r, QPointF(0, 0)).y() - 1, 3.0);
        QCOMPARE(cover->width(), 25.0);
        QCOMPARE(cover->height(), 25.0);
        QCOMPARE(xIn(itemProp(r, "labelItem"), r), 36.0);
    }

    // A cover that does not load leaves a readable row: fallback fill and icon, name on the grid.
    void coverFailedShowsFallback()
    {
        auto *b = make("import Panbooru\nAlbumRow { width: 221; label: \"Inbox\"; "
                       "coverSource: \"file:///nonexistent/cover.png\" }");
        QTRY_VERIFY(b->property("coverFailed").toBool());
        QVERIFY(!b->property("showsCover").toBool());
        QVERIFY(itemProp(b, "fallbackIcon")->isVisible());
        QCOMPARE(xIn(itemProp(b, "labelItem"), b), 36.0);
    }

    void blacklistedCoverBlurs()
    {
        auto *b = make("import Panbooru\nAlbumRow { width: 221; label: \"A\"; "
                       "coverSource: \"file:///nonexistent/cover.png\"; coverBlurred: true }");
        QVERIFY(b->findChild<QObject *>("blurredCover"));
        auto *sharp = b->findChild<QQuickItem *>("sharpCover");
        QVERIFY(!sharp || !sharp->isVisible());
    }

    void dropTargetBeatsActive()
    {
        auto *r = make("import Panbooru\nAlbumRow { width: 221; label: \"A\"; active: true; dropTarget: true }");
        QCOMPARE(r->property("fillColor").value<QColor>(), QColor("#34465a"));
        QCOMPARE(r->property("outlineColor").value<QColor>(), QColor("#90a9c5"));
        r->setProperty("dropTarget", false);
        QCOMPARE(r->property("fillColor").value<QColor>(), QColor("#252a35"));
    }

    void longNameElides()
    {
        auto *b = make("import Panbooru\nAlbumRow { width: 221; closable: true; "
                       "label: \"Portrait studies of the long winter and the spring after\" }");
        auto *label = itemProp(b, "labelItem");
        auto *close = itemProp(b, "closeItem");
        QVERIFY(label->property("truncated").toBool());
        QVERIFY(xIn(label, b) + label->width() <= xIn(close, b));
    }
    // Resizing the sidebar must not restart the cover's load (the cover would blink); the decode
    // is square and at least 2x the 25 px cover.
    void coverSizeIgnoresWidth()
    {
        auto *b = make("import Panbooru\nAlbumRow { width: 221; label: \"A\"; "
                       "coverSource: \"file:///nonexistent/cover.png\" }");
        auto *sharp = b->findChild<QQuickItem *>("sharpCover");
        QVERIFY(sharp);
        const QSize before = sharp->property("sourceSize").toSize();
        b->setWidth(300);
        QCOMPARE(sharp->property("sourceSize").toSize(), before);
        QVERIFY(before.width() >= 50);
        QCOMPARE(before.height(), before.width());
    }

    // A pinned album has no close button, for screen readers either.
    void pinnedHasNoCloseButton()
    {
        auto *b = make("import Panbooru\nAlbumRow { width: 221; label: \"A\"; kind: \"pinned\"; closable: false }");
        QVERIFY(!itemProp(b, "closeItem")->isVisible());
        b->setProperty("closable", true);
        QVERIFY(itemProp(b, "closeItem")->isVisible());
    }
    // New search is as tall as a row's highlight, with its icon 8 px from the left, top and
    // bottom like every sidebar icon, and its label on the text line.
    void newSearchEvenPadding()
    {
        auto *b = make("import Panbooru\nNewSearchButton { width: 225 }");
        QCOMPARE(b->height(), 31.0);
        auto *icon = itemProp(b, "iconItem");
        QCOMPARE(icon->width(), 15.0);
        QCOMPARE(xIn(icon, b), 8.0);
        QCOMPARE(icon->mapToItem(b, QPointF(0, 0)).y(), 8.0);
        QCOMPARE(xIn(itemProp(b, "labelItem"), b), 36.0);
    }
};

QTEST_MAIN(TstSidebarRows)
#include "tst_sidebarrows.moc"
