#include <QtTest>

#include "backend/jobs/exportservice.h"
#include "backend/library/itemstore.h"
#include "backend/library/removal.h"
#include "backend/source/gelboorunormalize.h"
#include "backendtestutil.h"
#include "jobsfakes.h"
#include "store/migrations.h"
#include "store/tagdecode.h"
#include "svccall.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QSqlError>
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

const QString kMd5A = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const QString kMd5B = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

/// The keys a `lookupFavorites` reply names, each with its item id.
QHash<QString, QString> favoriteKeys(const Result &r)
{
    QHash<QString, QString> out;
    for (const QJsonValue &v : r.data.toObject().value("favorites").toArray())
        out.insert(v.toObject().value("remoteId").toString(),
                   v.toObject().value("itemId").toString());
    return out;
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

    static QString savedId(const Result &r)
    {
        return r.ok ? r.data.toObject().value("itemId").toString() : QString();
    }

private slots:
    // Copy MD5 reads it from the listed post; a post whose file is unknown has no key.
    void listedItemsCarryTheirMd5()
    {
        TestBackend tb;
        QVERIFY(svc::addFavorite(svc::be(tb), post("100", kMd5A + ".jpg")).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), post("101", "a.jpg")).ok);
        QHash<QString, QJsonObject> byKey;
        for (const QJsonValue &v :
             svc::favoritesPage(svc::be(tb)).data.toObject().value("favorites").toArray())
            byKey.insert(v.toObject().value("remoteId").toString(), v.toObject());
        QCOMPARE(byKey.size(), 2);
        QCOMPARE(byKey.value("100").value("md5").toString(), kMd5A);
        QVERIFY(!byKey.value("101").contains("md5"));
    }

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
        QCOMPARE(bad.code, QString("BAD_REQUEST"));

        const Result lookup = svc::lookupFavorites(svc::be(tb), {"100", "999"});
        const QJsonArray found = lookup.data.toObject().value("favorites").toArray();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.at(0).toObject().value("itemId"), data.value("itemId"));

        const Result sug = svc::favoriteSuggestions(svc::be(tb), "so");
        QCOMPARE(sug.data.toObject().value("suggestions").toArray().at(0).toObject().value("name").toString(),
                 QString("solo"));

        const QString id = data.value("itemId").toString();
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        QCOMPARE(svc::removeFavorite(svc::be(tb), id).code, QString("NOT_FOUND"));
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
        QCOMPARE(svc::undoRemoval(svc::be(tb), removal).code, QString("NOT_FOUND"));
        QCOMPARE(svc::undoRemoval(svc::be(tb), "unknown").code, QString("NOT_FOUND"));
        // Expiry purged the orphaned item.
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 0);
    }

    // G169: Undo is refused while a backup runs, so that time does not use up the minute a removal
    // can be undone for ("You can undo this for a minute").
    void backupDoesNotUseUpTheUndoTime()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("9", "i.png"))
                               .data.toObject().value("itemId").toString();
        const QString file = tb.backend->paths().root + "/originals/9.png";
        QDir().mkpath(tb.backend->paths().originals());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("x") == 1);
        f.close();
        const qint64 end = QDateTime::currentMSecsSinceEpoch() + 3000; // 57 s of the minute are over
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        const QString removal = svc::currentRemoval(svc::be(tb));
        QVERIFY(!removal.isEmpty());
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into media_objects (id, content_hash, relative_path, state) values "
                           "('m', 'h', 'originals/9.png', 'ready')"));
            QVERIFY(q.exec("update saved_items set media_id = 'm'"));
            QVERIFY(q.exec(QString("update removal_actions set expires_at = %1").arg(end)));
        });

        tb.backend->setMaintenance(true);
        QVERIFY(QDateTime::currentMSecsSinceEpoch() < end);
        const bool undone = svc::undoRemoval(svc::be(tb), removal).ok; // refused today
        QTRY_VERIFY_WITH_TIMEOUT(QDateTime::currentMSecsSinceEpoch() > end, 10000);
        tb.backend->setMaintenance(false);
        const Result undo = svc::undoRemoval(svc::be(tb), removal);
        QVERIFY2(undone || undo.ok, qPrintable(undo.code + ": " + undo.message));
        QCOMPARE(scalar(tb, "select count(*) from favorites").toInt(), 1);
        QVERIFY(QFileInfo::exists(file));
    }

    // G96b: an expired removal whose purge can't be stored (a full disk) is still in the library,
    // so its files stay.
    void failedPurgeKeepsTheFiles()
    {
        TestBackend tb;
        const QString id = svc::addFavorite(svc::be(tb), post("9", "i.png"))
                               .data.toObject().value("itemId").toString();
        const QString file = tb.backend->paths().root + "/originals/9.png";
        QDir().mkpath(tb.backend->paths().originals());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("x") == 1);
        f.close();
        const auto sql = [&](const QString &statement) {
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                QVERIFY2(q.exec(statement), qPrintable(statement));
            });
        };
        sql("insert into media_objects (id, content_hash, relative_path, state) values ('m', 'h', "
            "'originals/9.png', 'ready')");
        sql("update saved_items set media_id = 'm'");
        QVERIFY(svc::removeFavorite(svc::be(tb), id).ok);
        sql("update removal_actions set expires_at = 1");
        // Stands in for the full disk: a deferred constraint, which SQLite reports at COMMIT.
        sql("create table t_parent (id integer primary key)");
        sql("create table t_child (ref integer references t_parent (id) deferrable initially deferred)");
        sql("create trigger t_break after delete on saved_items begin insert into t_child values (1); end");

        QVERIFY(svc::currentRemoval(svc::be(tb)).isEmpty());
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        QVERIFY(QFileInfo::exists(file));

        // The next look purges it.
        sql("drop trigger t_break");
        QVERIFY(svc::currentRemoval(svc::be(tb)).isEmpty());
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 0);
        QVERIFY(!QFileInfo::exists(file));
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
        QCOMPARE(svc::removeFavorite(svc::be(tb), id).ok, true);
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

    // G107: a post shown by the ref of an item that was purged since is saved like any other.
    void purgedItemIsSavedFromThePost()
    {
        TestBackend tb;
        const auto purged = [&](const QString &id, const QString &rating) {
            QJsonObject body = post(id, id + ".png");
            body["rating"] = rating;
            body["previewUrl"] = "https://img4.gelbooru.com/thumbnails/aa/bb/" + id + ".jpg";
            const QString item = svc::addFavorite(svc::be(tb), body)
                                     .data.toObject().value("itemId").toString();
            QStringList paths;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                panbooru::backend::library::removeMemberships(db, {{item, "favorite", {}}}, 1000,
                                                              &paths);
                panbooru::backend::library::expireRemovals(db, 1000 + 60'000);
            });
            // As Explore sends it: without a URL.
            body.remove("fileUrl");
            body.remove("previewUrl");
            body["mediaRef"] = "i:" + item;
            body["previewRef"] = "i:" + item;
            return body;
        };
        const QJsonObject favorite = purged("1", "general");
        const QJsonObject inAlbum = purged("2", "general");
        const QJsonObject hidden = purged("3", "explicit");
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 0);

        QVERIFY(!svc::addFavorite(svc::be(tb), QJsonObject{{"mediaRef", favorite["mediaRef"]}}).ok);
        tb.backend->setSafeMode(true);
        QVERIFY(!svc::addFavorite(svc::be(tb), hidden).ok);
        const Result saved = svc::addFavorite(svc::be(tb), favorite);
        QVERIFY2(saved.ok, qPrintable(saved.message));
        tb.backend->setSafeMode(false);
        const QJsonObject snapshot =
            QJsonDocument::fromJson(scalar(tb, "select snapshot from post_snapshots").toByteArray())
                .object();
        QCOMPARE(snapshot.value("remoteId").toString(), QString("1"));
        QCOMPARE(snapshot.value("fileUrl").toString(),
                 QString("https://img4.gelbooru.com/images/aa/bb/1.png"));
        QCOMPARE(snapshot.value("previewUrl").toString(),
                 QString("https://img4.gelbooru.com/thumbnails/aa/bb/1.jpg"));

        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "A"}})
                                  .data.toObject().value("id").toString();
        const Result added = svc::addAlbumItem(svc::be(tb), album, inAlbum);
        QVERIFY2(added.ok, qPrintable(added.message));
        QCOMPARE(scalar(tb, "select remote_id from saved_items join album_items on "
                            "album_items.item_id = saved_items.id").toString(), QString("2"));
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

        // Local meta-tags read the stored snapshot (remoteId, score, size, file name).
        const QString md5 = "0123456789abcdef0123456789abcdef";
        svc::addFavorite(svc::be(tb), post("30", md5 + ".jpg", {"meta"}));
        for (const auto &[query, count] :
             QList<QPair<QString, int>>{{"meta id:30", 1}, {"meta id:>30", 0}, {"meta score:>=5", 1},
                                        {"meta width:800 height:<601", 1}, {"meta md5:0123*", 1},
                                        {"meta rating:general", 1}, {"m*a", 1}}) {
            r = svc::favoritesPage(svc::be(tb), query);
            QVERIFY2(r.data.toObject().value("explanation").toString().isEmpty(), qPrintable(query));
            QCOMPARE(r.data.toObject().value("favorites").toArray().size(), count);
        }

        r = svc::favoritesPage(svc::be(tb), "a or b");
        page = r.data.toObject();
        QCOMPARE(page.value("favorites").toArray().size(), 0);
        QVERIFY(!page.value("explanation").toString().isEmpty());

        r = svc::favoritesPage(svc::be(tb));
        QVERIFY(!r.data.toObject().value("searched").toBool());
        QCOMPARE(r.data.toObject().value("favorites").toArray().size(), 3);
    }

    // Bug hunt F15: items saved before tag entities were decoded (or imported from the legacy
    // library) keep Gelbooru's escaped tag names. Once the library is upgraded (migration 11),
    // saving the same post again from a fresh (decoded) response must find that item, not create
    // a second one with a second job.
    void resavingPostWithEscapedStoredTagsDedupes()
    {
        TestBackend tb;
        const Result old = svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"girls&#039;_frontline", "solo"}));
        QVERIFY(old.ok);
        // The item above is what a library written before 22a26db holds: run its upgrade again.
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QString err;
            QVERIFY2(panbooru::store::decodeStoredTags(db, &err), qPrintable(err));
        });

        const QJsonObject raw{{"post", QJsonArray{QJsonObject{{"id", 100},
                                                                {"tags", "girls&#039;_frontline solo"},
                                                                {"width", 800},
                                                                {"height", 600},
                                                                {"rating", "general"},
                                                                {"file_url", "https://img4.gelbooru.com/images/aa/bb/a.jpg?x=1"}}}}};
        const auto posts = gelbooru::normalizePosts(raw);
        QCOMPARE(posts.size(), 1);
        QStringList fresh;
        for (const QJsonValue &t : posts.first().json.value("tags").toArray())
            fresh << t.toString();
        QVERIFY(fresh.contains("girls'_frontline"));
        const Result again = svc::addFavorite(svc::be(tb), post("100", "a.jpg", fresh));
        QVERIFY(again.ok);
        QCOMPARE(scalar(tb, "select count(*) from saved_items where remote_id = '100'").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 1);
    }

    // Review focus 3: favoriting `rule34.xxx:5` must not mark Gelbooru's `5`.
    void sameNumberOnTwoBoorusIsTwoPosts()
    {
        TestBackend tb;
        tb.backend->postHashes().remember("rule34.xxx:5", kMd5A);
        const Result saved = svc::addFavorite(svc::be(tb), post("rule34.xxx:5", "r5.jpg"));
        QVERIFY(saved.ok);
        const QString item = saved.data.toObject().value("itemId").toString();

        QHash<QString, QString> found =
            favoriteKeys(svc::lookupFavorites(svc::be(tb), {"5", "rule34.xxx:5"}));
        QCOMPARE(found.keys(), QStringList{"rule34.xxx:5"});
        QCOMPARE(found.value("rule34.xxx:5"), item);
        QCOMPARE(scalar(tb, "select md5 from saved_items").toString(), kMd5A);

        // Gelbooru's 5 is another file: another item.
        tb.backend->postHashes().remember("5", kMd5B);
        const Result gelbooru = svc::addFavorite(svc::be(tb), post("5", "g5.jpg"));
        QVERIFY(gelbooru.ok);
        QVERIFY(gelbooru.data.toObject().value("itemId").toString() != item);
        found = favoriteKeys(svc::lookupFavorites(svc::be(tb), {"5", "rule34.xxx:5"}));
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.value("5"), gelbooru.data.toObject().value("itemId").toString());
        QCOMPARE(found.value("rule34.xxx:5"), item);
    }

    void sameFileFromAnotherBooruIsTheSameItem()
    {
        TestBackend tb;
        // Gelbooru names its files by md5.
        const Result saved = svc::addFavorite(svc::be(tb), post("5", kMd5A + ".jpg"));
        QVERIFY(saved.ok);
        const QString item = saved.data.toObject().value("itemId").toString();
        tb.backend->postHashes().remember("rule34.xxx:9", kMd5A);

        const QHash<QString, QString> found =
            favoriteKeys(svc::lookupFavorites(svc::be(tb), {"rule34.xxx:9", "rule34.xxx:10"}));
        QCOMPARE(found.keys(), QStringList{"rule34.xxx:9"});
        QCOMPARE(found.value("rule34.xxx:9"), item);

        QSignalSpy deltas(tb.backend.get(), &Backend::delta);
        const Result again = svc::addFavorite(svc::be(tb), post("rule34.xxx:9", "other-name.jpg"));
        QVERIFY(again.ok);
        QCOMPARE(again.data.toObject().value("itemId").toString(), item);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 1);
        QCOMPARE(deltas.size(), 1);
        QCOMPARE(deltas.at(0).at(0).value<LibraryDelta>().remoteId, QString("rule34.xxx:9"));

        // The same booru keeps today's behavior: another post with that file is another item.
        tb.backend->postHashes().remember("6", kMd5A);
        const Result sameBooru = svc::addFavorite(svc::be(tb), post("6", "six.jpg"));
        QVERIFY(sameBooru.ok);
        QVERIFY(sameBooru.data.toObject().value("itemId").toString() != item);
    }

    // Gelbooru's tags change after a post was saved: saving it again finds the item by its id.
    void changedTagsReuseTheItem()
    {
        TestBackend tb;
        const QString item = savedId(svc::addFavorite(svc::be(tb), post("100", kMd5A + ".jpg", {"solo"})));
        QVERIFY(!item.isEmpty());
        const QString hash = scalar(tb, "select metadata_hash from saved_items").toString();
        const QString snapshot = scalar(tb, "select snapshot from post_snapshots").toString();

        const QJsonObject changed = post("100", kMd5A + ".jpg", {"solo", "hat"});
        QCOMPARE(savedId(svc::addFavorite(svc::be(tb), changed)), item);
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "A"}})
                                  .data.toObject().value("id").toString();
        QCOMPARE(savedId(svc::addAlbumItem(svc::be(tb), album, changed)), item);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from favorites").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from album_items").toInt(), 1);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 1);
        // The item keeps what it was saved with; new tags are the metadata refresh's work.
        QCOMPARE(scalar(tb, "select metadata_hash from saved_items").toString(), hash);
        QCOMPARE(scalar(tb, "select count(*) from post_snapshots").toInt(), 1);
        QCOMPARE(scalar(tb, "select snapshot from post_snapshots").toString(), snapshot);
    }

    // Another file under the same id: both are kept, and each later save finds its own.
    void replacedFileIsAnotherItem()
    {
        TestBackend tb;
        const QString first = savedId(svc::addFavorite(svc::be(tb), post("100", kMd5A + ".jpg", {"solo"})));
        // The new file saved from another booru doesn't stand in for it either.
        tb.backend->postHashes().remember("rule34.xxx:9", kMd5B);
        const QString other = savedId(svc::addFavorite(svc::be(tb), post("rule34.xxx:9", "r.jpg")));
        const QString second = savedId(svc::addFavorite(svc::be(tb), post("100", kMd5B + ".jpg", {"solo"})));
        QVERIFY(!second.isEmpty());
        QVERIFY(second != first && second != other);
        QCOMPARE(scalar(tb, "select md5 from saved_items where id = '" + first + "'").toString(), kMd5A);
        QCOMPARE(savedId(svc::addFavorite(svc::be(tb), post("100", kMd5A + ".jpg", {"hat"}))), first);
        QCOMPARE(savedId(svc::addFavorite(svc::be(tb), post("100", kMd5B + ".jpg", {"hat"}))), second);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 3);
    }

    // The post's own item goes before the same file of another booru, also under changed tags.
    void ownItemGoesBeforeAnotherBoorusFile()
    {
        TestBackend tb;
        const QString other = savedId(svc::addFavorite(svc::be(tb), post("tbib.org:1", "x.jpg")));
        const QString own = savedId(svc::addFavorite(svc::be(tb), post("5", kMd5A + ".jpg", {"solo"})));
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set md5 = '" + kMd5A + "', saved_at = 1 where id = '" +
                           other + "'"));
        });
        QCOMPARE(savedId(svc::addFavorite(svc::be(tb), post("5", kMd5A + ".jpg", {"hat"}))), own);
        // A post that isn't saved itself is the same file of another booru, the oldest.
        tb.backend->postHashes().remember("rule34.xxx:9", kMd5A);
        QCOMPARE(savedId(svc::addFavorite(svc::be(tb), post("rule34.xxx:9", "r.jpg", {"hat"}))), other);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 2);
    }

    // Libraries may hold several items of one post, from before saves looked it up by id.
    void savedTwiceAlreadyPicksOneItem()
    {
        TestBackend tb;
        const QString a = savedId(svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"solo"})));
        const QString b = savedId(svc::addFavorite(svc::be(tb), post("101", "a.jpg", {"hat"})));
        library::PostMetadata m;
        m.remoteId = "100";
        m.tags = QStringList{"hat"};
        m.width = 800;
        m.height = 600;
        m.fileUrl = "https://img4.gelbooru.com/images/aa/bb/a.jpg";
        const auto exec = [&](const QString &sql) {
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                QVERIFY2(q.exec(sql), qPrintable(q.lastError().text()));
            });
        };
        exec("update saved_items set remote_id = '100', saved_at = 1, metadata_hash = '" +
             library::metadataHash(m) + "' where id = '" + b + "'");
        exec("update saved_items set saved_at = 2 where id = '" + a + "'");

        const auto save = [&](const QString &file, const QString &tag) {
            return savedId(svc::addFavorite(svc::be(tb), post("100", file, {tag})));
        };
        QCOMPARE(save("a.jpg", "solo"), a); // the exact one
        QCOMPARE(save("a.jpg", "hat"), b);
        QCOMPARE(save("a.jpg", "new"), b); // else the oldest
        exec("update saved_items set saved_at = 1");
        QCOMPARE(save("a.jpg", "new"), qMin(a, b));
        // One known to have this file goes before an older one whose file is unknown.
        exec("update saved_items set saved_at = 3, md5 = '" + kMd5A + "' where id = '" + a + "'");
        QCOMPARE(save(kMd5A + ".jpg", "new"), a);
        QCOMPARE(save(kMd5B + ".jpg", "new"), b);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 2);
    }

    // An item whose file's md5 is unknown takes the facts about the file only when it is the same.
    void unknownFileKeepsNoFactsOfAnother()
    {
        TestBackend tb;
        const auto save = [&](const QString &file, const QString &tag) {
            QJsonObject p = post("100", file, {tag});
            p.insert("fileSize", 1234);
            p.insert("postedAt", 5000);
            tb.backend->postHashes().remember("100", kMd5A);
            return savedId(svc::addFavorite(svc::be(tb), p));
        };
        const QString item = savedId(svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"solo"})));
        QCOMPARE(save("b.jpg", "hat"), item);
        QVERIFY(scalar(tb, "select md5 from saved_items").isNull());
        QVERIFY(!scalar(tb, "select snapshot from post_snapshots").toString().contains("fileSize"));
        QCOMPARE(scalar(tb, "select posted_at from saved_items").toLongLong(), 5000);

        QCOMPARE(save("a.jpg", "hat"), item);
        QCOMPARE(scalar(tb, "select md5 from saved_items").toString(), kMd5A);
        QVERIFY(scalar(tb, "select snapshot from post_snapshots").toString().contains("\"fileSize\":1234"));
    }

    void savedRowsNameTheirBooru()
    {
        TestBackend tb;
        QJsonObject p = post("rule34.xxx:9", "r9.jpg");
        p.insert("postedAt", 1700000000000.0);
        QSignalSpy deltas(tb.backend.get(), &Backend::delta);
        const Result saved = svc::addFavorite(svc::be(tb), p);
        QVERIFY(saved.ok);
        const QString item = saved.data.toObject().value("itemId").toString();
        QCOMPARE(scalar(tb, "select source || ' ' || remote_id from saved_items").toString(),
                 QString("rule34.xxx 9"));
        QCOMPARE(scalar(tb, "select source || ' ' || remote_id from post_snapshots").toString(),
                 QString("rule34.xxx 9"));
        QCOMPARE(scalar(tb, "select json_extract(snapshot, '$.remoteId') from post_snapshots")
                     .toString(),
                 QString("9"));
        QCOMPARE(scalar(tb, "select posted_at from saved_items").toLongLong(), 1700000000000LL);
        QCOMPARE(deltas.at(0).at(0).value<LibraryDelta>().remoteId, QString("rule34.xxx:9"));

        const QJsonArray favorites =
            svc::favoritesPage(svc::be(tb)).data.toObject().value("favorites").toArray();
        QCOMPARE(favorites.size(), 1);
        QCOMPARE(favorites.at(0).toObject().value("remoteId").toString(), QString("rule34.xxx:9"));
        using ById = void (library::ItemService::*)(const QStringList &, Reply);
        const QJsonArray byId =
            tb.run(static_cast<ById>(&library::ItemService::itemsById), QStringList{item})
                .data.toObject()
                .value("items")
                .toArray();
        QCOMPARE(byId.at(0).toObject().value("remoteId").toString(), QString("rule34.xxx:9"));

        deltas.clear();
        QVERIFY(svc::removeFavorite(svc::be(tb), item).ok);
        QCOMPARE(deltas.at(0).at(0).value<LibraryDelta>().remoteId, QString("rule34.xxx:9"));
    }

    // Export by post key: the post's own item, else the same file from another booru.
    void exportFindsItemsByKey()
    {
        TestBackend tb;
        QVERIFY(svc::addFavorite(svc::be(tb), post("5", kMd5A + ".jpg")).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), post("rule34.xxx:5", "r5.jpg")).ok);
        tb.backend->postHashes().remember("tbib.org:7", kMd5A);
        const auto omitted = [&](const QJsonArray &ids) {
            QStringList out;
            bool done = false;
            tb.backend->service<ExportService>()->run(
                QJsonObject{{"itemIds", ids}}, tb.dir.path() + "/out.zip", this, [](qint64, qint64) {},
                [&](const ExportOutcome &o) {
                    out = o.omitted;
                    done = true;
                });
            if (!QTest::qWaitFor([&] { return done; }, 8000))
                qFatal("export did not finish");
            out.sort();
            return out;
        };
        // No originals are stored: each item shows up as its file name.
        QCOMPARE(omitted({"rule34.xxx:5"}), QStringList{"r5.jpg"});
        QCOMPARE(omitted({"5"}), QStringList{kMd5A + ".jpg"});
        QCOMPARE(omitted({"tbib.org:7"}), QStringList{kMd5A + ".jpg"});
        QCOMPARE(omitted({"tbib.org:8"}), QStringList{"tbib.org:8"});
    }

    void postHashesKeepValidMd5s()
    {
        PostHashes hashes;
        hashes.remember("1", kMd5A.toUpper());
        hashes.remember("2", "not-an-md5");
        hashes.remember("", kMd5B);
        QCOMPARE(hashes.md5("1"), kMd5A);
        QCOMPARE(hashes.md5("2"), QString());
        QCOMPARE(hashes.md5(""), QString());
        hashes.remember("1", kMd5B); // the newest answer wins
        QCOMPARE(hashes.md5("1"), kMd5B);
        for (int i = 0; i < PostHashes::kCapacity; ++i)
            hashes.remember("x" + QString::number(i), kMd5A);
        QCOMPARE(hashes.md5("1"), QString()); // the oldest is forgotten first
        QCOMPARE(hashes.md5("x0"), kMd5A);
    }

    // R4: a new save gets its upload date, estimated like migration 12 for an undated Gelbooru
    // post.
    void newSavesKnowTheirUploadDate()
    {
        TestBackend tb;
        QJsonObject dated = post("10", "a.jpg");
        dated.insert("postedAt", 1000.0);
        QVERIFY(svc::addFavorite(svc::be(tb), dated).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), post("20", "b.jpg")).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), post("rule34.xxx:30", "c.jpg")).ok);
        QCOMPARE(
            scalar(tb, "select posted_at from saved_items where remote_id = '20'").toLongLong(),
            1000LL);
        QVERIFY(scalar(tb, "select posted_at from saved_items where remote_id = '30'").isNull());
        QCOMPARE(scalar(tb, "select count(*) from saved_items where md5 is not null").toInt(), 0);
    }

    // G7: an estimated upload date gives way to the real one once the post is saved with it.
    void realUploadDateReplacesTheEstimate()
    {
        TestBackend tb;
        tb.backend->setFetcher(std::make_unique<FakeFetcher>());
        const auto save = [&](const QString &id, std::optional<double> postedAt) {
            QJsonObject p = post(id, id + ".jpg");
            if (postedAt)
                p.insert("postedAt", *postedAt);
            QVERIFY(svc::addFavorite(svc::be(tb), p).ok);
        };
        save("10", 1000);
        save("20", std::nullopt); // estimated from post 10
        save("15", 1500);
        save("20", 2000);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 3);
        QStringList newest;
        for (const QJsonValue &v : svc::favoritesPage(svc::be(tb), {}, "Newest")
                                       .data.toObject()
                                       .value("favorites")
                                       .toArray())
            newest << v.toObject().value("remoteId").toString();
        QCOMPARE(newest, (QStringList{"20", "15", "10"}));
    }

    // Only Gelbooru names its files by md5: elsewhere the name is not trusted (TBIB, part of
    // rule34.xxx), the md5 comes from the source service or from hashing the original.
    void fileNamesAreMd5OnlyOnGelbooru()
    {
        TestBackend tb;
        QVERIFY(svc::addFavorite(svc::be(tb), post("40", kMd5A + ".jpg")).ok);
        QVERIFY(svc::addFavorite(svc::be(tb), post("tbib.org:41", kMd5B + ".jpg")).ok);
        tb.backend->postHashes().remember("rule34.xxx:42", kMd5B);
        QVERIFY(svc::addFavorite(svc::be(tb), post("rule34.xxx:42", kMd5A + ".jpg")).ok);
        QCOMPARE(scalar(tb, "select md5 from saved_items where remote_id = '40'").toString(),
                 kMd5A);
        QVERIFY(scalar(tb, "select md5 from saved_items where remote_id = '41'").isNull());
        QCOMPARE(scalar(tb, "select md5 from saved_items where remote_id = '42'").toString(),
                 kMd5B);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 3);
    }

    // Ruling: an md5 match counts only between different boorus. Two Gelbooru posts with one file
    // stay two posts, in lookups as in saves.
    void sameFileOnOneBooruIsTwoPosts()
    {
        TestBackend tb;
        const Result five = svc::addFavorite(svc::be(tb), post("5", kMd5A + ".jpg"));
        QVERIFY(five.ok);
        tb.backend->postHashes().remember("6", kMd5A);
        QVERIFY(favoriteKeys(svc::lookupFavorites(svc::be(tb), {"6"})).isEmpty());
        QHash<QString, QString> items;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            items = library::itemsForPosts(db, {{"6", kMd5A}, {"rule34.xxx:6", kMd5A}});
        });
        QCOMPARE(items.keys(), QStringList{"rule34.xxx:6"});
    }

    // Ids are not comparable between boorus: Newest goes by upload date.
    void newestOrdersByUploadDateAcrossBoorus()
    {
        TestBackend tb;
        const auto save = [&](const QString &key, double postedAt) {
            QJsonObject p = post(key, QString(key).replace(u':', u'_') + ".jpg");
            p.insert("postedAt", postedAt);
            QVERIFY(svc::addFavorite(svc::be(tb), p).ok);
        };
        save("900", 1000);
        save("rule34.xxx:5", 3000);
        save("901", 2000);
        const auto order = [&](const QString &sort) {
            QStringList keys;
            for (const QJsonValue &v : svc::favoritesPage(svc::be(tb), {}, sort)
                                           .data.toObject()
                                           .value("favorites")
                                           .toArray())
                keys << v.toObject().value("remoteId").toString();
            return keys;
        };
        QCOMPARE(order("Newest"), (QStringList{"rule34.xxx:5", "901", "900"}));
        QCOMPARE(order("Oldest"), (QStringList{"900", "901", "rule34.xxx:5"}));
    }

    // A library that already holds one file twice: the shown copy's own item wins, else the oldest.
    void itemsForPostsPrefersThatPostThenTheOldest()
    {
        TestBackend tb;
        const QString older = svc::addFavorite(svc::be(tb), post("tbib.org:1", "x.jpg"))
                                  .data.toObject()
                                  .value("itemId")
                                  .toString();
        const QString newer = svc::addFavorite(svc::be(tb), post("rule34.xxx:9", "y.jpg"))
                                  .data.toObject()
                                  .value("itemId")
                                  .toString();
        QHash<QString, QString> items;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set md5 = '" + kMd5A + "'"));
            QVERIFY(q.exec("update saved_items set saved_at = 1 where id = '" + older + "'"));
            items = library::itemsForPosts(db, {{"rule34.xxx:9", kMd5A},
                                                {"xbooru.com:3", kMd5A},
                                                {"xbooru.com:4", kMd5B},
                                                {"tbib.org:1", QString()},
                                                {"5", QString()}});
        });
        QCOMPARE(items.size(), 3);
        QCOMPARE(items.value("rule34.xxx:9"), newer);
        QCOMPARE(items.value("xbooru.com:3"), older);
        QCOMPARE(items.value("tbib.org:1"), older);
    }

    // Step 7: originals saved before md5 was stored get it from their bytes, at startup and in the
    // background. A missing file is skipped, not retried in a loop.
    void originalsWithoutMd5AreHashed()
    {
        QTemporaryDir dir;
        const DataPaths paths{dir.path() + "/data", dir.path() + "/cache"};
        const QByteArray bytes = "not really a picture";
        const QByteArray other = "another picture";
        const auto md5Hex = [](const QByteArray &b) {
            return QString::fromLatin1(
                QCryptographicHash::hash(b, QCryptographicHash::Md5).toHex());
        };
        {
            Backend be(paths);
            QString err;
            QVERIFY2(be.open(&err), qPrintable(err));
            QVERIFY(QDir().mkpath(paths.originals()));
            for (const auto &[name, content] :
                 {std::pair{"a.jpg", bytes}, std::pair{"d.jpg", other}}) {
                QFile file(paths.originals() + "/" + name);
                QVERIFY(file.open(QIODevice::WriteOnly));
                file.write(content);
            }
            // Items are hashed in id order: the missing file of "b" comes before "c" and "d".
            be.db().runBlocking([&](QSqlDatabase &db) {
                const auto item = [&](const QString &id, const QString &source,
                                      const QVariant &media) {
                    QSqlQuery q(db);
                    q.prepare("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                              "snapshot_id, source, remote_id, media_id, retention_state) values "
                              "(?, ?, 1, 1, ?, ?, ?, ?, 'retained')");
                    for (const QVariant &v :
                         QVariantList{id, "h-" + id, "s-" + id, source, id, media})
                        q.addBindValue(v);
                    QVERIFY2(q.exec(), qPrintable(id));
                    q.prepare(
                        "insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                        "fetched_at) values (?, ?, '{}', ?, ?, 1)");
                    for (const QVariant &v : QVariantList{"s-" + id, id, source, id})
                        q.addBindValue(v);
                    QVERIFY2(q.exec(), qPrintable(id));
                };
                QSqlQuery q(db);
                QVERIFY(q.exec("insert into media_objects values ('m1', 'h1', 'originals/a.jpg', "
                               "'image/jpeg', 20, 1, 'ready')"));
                QVERIFY(
                    q.exec("insert into media_objects values ('m2', 'h2', 'originals/gone.jpg', "
                           "'image/jpeg', 20, 1, 'ready')"));
                QVERIFY(q.exec("insert into media_objects values ('m4', 'h4', 'originals/d.jpg', "
                               "'image/jpeg', 15, 1, 'ready')"));
                item("a", "gelbooru", "m1");
                item("b", "gelbooru", "m2");                                     // its file is gone
                item("c", "gelbooru", QVariant(QMetaType::fromType<QString>())); // no original yet
                item("d", "rule34.xxx", "m4"); // another booru: md5 from its bytes
            });
            be.shutdown();
        }
        Backend be(paths);
        QString err;
        QVERIFY2(be.open(&err), qPrintable(err));
        const auto md5Of = [&](const QString &id) {
            QVariant out;
            be.db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare("select md5 from saved_items where id = ?");
                q.addBindValue(id);
                if (q.exec() && q.next())
                    out = q.value(0);
            });
            return out;
        };
        QTRY_COMPARE(md5Of("a").toString(), md5Hex(bytes));
        // "d" comes after the unreadable "b": hashing went past it.
        QTRY_COMPARE(md5Of("d").toString(), md5Hex(other));
        QVERIFY(md5Of("b").isNull());
        QVERIFY(md5Of("c").isNull());
        be.shutdown();
    }
};

QTEST_MAIN(TstLibraryItems)
#include "tst_libraryitems.moc"
