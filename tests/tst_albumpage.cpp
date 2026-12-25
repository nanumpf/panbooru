#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/originalstore.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
#include "librarytestutil.h"
#include "mediaimageprovider.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>

#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// Opening an album from the Albums page, through the real pages and Router in a Loader like
// AppShell's (offscreen).
class TstAlbumPage : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

    /// Records a ready original (no file): a grid leaves out posts that still download.
    static void storeOriginal(TestBackend &tb, const QString &item)
    {
        bool ok = false;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            ok = panbooru::backend::OriginalStore::recordOriginal(
                db, item, "hash-" + item, "originals/" + item + ".jpg", "image/jpeg", 1);
        });
        QVERIFY(ok);
    }

    /// What the viewer asks Gelbooru gets an empty answer from `server`; no other host is reached.
    static void stayOffline(TestBackend &tb, const FakeHttpServer &server)
    {
        auto *fetcher = qobject_cast<panbooru::backend::GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setTestResolver([](const QString &) { return QList<QHostAddress>(); });
        for (const char *host : {"gelbooru.com", "img4.gelbooru.com"})
            fetcher->setTestHostOverride(host, QUrl(server.baseUrl()));
    }

    /// The Favorites and album pages in a window, on their own library.
    struct Scene {
        FakeHttpServer server{[](const FakeRequest &) { return FakeResponse::json(200, "[]"); }};
        TestBackend tb;
        ApiBridge bridge{tb.backend.get()};
        panbooru::app::AppContext context{tb.backend.get(), &bridge};
        QQmlEngine engine;
        std::unique_ptr<QObject> root;

        Scene()
        {
            stayOffline(tb, server);
            panbooru::app::AppContext::attach(&engine, &context);
            engine.addImageProvider("api", new MediaImageProvider(tb.backend.get()));
            QQmlComponent component(&engine);
            component.setData(R"(
import QtQuick
import Panbooru
Window {
    width: 1000; height: 700; visible: true
    function go(page, id) { Router.go(page, id ? { id: id } : {}); }
    function sync(ids) { Favorites.sync(ids); }
    readonly property string removal: Library.removalId || ""
    Loader {
        objectName: "loader"
        anchors.fill: parent
        sourceComponent: Router.page === "album" ? album : Router.page === "favorites" ? favorites : null
        onLoaded: item.params = Qt.binding(() => Router.params)
    }
    Component { id: favorites; FavoritesPage {} }
    Component { id: album; AlbumPage {} }
}
)", QUrl::fromLocalFile(tb.dir.filePath("pages.qml")));
            root.reset(component.create());
            if (!root)
                qFatal("%s", qPrintable(component.errorString()));
            if (!QTest::qWaitForWindowExposed(window()))
                qFatal("the window is not shown");
        }
        QQuickWindow *window() const { return qobject_cast<QQuickWindow *>(root.get()); }
        void go(const char *page, const QString &id)
        {
            QMetaObject::invokeMethod(root.get(), "go", Q_ARG(QVariant, QString(page)),
                                      Q_ARG(QVariant, id));
        }
        QQuickItem *find(const std::function<bool(QQuickItem *)> &wanted) const
        {
            QList<QQuickItem *> items{window()->contentItem()};
            while (!items.isEmpty()) {
                QQuickItem *item = items.takeLast();
                if (wanted(item))
                    return item;
                items += item->childItems();
            }
            return nullptr;
        }
        QQuickItem *view() const
        {
            return find([](QQuickItem *i) { return i->property("viewerIndex").isValid(); });
        }
        /// Ids of the posts the page lists.
        QStringList posts() const
        {
            QStringList out;
            if (QQuickItem *v = view())
                for (const QVariant &post : v->property("posts").toList())
                    out << post.toMap().value("id").toString();
            return out;
        }
        QQuickItem *viewer() const
        {
            return find([](QQuickItem *i) {
                return QByteArray(i->metaObject()->className()).startsWith("Viewer_QMLTYPE");
            });
        }
        QString shownId() const
        {
            QQuickItem *v = viewer();
            return v ? v->property("current").toMap().value("id").toString() : QString();
        }
        /// Opens post `index` and waits until the viewer covers the page.
        void open(int index)
        {
            QMetaObject::invokeMethod(view(), "openViewer", Q_ARG(QVariant, index));
            QTRY_VERIFY(viewer() && viewer()->property("coversGallery").toBool());
        }
    };

private slots:
    void initTestCase()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void openFromAlbumsPage()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        QStringList ids;
        for (int a = 0; a < 2; ++a) {
            const QString album = await([&](auto cb) {
                                      albums.createAlbum(QString("Album %1").arg(a), cb);
                                  }).data.toObject().value("id").toString();
            for (int i = 0; i <= a; ++i) {
                const QString item = makeItem(tb, QString::number(100 + a * 10 + i),
                                              QString("%1%2.jpg").arg(a).arg(i));
                storeOriginal(tb, item);
                QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);
            }
            ids << album;
        }

        ApiBridge bridge(tb.backend.get());
        panbooru::app::AppContext context(tb.backend.get(), &bridge);
        QQmlEngine engine;
        panbooru::app::AppContext::attach(&engine, &context);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import Panbooru
Window {
    width: 1000; height: 700; visible: true
    property alias page: loader.item
    function go(page, id) { Router.go(page, id ? { id: id } : {}); }
    Loader {
        id: loader
        objectName: "loader"
        anchors.fill: parent
        sourceComponent: Router.page === "album" ? album : albums
        onLoaded: if (item && item.hasOwnProperty("params")) item.params = Qt.binding(() => Router.params)
    }
    Component { id: albums; AlbumsPage {} }
    Component { id: album; AlbumPage {} }
}
)", QUrl::fromLocalFile(m_settingsDir.filePath("test.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *loader = root->findChild<QQuickItem *>("loader");
        const auto page = [&] { return loader->property("item").value<QQuickItem *>(); };
        const auto view = [&]() -> QQuickItem * {
            for (QQuickItem *c : page()->childItems())
                if (c->property("selectionKey").isValid())
                    return c;
            return nullptr;
        };
        const auto go = [&](const char *to, const QString &id) {
            return QMetaObject::invokeMethod(root.get(), "go", Q_ARG(QVariant, QString(to)),
                                             Q_ARG(QVariant, id));
        };
        const auto shown = [&](int a) {
            QTRY_VERIFY(view());
            QTRY_COMPARE(view()->property("heading").toString(), QString("Album %1").arg(a));
            // What the grid holds, not only what the view loaded.
            const auto gridPosts = [&] {
                auto *gallery = view()->property("galleryItem").value<QQuickItem *>();
                return gallery->property("rows").value<QObject *>()->property("postCount").toInt();
            };
            QTRY_COMPARE(gridPosts(), a + 1);
        };
        for (int a = 0; a < 2; ++a) {
            QVERIFY(go("albums", {}));
            QTRY_COMPARE(page()->property("albums").toList().size(), 2);
            QVERIFY(QMetaObject::invokeMethod(page(), "open", Q_ARG(QVariant, ids[a])));
            shown(a);
            if (QTest::currentTestFailed())
                return;
        }
        // From one album straight to another: the same page stays loaded.
        QVERIFY(go("album", ids[0]));
        shown(0);
    }

    // G70: the heart in the Favorites viewer takes the open post out of the list. Whether the
    // viewer stays on it or moves on, the arrow keys go on to a post that is still a favorite.
    void unfavoritingTheOpenPostLeavesTheKeysWorking()
    {
        Scene scene;
        QStringList remote;
        for (int i = 0; i < 4; ++i) {
            remote << QString::number(300 + i);
            storeOriginal(scene.tb, makeItem(scene.tb, remote.last(), QString("fav%1.jpg").arg(i)));
        }
        scene.go("favorites", {});
        QTRY_COMPARE(scene.posts().size(), 4);
        // What Explore does with the posts it shows: their hearts are known.
        QMetaObject::invokeMethod(scene.root.get(), "sync", Q_ARG(QVariant, remote));
        scene.open(1);
        const auto favorite = [&] {
            QVariant on;
            QMetaObject::invokeMethod(scene.viewer(), "isFavorite", Q_RETURN_ARG(QVariant, on));
            return on.toBool();
        };
        QTRY_VERIFY(favorite());
        const QString removed = scene.shownId();
        QTest::keyClick(scene.window(), Qt::Key_W);
        QTRY_COMPARE(scene.posts().size(), 3);
        QVERIFY(!scene.posts().contains(removed));
        QTest::qWait(50); // what follows the removal
        QVERIFY(scene.viewer());
        QTest::keyClick(scene.window(), Qt::Key_Right);
        QTRY_VERIFY2_WITH_TIMEOUT(scene.posts().contains(scene.shownId()),
                                  "still on the removed post", 2000);
    }

    // G70: the last post's heart leads to the one before it, and the only post's back to the empty
    // page (UI Decisions, section 26).
    void unfavoritingDownToNone()
    {
        Scene scene;
        const QStringList remote{"300", "301"};
        for (const QString &id : remote)
            storeOriginal(scene.tb, makeItem(scene.tb, id, "fav" + id + ".jpg"));
        scene.go("favorites", {});
        QTRY_COMPARE(scene.posts().size(), 2);
        QMetaObject::invokeMethod(scene.root.get(), "sync", Q_ARG(QVariant, remote));
        const auto favorite = [&] {
            QVariant on;
            QMetaObject::invokeMethod(scene.viewer(), "isFavorite", Q_RETURN_ARG(QVariant, on));
            return on.toBool();
        };
        scene.open(1);
        const QString first = scene.posts().first();
        QTRY_VERIFY(favorite());
        QTest::keyClick(scene.window(), Qt::Key_W);
        QTRY_COMPARE(scene.posts(), QStringList{first});
        QTRY_COMPARE(scene.shownId(), first);
        QCOMPARE(scene.view()->property("viewerIndex").toInt(), 0);
        QTRY_VERIFY(favorite());
        QTest::keyClick(scene.window(), Qt::Key_W);
        QTRY_VERIFY(scene.posts().isEmpty());
        QTRY_VERIFY(!scene.viewer());
        QCOMPARE(scene.view()->property("viewerIndex").toInt(), -1);
    }

    // G70: the album picker takes the open post out of the album it is viewed in. The viewer stays
    // on that post while the picker is open, so another album gets the post on screen, and goes on
    // once the picker closes.
    void pickerKeepsItsPostOnScreen_data()
    {
        QTest::addColumn<int>("count");
        QTest::addColumn<int>("opened");
        QTest::newRow("in the middle") << 3 << 1;
        QTest::newRow("the last") << 3 << 2;
        QTest::newRow("the only one") << 1 << 0;
    }
    void pickerKeepsItsPostOnScreen()
    {
        QFETCH(int, count);
        QFETCH(int, opened);
        QTest::failOnWarning(QRegularExpression("TypeError|callback error|Binding loop"));
        Scene scene;
        AlbumsController albums(scene.tb.backend.get());
        const auto create = [&](const QString &name) {
            return await([&](auto cb) { albums.createAlbum(name, cb); })
                .data.toObject().value("id").toString();
        };
        const QString here = create("Here"), other = create("Other");
        for (int i = 0; i < count; ++i) {
            const QString item = makeItem(scene.tb, QString::number(500 + i), QString("p%1.jpg").arg(i));
            storeOriginal(scene.tb, item);
            QVERIFY(await([&](auto cb) { albums.addPost(here, {{"itemId", item}}, cb); }).ok);
        }
        scene.go("album", here);
        QTRY_COMPARE(scene.posts().size(), count);
        scene.open(opened);
        const QStringList before = scene.posts();
        const QString post = scene.shownId();
        QCOMPARE(post, before.at(opened));
        QMetaObject::invokeMethod(scene.viewer(), "openPicker");
        const QPointer<QObject> picker = scene.viewer()->property("_pickerObj").value<QObject *>();
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("opened").toBool() && picker->property("loaded").toBool());
        const auto toggle = [&](const QString &album) {
            QMetaObject::invokeMethod(picker, "toggleAlbum", Q_ARG(QVariant, album));
            QTRY_VERIFY(!picker->property("busy").toBool()
                        && picker->property("pending").toMap().isEmpty());
        };
        const auto stays = [&] {
            QTest::qWait(50); // what follows the change
            return scene.viewer() && scene.shownId() == post && picker->property("opened").toBool()
                && scene.viewer()->property("albumOpen").toBool();
        };
        toggle(here);
        QTRY_COMPARE(scene.posts().size(), count - 1);
        QVERIFY(stays());
        int place = qMin(opened, count - 2);
        if (opened == 1) { // back in (as the newest, elsewhere in the list), and out again
            toggle(here);
            QTRY_COMPARE(scene.posts().size(), count);
            QVERIFY(stays());
            place = qMin(int(scene.posts().indexOf(post)), count - 2);
            toggle(here);
            QTRY_COMPARE(scene.posts().size(), count - 1);
        }
        toggle(other);
        QVERIFY(stays());
        const QStringList left = scene.posts();
        QTest::keyClick(scene.window(), Qt::Key_Escape);
        QTRY_VERIFY(!picker || !picker->property("visible").toBool());
        if (left.isEmpty()) {
            QTRY_VERIFY(!scene.viewer());
        } else {
            QTRY_COMPARE(scene.shownId(), left.at(place));
            QVERIFY(!scene.viewer()->property("albumOpen").toBool());
        }
        scene.go("album", other);
        QTRY_COMPARE(scene.posts(), QStringList{post});
    }

    // G71: taking the last post out of its album from the viewer leads back to the empty album, and
    // an undo restores the post there without opening it (UI Decisions, section 26).
    void undoAfterTheLastPostStaysInTheGallery()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|callback error"));
        Scene scene;
        AlbumsController albums(scene.tb.backend.get());
        const QString album = await([&](auto cb) { albums.createAlbum("Single", cb); })
                                  .data.toObject().value("id").toString();
        const QString item = makeItem(scene.tb, "400", "single.jpg");
        storeOriginal(scene.tb, item);
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);
        scene.go("album", album);
        QTRY_COMPARE(scene.posts().size(), 1);
        scene.open(0);
        QTest::keyClick(scene.window(), Qt::Key_Backspace, Qt::ControlModifier);
        QTRY_COMPARE(scene.posts().size(), 0);
        QTRY_VERIFY(!scene.viewer());
        // The undo is offered (Cmd/Ctrl+Z and the message).
        QTRY_VERIFY(!scene.root->property("removal").toString().isEmpty());
        const QString removal = svc::currentRemoval(*scene.tb.backend);
        QVERIFY(!removal.isEmpty());
        QVERIFY(svc::undoRemoval(*scene.tb.backend, removal).ok);
        QTRY_COMPARE(scene.posts().size(), 1);
        QVERIFY2(!scene.viewer(), "the undo opened the viewer");
    }
};

QTEST_MAIN(TstAlbumPage)
#include "tst_albumpage.moc"
