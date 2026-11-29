#include <QtTest>

#include "backend/library/layout.h"
#include "backend/library/itemstore.h"
#include "backend/library/removal.h"
#include "backendtestutil.h"
#include "svccall.h"

#include <QDateTime>
#include <QSignalSpy>
#include <QSqlQuery>

using namespace panbooru::backend;

namespace
{
QJsonObject post(const QString &remoteId, const QString &file, const QStringList &tags = {"solo", "1girl"})
{
    return {{"remoteId", remoteId},
            {"tags", QJsonArray::fromStringList(tags)},
            {"width", 800},
            {"height", 600},
            {"rating", "general"},
            {"score", 5},
            {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + file + "?x=1"}};
}
} // namespace

class TstLibraryItems : public QObject
{
    Q_OBJECT

    static QVariant scalar(TestBackend &tb, const QString &sql)
    {
        QVariant out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (q.exec(sql) && q.next())
                out = q.value(0);
        });
        return out;
    }

private slots:
    void saveLookupSuggestDelete()
    {
        TestBackend tb;
        QSignalSpy changed(tb.backend.get(), &Backend::changed);
        const Result saved = svc::addFavorite(svc::be(tb), post("100", "a.jpg"));
        QVERIFY(saved.ok);
        const QJsonObject data = saved.data.toObject();
        QCOMPARE(data.value("membership").toString(), QString("favorite"));
        QCOMPARE(data.value("original").toString(), QString("queued"));
        QVERIFY(!changed.isEmpty());

        // Same post again dedupes to the same item and one job.
        const Result again = svc::addFavorite(svc::be(tb), post("100", "a.jpg"));
        QCOMPARE(again.data.toObject().value("itemId"), data.value("itemId"));
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 1);

        const Result bad = svc::addFavorite(svc::be(tb), QJsonObject{{"remoteId", "1"}});
        QVERIFY(!bad.ok);
        QCOMPARE(bad.status, 400);

        const Result lookup = svc::lookupFavorites(svc::be(tb), {"100", "999"});
        const QJsonArray found = lookup.data.toObject().value("favorites").toArray();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.at(0).toObject().value("itemId"), data.value("itemId"));

        const Result sug = svc::favoriteSuggestions(svc::be(tb), "so");
        QCOMPARE(sug.data.toObject().value("suggestions").toArray().at(0).toObject().value("name").toString(),
                 QString("solo"));

        const QString id = data.value("itemId").toString();
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        QCOMPARE(svc::removeFavorite(svc::be(tb), id).status, 404);
        QCOMPARE(scalar(tb, "select count(*) from favorites").toInt(), 0);
    }

    void saveByItemIdAndMediaRef()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("5", "e.png"))
                               .data.toObject().value("itemId").toString();
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        // Re-favorite the held item by id (and by "i:" mediaRef).
        const Result r = svc::addFavorite(svc::be(tb), QJsonObject{{"itemId", id}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("itemId").toString(), id);
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), QJsonObject{{"mediaRef", "i:" + id}}).ok);
        QVERIFY(!svc::addFavorite(svc::be(tb), QJsonObject{{"itemId", "nope"}}).ok);
    }

    void undoRestoresFavoriteAndAlbum()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("7", "g.gif"))
                               .data.toObject().value("itemId").toString();
        // An album membership as the collections service writes it.
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into albums (id, name, created_at, updated_at) values ('al', 'A', 1, 1)"));
            QVERIFY(q.exec("insert into album_items (album_id, item_id, added_at) values ('al', '" + id + "', 42)"));
        });
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QStringList paths;
            QVERIFY(panbooru::backend::library::removeMemberships(
                db, {{id, "favorite", {}}, {id, "album", "al"}}, QDateTime::currentMSecsSinceEpoch(), &paths));
        });
        QCOMPARE(scalar(tb, "select count(*) from favorites").toInt(), 0);
        QCOMPARE(scalar(tb, "select count(*) from album_items").toInt(), 0);
        const QString removal = scalar(tb, "select id from removal_actions").toString();
        QVERIFY(!removal.isEmpty());

        const Result page = svc::favoritesPage(svc::be(tb), "", "Newest");
        QVERIFY(page.ok);
        QCOMPARE(svc::currentRemoval(svc::be(tb)), removal);
        QCOMPARE(page.data.toObject().value("favorites").toArray().size(), 0);

        QSignalSpy changed(tb.backend.get(), &Backend::changed);
        const Result undo = svc::undoRemoval(svc::be(tb), removal);
        QVERIFY(undo.ok);
        QCOMPARE(scalar(tb, "select count(*) from favorites").toInt(), 1);
        QCOMPARE(scalar(tb, "select added_at from album_items where album_id = 'al'").toInt(), 42);
        bool albums = false;
        for (const auto &args : changed)
            albums |= args.at(0).toString() == "albums";
        QVERIFY(albums);
    }

    void expiredRemovalCannotBeUndone()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("9", "i.png"))
                               .data.toObject().value("itemId").toString();
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QStringList paths;
            QVERIFY(panbooru::backend::library::removeMemberships(db, {{id, "favorite", {}}}, 1000, &paths));
        });
        const QString removal = scalar(tb, "select id from removal_actions").toString();
        QCOMPARE(svc::undoRemoval(svc::be(tb), removal).status, 404);
        QCOMPARE(svc::undoRemoval(svc::be(tb), "unknown").status, 404);
        // Expiry purged the orphaned item.
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 0);
    }

    void undoWithinHold()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("8", "h.mp4"))
                               .data.toObject().value("itemId").toString();
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into albums (id, name, created_at, updated_at) values ('al', 'A', 1, 1)"));
            QVERIFY(q.exec("insert into album_items (album_id, item_id, added_at) values ('al', '" + id + "', 42)"));
        });
        QCOMPARE(svc::removeFavorite(svc::be(tb), id).status, 200);
        // Delete the album membership through the shared SQL path with the real clock, replacing
        // nothing: the first removal is replaced by this one (single open removal).
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QStringList paths;
            QVERIFY(panbooru::backend::library::removeMemberships(
                db, {{id, "album", "al"}}, QDateTime::currentMSecsSinceEpoch(), &paths));
        });
        // The favorite removal was replaced, but the item is still held by the album removal.
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        const QString removal = scalar(tb, "select id from removal_actions").toString();
        const Result undo = svc::undoRemoval(svc::be(tb), removal);
        QVERIFY(undo.ok);
        QVERIFY(undo.data.toObject().value("restored").toBool());
        QCOMPARE(scalar(tb, "select added_at from album_items where album_id = 'al'").toInt(), 42);
        QCOMPARE(scalar(tb, "select count(*) from removal_actions").toInt(), 0);
    }

    void newRemovalPurgesPreviousItems()
    {
        TestBackend tb;
        const QString a = svc::addFavorite(svc::be(tb), post("1", "1.png"))
                              .data.toObject().value("itemId").toString();
        const QString b = svc::addFavorite(svc::be(tb), post("2", "2.png"))
                              .data.toObject().value("itemId").toString();
        QVERIFY(svc::removeFavorite(svc::be(tb), a).ok);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 2);
        QVERIFY(svc::removeFavorite(svc::be(tb), b).ok);
        // Removing b replaced the removal of a: a is gone for good.
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 1);
    }

    void searchQueryInPageData()
    {
        TestBackend tb;
        svc::addFavorite(svc::be(tb), post("1", "1.png", {"solo", "blue_hair"}));
        svc::addFavorite(svc::be(tb), post("2", "2.png", {"duo"}));
        Result r = svc::favoritesPage(svc::be(tb), "solo", "Oldest");
        QJsonObject page = r.data.toObject();
        QCOMPARE(page.value("favorites").toArray().size(), 1);
        QVERIFY(page.value("searched").toBool());
        const QJsonObject item = page.value("favorites").toArray().at(0).toObject();
        QCOMPARE(item.value("src").toString().startsWith("/api/library/originals/"), true);
        QVERIFY(item.value("mediaRef").toString().startsWith("i:"));
        QVERIFY(!item.contains("fileUrl"));
        QVERIFY(!QJsonDocument(item).toJson().contains("gelbooru.com"));

        r = svc::favoritesPage(svc::be(tb), "a or b");
        page = r.data.toObject();
        QCOMPARE(page.value("favorites").toArray().size(), 0);
        QVERIFY(!page.value("explanation").toString().isEmpty());

        r = svc::favoritesPage(svc::be(tb));
        QVERIFY(!r.data.toObject().value("searched").toBool());
        QCOMPARE(r.data.toObject().value("favorites").toArray().size(), 2);
    }

    void layoutProviders()
    {
        TestBackend tb;
        int owner = 0;
        panbooru::backend::registerLayoutProvider(
            "test", [](std::function<void(QJsonObject)> cb) { cb({{"albums", QJsonArray{1}}}); }, &owner);
        QJsonObject layout;
        bool collected = false;
        panbooru::backend::collectLayout([&](QJsonObject l) {
            layout = l;
            collected = true;
        });
        QTRY_VERIFY(collected);
        QVERIFY(layout.value("authenticated").toBool());
        QCOMPARE(layout.value("albums").toArray().size(), 1);
        QVERIFY(layout.contains("removalId"));
        panbooru::backend::unregisterLayoutProviders(&owner);
    }
};

QTEST_MAIN(TstLibraryItems)
#include "tst_libraryitems.moc"
