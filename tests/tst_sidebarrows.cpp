#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/library/albumservice.h"
#include "fakehttpserver.h"
#include "phonescene.h"
#include "prefs.h"
#include "tasklogic.h"

#include <QtTest>

#include <QDir>
#include <QFontMetricsF>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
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

    /// The whole sidebar next to an empty page, with 20 pinned albums: more than its list shows.
    struct AlbumSidebar {
        FakeHttpServer media{[](const FakeRequest &) { return FakeResponse::json(404, "{}"); }}; ///< no image loads
        PhoneScene scene{R"(
            property bool shown: false
            onShownChanged: Library.refresh()
            Loader { height: parent.height; active: window.shown; sourceComponent: Sidebar { height: window.height } }
        )", {1280, 700}};
        QHash<QString, QString> ids; ///< name -> id
        AlbumsController *controller = nullptr;

        AlbumSidebar()
        {
            auto *fetcher = qobject_cast<panbooru::backend::GelbooruFetcher *>(backend().backend->fetcher());
            fetcher->setTestResolver([](const QString &) { return QList<QHostAddress>(); });
            fetcher->setTestHostOverride("img4.gelbooru.com", QUrl(media.baseUrl()));
            for (int a = 0; a < 20; ++a) {
                const QString name = QString("Album %1").arg(a);
                ids[name] = svc::createAlbum(svc::be(scene.backend()), QJsonObject{{"name", name}})
                                .data.toObject().value("id").toString();
                if (!scene.backend().run(&panbooru::backend::AlbumService::pinAlbum, ids[name], true, -1, false).ok)
                    qFatal("pinAlbum failed");
            }
            scene.window()->setProperty("shown", true);
            controller = qmlEngine(scene.window())->singletonInstance<AlbumsController *>("Panbooru", "AlbumsController");
        }
        QQuickItem *list() const { return scene.item("albumList"); }
        /// The list scrolled down by seven rows.
        bool scrolled() const
        {
            if (!QTest::qWaitFor([&] { return list() && list()->property("count").toInt() == 20; }))
                return false;
            scene.window()->grabWindow();
            list()->setProperty("contentY", 245);
            scene.window()->grabWindow();
            return list()->property("contentY").toReal() == 245.0;
        }
        QQuickItem *rowAt(int index) const
        {
            QQuickItem *row = nullptr;
            QMetaObject::invokeMethod(list(), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, index));
            return row;
        }
        /// Where the album's row is in the list's visible part, or "out of sight".
        QString place(const QString &name) const
        {
            QString out = "out of sight";
            phone::walk(list(), [&](QQuickItem *item) {
                if (!QByteArray(item->metaObject()->className()).startsWith("AlbumRow")
                    || item->property("label").toString() != name)
                    return;
                const qreal y = item->mapToItem(list(), QPointF(0, 0)).y();
                if (y > -item->height() && y < list()->height())
                    out = QString::number(y);
            });
            return out;
        }
        /// What an import or a quick add does to the list: another album changes.
        bool changeAnother() const
        {
            QSignalSpy loaded(controller, &AlbumsController::albumsLoaded);
            if (!backend().run(&panbooru::backend::AlbumService::renameAlbum, ids["Album 19"], QString("Changed")).ok)
                return false;
            if (!QTest::qWaitFor([&] { return loaded.count() > 0; }))
                return false;
            PhoneScene::settle();
            scene.window()->grabWindow();
            return true;
        }
        TestBackend &backend() const { return const_cast<PhoneScene &>(scene).backend(); }
        /// The shown menu entry with this label.
        QQuickItem *entry(const QString &label) const
        {
            QQuickItem *hit = nullptr;
            QQuickItem *top = scene.window()->contentItem();
            phone::walk(top->parentItem() ? top->parentItem() : top, [&](QQuickItem *item) {
                if (item->objectName() == "menuLabel" && item->property("text").toString() == label)
                    hit = item;
            });
            return hit;
        }
    };

    /// The task popover's cards for one running search download, `written` of 1000 posts so far.
    struct Tasks {
        PhoneScene scene{R"(
            property var tasks: ({})
            property string calls: ""
            QtObject { id: sink; function downloadAction(id, action) { window.calls += action + " " + id + ";"; } }
            TaskList { width: 320; t: window.tasks; handler: sink }
        )", {1280, 800}};
        TaskLogic logic;

        void progress(int written, const QString &state = "running")
        {
            const QVariantMap download{{"id", "d1"}, {"name", "blue_sky"}, {"folderName", "blue_sky"},
                                       {"state", state}, {"phase", "walk"}, {"error", ""},
                                       {"written", written}, {"skipped", 0}, {"bytes", 2048 * written},
                                       {"total", 1000}};
            scene.window()->setProperty("tasks", logic.update(QVariantMap{
                {"jobs", QVariantList()}, {"transfer", QVariant()}, {"paused", false},
                {"imports", QVariantList()}, {"searchDownloads", QVariantList{download}}}));
            PhoneScene::settle();
            scene.window()->grabWindow();
        }
        /// The shown button with this text or label.
        QQuickItem *button(const QString &name) const
        {
            QQuickItem *hit = nullptr;
            phone::walk(scene.window()->contentItem(), [&](QQuickItem *item) {
                if (item->inherits("QQuickAbstractButton")
                    && (item->property("label").toString() == name || item->property("text").toString() == name))
                    hit = item;
            });
            return hit;
        }
        QString calls() const { return scene.window()->property("calls").toString(); }
    };

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        phone::isolateSettings(m_dir);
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

    void albumChangeKeepsTheListsPlace_data()
    {
        QTest::addColumn<bool>("add");
        QTest::newRow("another album changes") << false;
        QTest::newRow("a post is added to a visible album") << true;
    }

    // G151: the sidebar's album list stays where it was scrolled to when an album changes: a quick
    // add, a dropped post or an import.
    void albumChangeKeepsTheListsPlace()
    {
        QFETCH(bool, add);
        AlbumSidebar s;
        // The post's original stays queued: nothing is downloaded.
        QVERIFY(s.backend().run(&panbooru::backend::JobService::pauseAll).ok);
        const QString item = makeItem(s.backend(), "100", "a.jpg");
        QVERIFY(s.scrolled());
        QQuickItem *row = s.rowAt(9); // the third in sight
        QVERIFY(row);
        const QString name = row->property("label").toString();
        const QString before = s.place(name);
        QCOMPARE(before, QString("70"));
        if (add) {
            QSignalSpy loaded(s.controller, &AlbumsController::albumsLoaded);
            QVERIFY(svc::addAlbumItem(svc::be(s.backend()), s.ids[name], QJsonObject{{"itemId", item}}).ok);
            QTRY_VERIFY(loaded.count() > 0);
            PhoneScene::settle();
            s.scene.window()->grabWindow();
        } else {
            QVERIFY(s.changeAnother());
        }
        QCOMPARE(s.place(name), before);
    }

    // G151: and the row with the keyboard focus keeps it.
    void albumChangeKeepsTheFocusedRow()
    {
        AlbumSidebar s;
        QVERIFY(s.scrolled());
        QQuickItem *row = s.rowAt(9);
        QVERIFY(row);
        const QString name = row->property("label").toString();
        const auto focused = [&] {
            const QQuickItem *item = s.scene.window()->activeFocusItem();
            return item ? item->property("label").toString() : QString();
        };
        row->forceActiveFocus(Qt::TabFocusReason);
        QCOMPARE(focused(), name);
        QVERIFY(s.changeAnother());
        QCOMPARE(focused(), name);
    }

    // G151: a row outlives the changes, but a cover that failed to load is requested again with the
    // next one, as when the rows were rebuilt.
    void failedCoverLoadsAfterAChange()
    {
        AlbumSidebar s;
        QVERIFY(s.backend().run(&panbooru::backend::JobService::pauseAll).ok);
        QTRY_VERIFY(s.list() && s.rowAt(1));
        const QPointer<QQuickItem> row = s.rowAt(1);
        const QString item = makeItem(s.backend(), "100", "a.jpg");
        QVERIFY(svc::addAlbumItem(svc::be(s.backend()), s.ids[row->property("label").toString()],
                                  QJsonObject{{"itemId", item}}).ok);
        QTRY_VERIFY_WITH_TIMEOUT(row && row->property("coverFailed").toBool(), 10000);

        // The original arrives.
        const QString file = "originals/" + item + ".jpg";
        const QString root = s.backend().backend->paths().root;
        QVERIFY(QDir().mkpath(root + "/originals"));
        QImage image(200, 200, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(root + "/" + file));
        bool ok = false;
        s.backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            ok = panbooru::backend::OriginalStore::recordOriginal(db, item, "hash", file, "image/jpeg", 1);
        });
        QVERIFY(ok);
        QVERIFY(s.changeAnother());
        QCOMPARE(s.rowAt(1), row.data());
        QTRY_VERIFY(row->property("showsCover").toBool());
    }

    void coverRetriesOnlyAFailedLoad_data()
    {
        QTest::addColumn<bool>("blurred");
        QTest::newRow("sharp") << false;
        QTest::newRow("blurred") << true;
    }

    void coverRetriesOnlyAFailedLoad()
    {
        QFETCH(bool, blurred);
        const QString file = m_dir.filePath(blurred ? "late-blurred.png" : "late-sharp.png");
        auto *cover = make("import Panbooru\nAlbumCover { width: 25; height: 25; blurred: "
                           + QByteArray(blurred ? "true" : "false") + "; source: \""
                           + QUrl::fromLocalFile(file).toEncoded() + "\" }");
        auto *image = cover->findChild<QQuickItem *>(blurred ? "blurredCover" : "sharpCover");
        QVERIFY(image);
        const auto status = [image] { return image->property("status").toInt(); };
        QTRY_COMPARE(status(), 3); // Image.Error
        QImage png(50, 50, QImage::Format_RGB32);
        png.fill(Qt::red);
        QVERIFY(png.save(file));
        QVERIFY(QMetaObject::invokeMethod(cover, "retry"));
        QTRY_COMPARE(status(), 1); // Image.Ready
        QSignalSpy changes(image, SIGNAL(statusChanged()));
        QVERIFY(changes.isValid());
        QVERIFY(QMetaObject::invokeMethod(cover, "retry"));
        QCOMPARE(changes.count(), 0);
        QCOMPARE(status(), 1);
    }

    // G151: an album pinned while the list is at its top shows there.
    void newlyPinnedAlbumShowsAtTheTop()
    {
        AlbumSidebar s;
        QTRY_VERIFY(s.list() && s.list()->property("count").toInt() == 20);
        s.scene.window()->grabWindow();
        const QString id = svc::createAlbum(svc::be(s.backend()), QJsonObject{{"name", "New"}})
                               .data.toObject().value("id").toString();
        QVERIFY(s.backend().run(&panbooru::backend::AlbumService::pinAlbum, id, true, 0, false).ok);
        QTRY_COMPARE(s.list()->property("count").toInt(), 21);
        PhoneScene::settle();
        s.scene.window()->grabWindow();
        QCOMPARE(s.place("New"), QString("0"));
        QCOMPARE(s.place(s.rowAt(1)->property("label").toString()), QString("35"));
        // And its row follows a rename.
        QVERIFY(s.backend().run(&panbooru::backend::AlbumService::renameAlbum, id, QString("Renamed")).ok);
        QTRY_COMPARE(s.place("Renamed"), QString("0"));
    }

    void albumMenuActsAfterAChange_data()
    {
        QTest::addColumn<bool>("change");
        QTest::newRow("nothing changed") << false;
        QTest::newRow("another album changed") << true;
    }

    // G155: an open menu of a sidebar album still acts on that album when an album changed since.
    void albumMenuActsAfterAChange()
    {
        QFETCH(bool, change);
        AlbumSidebar s;
        QTRY_VERIFY(s.list() && s.list()->property("count").toInt() == 20);
        s.scene.window()->grabWindow();
        QQuickItem *row = s.rowAt(2);
        QVERIFY(row);
        const QString id = s.ids[row->property("label").toString()];
        const auto pinned = [&] {
            return s.backend().run(&panbooru::backend::AlbumService::getAlbum, id)
                .data.toObject().value("pinned").toBool();
        };
        QVERIFY(pinned());
        QTest::mouseClick(s.scene.window(), Qt::RightButton, {}, PhoneScene::center(row).toPoint());
        QTRY_VERIFY(s.entry("Unpin"));
        if (change)
            QVERIFY(s.changeAnother());
        PhoneScene::settle();
        QVERIFY(s.entry("Unpin"));
        QTest::mouseClick(s.scene.window(), Qt::LeftButton, {}, PhoneScene::center(s.entry("Unpin")).toPoint());
        QTRY_VERIFY(!s.entry("Unpin"));
        QTRY_VERIFY(!pinned());
    }

    void taskButtonClicksThroughProgress_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("call");
        QTest::newRow("pause") << "Pause" << "pause d1;";
        QTest::newRow("cancel") << "Cancel" << "cancel d1;";
    }

    // G153: progress that arrives while the mouse button is down does not swallow the click.
    void taskButtonClicksThroughProgress()
    {
        QFETCH(QString, name);
        QFETCH(QString, call);
        Tasks tasks;
        tasks.progress(100);
        QVERIFY(tasks.button(name));
        const QPoint at = PhoneScene::center(tasks.button(name)).toPoint();
        QTest::mouseClick(tasks.scene.window(), Qt::LeftButton, {}, at);
        QCOMPARE(tasks.calls(), call);
        QTest::mousePress(tasks.scene.window(), Qt::LeftButton, {}, at);
        tasks.progress(110);
        QVERIFY(tasks.button(name));
        QCOMPARE(PhoneScene::center(tasks.button(name)).toPoint(), at);
        QTest::mouseRelease(tasks.scene.window(), Qt::LeftButton, {}, at);
        QCOMPARE(tasks.calls(), call + call);
    }

    // G153: the x of a card is Cancel, then Dismiss once the task failed: a press on Cancel does not
    // dismiss a task that fails before the release.
    void cancelNeverBecomesDismiss()
    {
        Tasks tasks;
        tasks.progress(100);
        QVERIFY(tasks.button("Cancel"));
        const QPoint at = PhoneScene::center(tasks.button("Cancel")).toPoint();
        QTest::mousePress(tasks.scene.window(), Qt::LeftButton, {}, at);
        tasks.progress(110, "failed");
        QVERIFY(tasks.button("Dismiss"));
        QTest::mouseRelease(tasks.scene.window(), Qt::LeftButton, {}, at);
        QCOMPARE(tasks.calls(), QString());
    }

    // G164: the thumbnail of a blacklisted post whose original failed is drawn like its cover would be:
    // blurred, unless the collections mode is Show.
    void failedOriginalOfABlacklistedPostIsBlurred()
    {
        Tasks tasks;
        const auto job = [](const QString &id, bool blacklisted) {
            return QVariantMap{{"id", "j" + id}, {"state", "failed"}, {"progress", 0}, {"error", "x"},
                               {"itemId", "item" + id}, {"postId", id}, {"blacklisted", blacklisted}};
        };
        tasks.scene.window()->setProperty("tasks", tasks.logic.update(QVariantMap{
            {"jobs", QVariantList{job("1", true), job("2", false)}}, {"transfer", QVariant()},
            {"paused", false}, {"imports", QVariantList()}, {"searchDownloads", QVariantList()}}));
        PhoneScene::settle();
        // The item each shown thumbnail of this kind asks for.
        const auto drawn = [&](const char *name) {
            QStringList out;
            phone::walk(tasks.scene.window()->contentItem(), [&](QQuickItem *item) {
                if (item->objectName() == QLatin1String(name) && item->isVisible())
                    out << item->property("source").toString().section("originals/", 1).section('?', 0, 0);
            });
            return out;
        };
        auto *prefs = qmlEngine(tasks.scene.window())->singletonInstance<Prefs *>("Panbooru", "Prefs");
        QVERIFY(prefs);
        const auto restore = qScopeGuard([prefs] { prefs->setBlacklistCollectionsMode("blur"); });
        for (const char *mode : {"blur", "hide", "show"}) {
            prefs->setBlacklistCollectionsMode(mode);
            const bool show = mode == QLatin1String("show");
            QCOMPARE(drawn("blurredThumb"), show ? QStringList() : QStringList{"item1"});
            QCOMPARE(drawn("sharpThumb"), show ? (QStringList{"item1", "item2"}) : QStringList{"item2"});
        }
    }

    // G153: nor does it take the keyboard focus off the button.
    void taskButtonKeepsFocusThroughProgress()
    {
        Tasks tasks;
        tasks.progress(100);
        QVERIFY(tasks.button("Pause"));
        tasks.button("Pause")->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(tasks.button("Pause")->hasActiveFocus());
        const auto detail = [&] {
            QString text;
            phone::walk(tasks.scene.window()->contentItem(), [&](QQuickItem *item) {
                if (QByteArray(item->metaObject()->className()).startsWith("TaskCard"))
                    text = item->property("detail").toString();
            });
            return text;
        };
        const QString before = detail();
        QVERIFY(!before.isEmpty());
        tasks.progress(110);
        QVERIFY(tasks.button("Pause"));
        QVERIFY(tasks.button("Pause")->hasActiveFocus());
        QVERIFY(detail() != before); // the card still follows its task
    }
};

QTEST_MAIN(TstSidebarRows)
#include "tst_sidebarrows.moc"
