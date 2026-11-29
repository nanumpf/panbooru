#include "albumscontroller.h"
#include "librarytestutil.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstAlbumsController : public QObject
{
    Q_OBJECT

    static QString albumName(const QVariant &album) { return album.toMap().value("name").toString(); }
    static QVariantMap firstAlbum(AlbumsController &albums)
    {
        return albums.albums().isEmpty() ? QVariantMap() : albums.albums().first().toMap();
    }

private slots:
    void cleanup() { panbooru::app::setAppBackend(nullptr); }

    void createRenamePinOpenCloseRemove()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumsController albums;
        QSignalSpy sidebar(&albums, &AlbumsController::albumSidebarChanged);

        const Result created = await([&](auto cb) { albums.create("First", cb); });
        QVERIFY(created.ok);
        const QString id = created.data.toObject().value("id").toString();
        QVERIFY(!id.isEmpty());

        // The list follows Backend::changed without any refresh call.
        QTRY_COMPARE(albums.albums().size(), 1);
        QCOMPARE(albumName(albums.albums().first()), QString("First"));
        QCOMPARE(albums.model()->rowCount(), 1);
        QCOMPARE(albums.model()->get(0).value("name").toString(), QString("First"));

        QVERIFY(await([&](auto cb) { albums.rename(id, "Renamed", cb); }).ok);
        QTRY_COMPARE(firstAlbum(albums).value("name").toString(), QString("Renamed"));
        QCOMPARE(albums.model()->data(albums.model()->index(0), Qt::UserRole + 2).toString(),
                 QString("Renamed"));

        QVERIFY(await([&](auto cb) { albums.pin(id, true, -1, false, cb); }).ok);
        QCOMPARE(albums.albumSidebar().value("pinned").toList(), QVariantList{id});
        QVERIFY(sidebar.count() >= 1);
        QVERIFY(await([&](auto cb) { albums.pin(id, false, -1, false, cb); }).ok);
        QVERIFY(albums.albumSidebar().value("pinned").toList().isEmpty());

        QVERIFY(await([&](auto cb) { albums.open(id, cb); }).ok);
        QCOMPARE(albums.albumSidebar().value("temporary").toList(), QVariantList{id});
        QVERIFY(await([&](auto cb) { albums.close(id, cb); }).ok);
        QVERIFY(albums.albumSidebar().value("temporary").toList().isEmpty());

        QVERIFY(await([&](auto cb) { albums.remove(id, cb); }).ok);
        QTRY_VERIFY(albums.albums().isEmpty());
        QCOMPARE(albums.model()->rowCount(), 0);
        QCOMPARE(await([&](auto cb) { albums.remove(id, cb); }).status, 404);
    }

    void itemsAndDrops()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumsController albums;
        const QString item = makeItem(tb, "100", "a.jpg");
        const QString album =
            await([&](auto cb) { albums.create("A", cb); }).data.toObject().value("id").toString();

        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);
        QTRY_COMPARE(firstAlbum(albums).value("itemCount").toInt(), 1);

        const Result page = await([&](auto cb) { albums.loadPage(cb); });
        QVERIFY(page.ok);
        QCOMPARE(page.data.toObject().value("albums").toArray().size(), 1);
        QCOMPARE(page.data.toObject().value("albumPosts").toObject().value(album).toArray().size(), 1);

        QVERIFY(await([&](auto cb) { albums.removeItem(album, item, cb); }).ok);
        QTRY_COMPARE(firstAlbum(albums).value("itemCount").toInt(), 0);

        // Drops: library posts to an album and to favorites, counting successes.
        int ok = -1, total = -1;
        albums.addPosts(album, {QVariantMap{{"id", item}}, QVariantMap{{"id", "missing"}}},
                        [&](int o, int t) { ok = o; total = t; });
        QTRY_COMPARE(total, 2);
        QCOMPARE(ok, 1);
        total = -1;
        albums.addPosts("favorites", {}, [&](int o, int t) { ok = o; total = t; });
        QTRY_COMPARE(total, 0);
    }

    void coverAndErrors()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumsController albums;
        const QString item = makeItem(tb, "7", "c.jpg");
        const QString album =
            await([&](auto cb) { albums.create("C", cb); }).data.toObject().value("id").toString();
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);
        QVERIFY(await([&](auto cb) { albums.setCover(album, {item, QVariant(), QVariant(), QVariant()}, cb); }).ok);
        QTRY_VERIFY(firstAlbum(albums).value("cover").toMap().value("saved").toBool());
        QVERIFY(!await([&](auto cb) { albums.setCover(album, {QVariant(), QVariant()}, cb); }).ok);
        QVERIFY(!await([&](auto cb) { albums.create("", cb); }).ok);
    }

    void modelKeepsRowsStable()
    {
        AlbumsModel model;
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        model.setRows({QVariantMap{{"id", "a"}, {"name", "A"}}, QVariantMap{{"id", "b"}, {"name", "B"}}});
        QCOMPARE(reset.count(), 1);
        QCOMPARE(model.count(), 2);
        model.setRows({QVariantMap{{"id", "a"}, {"name", "A2"}}, QVariantMap{{"id", "b"}, {"name", "B"}}});
        QCOMPARE(reset.count(), 1);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(model.indexOfId("b"), 1);
        model.setRows({QVariantMap{{"id", "b"}, {"name", "B"}}});
        QCOMPARE(reset.count(), 2);
        QCOMPARE(model.get(0).value("id").toString(), QString("b"));
    }
};

QTEST_MAIN(TstAlbumsController)
#include "tst_albumscontroller.moc"
