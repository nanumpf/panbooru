#include "albumscontroller.h"
#include "collectioncontroller.h"
#include "librarytestutil.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstCollectionController : public QObject
{
    Q_OBJECT

private slots:

    void favoritesCollection()
    {
        TestBackend tb;
        CollectionController favorites(tb.backend.get());
        QSignalSpy content(&favorites, &CollectionController::contentChanged);

        const Result empty = await([&](auto cb) { favorites.load("", "Date added", cb); });
        QVERIFY(empty.ok);
        QVERIFY(empty.data.toObject().value("items").toArray().isEmpty());

        // A new favorite arrives as a patch with its row, without a reload.
        QSignalSpy added(&favorites, &CollectionController::postsAdded);
        const QString item = makeItem(tb, "100", "a.jpg");
        QTRY_COMPARE(added.count(), 1);
        QCOMPARE(added.first().first().toList().first().toMap().value("id").toString(), item);
        QTest::qWait(150);
        QCOMPARE(content.count(), 0);
        const Result loaded = await([&](auto cb) { favorites.load("solo", "Newest", cb); });
        QVERIFY(loaded.ok);
        const QJsonObject data = loaded.data.toObject();
        QCOMPARE(data.value("items").toArray().size(), 1);
        QCOMPARE(data.value("items").toArray().first().toObject().value("id").toString(), item);
        QVERIFY(data.value("searched").toBool());
        QCOMPARE(data.value("sort").toString(), QString("Newest"));

        const Result suggestions = await([&](auto cb) { favorites.suggest("so", cb); });
        QVERIFY(suggestions.ok);
        QVERIFY(!suggestions.data.toObject().value("suggestions").toArray().isEmpty());

        // An arrived original patches its row in place, without a reload.
        QSignalSpy updated(&favorites, &CollectionController::postsUpdated);
        content.clear();
        emit tb.backend->delta({panbooru::backend::LibraryDelta::Kind::ItemUpdated, item, {}, {}});
        emit tb.backend->changed("items");
        QTRY_COMPARE(updated.count(), 1);
        QCOMPARE(updated.first().first().toList().first().toMap().value("id").toString(), item);
        QTest::qWait(150);
        QCOMPARE(content.count(), 0);

        // A removal drops the row in place, without a reload.
        QSignalSpy removed(&favorites, &CollectionController::postsRemoved);
        QVERIFY(await([&](auto cb) { favorites.removeItems({item}, cb); }).ok);
        QTRY_COMPARE(removed.count(), 1);
        QCOMPARE(removed.first().first().toStringList(), QStringList{item});
        QTest::qWait(150);
        QCOMPARE(content.count(), 0);
        QVERIFY(await([&](auto cb) { favorites.load("", "Date added", cb); })
                    .data.toObject().value("items").toArray().isEmpty());
    }

    // Removing a selection is one removal, and the view hears of it once.
    void removesSeveralAtOnce()
    {
        TestBackend tb;
        CollectionController favorites(tb.backend.get());
        const QStringList ids{makeItem(tb, "5", "a.jpg"), makeItem(tb, "6", "b.jpg")};
        QTest::qWait(100); // the additions are announced
        QSignalSpy removed(&favorites, &CollectionController::postsRemoved);
        const Result r = await([&](auto cb) { favorites.removeItems(ids + QStringList{"missing"}, cb); });
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("itemIds").toArray(), QJsonArray::fromStringList(ids));
        QTRY_COMPARE(removed.count(), 1);
        QCOMPARE(removed.first().first().toStringList(), ids);
        QVERIFY(svc::undoRemoval(svc::be(tb), svc::currentRemoval(svc::be(tb))).ok);
        QCOMPARE(await([&](auto cb) { favorites.load("", "Date added", cb); })
                     .data.toObject().value("items").toArray().size(), 2);
        QCOMPARE(await([&](auto cb) { favorites.removeItems({"missing"}, cb); }).code, QString("NOT_FOUND"));
    }

    void albumCollection()
    {
        TestBackend tb;
        AlbumsController albums(tb.backend.get());
        const QString item = makeItem(tb, "5", "b.jpg");
        const QString album =
            await([&](auto cb) { albums.createAlbum("Mine", cb); }).data.toObject().value("id").toString();
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);

        CollectionController collection(tb.backend.get());
        collection.setKind("album");
        collection.setAlbumId(album);
        CollectionController favorites(tb.backend.get());

        // Adding to this album patches it; the favorites view is not told about it.
        QSignalSpy added(&collection, &CollectionController::postsAdded);
        QSignalSpy favoritesAdded(&favorites, &CollectionController::postsAdded);
        const QString second = makeItem(tb, "6", "c.jpg");
        QTRY_COMPARE(favoritesAdded.count(), 1); // makeItem favorites it
        favoritesAdded.clear();
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", second}}, cb); }).ok);
        QTRY_COMPARE(added.count(), 1);
        QCOMPARE(added.first().first().toList().first().toMap().value("id").toString(), second);
        QTest::qWait(100);
        QCOMPARE(favoritesAdded.count(), 0);
        QVERIFY(await([&](auto cb) { collection.removeItems({second}, cb); }).ok);
        const Result loaded = await([&](auto cb) { collection.load("", "Date added", cb); });
        QVERIFY(loaded.ok);
        const QJsonObject data = loaded.data.toObject();
        QCOMPARE(data.value("album").toObject().value("name").toString(), QString("Mine"));
        QCOMPARE(data.value("items").toArray().size(), 1);

        QVERIFY(await([&](auto cb) { collection.removeItems({item}, cb); }).ok);
        QVERIFY(await([&](auto cb) { collection.load("", "Date added", cb); })
                    .data.toObject().value("items").toArray().isEmpty());

        collection.setAlbumId("missing");
        const Result missing = await([&](auto cb) { collection.load("", "Date added", cb); });
        QVERIFY(!missing.ok);
        QCOMPARE(missing.code, QString("NOT_FOUND"));
        // An id that was never set is no album, not any album.
        CollectionController unset(tb.backend.get());
        unset.setKind("album");
        const Result none = await([&](auto cb) { unset.load("", "Date added", cb); });
        QVERIFY(!none.ok);
        QCOMPARE(none.code, QString("NOT_FOUND"));
    }
};

QTEST_MAIN(TstCollectionController)
#include "tst_collectioncontroller.moc"
