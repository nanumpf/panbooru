#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/originalstore.h"
#include "backend/posthashes.h"
#include "librarytestutil.h"

#include <QDir>
#include <QFile>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <functional>
#include <memory>
#include <tuple>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

namespace
{
/// A window with the library pages behind the Router, in a Loader like AppShell's.
class PagesScene
{
public:
    PagesScene(TestBackend &tb, const QString &page, const QString &albumId = {})
        : m_bridge(tb.backend.get()), m_context(tb.backend.get(), &m_bridge)
    {
        panbooru::app::AppContext::attach(&m_engine, &m_context);
        QQmlComponent component(&m_engine);
        component.setData(R"(
import QtQuick
import Panbooru
Window {
    id: window
    width: 1000; height: 700; visible: true
    property alias page: loader.item
    readonly property int toasts: Toasts.count
    property string undone: ""
    function go(page, id) { Router.go(page, id ? { id: id } : {}); }
    function undo() { Library.undoRemoval(ok => window.undone = ok ? "yes" : "no"); }
    function pin(id) { AlbumsController.pin(id, true, -1, false, () => {}); }
    function lookUp(keys) { Favorites.sync(keys); }
    function isFavorite(key) { return Favorites.isFavorite({ id: key }); }
    function toggleAll(keys) { Favorites.bulk(keys.map(key => ({ id: key })), () => {}); }
    function back() { return Router.back(); }
    function saveSearch(name) {
        // Dated: no preview is looked up for it.
        SavedSearchesController.createSaved({ name: name, type: "search", query: name,
                                              rating: [], media: [], sort: "Newest", postedFrom: "2024-01-01" }, () => {});
    }
    Loader {
        id: loader
        anchors.fill: parent
        sourceComponent: Router.page === "album" ? album : Router.page === "favorites" ? favorites
                       : Router.page === "albums" ? albums : Router.page === "saved" ? saved : null
        onLoaded: if (item && item.hasOwnProperty("params")) item.params = Qt.binding(() => Router.params)
    }
    Component { id: albums; AlbumsPage {} }
    Component { id: album; AlbumPage {} }
    Component { id: favorites; FavoritesPage {} }
    Component { id: saved; SavedPage {} }
}
)", QUrl::fromLocalFile(tb.dir.filePath("scene.qml")));
        m_root.reset(component.create());
        if (!m_root)
            qFatal("scene: %s", qPrintable(component.errorString()));
        if (!QTest::qWaitForWindowExposed(window()))
            qFatal("scene: the window is not shown");
        QMetaObject::invokeMethod(m_root.get(), "go", Q_ARG(QVariant, page), Q_ARG(QVariant, albumId));
    }

    QQuickWindow *window() const { return qobject_cast<QQuickWindow *>(m_root.get()); }
    QQuickItem *page() const { return m_root->property("page").value<QQuickItem *>(); }
    /// The page's CollectionView.
    QQuickItem *view() const
    {
        if (page())
            for (QQuickItem *c : page()->childItems())
                if (c->property("selectionKey").isValid())
                    return c;
        return nullptr;
    }
    QQuickItem *gallery() const
    {
        return view() ? view()->property("galleryItem").value<QQuickItem *>() : nullptr;
    }
    double galleryY() const { return gallery()->property("contentY").toDouble(); }
    /// The posts as the page has them (what the viewer steps through), named by their remote ids.
    QString posts() const
    {
        QStringList out;
        if (view())
            for (const QVariant &p : view()->property("posts").toList())
                out << p.toMap().value("remoteId").toString();
        return out.join(' ');
    }
    /// The posts as the grid shows them.
    QString tiles() const
    {
        QStringList out;
        auto *rows = gallery() ? gallery()->property("rows").value<QObject *>() : nullptr;
        for (int i = 0; rows && i < rows->property("postCount").toInt(); ++i) {
            QVariantMap post;
            QMetaObject::invokeMethod(rows, "postAt", Q_RETURN_ARG(QVariantMap, post), Q_ARG(int, i));
            out << post.value("remoteId").toString();
        }
        return out.join(' ');
    }
    QVariant call(const char *function, const QVariant &arg)
    {
        QVariant out;
        QMetaObject::invokeMethod(m_root.get(), function, Q_RETURN_ARG(QVariant, out), Q_ARG(QVariant, arg));
        return out;
    }
    void undo() { QMetaObject::invokeMethod(m_root.get(), "undo"); }
    QString undone() const { return m_root->property("undone").toString(); }
    int toasts() const { return m_root->property("toasts").toInt(); }

    /// The first shown item under the window for which `test` holds.
    QQuickItem *find(const std::function<bool(QQuickItem *)> &test) const
    {
        QQuickItem *top = window()->contentItem();
        while (top->parentItem())
            top = top->parentItem();
        return find(top, test);
    }
    void click(const QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
    {
        QTest::mouseClick(window(), button, {},
                          item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    }

private:
    static QQuickItem *find(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (!in->isVisible())
            return nullptr;
        if (test(in))
            return in;
        for (QQuickItem *child : in->childItems())
            if (QQuickItem *hit = find(child, test))
                return hit;
        return nullptr;
    }

    ApiBridge m_bridge;
    panbooru::app::AppContext m_context;
    QQmlEngine m_engine;
    std::unique_ptr<QObject> m_root;
};

/// The first column of the first row `sql` returns.
QVariant sqlValue(TestBackend &tb, const QString &sql)
{
    QVariant out;
    tb.backend->db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (q.exec(sql) && q.next())
            out = q.value(0);
    });
    return out;
}
} // namespace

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

    /// Favorite number `n` with a stored original, favorited and posted later than those before it.
    static QString storeFavorite(TestBackend &tb, int n, int score = 5)
    {
        const QString remoteId = QString::number(100 + n);
        const QString id = svc::addFavorite(svc::be(tb), QJsonObject{
            {"remoteId", remoteId}, {"tags", QJsonArray{"solo"}}, {"width", 800}, {"height", 600},
            {"rating", "general"}, {"score", score}, {"postedAt", 1.6e12 + n * 60000.0},
            {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + remoteId + ".jpg"}})
                               .data.toObject().value("itemId").toString();
        storeOriginal(tb, id);
        sqlValue(tb, QString("update favorites set favorited_at = %1 where item_id = '%2' returning 1")
                         .arg(1'700'000'000'000LL + n).arg(id));
        return id;
    }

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

    void undoRestoresTheWholeRemoval_data()
    {
        QTest::addColumn<bool>("album");
        QTest::addRow("favorites") << false;
        QTest::addRow("album") << true;
    }
    // G79: removing a selection is one action (Panbooru-UI-Decisions.md section 26): Undo brings
    // every post of it back, with its original.
    void undoRestoresTheWholeRemoval()
    {
        QFETCH(bool, album);
        TestBackend tb;
        QString albumId;
        if (album)
            albumId = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Album"}})
                          .data.toObject().value("id").toString();
        const QDir root(tb.backend->paths().root);
        QVERIFY(root.mkpath("originals"));
        QStringList files;
        for (int n = 0; n < 3; ++n) {
            const QString id = storeFavorite(tb, n);
            files << root.filePath("originals/" + id + ".jpg");
            QFile file(files.last());
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("x") == 1);
            if (album)
                QVERIFY(svc::addAlbumItem(svc::be(tb), albumId, QJsonObject{{"itemId", id}}).ok);
        }
        const auto kept = [&] {
            const int posts = sqlValue(tb, album ? "select count(*) from album_items"
                                                 : "select count(*) from favorites").toInt();
            const auto there = std::count_if(files.cbegin(), files.cend(),
                                             [](const QString &f) { return QFile::exists(f); });
            return QString("%1 posts, %2 originals").arg(posts).arg(there);
        };
        QCOMPARE(kept(), "3 posts, 3 originals");

        PagesScene scene(tb, album ? "album" : "favorites", albumId);
        QTRY_COMPARE(scene.tiles().split(' ', Qt::SkipEmptyParts).size(), 3);
        QVERIFY(QMetaObject::invokeMethod(scene.gallery(), "toggleSelectAll"));
        QVERIFY(QMetaObject::invokeMethod(scene.view(), "removeSelection"));
        QTRY_COMPARE(scene.posts(), "");
        QTRY_VERIFY(scene.toasts() > 0); // "Removed 3 images", Undo
        scene.undo();
        QTRY_COMPARE(scene.undone(), "yes");
        QCOMPARE(kept(), "3 posts, 3 originals");
    }

    // G79: so is unfavoriting a selection in Explore.
    void undoRestoresUnfavoritedSelection()
    {
        TestBackend tb;
        for (int n = 0; n < 3; ++n)
            storeFavorite(tb, n);
        const auto favorites = [&] { return sqlValue(tb, "select count(*) from favorites").toInt(); };
        PagesScene scene(tb, "");
        const QStringList keys{"100", "101", "102"};
        scene.call("lookUp", keys);
        QTRY_VERIFY(scene.call("isFavorite", "102").toBool());
        scene.call("toggleAll", keys);
        QTRY_COMPARE(favorites(), 0);
        QTRY_VERIFY(!scene.call("isFavorite", "100").toBool());
        QVERIFY(svc::undoRemoval(svc::be(tb), svc::currentRemoval(svc::be(tb))).ok);
        QCOMPARE(favorites(), 3);
    }

    // G80: an album's posts show whether they are favorites.
    void heartIsKnownInAnAlbum()
    {
        TestBackend tb;
        const QString albumId = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Album"}})
                                    .data.toObject().value("id").toString();
        QVERIFY(svc::addAlbumItem(svc::be(tb), albumId, QJsonObject{{"itemId", storeFavorite(tb, 0)}}).ok);
        PagesScene scene(tb, "album", albumId);
        QTRY_COMPARE(scene.tiles(), "100");
        QTRY_VERIFY(scene.call("isFavorite", "100").toBool());
    }

    void heartUnfavoritesOnTheFavoritesPage_data()
    {
        QTest::addColumn<bool>("selection");
        QTest::addColumn<int>("left");
        QTest::addRow("tile") << false << 1;
        QTest::addRow("selection") << true << 0;
    }
    // G80: on the Favorites page every heart is filled, so it removes, also right after the start.
    void heartUnfavoritesOnTheFavoritesPage()
    {
        QFETCH(bool, selection);
        QFETCH(int, left);
        TestBackend tb;
        storeFavorite(tb, 0);
        storeFavorite(tb, 1);
        PagesScene scene(tb, "favorites");
        QTRY_COMPARE(scene.tiles(), "101 100");
        // Time for a page that looks its posts up to know them. The hearts are filled either way.
        std::ignore = QTest::qWaitFor([&] {
            return scene.call("isFavorite", "100").toBool() && scene.call("isFavorite", "101").toBool();
        }, 1500);
        if (selection) {
            QVERIFY(QMetaObject::invokeMethod(scene.gallery(), "toggleSelectAll"));
            QVERIFY(QMetaObject::invokeMethod(scene.gallery(), "bulkFavorite"));
        } else {
            const QVariant post = scene.view()->property("posts").toList().at(1);
            QVERIFY(QMetaObject::invokeMethod(scene.gallery(), "toggleFavorite", Q_ARG(QVariant, post)));
        }
        QTRY_COMPARE(sqlValue(tb, "select count(*) from favorites").toInt(), left);
        QTRY_COMPARE(scene.tiles(), selection ? "" : "101");
    }

    // G80: a file favorited from one booru is a favorite on its posts of the other boorus too, also
    // on those that were already shown as not a favorite.
    void heartFillsOnTheSameFileOfAnotherBooru()
    {
        TestBackend tb;
        const QString md5(32, 'a');
        for (const QString &key : {QStringLiteral("5"), QStringLiteral("rule34.xxx:7")})
            tb.backend->postHashes().remember(key, md5);
        storeFavorite(tb, 9);
        PagesScene scene(tb, "");
        // One lookup for all three: with the answer for 109 the others have theirs.
        scene.call("lookUp", QStringList{"109", "5", "rule34.xxx:7"});
        QTRY_VERIFY(scene.call("isFavorite", "109").toBool());
        QVERIFY(!scene.call("isFavorite", "5").toBool());
        QVERIFY(!scene.call("isFavorite", "rule34.xxx:7").toBool());

        QVERIFY(!makeItem(tb, "5", md5 + ".jpg").isEmpty());
        QTRY_VERIFY(scene.call("isFavorite", "5").toBool());
        // The library counts the other post as this favorite.
        QCOMPARE(svc::lookupFavorites(svc::be(tb), {"rule34.xxx:7"})
                     .data.toObject().value("favorites").toArray().size(), 1);
        // The view of the other booru comes back.
        scene.call("lookUp", QStringList{"rule34.xxx:7"});
        QTRY_VERIFY(scene.call("isFavorite", "rule34.xxx:7").toBool());
    }

    // G81: another order (or search) shows its first posts, not the place where the post that was
    // first before went.
    void newOrderStartsAtTheTop()
    {
        TestBackend tb;
        for (int n = 0; n < 60; ++n)
            storeFavorite(tb, n);
        PagesScene scene(tb, "favorites");
        QTRY_VERIFY(scene.tiles().startsWith("159 158 "));
        scene.window()->grabWindow();
        QCOMPARE(scene.galleryY(), 0.0);
        QVERIFY(QMetaObject::invokeMethod(scene.view(), "search", Q_ARG(QVariant, ""),
                                          Q_ARG(QVariant, "Oldest"), Q_ARG(QVariant, QVariantList()),
                                          Q_ARG(QVariant, QVariantList())));
        QTRY_VERIFY(scene.tiles().startsWith("100 101 "));
        scene.window()->grabWindow();
        QCOMPARE(scene.galleryY(), 0.0);
        // Back stays with the post that was in view.
        QVERIFY(QMetaObject::invokeMethod(scene.window(), "back"));
        QTRY_VERIFY(scene.tiles().startsWith("159 158 "));
        scene.window()->grabWindow();
        QVERIFY(scene.galleryY() > 1000);
    }

    // G82: another order with the same first and last post is another list: the grid shows it, and a
    // click opens the post that was clicked.
    void newOrderWithTheSameEndsReachesTheGrid()
    {
        TestBackend tb;
        const int scores[] = {1, 3, 2, 4}; // in the order they were added
        for (int n = 0; n < 4; ++n)
            storeFavorite(tb, n, scores[n]);
        PagesScene scene(tb, "favorites");
        QTRY_COMPARE(scene.tiles(), "103 102 101 100");
        QVERIFY(QMetaObject::invokeMethod(scene.view(), "search", Q_ARG(QVariant, ""),
                                          Q_ARG(QVariant, "Highest score"), Q_ARG(QVariant, QVariantList()),
                                          Q_ARG(QVariant, QVariantList())));
        QTRY_COMPARE(scene.posts(), "103 101 102 100");
        scene.window()->grabWindow();
        const QString shown = scene.tiles();
        QVariant tile;
        const QString second = scene.gallery()->property("posts").toList().at(1).toMap().value("id").toString();
        QVERIFY(QMetaObject::invokeMethod(scene.gallery(), "tileItem", Q_RETURN_ARG(QVariant, tile),
                                          Q_ARG(QVariant, second)));
        QVERIFY(tile.value<QQuickItem *>());
        scene.click(tile.value<QQuickItem *>());
        QTRY_VERIFY(scene.view()->property("viewerIndex").toInt() >= 0);
        const QString opened = scene.posts().split(' ').at(scene.view()->property("viewerIndex").toInt());
        QCOMPARE(QString("grid %1, a click on 101 opens %2").arg(shown, opened),
                 "grid 103 101 102 100, a click on 101 opens 101");
    }

    // G83: Rename in an album's menu opens the name field every time, also after a cancelled rename.
    void renameAgainAfterCancelling()
    {
        TestBackend tb;
        QVERIFY(svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}}).ok);
        PagesScene scene(tb, "albums");
        const auto card = [&] {
            return scene.find([](QQuickItem *i) {
                return QByteArray(i->metaObject()->className()).startsWith("CollectionCard");
            });
        };
        const auto nameField = [&]() -> QQuickItem * {
            return scene.find([](QQuickItem *i) {
                return i->inherits("QQuickTextField") && i->property("text").toString() == "Cats";
            });
        };
        QTRY_VERIFY(card());
        const auto menuOpened = [&] {
            for (const QObject *o : scene.page()->findChildren<QObject *>())
                if (QByteArray(o->metaObject()->className()).startsWith("ContextMenu")
                    && o->property("opened").toBool())
                    return true;
            return false;
        };
        for (int round = 1; round <= 2; ++round) {
            scene.click(card(), Qt::RightButton);
            const auto rename = [&] {
                return scene.find([](QQuickItem *i) {
                    return i->objectName() == "menuLabel" && i->property("text").toString() == "Rename";
                });
            };
            QTRY_VERIFY(rename() && menuOpened());
            scene.click(rename());
            QTRY_VERIFY(!rename());
            QTRY_VERIFY2(nameField(), qPrintable(QString("no name field, round %1").arg(round)));
            QTRY_VERIFY(nameField()->hasActiveFocus());
            QTest::keyClick(scene.window(), Qt::Key_Escape);
            QTRY_VERIFY(!nameField());
        }
    }

    // G86: a new saved search leaves the Saved searches grid where it was scrolled to.
    void savedSearchChangeKeepsTheGridsPlace()
    {
        TestBackend tb;
        PagesScene scene(tb, "saved");
        for (int s = 0; s < 60; ++s)
            scene.call("saveSearch", QString("Search %1").arg(s));
        const auto grid = [&] {
            return scene.find([](QQuickItem *i) { return i->inherits("QQuickGridView"); });
        };
        QTRY_VERIFY(grid() && grid()->property("count").toInt() == 60);
        scene.window()->grabWindow();
        grid()->setProperty("contentY", 1500);
        scene.window()->grabWindow();
        QCOMPARE(grid()->property("contentY").toDouble(), 1500.0);
        scene.call("saveSearch", "One more");
        QTRY_COMPARE(grid()->property("count").toInt(), 61);
        scene.window()->grabWindow();
        QCOMPARE(grid()->property("contentY").toDouble(), 1500.0);
    }

    // G86: changing an album leaves the Albums grid where it was scrolled to.
    void albumChangeKeepsTheGridsPlace()
    {
        TestBackend tb;
        QStringList ids;
        for (int a = 0; a < 60; ++a)
            ids << svc::createAlbum(svc::be(tb), QJsonObject{{"name", QString("Album %1").arg(a)}})
                       .data.toObject().value("id").toString();
        PagesScene scene(tb, "albums");
        const auto grid = [&] {
            return scene.find([](QQuickItem *i) { return i->inherits("QQuickGridView"); });
        };
        QTRY_VERIFY(grid() && grid()->property("count").toInt() == 60);
        scene.window()->grabWindow();
        QVERIFY(grid()->property("contentHeight").toDouble() > 1500 + grid()->height());
        grid()->setProperty("contentY", 1500);
        scene.window()->grabWindow();
        QCOMPARE(grid()->property("contentY").toDouble(), 1500.0);
        scene.call("pin", ids[30]);
        const auto pinned = [&] {
            for (const QVariant &a : scene.page()->property("albums").toList())
                if (a.toMap().value("id").toString() == ids[30])
                    return a.toMap().value("pinned").toBool();
            return false;
        };
        QTRY_VERIFY(pinned());
        scene.window()->grabWindow();
        QCOMPARE(grid()->property("contentY").toDouble(), 1500.0);
    }
};

QTEST_MAIN(TstAlbumPage)
#include "tst_albumpage.moc"
