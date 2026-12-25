#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "fakehttpserver.h"

#include <QtTest>

#include <QDir>
#include <QFontMetricsF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>

#include <functional>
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

    // The sidebar's sections are 12 px apart between their visible edges (row highlights are 1 px
    // inside their rows; the Albums label's box depends on the font, hence its tolerance).
    void sectionGapsAreEven()
    {
        auto *bar = make("import Panbooru\nSidebar { width: 246; height: 800 }");
        QQuickWindow window;   // layouts only follow later size changes inside a shown window
        window.resize(246, 800);
        bar->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto detach = qScopeGuard([bar] { bar->setParentItem(nullptr); });
        const auto child = [bar](const char *name) {
            auto *item = bar->findChild<QQuickItem *>(name);
            if (!item)
                qFatal("no %s", name);
            return item;
        };
        const auto top = [bar](QQuickItem *item) { return item->mapToItem(bar, QPointF(0, 0)).y(); };
        const auto bottom = [top](QQuickItem *item) { return top(item) + item->height(); };
        auto *albums = child("albumList");
        albums->setProperty("model", QVariantList{QVariantMap{{"id", "a"}, {"name", "A"}, {"kind", "pinned"}}});
        auto *views = child("viewList");
        auto *dock = child("dock");
        QTRY_COMPARE(albums->height(), 33.0);
        QTRY_COMPARE(top(dock) - (bottom(albums) - 1), 12.0);
        QCOMPARE(top(child("newSearch")), 48.0);   // the 24 px logo is centred in the 48 above
        // A scrolled list ends in a line 6 px under New search and one at its bottom; an empty
        // list has neither.
        QCOMPARE(top(child("viewsTopLine")), bottom(child("newSearch")) + 6);
        QCOMPARE(bottom(child("viewsBottomLine")), bottom(views));
        QVERIFY(!child("viewsTopLine")->isVisible());
        QVERIFY(!child("viewsBottomLine")->isVisible());
        QCOMPARE(top(views) + views->property("topMargin").toReal() + 1 - bottom(child("newSearch")), 12.0);
        // The Albums title's capitals sit as far under the view list as they are from the left edge.
        auto *label = child("albumsLabel");
        const QFontMetricsF metrics(label->property("font").value<QFont>());
        const qreal capTop = top(label) + metrics.ascent() - metrics.capHeight();
        const qreal above = capTop - bottom(views);
        const qreal left = label->mapToItem(bar, QPointF(0, 0)).x();
        QVERIFY2(qAbs(above - left) <= 1.0, qPrintable(QStringLiteral("above %1, left %2").arg(above).arg(left)));
        // 8 px to the left, right (inside the 1 px border) and bottom edges, for rows too.
        QCOMPARE(bar->height() - bottom(dock), 8.0);
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(albums, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0));
        QVERIFY(row);
        for (QQuickItem *item : {child("newSearch"), dock, row}) {
            QCOMPARE(xIn(item, bar), 8.0);
            QCOMPARE(bar->width() - 1 - xIn(item, bar) - item->width(), 8.0);
        }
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

    // A dock button is 30 px tall and shares a row's states; a drop target beats active.
    void dockButtonStates()
    {
        auto *d = make("import Panbooru\nDockButton { width: 50; label: \"Favorites\"; iconName: \"heart\"; "
                       "active: true; dropTarget: true }");
        QCOMPARE(d->height(), 30.0);
        QCOMPARE(d->property("fillColor").value<QColor>(), QColor("#34465a"));
        d->setProperty("dropTarget", false);
        QCOMPARE(d->property("fillColor").value<QColor>(), QColor("#2a2f3b"));
        d->setProperty("active", false);
        QCOMPARE(d->property("fillColor").value<QColor>().alpha(), 0);
    }
    // The dock's label shows only when the sidebar says there is room.
    void dockButtonLabel()
    {
        auto *d = make("import Panbooru\nDockButton { width: 100; label: \"Saved searches\"; shortLabel: \"Saved\"; "
                       "iconName: \"saved\" }");
        auto *text = d->findChild<QQuickItem *>("dockLabel");
        QVERIFY(text);
        QVERIFY(!text->isVisible());
        QCOMPARE(text->property("text").toString(), QString("Saved"));
        d->setProperty("showLabel", true);
        QVERIFY(text->isVisible());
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
    // The face an album leads with: slot 0 of a saved cover, else its first item.
    void albumFace()
    {
        auto *t = make("import Panbooru\nItem {\n"
                       "property var saved: CollectionData.albumFace({ cover: { saved: true, slots: [{ src: \"s0\" }, null] } })\n"
                       "property var first: CollectionData.albumFace({ cover: { saved: false, firstItems: [{ src: \"f0\" }] } })\n"
                       "property var none: CollectionData.albumFace({ name: \"x\" }) }");
        QCOMPARE(t->property("saved").toMap().value("src").toString(), QString("s0"));
        QCOMPARE(t->property("first").toMap().value("src").toString(), QString("f0"));
        QVERIFY(t->property("none").isNull() || !t->property("none").isValid());
    }

    void albumCoverStates()
    {
        auto *c = make("import Panbooru\nAlbumCover { width: 25; height: 25 }");
        QVERIFY(!c->property("showsCover").toBool());
        QVERIFY(itemProp(c, "fallbackIcon")->isVisible());
        auto *b = make("import Panbooru\nAlbumCover { width: 25; height: 25; "
                       "source: \"file:///nonexistent/cover.png\"; blurred: true }");
        QVERIFY(b->findChild<QObject *>("blurredCover"));
    }

    // Bug hunt F4: an album name comes from outside the app (archive manifest). The row must show
    // it as plain text; as AutoText an <img src> in it makes the QML engine fetch that URL itself,
    // bypassing SafeFetcher.
    void albumNameIsPlainTextAndFetchesNothing()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.headers = {{"Content-Type", "image/png"}};
            return r;
        });
        QVERIFY(server.ok());
        const QByteArray name = "<img src=\\\"" + server.baseUrl().toLatin1() + "/p.png\\\">";
        auto *r = make("import Panbooru\nAlbumRow { width: 221; label: \"" + name + "\" }");
        auto *label = itemProp(r, "labelItem");
        QTest::qWait(500);
        QCOMPARE(server.requests().size(), 0);
        QCOMPARE(label->property("textFormat").toInt(), 0 /* Text.PlainText */);
    }

    // Bug hunt F4: rich text that is styled on purpose still must not reach the network. An
    // engine with an AppContext refuses every request; the same text in a bare engine does fetch,
    // so the check is not vacuous.
    void styledTextImageFetchesNothing()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.headers = {{"Content-Type", "image/png"}};
            return r;
        });
        QVERIFY(server.ok());
        const QByteArray qml = "Text { textFormat: Text.StyledText; text: \"<img src=\\\""
                               + server.baseUrl().toLatin1() + "/p.png\\\">\" }";
        make(qml);
        QTest::qWait(500);
        QCOMPARE(server.requests().size(), 0);

        QQmlEngine bare;
        QQmlComponent component(&bare);
        component.setData("import QtQuick\n" + qml, QUrl::fromLocalFile(m_dir.filePath("bare.qml")));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        QTRY_COMPARE(server.requests().size(), 1);
    }

    // Each album in the picker shows its cover next to the checkbox.
    void pickerRowsShowCovers()
    {
        auto *p = make("import Panbooru\nItem { property alias picker: pk; width: 300; height: 400\n"
                       "AlbumPicker { id: pk } }");
        QObject *picker = p->property("picker").value<QObject *>();
        QVERIFY(picker);
        picker->setProperty("albums", QVariantList{QVariantMap{{"id", "a1"}, {"name", "Cats"}},
                                                   QVariantMap{{"id", "a2"}, {"name", "Dogs"}}});
        picker->setProperty("posts", QVariantList{QVariantMap{{"remoteId", "1"}}});
        auto *content = picker->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        const auto covers = [content] {
            int n = 0;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("pickerCover")) // the popup is closed: nothing is visible
                    ++n;
                for (QQuickItem *child : it->childItems())
                    walk(child);
            };
            walk(content);
            return n;
        };
        QTRY_VERIFY(covers() >= 1); // the closed popup lays out only the first row
    }
};

QTEST_MAIN(TstSidebarRows)
#include "tst_sidebarrows.moc"
