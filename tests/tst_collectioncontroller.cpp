#include "albumscontroller.h"
#include "collectioncontroller.h"
#include "librarytestutil.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstCollectionController : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { panbooru::app::setAppBackend(nullptr); }

    void favoritesCollection()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        CollectionController favorites;
        QSignalSpy content(&favorites, &CollectionController::contentChanged);

        const Result empty = await([&](auto cb) { favorites.load("", "Date added", cb); });
        QVERIFY(empty.ok);
        QVERIFY(empty.data.toObject().value("items").toArray().isEmpty());

        const QString item = makeItem(tb, "100", "a.jpg");
        QTRY_VERIFY(content.count() >= 1);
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

        content.clear();
        QVERIFY(await([&](auto cb) { favorites.removeItem(item, cb); }).ok);
        QTRY_VERIFY(content.count() >= 1);
        QVERIFY(await([&](auto cb) { favorites.load("", "Date added", cb); })
                    .data.toObject().value("items").toArray().isEmpty());
    }

    void albumCollection()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumsController albums;
        const QString item = makeItem(tb, "5", "b.jpg");
        const QString album =
            await([&](auto cb) { albums.create("Mine", cb); }).data.toObject().value("id").toString();
        QVERIFY(await([&](auto cb) { albums.addPost(album, {{"itemId", item}}, cb); }).ok);

        CollectionController collection;
        collection.setKind("album");
        collection.setAlbumId(album);
        const Result loaded = await([&](auto cb) { collection.load("", "Date added", cb); });
        QVERIFY(loaded.ok);
        const QJsonObject data = loaded.data.toObject();
        QCOMPARE(data.value("album").toObject().value("name").toString(), QString("Mine"));
        QCOMPARE(data.value("items").toArray().size(), 1);

        QVERIFY(await([&](auto cb) { collection.removeItem(item, cb); }).ok);
        QVERIFY(await([&](auto cb) { collection.load("", "Date added", cb); })
                    .data.toObject().value("items").toArray().isEmpty());

        collection.setAlbumId("missing");
        const Result missing = await([&](auto cb) { collection.load("", "Date added", cb); });
        QVERIFY(!missing.ok);
        QCOMPARE(missing.code, QString("NOT_FOUND"));
    }
};

QTEST_MAIN(TstCollectionController)
#include "tst_collectioncontroller.moc"
