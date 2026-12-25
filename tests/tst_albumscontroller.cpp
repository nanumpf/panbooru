#include "albumscontroller.h"
#include "backend/source/booruregistry.h"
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

    void createRenamePinOpenCloseRemove()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        QSignalSpy sidebar(&albums, &AlbumsController::albumSidebarChanged);

        const Result created = await([&](auto cb) { albums.createAlbum("First", cb); });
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
        QCOMPARE(await([&](auto cb) { albums.remove(id, cb); }).code, QString("NOT_FOUND"));
    }

    // A refused import leaves no album behind: refused up front, nothing is created; refused
    // once the album exists, the album goes again.
    void refusedImportCreatesNoAlbum()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        const QVariantMap other{{"operation", "add"}, {"destination", "album"},
                                {"source", "saved-search"}, {"booru", "rule34.xxx"},
                                {"query", "sky"}};
        const Result refused = await([&](auto cb) { albums.importIntoNewAlbum("Sky", other, cb); });
        QCOMPARE(refused.code, QString("BAD_REQUEST"));
        QCOMPARE(refused.message, QString("rule34.xxx was removed"));
        // A query the booru can't run is refused up front too.
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == "tbib.org")
                QVERIFY(runOn(*tb.backend, &panbooru::backend::BooruRegistry::add, profile,
                              QByteArray())
                            .ok);
        QVariantMap unsupported = other;
        unsupported.insert("booru", "tbib.org");
        unsupported.insert("query", "{a ~ b}");
        const Result cannot =
            await([&](auto cb) { albums.importIntoNewAlbum("Sky", unsupported, cb); });
        QCOMPARE(cannot.code, QString("BAD_REQUEST"));
        QCOMPARE(cannot.message, QString("TBIB can't run this search"));

        QVariantMap bogus = other;
        bogus.remove("booru");
        bogus.insert("source", "bogus");
        QCOMPARE(await([&](auto cb) { albums.importIntoNewAlbum("Sky", bogus, cb); }).code,
                 QString("BAD_REQUEST"));
        QVERIFY(await([&](auto cb) { albums.refresh(cb); }).ok);
        QVERIFY(albums.albums().isEmpty());

        QVariantMap local = bogus;
        local.insert("source", "favorites");
        const Result started =
            await([&](auto cb) { albums.importIntoNewAlbum("Faves", local, cb); });
        QVERIFY2(started.ok, qPrintable(started.message));
        QTRY_COMPARE(albums.albums().size(), 1);
        QCOMPARE(albumName(albums.albums().first()), QString("Faves"));
    }

    // G99: the album of a refused import goes away without closing the undo of a removal before it.
    void refusedImportKeepsTheOpenRemoval()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        const QString item = makeItem(tb, "101", "a.jpg");
        using panbooru::backend::library::ItemService;
        QVERIFY(tb.run(&ItemService::removeFavorite, item).ok);
        const auto openRemoval = [&] {
            return tb.run(&ItemService::currentRemoval).data.toObject().value("removalId").toString();
        };
        const QString open = openRemoval();
        QVERIFY(!open.isEmpty());
        // Passes the check up front, refused once the album exists.
        const QVariantMap bogus{{"operation", "add"}, {"destination", "album"}, {"source", "bogus"}};
        QCOMPARE(await([&](auto cb) { albums.importIntoNewAlbum("Sky", bogus, cb); }).code,
                 QString("BAD_REQUEST"));
        QVERIFY(await([&](auto cb) { albums.refresh(cb); }).ok);
        QVERIFY(albums.albums().isEmpty());
        QCOMPARE(openRemoval(), open);
        QVERIFY(tb.run(&ItemService::undoRemoval, open).ok);
        QCOMPARE(svc::favoritesPage(svc::be(tb)).data.toObject().value("favorites").toArray().size(), 1);
    }

    void itemsAndDrops()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        const QString item = makeItem(tb, "100", "a.jpg");
        const QString album =
            await([&](auto cb) { albums.createAlbum("A", cb); }).data.toObject().value("id").toString();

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
        AlbumsController albums(tb.backend.get());
        const QString item = makeItem(tb, "7", "c.jpg");
        const QString album =
            await([&](auto cb) { albums.createAlbum("C", cb); }).data.toObject().value("id").toString();
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);
        QVERIFY(await([&](auto cb) { albums.setCover(album, {item, QVariant(), QVariant(), QVariant()}, cb); }).ok);
        QTRY_VERIFY(firstAlbum(albums).value("cover").toMap().value("saved").toBool());
        QVERIFY(!await([&](auto cb) { albums.setCover(album, {QVariant(), QVariant()}, cb); }).ok);
        QVERIFY(!await([&](auto cb) { albums.createAlbum("", cb); }).ok);
    }

    void showInSafeMode()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        const QString marked =
            await([&](auto cb) { albums.createAlbum("Marked", cb); }).data.toObject().value("id").toString();
        const QString plain =
            await([&](auto cb) { albums.createAlbum("Plain", cb); }).data.toObject().value("id").toString();
        QTRY_COMPARE(albums.albums().size(), 2);
        for (const QVariant &a : albums.albums())
            QCOMPARE(a.toMap().value("showInSafeMode").toBool(), false);

        const Result set = await([&](auto cb) { albums.setShowInSafeMode(marked, true, cb); });
        QVERIFY(set.ok);
        QCOMPARE(set.data.toObject().value("showInSafeMode").toBool(), true);
        const auto flagOf = [&](const QString &id) {
            for (const QVariant &a : albums.albums())
                if (a.toMap().value("id").toString() == id)
                    return QVariant(a.toMap().value("showInSafeMode"));
            return QVariant();
        };
        QTRY_COMPARE(flagOf(marked), QVariant(true));
        QCOMPARE(flagOf(plain), QVariant(false));
        const int row = albums.model()->indexOfId(marked);
        QVERIFY(row >= 0);
        QCOMPARE(albums.model()->get(row).value("showInSafeMode").toBool(), true);

        // Toggle off and back on.
        QVERIFY(await([&](auto cb) { albums.setShowInSafeMode(plain, true, cb); }).ok);
        QTRY_COMPARE(flagOf(plain), QVariant(true));
        QVERIFY(await([&](auto cb) { albums.setShowInSafeMode(plain, false, cb); }).ok);
        QTRY_COMPARE(flagOf(plain), QVariant(false));
        QCOMPARE(await([&](auto cb) { albums.setShowInSafeMode("missing", true, cb); }).code, QString("NOT_FOUND"));

        // A safe workspace hides the unmarked album and refuses marking.
        tb.backend->setSafeMode(true);
        QTRY_COMPARE(albums.albums().size(), 1);
        QCOMPARE(firstAlbum(albums).value("id").toString(), marked);
        QCOMPARE(albums.model()->rowCount(), 1);
        const Result refused = await([&](auto cb) { albums.setShowInSafeMode(plain, true, cb); });
        QVERIFY(!refused.ok);
        QCOMPARE(refused.code, QString("SAFE_MODE"));
        const Result refusedMarked =
            await([&](auto cb) { albums.setShowInSafeMode(marked, false, cb); });
        QCOMPARE(refusedMarked.code, QString("SAFE_MODE"));
        QTRY_COMPARE(albums.albums().size(), 1);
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
