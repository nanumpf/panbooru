#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "backend/library/itemstore.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/posthashes.h"
#include "fakehttpserver.h"
#include "librarytestutil.h"
#include "mediaimageprovider.h"
#include "phonescene.h"
#include "prefs.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QSqlError>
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
    readonly property string removal: Library.removalId
    readonly property int running: (Library.tasks.imports || []).length
    readonly property int finished: Library.finishedImports.length
    readonly property string taskTone: Library.taskTone
    function follow(on) { if (on) Library.start(); else Library.stop(); }
    function go(page, id) { Router.go(page, id ? { id: id } : {}); }
    function undo() { Library.undoRemoval(ok => window.undone = ok ? "yes" : "no"); }
    readonly property string toast: Toasts.count > 0 ? Toasts.floating.get(Toasts.floating.count - 1).message : ""
    function pressToast(id) { Toasts.runAction(id); }
    function pin(id) { AlbumsController.pin(id, true, -1, false, () => {}); }
    function lookUp(keys) { Favorites.sync(keys); }
    function isFavorite(key) { return Favorites.isFavorite({ id: key }); }
    function toggleAll(keys) { Favorites.bulk(keys.map(key => ({ id: key })), () => {}); }
    function back() { return Router.back(); }
    readonly property string route: Router.page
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
    /// The message of the newest toast.
    QString toast() const { return m_root->property("toast").toString(); }
    QString route() const { return m_root->property("route").toString(); }
    QString removal() const { return m_root->property("removal").toString(); }
    /// The background tasks as the task bar has them.
    QString tasks() const
    {
        return QString("%1 running, %2 finished, %3")
            .arg(m_root->property("running").toInt())
            .arg(m_root->property("finished").toInt())
            .arg(m_root->property("taskTone").toString());
    }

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
    readonly property string workspace: Workspace.phase === "ready" ? Workspace.currentId : ""
    readonly property bool safe: Workspace.safeMode
    function createWorkspace(name, safe) { Workspace.createWorkspace(name, safe); }
    function openWorkspace(id) { Workspace.openWorkspace(id); }
    function reopen(id) { Workspace.closeTemporaryAlbum(id); Shell.reopenClosed(); }
    readonly property string route: Router.page + " " + (Router.params.id || "")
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
        /// The label of the viewer's album button (its tooltip and accessible name).
        QString albumButton() const
        {
            const QQuickItem *button = find([](QQuickItem *i) {
                return i->property("iconName").toString() == "book-image" && i->property("tint").isValid();
            });
            return button ? button->property("label").toString() : QString();
        }
        /// Creates a workspace and waits until it is open; returns its id.
        QString createWorkspace(const QString &name, bool safe)
        {
            const QString before = root->property("workspace").toString();
            QMetaObject::invokeMethod(root.get(), "createWorkspace", Q_ARG(QVariant, name),
                                      Q_ARG(QVariant, safe));
            const auto id = [&] { return root->property("workspace").toString(); };
            if (!QTest::qWaitFor([&] { return !id().isEmpty() && id() != before; }))
                qFatal("no workspace");
            return id();
        }
        /// Opens post `index` and waits until the viewer covers the page.
        void open(int index)
        {
            QMetaObject::invokeMethod(view(), "openViewer", Q_ARG(QVariant, index));
            QTRY_VERIFY(viewer() && viewer()->property("coversGallery").toBool());
        }
    };

    /// Favorite number `n` with a stored original, favorited and posted later than those before it.
    static QString storeFavorite(TestBackend &tb, int n, int score = 5, const QString &tag = "solo")
    {
        const QString remoteId = QString::number(100 + n);
        const QString id = svc::addFavorite(svc::be(tb), QJsonObject{
            {"remoteId", remoteId}, {"tags", QJsonArray{tag}}, {"width", 800}, {"height", 600},
            {"rating", "general"}, {"score", score}, {"postedAt", 1.6e12 + n * 60000.0},
            {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + remoteId + ".jpg"}})
                               .data.toObject().value("itemId").toString();
        storeOriginal(tb, id);
        sqlValue(tb, QString("update favorites set favorited_at = %1 where item_id = '%2' returning 1")
                         .arg(1'700'000'000'000LL + n).arg(id));
        return id;
    }

    /// In a normal workspace, arms "Private" (not shown in safe mode) for quick add from the viewer
    /// in Favorites. Returns that workspace.
    static QString armHiddenAlbum(Scene &scene)
    {
        storeFavorite(scene.tb, 0);
        const QString workspace = scene.createWorkspace("Normal", false);
        AlbumsController albums(scene.tb.backend.get());
        const QString album = await([&](auto cb) { albums.createAlbum("Private", cb); })
                                  .data.toObject().value("id").toString();
        scene.go("favorites", {});
        if (!QTest::qWaitFor([&] { return scene.posts().size() == 1; }))
            qFatal("no favorite");
        scene.open(0);
        QMetaObject::invokeMethod(scene.viewer(), "openPicker");
        const QPointer<QObject> picker = scene.viewer()->property("_pickerObj").value<QObject *>();
        if (!picker || !QTest::qWaitFor([&] { return picker->property("loaded").toBool(); }))
            qFatal("no album picker");
        QMetaObject::invokeMethod(picker, "armTarget",
                                  Q_ARG(QVariant, (QVariantMap{{"id", album}, {"name", "Private"}})));
        if (!QTest::qWaitFor([&] { return !picker->property("busy").toBool(); }))
            qFatal("the album picker is busy");
        QMetaObject::invokeMethod(scene.viewer(), "closePicker");
        if (!QTest::qWaitFor([&] { return scene.viewer()->hasActiveFocus(); }))
            qFatal("the viewer did not get the keys back");
        return workspace;
    }
    /// Opens the post in Favorites unless the viewer still shows it.
    static void openFavorite(Scene &scene)
    {
        QTRY_COMPARE(scene.posts().size(), 1);
        if (!scene.viewer())
            scene.open(0);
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

    // G167: opening an album from the Albums page only reads it. That its row in the sidebar can't
    // be stored does not keep it closed.
    void albumOpensWhenItsSidebarRowCannotBeStored_data()
    {
        QTest::addColumn<bool>("backup");
        QTest::addRow("full disk") << false;
        QTest::addRow("backup") << true; // writes are refused while it runs
    }
    void albumOpensWhenItsSidebarRowCannotBeStored()
    {
        QFETCH(bool, backup);
        TestBackend tb;
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QVERIFY(svc::addAlbumItem(svc::be(tb), album, QJsonObject{{"itemId", storeFavorite(tb, 0)}}).ok);
        if (backup)
            tb.backend->setMaintenance(true);
        else
            tb.backend->db().runBlocking([](QSqlDatabase &db) {
                QSqlQuery q(db);
                QVERIFY(q.exec("create trigger disk_full before update of temporary_open on albums "
                               "begin select raise(abort, 'database or disk is full'); end"));
            });
        PagesScene scene(tb, "albums");
        QTRY_VERIFY(scene.page() && scene.page()->property("albums").toList().size() == 1);
        QVERIFY(QMetaObject::invokeMethod(scene.page(), "clickCard", Q_ARG(QVariant, album),
                                          Q_ARG(QVariant, 0)));
        QTRY_VERIFY(scene.route() == "album" || scene.toasts() > 0);
        QVERIFY2(scene.route() == "album", qPrintable("still on " + scene.route() + ": " + scene.toast()));
        QTRY_COMPARE(scene.tiles(), "100");
        tb.backend->setMaintenance(false);
    }

    // G167: nor does Cmd+Shift+T leave a closed album closed for that, unless it was deleted.
    void closedAlbumReopensWithoutItsSidebarRow()
    {
        Scene scene;
        scene.createWorkspace("Main", false);
        const QString album = svc::createAlbum(svc::be(scene.tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        const auto reopen = [&](const QString &id) {
            scene.go("favorites", {});
            QMetaObject::invokeMethod(scene.root.get(), "reopen", Q_ARG(QVariant, id));
        };
        const auto route = [&] { return scene.root->property("route").toString(); };
        scene.tb.backend->setMaintenance(true);
        reopen(album);
        QTRY_COMPARE(route(), "album " + album);
        scene.tb.backend->setMaintenance(false);
        reopen("deleted");
        QTRY_COMPARE(route(), "favorites ");
        QTest::qWait(200);
        QCOMPARE(route(), "favorites ");
    }

    // G167: an album that is gone is not opened.
    void deletedAlbumDoesNotOpen()
    {
        TestBackend tb;
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        PagesScene scene(tb, "albums");
        QTRY_VERIFY(scene.page() && scene.page()->property("albums").toList().size() == 1);
        tb.backend->db().runBlocking([](QSqlDatabase &db) { // the page does not hear of it
            QSqlQuery q(db);
            QVERIFY(q.exec("delete from albums"));
        });
        QVERIFY(QMetaObject::invokeMethod(scene.page(), "clickCard", Q_ARG(QVariant, album),
                                          Q_ARG(QVariant, 0)));
        QTRY_COMPARE(scene.toast(), "Album could not be opened");
        QCOMPARE(scene.route(), "albums");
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
        // Nor when the post that is still on its way is one the filter hides.
        makeItem(scene.backend(), "101", "b.jpg");
        QTRY_COMPARE(sqlValue(scene.backend(), "select count(*) from favorites").toInt(), 2);
        QTest::qWait(100);
        QCOMPARE(gallery()->property("emptyText").toString(), text);
    }

    // G105: a post the filter shows and that still downloads is announced.
    void filterAnnouncesTheDownloadItShows()
    {
        Scene scene;
        makeItem(scene.tb, "100", "a.jpg"); // General, queued
        scene.go("favorites", {});
        const auto text = [&] {
            QQuickItem *view = scene.view();
            return view ? view->property("emptyText").toString() : QString();
        };
        QTRY_VERIFY(text().contains("download"));
        scene.view()->setProperty("ratingFilter", QStringList{"General"});
        QTRY_VERIFY(text().contains("download"));
        scene.view()->setProperty("ratingFilter", QStringList{"Explicit"});
        QTRY_VERIFY(!text().isEmpty() && !text().contains("download"));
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

    // G104: the open post's heart leads past blurred posts, and out of the viewer when only those
    // are left.
    void unfavoritingSkipsBlurredPosts_data()
    {
        QTest::addColumn<QString>("posts"); // as listed; upper case: blacklisted
        QTest::addColumn<int>("opened");
        QTest::addColumn<int>("next");
        QTest::newRow("the next is blurred") << "abCd" << 1 << 3;
        QTest::newRow("the last, after a blurred one") << "abCd" << 3 << 1;
        QTest::newRow("only blurred ones after it") << "abCD" << 1 << 0;
        QTest::newRow("only blurred ones left") << "aBC" << 0 << -1;
    }
    void unfavoritingSkipsBlurredPosts()
    {
        QFETCH(QString, posts);
        QFETCH(int, opened);
        QFETCH(int, next);
        QTest::failOnWarning(QRegularExpression("TypeError|callback error|Binding loop"));
        Scene scene;
        QStringList remote, ids;
        for (int i = 0; i < posts.size(); ++i) {
            remote << QString::number(400 + i);
            ids << svc::addFavorite(svc::be(scene.tb), QJsonObject{
                {"remoteId", remote.last()}, {"tags", QJsonArray{posts[i].isUpper() ? "gore" : "solo"}},
                {"width", 800}, {"height", 600}, {"rating", "general"},
                {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + remote.last() + ".jpg"}})
                       .data.toObject().value("itemId").toString();
            storeOriginal(scene.tb, ids.last());
            sqlValue(scene.tb, QString("update favorites set favorited_at = %1 where item_id = '%2' returning 1")
                                   .arg(1'700'000'000'000LL - i).arg(ids.last()));
        }
        scene.tb.backend->setBlacklist("ws", panbooru::core::BlacklistList{{"gore"}, {}});
        scene.go("favorites", {});
        QTRY_COMPARE(scene.posts(), ids);
        QMetaObject::invokeMethod(scene.root.get(), "sync", Q_ARG(QVariant, remote));
        scene.open(opened);
        QCOMPARE(scene.shownId(), ids[opened]);
        const auto favorite = [&] {
            QVariant on;
            QMetaObject::invokeMethod(scene.viewer(), "isFavorite", Q_RETURN_ARG(QVariant, on));
            return on.toBool();
        };
        QTRY_VERIFY(favorite());
        QTest::keyClick(scene.window(), Qt::Key_W);
        QTRY_COMPARE(scene.posts().size(), posts.size() - 1);
        if (next < 0) {
            QTRY_VERIFY(!scene.viewer());
            return;
        }
        QTRY_COMPARE(scene.shownId(), ids[next]);
        QTest::qWait(50); // what follows the removal
        QCOMPARE(scene.shownId(), ids[next]);
        QCOMPARE(scene.view()->property("viewerIndex").toInt(), int(scene.posts().indexOf(ids[next])));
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

    // G129: the post in its place is one that is not blurred: the viewer stops on a blurred post
    // only when it was opened on it (docs/features/tag-blacklist.md, "Viewer").
    void unfavoritingTheOpenPostSkipsBlurredPosts()
    {
        Scene scene;
        const QString last = storeFavorite(scene.tb, 0);
        const QString blurred = storeFavorite(scene.tb, 1, 5, "gore");
        const QString first = storeFavorite(scene.tb, 2);
        scene.tb.backend->setBlacklist("ws", panbooru::core::BlacklistList{{"gore"}, {}});
        scene.go("favorites", {});
        QTRY_COMPARE(scene.posts(), QStringList({first, blurred, last}));
        QMetaObject::invokeMethod(scene.root.get(), "sync",
                                  Q_ARG(QVariant, QStringList({"100", "101", "102"})));
        scene.open(0);
        QCOMPARE(scene.shownId(), first);
        QTest::keyClick(scene.window(), Qt::Key_Right); // stepping leaves the blurred post out
        QTRY_COMPARE(scene.shownId(), last);
        QTest::keyClick(scene.window(), Qt::Key_Left);
        QTRY_COMPARE(scene.shownId(), first);
        const auto favorite = [&] {
            QVariant on;
            QMetaObject::invokeMethod(scene.viewer(), "isFavorite", Q_RETURN_ARG(QVariant, on));
            return on.toBool();
        };
        QTRY_VERIFY(favorite());
        QTest::keyClick(scene.window(), Qt::Key_W);
        QTRY_COMPARE(scene.posts(), QStringList({blurred, last}));
        QTRY_VERIFY(scene.shownId() != first);
        QCOMPARE(scene.shownId(), last);
    }

    // G130: an album that is not marked "Show in safe mode" does not exist in the UI of a safe
    // workspace (docs/SAFE-MODE-PLAN.md): the viewer does not name it as the quick add album.
    void safeWorkspaceDoesNotNameAHiddenQuickAddAlbum()
    {
        const auto clear = qScopeGuard([] { QSettings().remove("quick/albums"); });
        Scene scene;
        armHiddenAlbum(scene);
        QCOMPARE(scene.albumButton(), "Toggle in Private");
        scene.createWorkspace("Safe", true);
        QVERIFY(scene.root->property("safe").toBool());
        openFavorite(scene);
        QTRY_VERIFY(scene.viewer());
        QTRY_VERIFY2_WITH_TIMEOUT(!scene.albumButton().contains("Private"),
                                  qPrintable(scene.albumButton()), 2000);
        QVERIFY(!scene.albumButton().isEmpty());
    }

    // G130: an album marked "Show in safe mode" stays the quick add album in a safe workspace.
    void safeWorkspaceNamesAShownQuickAddAlbum()
    {
        const auto clear = qScopeGuard([] { QSettings().remove("quick/albums"); });
        Scene scene;
        armHiddenAlbum(scene);
        AlbumsController albums(scene.tb.backend.get());
        const panbooru::backend::Result list = await([&](auto cb) { albums.refresh(cb); });
        const QString id =
            list.data.toObject().value("albums").toArray().at(0).toObject().value("id").toString();
        QVERIFY(await([&](auto cb) { albums.setShowInSafeMode(id, true, cb); }).ok);
        scene.createWorkspace("Safe", true);
        QVERIFY(scene.root->property("safe").toBool());
        openFavorite(scene);
        QTRY_VERIFY(scene.viewer());
        QTRY_COMPARE(scene.albumButton(), "Toggle in Private");
    }

    // G130: and the album key there does not disarm it for the workspaces that do show it.
    void safeWorkspaceKeepsAHiddenQuickAddAlbumArmed()
    {
        const auto clear = qScopeGuard([] { QSettings().remove("quick/albums"); });
        Scene scene;
        const QString normal = armHiddenAlbum(scene);
        QCOMPARE(scene.albumButton(), "Toggle in Private");
        scene.createWorkspace("Safe", true);
        openFavorite(scene);
        QTRY_VERIFY(scene.viewer());
        QTest::keyClick(scene.window(), Qt::Key_S);
        QTRY_VERIFY(scene.viewer()->property("albumOpen").toBool());
        QMetaObject::invokeMethod(scene.viewer(), "closePicker");
        QMetaObject::invokeMethod(scene.root.get(), "openWorkspace", Q_ARG(QVariant, normal));
        QTRY_COMPARE(scene.root->property("workspace").toString(), normal);
        QVERIFY(!scene.root->property("safe").toBool());
        openFavorite(scene);
        QTRY_VERIFY(scene.viewer());
        QTRY_COMPARE_WITH_TIMEOUT(scene.albumButton(), "Toggle in Private", 2000);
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

    // G115: undoing the removal of a whole search that is still going ends it, which is not
    // "All tasks finished".
    void undoneRunningRemovalIsNotAFinishedTask()
    {
        TestBackend tb;
        const QString item = storeFavorite(tb, 0);
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QStringList released;
            QVERIFY(panbooru::backend::library::removeMemberships(
                db, {{item, "favorite", {}}}, QDateTime::currentMSecsSinceEpoch(), &released, nullptr,
                "removal"));
            QSqlQuery q(db);
            QVERIFY2(q.exec("insert into collection_imports (id, operation, destination_kind, "
                            "source_kind, query, rating, media, sort, posted_from, posted_to, "
                            "random_seed, excluded_ids, page_cursor, added_count, state, created_at, "
                            "updated_at) values ('removal', 'remove', 'favorite', 'gelbooru', 'cat', "
                            "'[]', '[]', 'Newest', '', '', 0, '[]', 1, 1, 'paused', 1, 1)"),
                     qPrintable(q.lastError().text()));
        });
        PagesScene scene(tb, "");
        scene.call("follow", true);
        QTRY_COMPARE(scene.tasks(), "1 running, 0 finished, running");
        QTRY_COMPARE(scene.removal(), "removal");
        scene.undo();
        QTRY_COMPARE(scene.undone(), "yes");
        QTRY_VERIFY(scene.tasks().startsWith("0 running"));
        QTest::qWait(200);
        QCOMPARE(scene.tasks(), "0 running, 0 finished, running");
        QCOMPARE(sqlValue(tb, "select count(*) from favorites").toInt(), 1);
        scene.call("follow", false);
    }

    // G170: Undo on "Album deleted" is about that album: it never undoes a newer removal instead,
    // such as a heart taken off in Explore, which shows no message of its own.
    void undoOnAMessageIsForTheRemovalItNames()
    {
        TestBackend tb;
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        storeFavorite(tb, 0);
        const auto favorites = [&] { return sqlValue(tb, "select count(*) from favorites").toInt(); };
        PagesScene scene(tb, "albums");
        QTRY_VERIFY(scene.page() && scene.page()->property("albums").toList().size() == 1);
        QVERIFY(QMetaObject::invokeMethod(scene.page(), "deleteAlbums",
                                          Q_ARG(QVariant, QStringList{album})));
        QTRY_COMPARE(scene.toast(), "Album deleted");
        const QString deletion = scene.removal();
        QVERIFY(!deletion.isEmpty());

        const QStringList keys{"100"};
        scene.call("lookUp", keys);
        QTRY_VERIFY(scene.call("isFavorite", "100").toBool());
        scene.call("toggleAll", keys);
        QTRY_COMPARE(favorites(), 0);
        QTRY_VERIFY(!scene.removal().isEmpty() && scene.removal() != deletion);

        if (scene.toast() != "Album deleted")
            return; // gone with the removal it was about
        scene.call("pressToast", "removal");
        QTRY_VERIFY(scene.toasts() > 0); // what became of it
        QVERIFY2(scene.toast() != "Restored",
                 qPrintable(QString("Undo of \"Album deleted\" says Restored: %1 albums, %2 favorites")
                                .arg(sqlValue(tb, "select count(*) from albums").toInt())
                                .arg(favorites())));
        QCOMPARE(favorites(), 0);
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

    // Every submitted search in Random order draws a new sequence; a reload keeps it, and back
    // returns to the one before.
    void randomSearchDrawsANewOrder()
    {
        TestBackend tb;
        for (int n = 0; n < 40; ++n)
            storeFavorite(tb, n);
        PagesScene scene(tb, "favorites");
        QTRY_VERIFY(scene.posts().startsWith("139 138 "));
        const auto searchRandom = [&] {
            return QMetaObject::invokeMethod(scene.view(), "search", Q_ARG(QVariant, ""),
                                             Q_ARG(QVariant, "Random"), Q_ARG(QVariant, QVariantList()),
                                             Q_ARG(QVariant, QVariantList()));
        };
        const QString byDate = scene.posts();
        QVERIFY(searchRandom());
        QTRY_VERIFY(scene.posts() != byDate);
        const QString first = scene.posts();
        QVERIFY(searchRandom());
        QTRY_VERIFY(scene.posts() != first);
        const QString second = scene.posts();
        QVERIFY(second != byDate);

        QSignalSpy loaded(scene.view(), SIGNAL(postsChanged()));
        QVERIFY(QMetaObject::invokeMethod(scene.view(), "reload"));
        QTRY_VERIFY(!loaded.isEmpty());
        QCOMPARE(scene.posts(), second);

        QVERIFY(QMetaObject::invokeMethod(scene.window(), "back"));
        QTRY_COMPARE(scene.posts(), first);
        QVERIFY(QMetaObject::invokeMethod(scene.window(), "back"));
        QTRY_COMPARE(scene.posts(), byDate);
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

    void coverEditorBlursBlacklistedPosts_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("sharp");
        QTest::newRow("blur") << "blur" << false;
        QTest::newRow("hide") << "hide" << false;
        QTest::newRow("show") << "show" << true;
    }

    // G154: the cover editor does not show blacklisted posts sharp, neither among the candidates nor
    // in the cover's places (docs/features/tag-blacklist.md, "Albums and Favorites: blur").
    void coverEditorBlursBlacklistedPosts()
    {
        QFETCH(QString, mode);
        QFETCH(bool, sharp);
        TestBackend tb;
        QVERIFY(tb.run(&panbooru::backend::JobService::pauseAll).ok);
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QStringList items;
        for (const char *tag : {"gore", "solo"}) {
            const QString remoteId = QString::number(100 + items.size());
            items << svc::addFavorite(svc::be(tb), QJsonObject{
                {"remoteId", remoteId}, {"tags", QJsonArray{tag}}, {"width", 800}, {"height", 600},
                {"rating", "general"}, {"score", 5},
                {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + remoteId + ".jpg"}})
                         .data.toObject().value("itemId").toString();
            storeOriginal(tb, items.last());
            QVERIFY(svc::addAlbumItem(svc::be(tb), album, QJsonObject{{"itemId", items.last()}}).ok);
        }
        tb.backend->setBlacklist("ws", {{"gore"}, {}});

        PagesScene scene(tb, "albums");
        auto *prefs = qmlEngine(scene.window())->singletonInstance<Prefs *>("Panbooru", "Prefs");
        QVERIFY(prefs);
        prefs->setBlacklistCollectionsMode(mode);
        const auto restore = qScopeGuard([&] { prefs->setBlacklistCollectionsMode("blur"); });
        QTRY_COMPARE(scene.page()->property("albums").toList().size(), 1);
        // Shown pictures of the post that are not blurred, in the window with its dialogs.
        const auto drawnSharp = [&](const QString &item) {
            int images = 0;
            QQuickItem *top = scene.window()->contentItem();
            phone::walk(top->parentItem() ? top->parentItem() : top, [&](QQuickItem *i) {
                if (i->property("source").toString().contains(item) && !i->property("blurred").toBool()
                    && !QByteArray(i->metaObject()->className()).startsWith("BlurredCover"))
                    ++images;
            });
            return images;
        };
        QTRY_COMPARE(drawnSharp(items[1]), 1); // the album's card
        QCOMPARE(drawnSharp(items[0]), sharp ? 1 : 0);

        QVERIFY(QMetaObject::invokeMethod(scene.page(), "editCover", Q_ARG(QVariant, album)));
        QTRY_COMPARE(drawnSharp(items[1]), 3); // and its place and candidate in the editor
        QCOMPARE(drawnSharp(items[0]), sharp ? 3 : 0);
    }

    // G135: a name being typed survives a change of another album (an import filling it, say).
    void renameSurvivesAnotherAlbumsChange()
    {
        TestBackend tb;
        QStringList ids;
        for (const char *name : {"Cats", "Dogs"})
            ids << svc::createAlbum(svc::be(tb), QJsonObject{{"name", name}})
                       .data.toObject().value("id").toString();
        const QString item = storeFavorite(tb, 0);
        PagesScene scene(tb, "albums");
        QTRY_COMPARE(scene.page()->property("albums").toList().size(), 2);
        scene.window()->grabWindow(); // the cards are in place
        const auto field = [&] {
            return scene.find([](QQuickItem *i) {
                return i->inherits("QQuickTextField") && i->property("maximumLength").toInt() == 80;
            });
        };
        scene.page()->setProperty("renameId", ids[0]); // what Rename in the card's menu does
        QTRY_VERIFY(field() && field()->hasActiveFocus());
        for (const char key : {'l', 'i', 'o', 'n', 's'})
            QTest::keyClick(scene.window(), key);
        QCOMPARE(field()->property("text").toString(), "lions");

        auto *albums = qmlEngine(scene.page())
                           ->singletonInstance<AlbumsController *>("Panbooru", "AlbumsController");
        QVERIFY(albums);
        QSignalSpy changed(albums, &AlbumsController::contentChanged);
        QVERIFY(svc::addAlbumItem(svc::be(tb), ids[1], QJsonObject{{"itemId", item}}).ok);
        QTRY_VERIFY(!changed.isEmpty());
        // The page asked for the albums before this does: it has them by now.
        QVERIFY(await([&](auto cb) { albums->loadPage(cb); }).ok);
        QCoreApplication::processEvents();
        QVERIFY2(field(), "the rename was closed");
        QCOMPARE(field()->property("text").toString(), "lions");
        QVERIFY(field()->hasActiveFocus());
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_COMPARE(sqlValue(tb, "select name from albums where id = '" + ids[0] + "'").toString(),
                     "lions");
        // Then the page catches up on both.
        const auto album = [&](const QString &id) {
            for (const QVariant &a : scene.page()->property("albums").toList())
                if (a.toMap().value("id").toString() == id)
                    return a.toMap();
            return QVariantMap();
        };
        QTRY_COMPARE(album(ids[1]).value("itemCount").toInt(), 1);
        QTRY_COMPARE(album(ids[0]).value("name").toString(), "lions");
        QCOMPARE(scene.window()->property("route").toString(), "albums"); // Enter only ended the rename

        // A rename that ends without a new name lets the page load again too: by Escape, or when
        // its card is scrolled out of sight.
        for (int a = 0; a < 60; ++a)
            QVERIFY(svc::createAlbum(svc::be(tb), QJsonObject{{"name", QString("Album %1").arg(a)}}).ok);
        QTRY_COMPARE(scene.page()->property("albums").toList().size(), 62);
        for (const bool scrolled : {false, true}) {
            scene.window()->grabWindow();
            // Not the first: the grid keeps that card, its current item.
            scene.page()->setProperty(
                "renameId", scene.page()->property("visibleAlbums").toList().at(1).toMap().value("id"));
            QTRY_VERIFY(field() && field()->hasActiveFocus());
            QVERIFY(svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Late"}}).ok);
            QTRY_VERIFY(scene.page()->property("reloadHeld").toBool());
            if (scrolled) {
                auto *grid = scene.find([](QQuickItem *i) { return i->inherits("QQuickGridView"); });
                grid->setProperty("contentY", 3000);
                scene.window()->grabWindow();
            } else {
                QTest::keyClick(scene.window(), Qt::Key_Escape);
            }
            QTRY_COMPARE(scene.page()->property("albums").toList().size(), scrolled ? 64 : 63);
        }
    }

    // G135: the same on Saved searches.
    void renameSurvivesAnotherSavedSearchsChange()
    {
        TestBackend tb;
        PagesScene scene(tb, "saved");
        scene.call("saveSearch", "Cats");
        const auto searches = [&] { return scene.page()->property("searches").toList(); };
        QTRY_VERIFY(scene.page());
        QTRY_COMPARE(searches().size(), 1);
        scene.window()->grabWindow();
        const auto field = [&] {
            return scene.find([](QQuickItem *i) {
                return i->inherits("QQuickTextField") && i->property("maximumLength").toInt() == 80;
            });
        };
        scene.page()->setProperty("renameId", searches().first().toMap().value("id"));
        QTRY_VERIFY(field() && field()->hasActiveFocus());
        for (const char key : {'l', 'i', 'o', 'n', 's'})
            QTest::keyClick(scene.window(), key);
        scene.call("saveSearch", "Dogs");
        QTRY_VERIFY(scene.page()->property("reloadHeld").toBool());
        QVERIFY2(field(), "the rename was closed");
        QCOMPARE(field()->property("text").toString(), "lions");
        QVERIFY(field()->hasActiveFocus());
        QTest::keyClick(scene.window(), Qt::Key_Return);
        const auto names = [&] {
            QStringList out;
            for (const QVariant &s : searches())
                out << s.toMap().value("name").toString();
            out.sort();
            return out;
        };
        QTRY_COMPARE(names(), (QStringList{"Dogs", "lions"}));
        QCOMPARE(scene.window()->property("route").toString(), "saved"); // Enter only ends the rename
    }

    // G135: the page can change while a card's menu is open. Rename then still opens the name field,
    // also when the card went out of sight, and not at all when it is gone: the page never waits for
    // a rename that nobody sees.
    void renameAfterThePageChangedUnderTheMenu_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("deleted");
        for (const char *name : {"albums", "saved"}) {
            QTest::addRow("%s, out of sight", name) << name << false;
            QTest::addRow("%s, deleted", name) << name << true;
        }
    }
    void renameAfterThePageChangedUnderTheMenu()
    {
        QFETCH(QString, name);
        QFETCH(bool, deleted);
        const bool albums = name == "albums";
        TestBackend tb;
        PagesScene scene(tb, name);
        const auto create = [&](const QString &title) {
            if (albums)
                QVERIFY(svc::createAlbum(svc::be(tb), QJsonObject{{"name", title}}).ok);
            else
                scene.call("saveSearch", title);
        };
        const auto count = [&] {
            return scene.page()->property(albums ? "albums" : "searches").toList().size();
        };
        const auto cardOf = [&](const QString &title) {
            return scene.find([&](QQuickItem *i) {
                return QByteArray(i->metaObject()->className()).startsWith("CollectionCard")
                       && i->property("title").toString() == title;
            });
        };
        const auto field = [&] {
            return scene.find([](QQuickItem *i) {
                return i->inherits("QQuickTextField") && i->property("maximumLength").toInt() == 80;
            });
        };
        const auto rename = [&] {
            return scene.find([](QQuickItem *i) {
                return i->objectName() == "menuLabel" && i->property("text").toString() == "Rename";
            });
        };
        const auto menuOpened = [&] {
            for (const QObject *o : scene.page()->findChildren<QObject *>())
                if (QByteArray(o->metaObject()->className()).startsWith("ContextMenu")
                    && o->property("opened").toBool())
                    return true;
            return false;
        };
        QTRY_VERIFY(scene.page());
        create("Cats");
        QTRY_VERIFY(cardOf("Cats"));
        scene.window()->grabWindow();
        scene.click(cardOf("Cats"), Qt::RightButton);
        QTRY_VERIFY(rename() && menuOpened());

        int expected = 1;
        if (deleted) {
            sqlValue(tb, QString("delete from %1 returning 1").arg(albums ? "albums" : "saved_searches"));
            expected = 0;
        }
        const int added = deleted ? 2 : 60; // newer ones come first
        for (int n = 0; n < added; ++n)
            create(QString("New %1").arg(n));
        expected += added;
        QTRY_COMPARE(count(), expected);
        scene.window()->grabWindow();
        const auto *grid = scene.find([](QQuickItem *i) { return i->inherits("QQuickGridView"); });
        QVERIFY(grid);
        const double before = grid->property("contentY").toDouble();
        QVERIFY(!cardOf("Cats"));

        scene.click(rename());
        QTRY_VERIFY(!rename());
        if (deleted) {
            QCOMPARE(scene.page()->property("renameId").toString(), "");
            QVERIFY(!field());
        } else {
            QTRY_VERIFY(field() && field()->hasActiveFocus());
            QCOMPARE(field()->property("text").toString(), "Cats");
            QVERIFY(grid->property("contentY").toDouble() > before);
            const QRectF shown = field()->mapRectToScene(field()->boundingRect());
            QVERIFY(QRectF(0, 0, scene.window()->width(), scene.window()->height()).contains(shown));
            QTest::keyClick(scene.window(), Qt::Key_Escape);
            QTRY_VERIFY(!field());
        }
        create("Later");
        QTRY_COMPARE(count(), expected + 1);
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
