#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/originalstore.h"
#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "librarytestutil.h"
#include "phonescene.h"

#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSqlQuery>
#include <QTemporaryDir>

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

    // G100: a chosen cover image stays on the cover after its post was removed and its original
    // deleted: its small preview is kept for that (Panbooru-UI-Decisions, albums).
    void coverOutlivesItsPost()
    {
        PhoneScene scene(R"(
            property bool shown: false
            Loader { anchors.fill: parent; active: window.shown; sourceComponent: AlbumsPage {} }
        )", {1280, 800});
        TestBackend &tb = scene.backend();
        const QString root = tb.backend->paths().root;
        QVERIFY(QDir().mkpath(root + "/originals"));
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QStringList items;
        for (int i = 0; i < 2; ++i) {
            items << makeItem(tb, QString::number(100 + i), QString("%1.jpg").arg(i));
            QImage image(200, 200, QImage::Format_RGB32);
            image.fill(i ? Qt::blue : Qt::red);
            QVERIFY(image.save(root + "/originals/" + items[i] + ".jpg"));
            storeOriginal(tb, items[i]);
            QVERIFY(svc::addAlbumItem(svc::be(tb), album, QJsonObject{{"itemId", items[i]}}).ok);
        }
        const QJsonValue none(QJsonValue::Null);
        QVERIFY(svc::albumCover(svc::be(tb), album,
                                QJsonObject{{"slots", QJsonArray{items[0], items[1], none, none}}}).ok);
        QTRY_VERIFY(tb.svc<panbooru::backend::AlbumService>()->covers().idle());

        // How many images the album's cover draws.
        const auto drawn = [&] {
            int images = 0;
            phone::walk(scene.window()->contentItem(), [&](QQuickItem *item) {
                if (QByteArray(item->metaObject()->className()).startsWith("SquircleImage")
                    && item->property("ready").toBool())
                    ++images;
            });
            return images;
        };
        scene.window()->setProperty("shown", true);
        QTRY_COMPARE(drawn(), 2);
        scene.window()->setProperty("shown", false);

        // The post leaves the library, and its 60 seconds are over.
        AlbumsController albums(tb.backend.get());
        QVERIFY(tb.run(&panbooru::backend::library::ItemService::removeFavorite, items[0]).ok);
        QVERIFY(await([&](auto cb) { albums.removeItem(album, items[0], cb); }).ok);
        const auto sql = [&](const char *statement) {
            int out = -1;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                if (q.exec(QLatin1String(statement)) && q.next())
                    out = q.value(0).toInt();
            });
            return out;
        };
        sql("update removal_actions set expires_at = 1");
        QVERIFY(tb.run(&panbooru::backend::library::ItemService::currentRemoval).ok);
        QCOMPARE(sql("select count(*) from saved_items"), 1);

        scene.window()->setProperty("shown", true);
        QTRY_VERIFY(drawn() >= 1);
        QTRY_COMPARE(drawn(), 2);
    }

    // G101: with posts selected, the favorite key acts on the selection
    // (docs/features/drag-and-hover-actions.md). The selection's own Escape layer does not block it.
    void favoriteKeyActsOnTheSelection()
    {
        PhoneScene scene(R"(
            readonly property bool selecting: page.children[0].selecting
            function open(album) { Router.go("album", { id: album }); }
            AlbumPage { id: page; anchors.fill: parent; params: Router.params }
        )", {1280, 800});
        TestBackend &tb = scene.backend();
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QStringList items;
        for (int i = 0; i < 3; ++i) {
            items << makeItem(tb, QString::number(100 + i), QString("%1.jpg").arg(i));
            storeOriginal(tb, items[i]);
            QVERIFY(svc::addAlbumItem(svc::be(tb), album, QJsonObject{{"itemId", items[i]}}).ok);
            QVERIFY(tb.run(&panbooru::backend::library::ItemService::removeFavorite, items[i]).ok);
        }
        const auto favorites = [&] {
            QStringList out;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q("select item_id from favorites", db);
                while (q.next())
                    out << q.value(0).toString();
            });
            out.sort();
            return out;
        };
        QCOMPARE(favorites(), QStringList());
        const auto tile = [&](const QString &id) {
            QQuickItem *hit = nullptr;
            phone::walk(scene.window()->contentItem(), [&](QQuickItem *item) {
                if (item->property("albumAnchor").isValid()
                    && item->property("post").toMap().value("id").toString() == id)
                    hit = item;
            });
            return hit;
        };
        QVERIFY(QMetaObject::invokeMethod(scene.window(), "open", Q_ARG(QVariant, album)));
        QTRY_VERIFY(tile(items[0]) && tile(items[1]) && tile(items[2]));
        scene.settle();
        for (int i : {0, 1}) {
            const QPoint at = PhoneScene::center(tile(items[i])).toPoint();
            QTest::mouseMove(scene.window(), at - QPoint(12, 12));
            QTest::mouseMove(scene.window(), at);
            QTRY_VERIFY(tile(items[i])->property("hovered").toBool());
            QTest::mouseClick(scene.window(), Qt::LeftButton, Qt::ControlModifier, at);
            QTRY_VERIFY(tile(items[i])->property("selected").toBool());
        }
        QTRY_VERIFY(scene.window()->property("selecting").toBool());
        QTest::keyClick(scene.window(), Qt::Key_W);
        QStringList both = items.first(2);
        both.sort();
        QTRY_COMPARE(favorites(), both);
    }

    // G105: a rating filter that matches nothing says so; nothing is downloading.
    void filterWithoutMatchesPromisesNoDownload()
    {
        PhoneScene scene(R"(
            function open(rating) { Router.go("favorites", { search: { rating: rating } }); }
            readonly property var gallery: page.children[0].galleryItem
            FavoritesPage { id: page; anchors.fill: parent; params: Router.params }
        )", {1280, 800});
        storeOriginal(scene.backend(), makeItem(scene.backend(), "100", "a.jpg")); // General
        const auto gallery = [&] { return scene.window()->property("gallery").value<QQuickItem *>(); };
        const auto shown = [&] { return gallery()->property("posts").toList().size(); };
        const auto open = [&](const QStringList &rating) {
            return QMetaObject::invokeMethod(scene.window(), "open", Q_ARG(QVariant, rating));
        };
        QVERIFY(open({"General"}));
        QTRY_COMPARE(shown(), 1);
        QVERIFY(open({"Explicit"}));
        QTRY_COMPARE(shown(), 0);
        QTRY_VERIFY(!gallery()->property("emptyText").toString().isEmpty());
        const QString text = gallery()->property("emptyText").toString();
        QVERIFY2(!text.contains("download"), qPrintable(text));
    }
};

QTEST_MAIN(TstAlbumPage)
#include "tst_albumpage.moc"
