#include "albumscontroller.h"
#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/originalstore.h"
#include "librarytestutil.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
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
};

QTEST_MAIN(TstAlbumPage)
#include "tst_albumpage.moc"
