#include "backend/jobs/backup.h"
#include "backend/jobs/collectionimportservice.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "svccall.h"
#include "jobsfakes.h"
#include "heldsecretstore.h"
#include "store/dbthread.h"

#include <QFileInfo>
#include <QtTest>

using namespace panbooru::backend;
using namespace jobstest;

namespace
{
QJsonObject postBody(int id)
{
    return {{"remoteId", QString::number(id)},
            {"tags", QJsonArray{"cat", QString("tag%1").arg(id)}},
            {"width", 10},
            {"height", 10},
            {"rating", "general"},
            {"fileUrl", QString("https://img3.gelbooru.com/images/ab/cd/%1.jpg").arg(id)}};
}

QJsonObject importBody(const QString &destination, const QString &source, const QString &query = {})
{
    return {{"destination", destination}, {"source", source}, {"query", query}};
}

using FetchHandler = std::function<std::optional<QByteArray>(const QUrlQuery &)>;
} // namespace

class TstCollectionImport : public QObject
{
    Q_OBJECT

    static QString stateOf(Backend &b, const QString &id)
    {
        const Result r = svc::getImport(b, id);
        return r.data.toObject().value("import").toObject().value("state").toString();
    }
    static QString create(Backend &b, const QJsonObject &body)
    {
        const Result r = svc::createImport(b, body);
        if (!r.ok)
            qWarning("create failed: %s %s", qPrintable(r.code), qPrintable(r.message));
        return r.data.toObject().value("import").toObject().value("id").toString();
    }
    static FakeFetcher *install(Backend &b, FetchHandler h)
    {
        auto fake = std::make_unique<FakeFetcher>();
        fake->handler = std::move(h);
        FakeFetcher *raw = fake.get();
        b.setFetcher(std::move(fake));
        return raw;
    }
    static void addBooru(Backend &b, const QString &id)
    {
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == id) {
                const Result r = runOn(b, &BooruRegistry::add, profile, QByteArray());
                QVERIFY2(r.ok, qPrintable(r.message));
                return;
            }
        QFAIL("unknown booru");
    }
    /// Gives every saved item without a file a ready original on disk; their relative paths.
    static QStringList storeOriginals(Backend &b)
    {
        QStringList paths;
        b.db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select id from saved_items where media_id is null");
            QStringList items;
            while (q.next())
                items.append(q.value(0).toString());
            for (const QString &item : std::as_const(items)) {
                const QString path = "originals/" + item + ".jpg";
                QFile file(b.paths().root + "/" + path);
                if (!file.open(QIODevice::WriteOnly) || file.write(item.toUtf8()) < 0)
                    qFatal("cannot write %s", qPrintable(path));
                if (!q.exec(QString("insert into media_objects (id, content_hash, relative_path, mime, "
                                    "byte_size, state) values ('m%1', '%1', '%2', 'image/jpeg', %3, "
                                    "'ready')")
                                .arg(item, path)
                                .arg(item.size())) ||
                    !q.exec(QString("update saved_items set media_id = 'm%1' where id = '%1'").arg(item)))
                    qFatal("%s", qPrintable(q.lastError().text()));
                paths.append(path);
            }
        });
        return paths;
    }
    static int filesOnDisk(const QString &root, const QStringList &paths)
    {
        int n = 0;
        for (const QString &path : paths)
            n += QFileInfo::exists(root + "/" + path);
        return n;
    }
    static FetchHandler searchHandler(int total)
    {
        return [total](const QUrlQuery &q) -> std::optional<QByteArray> {
            return postsPage(q.queryItemValue("pid").toInt(), total);
        };
    }

private slots:
    void searchIntoFavorites()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        QSignalSpy changed(backend.get(), &Backend::changed);
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);

        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
        QCOMPARE(scalar(*backend, "select count(*) from jobs").toInt(), 45);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports").toInt(), 45);
        QCOMPARE(scalar(*backend, "select page_cursor from collection_imports").toInt(), 3);
        QCOMPARE(fake->pids(), (QList<int>{0, 1, 2}));
        QCOMPARE(fake->requests.at(0).queryItemValue("tags", QUrl::FullyDecoded), QString("cat"));
        QCOMPARE(fake->requests.at(0).queryItemValue("limit"), QString("20"));
        QCOMPARE(scalar(*backend, "select count(*) from favorite_import_entries").toInt(), 0);
        bool sawImports = false;
        for (const auto &args : changed)
            sawImports |= args.at(0).toString() == "imports";
        QVERIFY(sawImports);

        const Result view = svc::getImport(*backend, id);
        const QJsonObject imp = view.data.toObject().value("import").toObject();
        QCOMPARE(imp.value("destinationName").toString(), QString("Favorites"));
        QCOMPARE(imp.value("destinationKind").toString(), QString("favorite"));
        QVERIFY(imp.value("albumId").isNull());
        QCOMPARE(imp.value("addedCount").toInt(), 45);
        QCOMPARE(imp.value("total").toInt(), 45);
        QVERIFY(imp.value("examined").isNull());
        QVERIFY(imp.value("stage").isNull());
        // A second identical import adds nothing.
        const QString again = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, again), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports where id = '" + again + "'").toInt(), 0);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
    }

    void upstreamTagsFollowTheSearch()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(3));
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("rating", QJsonArray{"General"});
        body.insert("media", QJsonArray{"Videos"});
        body.insert("sort", "Random");
        body.insert("seed", 7);
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->requests.at(0).queryItemValue("tags", QUrl::FullyDecoded),
                 QString("cat rating:general sort:random:7 video"));
        QCOMPARE(scalar(*backend, "select random_seed from collection_imports").toInt(), 7);
    }

    void albumDestinationAndRemoval()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, searchHandler(25));
        const Result album = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Cats"}});
        QVERIFY(album.ok);
        const QString albumId = album.data.toObject().value("id").toString();

        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", albumId);
        body.insert("excludedIds", QJsonArray{"1003"});
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 24);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
        const QJsonObject view = svc::getImport(*backend, id)
                                     .data.toObject().value("import").toObject();
        QCOMPARE(view.value("destinationName").toString(), QString("Cats"));
        QCOMPARE(view.value("destinationKind").toString(), QString("album"));
        QCOMPARE(view.value("albumId").toString(), albumId);

        body.insert("operation", "remove");
        body.remove("excludedIds");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        // 1003 was never added; the other 24 are removed.
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 0);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports where id = '" + removal + "'").toInt(), 24);
        // The whole import is one removal, held for the global Undo: every item is still stored.
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 24);
        QCOMPARE(scalar(*backend, "select count(*) from removal_memberships").toInt(), 24);
    }

    void localSourcesUseTheLibrary()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, [](const QUrlQuery &) -> std::optional<QByteArray> { return std::nullopt; });
        for (int i = 0; i < 30; ++i) {
            QJsonObject p = postBody(2000 + i);
            p.insert("tags", QJsonArray{(i % 2) ? "odd" : "even", "all"});
            QVERIFY(svc::addFavorite(svc::be(backend), p).ok);
        }
        const QString albumId = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Odd"}})
                                    .data.toObject().value("id").toString();
        QJsonObject body = importBody("album", "favorites", "odd");
        body.insert("albumId", albumId);
        body.insert("sort", "Date added");
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 15);
        QCOMPARE(scalar(*backend, "select total from collection_imports").toInt(), 15);

        // Removing an album's posts from favorites works although the pages are read from the
        // list being shrunk.
        QJsonObject remove = importBody("favorite", "album");
        remove.insert("operation", "remove");
        remove.insert("sourceAlbumId", albumId);
        const QString rid = create(*backend, remove);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, rid), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 15);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 15);

        QJsonObject random = importBody("favorite", "favorites");
        random.insert("operation", "remove");
        random.insert("sort", "Random");
        random.insert("seed", 3);
        const QString all = create(*backend, random);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, all), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
    }

    // An import of another booru's search asks that booru, saves its posts under their key and
    // drops what the search would not have shown (the site's index can lag).
    void importsFromAnotherBooru()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            const int pid = q.queryItemValue("pid").toInt();
            QList<QByteArray> posts;
            for (int i = pid * 20; i < qMin(25, (pid + 1) * 20); ++i)
                posts.append(booruPostXml("safebooru.org", 1000 + i, i % 5 == 0 ? "q" : "g"));
            return booruPostsXml(25, posts);
        });
        QJsonObject body = importBody("favorite", "gelbooru", "{cat ~ dog}");
        body.insert("booru", "safebooru.org");
        body.insert("rating", QJsonArray{"General"});
        body.insert("media", QJsonArray{"Animated images", "Videos"});
        const QString id = create(*backend, body);
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);

        QCOMPARE(scalar(*backend, "select booru from collection_imports").toString(),
                 QString("safebooru.org"));
        QCOMPARE(fake->pids(), (QList<int>{0, 1}));
        for (const QUrl &url : fake->urls)
            QCOMPARE(url.host(), QString("safebooru.org"));
        QCOMPARE(fake->requests.at(0).queryItemValue("tags", QUrl::FullyDecoded),
                 QString("( cat ~ dog ) rating:general ( animated ~ video )"));
        // Five of the 25 are rated questionable: not what the search asked for.
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where source = 'safebooru.org'")
                     .toInt(),
                 20);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where remote_id = '1001' and "
                                  "md5 is not null and md5 <> ''")
                     .toInt(),
                 1);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where remote_id = '1000'").toInt(),
                 0);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports").toInt(), 20);
    }

    // G13: removing a whole search takes the posts its hearts show as saved, also those whose file
    // was saved from another booru.
    void removesPostsSavedFromAnotherBooru()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        install(*backend, searchHandler(5));
        const QString saved = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, saved), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 5);

        // The same five files on Safebooru (one md5 per id), under other ids there.
        install(*backend, [](const QUrlQuery &) -> std::optional<QByteArray> {
            QList<QByteArray> posts;
            for (int id = 1000; id < 1005; ++id)
                posts.append(booruPostXml("safebooru.org", id)
                                 .replace("id=\"" + QByteArray::number(id) + "\"",
                                          "id=\"" + QByteArray::number(id + 7000) + "\""));
            return booruPostsXml(5, posts);
        });
        // Adding the search finds every post already in Favorites.
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", "safebooru.org");
        const QString add = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports where id = '" + add + "'").toInt(), 0);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 5);

        // One post is also saved itself, but only in an album: its heart still stands for the
        // Gelbooru item.
        exec(*backend, "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, source, "
                       "remote_id, retention_state) values ('own', 'h', 1, 1, 's', 'safebooru.org', '8000', "
                       "'retained')");
        exec(*backend, "insert into albums (id, name, created_at) values ('a', 'A', 1)");
        exec(*backend, "insert into album_items values ('a', 'own', 1)");

        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 1);
    }

    // Posts saved before under other tags are the same items: an import counts only those that are
    // new to its destination.
    void changedTagsAreAlreadySaved()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, searchHandler(5));
        const QString first = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, first), QString("succeeded"), 10000);

        install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            QJsonObject page =
                QJsonDocument::fromJson(postsPage(q.queryItemValue("pid").toInt(), 6)).object();
            QJsonArray posts;
            for (const QJsonValue &v : page.value("post").toArray()) {
                QJsonObject p = v.toObject();
                p.insert("tags", p.value("tags").toString() + " new_tag");
                posts.append(p);
            }
            page.insert("post", posts);
            return QJsonDocument(page).toJson(QJsonDocument::Compact);
        });
        const auto added = [&](const QString &id) {
            return scalar(*backend, "select added_count from collection_imports where id = '" + id + "'").toInt();
        };
        const QString again = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, again), QString("succeeded"), 10000);
        QCOMPARE(added(again), 1);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 6);

        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", svc::createAlbum(svc::be(backend), QJsonObject{{"name", "A"}})
                                   .data.toObject().value("id").toString());
        const QString album = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, album), QString("succeeded"), 10000);
        QCOMPARE(added(album), 6);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 6);
    }

    // Excluded posts arrive as keys: only those of the import's booru count, as bare ids.
    void excludedKeysAreBare()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            return booruPostsPage("safebooru.org", q.queryItemValue("pid").toInt(), 10);
        });
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", "safebooru.org");
        body.insert("excludedIds", QJsonArray{"safebooru.org:1007", "1004", "rule34.xxx:1005"});
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select excluded_ids from collection_imports").toString(),
                 QString("[\"1007\"]"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 9);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where remote_id = '1007'").toInt(),
                 0);

        // On Gelbooru a bare id is Gelbooru's; another booru's key is not.
        exec(*backend, "delete from collection_imports");
        install(*backend, searchHandler(10));
        QJsonObject gelbooru = importBody("album", "gelbooru", "cat");
        gelbooru.insert("albumId", svc::createAlbum(svc::be(backend), QJsonObject{{"name", "A"}})
                                       .data.toObject().value("id").toString());
        gelbooru.insert("excludedIds", QJsonArray{"1004", "safebooru.org:1005"});
        const QString gid = create(*backend, gelbooru);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, gid), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select excluded_ids from collection_imports").toString(),
                 QString("[\"1004\"]"));
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 9);
    }

    // A booru switched off while its import runs ends the import with a readable message; the
    // import keeps what it saved and resumes where it stopped once the booru is back.
    void switchedOffMidImportFails()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            return booruPostsPage("safebooru.org", q.queryItemValue("pid").toInt(), 45);
        });
        fake->hold = true;
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", "safebooru.org");
        const QString id = create(*backend, body);
        QTRY_COMPARE(fake->pending.size(), 1);
        fake->flush();
        QTRY_COMPARE(fake->pending.size(), 1); // page 1 is out
        QVERIFY(runOn(*backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        fake->flush(); // the page already asked for is still applied
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);
        QCOMPARE(scalar(*backend, "select error from collection_imports").toString(),
                 QString("Safebooru is switched off"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 40);
        QCOMPARE(fake->requests.size(), 2);
        QTest::qWait(100);
        QCOMPARE(fake->requests.size(), 2); // no retry loop

        // Still off: a retry fails again at once, without a request.
        QVERIFY(svc::importAction(*backend, id, "retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);
        QCOMPARE(fake->requests.size(), 2);

        QVERIFY(runOn(*backend, &BooruRegistry::setEnabled, QString("safebooru.org"), true).ok);
        fake->hold = false;
        QVERIFY(svc::importAction(*backend, id, "retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->pids(), (QList<int>{0, 1, 2}));
        QCOMPARE(fake->urls.last().host(), QString("safebooru.org"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
    }

    // G21: a site whose XML writes General as `q` has such posts' ratings read from the same page
    // as JSON. Switched off between the two, the page must not be saved with `q` read as
    // Questionable; once the booru is back, the import ends with every post rated General.
    void switchedOffMidImportKeepsRatingsRight()
    {
        DataDir data;
        auto backend = data.open();
        panbooru::core::BooruProfile site;
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == QLatin1String("safebooru.org"))
                site = profile;
        site.jsonRatings = true; // as measured when it is added in Settings
        QVERIFY(runOn(*backend, &BooruRegistry::add, site, QByteArray()).ok);
        FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            const int from = q.queryItemValue("pid").toInt() * 20;
            QList<QByteArray> xml;
            QJsonArray json;
            for (int i = from; i < qMin(from + 20, 45); ++i) {
                xml << booruPostXml("safebooru.org", 1000 + i, "q");
                json << QJsonObject{{"id", 1000 + i}, {"rating", "general"}};
            }
            return q.hasQueryItem("json") ? QJsonDocument(json).toJson() : booruPostsXml(45, xml);
        });
        fake->hold = true;
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", "safebooru.org");
        const QString id = create(*backend, body);
        QTRY_COMPARE(fake->pending.size(), 1);
        QVERIFY(!fake->requests.first().hasQueryItem("json")); // page 0's XML is out
        QVERIFY(runOn(*backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        fake->hold = false;
        fake->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);

        QVERIFY(runOn(*backend, &BooruRegistry::setEnabled, QString("safebooru.org"), true).ok);
        QVERIFY(svc::importAction(*backend, id, "retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
        QCOMPARE(scalar(*backend,
                        "select group_concat(n, ', ') from (select json_extract(p.snapshot, "
                        "'$.rating') || ' ' || count(*) as n from saved_items i "
                        "join post_snapshots p on p.id = i.snapshot_id group by "
                        "json_extract(p.snapshot, '$.rating') order by n)")
                     .toString(),
                 QString("general 45"));
    }

    // At launch a booru's keys are read after the imports resume: a recovered import on a booru
    // that needs them waits for them instead of failing.
    void recoveredImportWaitsForPendingKeys()
    {
        DataDir data;
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        const auto pages = [](const QUrlQuery &q) -> std::optional<QByteArray> {
            return booruPostsPage("rule34.xxx", q.queryItemValue("pid").toInt(), 25);
        };
        QString id;
        {
            auto backend = data.open();
            addBooru(*backend, "rule34.xxx");
            QVERIFY(backend->secrets().set(keys.userId, "7"));
            QVERIFY(backend->secrets().set(keys.apiKey, "k"));
            FakeFetcher *fake = install(*backend, pages);
            fake->hold = true;
            QJsonObject body = importBody("favorite", "gelbooru", "cat");
            body.insert("booru", "rule34.xxx");
            id = create(*backend, body);
            QTRY_COMPARE(fake->pending.size(), 1);
        }
        auto held = std::make_unique<HeldSecretStore>(data.paths().root + "/secrets.json");
        HeldSecretStore *store = held.get();
        store->holding = true;
        auto backend = std::make_unique<Backend>(data.paths(), std::move(held));
        QString err;
        QVERIFY2(backend->open(&err), qPrintable(err));
        FakeFetcher *fake = install(*backend, pages);
        QTest::qWait(150);
        QVERIFY(fake->requests.isEmpty());
        QVERIFY(stateOf(*backend, id) != QString("failed"));
        store->release();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 25);
        QCOMPARE(fake->requests.first().queryItemValue("api_key"), QString("k"));
    }

    void removedMidImportFails()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            return booruPostsPage("safebooru.org", q.queryItemValue("pid").toInt(), 45);
        });
        fake->hold = true;
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", "safebooru.org");
        const QString id = create(*backend, body);
        QTRY_COMPARE(fake->pending.size(), 1);
        QVERIFY(runOn(*backend, &BooruRegistry::remove, QString("safebooru.org")).ok);
        fake->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);
        QCOMPARE(scalar(*backend, "select error from collection_imports").toString(),
                 QString("safebooru.org was removed"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        // Never continued on Gelbooru.
        for (const QUrl &url : fake->urls)
            QCOMPARE(url.host(), QString("safebooru.org"));
    }

    // At creation the booru must be usable and able to run the search; nothing is stored
    // otherwise.
    void unsupportedQueryIsRefused()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "tbib.org");
        addBooru(*backend, "safebooru.org");
        FakeFetcher *fake = install(*backend, searchHandler(1));
        const auto refused = [&](const QString &booru, const QString &query,
                                 const QJsonArray &media = {}) {
            QJsonObject body = importBody("favorite", "saved-search", query);
            body.insert("booru", booru);
            body.insert("media", media);
            return svc::createImport(*backend, body);
        };
        Result r = refused("tbib.org", "{a ~ b}");
        QCOMPARE(r.code, QString("BAD_REQUEST"));
        QCOMPARE(r.message, QString("TBIB can't run this search"));
        // Animated or video, without the still images, is an OR group too.
        r = refused("tbib.org", "cat", {"Animated images", "Videos"});
        QCOMPARE(r.code, QString("BAD_REQUEST"));
        QCOMPARE(r.message, QString("TBIB can't run this search"));
        QVERIFY(runOn(*backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        r = refused("safebooru.org", "cat");
        QCOMPARE(r.code, QString("BAD_REQUEST"));
        QCOMPARE(r.message, QString("Safebooru is switched off"));
        r = refused("rule34.xxx", "cat");
        QCOMPARE(r.code, QString("BAD_REQUEST"));
        QCOMPARE(r.message, QString("rule34.xxx was removed"));
        QCOMPARE(refused("HTTP://bad host", "cat").code, QString("BAD_REQUEST"));
        // A Multi-Booru search never runs on just one of its boorus.
        for (const char *source : {"gelbooru", "saved-search"}) {
            QJsonObject body = importBody("favorite", source, "cat");
            body.insert("multi", true);
            r = svc::createImport(*backend, body);
            QCOMPARE(r.code, QString("BAD_REQUEST"));
            QCOMPARE(r.message, QString("A Multi-Booru search can't be added as a whole"));
        }
        QCOMPARE(scalar(*backend, "select count(*) from collection_imports").toInt(), 0);
        QVERIFY(fake->requests.isEmpty());
        // The same query on TBIB without an OR group runs.
        QVERIFY(refused("tbib.org", "a b").ok);
        QVERIFY(refused("gelbooru", "{a ~ b}").ok);
    }

    // A row from before boorus (no booru written) runs on Gelbooru.
    void oldRowsResume()
    {
        DataDir data;
        auto backend = data.open();
        addBooru(*backend, "safebooru.org");
        FakeFetcher *fake = install(*backend, searchHandler(5));
        exec(*backend,
             "insert into collection_imports (id, operation, destination_kind, source_kind, query, "
             "rating, media, sort, posted_from, posted_to, random_seed, excluded_ids, page_cursor, "
             "added_count, state, created_at, updated_at) values ('old', 'add', 'favorite', "
             "'gelbooru', 'cat', '[]', '[]', 'Newest', '', '', 0, '[\"1002\"]', 0, 0, 'queued', 1, 1)");
        backend->service<CollectionImportService>()->kick();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, "old"), QString("succeeded"), 10000);
        QCOMPARE(fake->urls.first().host(), QString("gelbooru.com"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 4);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where source = 'gelbooru'").toInt(),
                 4);
    }

    // G30: an import that an earlier version began now sends more blacklist terms when its query
    // has an OR group with an excluded tag or a rating. Its results moved to earlier pages, so it
    // reads them from the start, once.
    void changedBlacklistTermsRestartTheWalk_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("blacklist");
        QTest::addColumn<QString>("state");
        QTest::addColumn<int>("page"); // the first one read after the upgrade
        const QString old = R"({"tags":["gore"],"ratings":["explicit"]})";
        const QString current = R"({"tags":["gore"],"ratings":["explicit"],"orGroups":true})";
        const int restarted = 0;
        const int resumed = 2;
        QTest::newRow("excluded tag") << "{cat ~ -gore}" << old << "leased" << restarted;
        QTest::newRow("rating") << "{Rating:general ~ cat}" << old << "queued" << restarted;
        QTest::newRow("loose") << "~cat ~-gore" << old << "queued" << restarted;
        QTest::newRow("paused") << "{cat ~ -gore}" << old << "paused" << restarted;
        QTest::newRow("failed") << "{cat ~ -gore}" << old << "failed" << restarted;
        QTest::newRow("other groups") << "{cat ~ semi-rimless} dog" << old << "queued" << resumed;
        QTest::newRow("no group") << "cat -gore" << old << "queued" << resumed;
        QTest::newRow("current version") << "{cat ~ -gore}" << current << "queued" << resumed;
        QTest::newRow("no blacklist") << "{cat ~ -gore}" << QString() << "queued" << resumed;
    }
    void changedBlacklistTermsRestartTheWalk()
    {
        QFETCH(QString, query);
        QFETCH(QString, blacklist);
        QFETCH(QString, state);
        QFETCH(int, page);
        DataDir data;
        {
            auto backend = data.open();
            exec(*backend,
                 QStringLiteral(
                     "insert into collection_imports (id, operation, destination_kind, source_kind, "
                     "query, rating, media, sort, posted_from, posted_to, random_seed, excluded_ids, "
                     "page_cursor, added_count, total, state, created_at, updated_at, blacklist) "
                     "values ('old', 'add', 'favorite', 'gelbooru', '%1', '[]', '[]', 'Newest', '', "
                     "'', 0, '[]', 2, 0, 70, '%2', 1, 1, %3)")
                     .arg(query, state,
                          blacklist.isEmpty() ? QStringLiteral("null") : u'\'' + blacklist + u'\''));
        }
        {
            // Restarted once only: this start stops at the first request.
            auto backend = data.open();
            FakeFetcher *fake = install(*backend, searchHandler(45));
            fake->hold = true;
            if (state == "paused")
                QVERIFY(svc::importAction(*backend, "old", "resume").ok);
            if (state == "failed")
                QVERIFY(svc::importAction(*backend, "old", "retry").ok);
            QTRY_COMPARE(fake->pids(), QList<int>{page});
            exec(*backend, "update collection_imports set page_cursor = 2");
        }
        {
            auto backend = data.open();
            FakeFetcher *fake = install(*backend, searchHandler(45));
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, "old"), QString("succeeded"), 10000);
            QCOMPARE(fake->pids(), QList<int>{2});
        }
    }

    // The same with posts: the blacklisted ones are gone from the front of the list, and no other
    // post is skipped.
    void restartedWalkSkipsNoPost()
    {
        DataDir data;
        {
            auto backend = data.open();
            exec(*backend,
                 "insert into collection_imports (id, operation, destination_kind, source_kind, "
                 "query, rating, media, sort, posted_from, posted_to, random_seed, excluded_ids, "
                 "page_cursor, added_count, state, created_at, updated_at, blacklist) values ('old', "
                 "'add', 'favorite', 'gelbooru', '{cat ~ -gore}', '[]', '[]', 'Newest', '', '', 0, "
                 "'[]', 1, 0, 'queued', 1, 1, '{\"tags\":[\"gore\"],\"ratings\":[]}')");
        }
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, "old"), QString("succeeded"), 10000);
        QCOMPARE(fake->requests.first().queryItemValue("tags", QUrl::FullyDecoded),
                 QString("{cat ~ -gore} -gore"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports").toInt(), 45);
    }

    // An import queued by this version goes on where it stopped.
    void newWalkWithAnOrGroupResumes()
    {
        DataDir data;
        QString id;
        {
            auto backend = data.open();
            backend->setBlacklist(QStringLiteral("w"), {{"gore"}, {}});
            FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
                const int pid = q.queryItemValue("pid").toInt();
                return pid < 2 ? std::optional<QByteArray>(postsPage(pid, 45)) : std::nullopt;
            });
            id = create(*backend, importBody("favorite", "gelbooru", "{cat ~ -gore}"));
            QTRY_COMPARE_WITH_TIMEOUT(fake->pids(), (QList<int>{0, 1, 2}), 10000);
            QCOMPARE(fake->requests.first().queryItemValue("tags", QUrl::FullyDecoded),
                     QString("{cat ~ -gore} -gore"));
        }
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->pids(), QList<int>{2});
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
    }

    void validationAndNotFound()
    {
        DataDir data;
        auto backend = data.open();
        Backend &r = *backend;
        QCOMPARE(svc::createImport(r, QJsonObject{}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::createImport(r, importBody("album", "favorites")).code, QString("BAD_REQUEST")); // no albumId
        QJsonObject missing = importBody("album", "favorites");
        missing.insert("albumId", "nope");
        QCOMPARE(svc::createImport(r, missing).code, QString("NOT_FOUND"));
        QJsonObject dateAdded = importBody("favorite", "gelbooru");
        dateAdded.insert("sort", "Date added");
        QCOMPARE(svc::createImport(r, dateAdded).code, QString("BAD_REQUEST"));
        QJsonObject operation = importBody("favorite", "gelbooru");
        operation.insert("operation", "swap");
        QCOMPARE(svc::createImport(r, operation).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::createImport(r, importBody("favorite", "gelbooru-favorites")).code, QString("BAD_REQUEST"));

        const Result get = svc::getImport(r, "does-not-exist");
        QCOMPARE(get.code, QString("NOT_FOUND"));
        QCOMPARE(get.message, QString("Import was not found"));
        QCOMPARE(svc::importAction(r, "does-not-exist", "pause").code, QString("NOT_FOUND"));
        QCOMPARE(svc::importAction(r, "does-not-exist", "dismiss").code, QString("NOT_FOUND"));
        // No credentials saved: a favorites import is refused.
        QJsonObject user{{"userId", "123"}};
        QCOMPARE(svc::importFavorites(r, user).code, QString("BAD_REQUEST"));
    }

    void pauseResumeCancel()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        fake->hold = true;
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_VERIFY(fake->requests.size() == 1 && fake->pending.size() == 1);

        const Result paused = svc::importAction(*backend, id, "pause");
        QVERIFY(paused.ok);
        QCOMPARE(paused.data.toObject().value("import").toObject().value("state").toString(), QString("paused"));
        fake->flush(); // the page already read is still applied, then the import stays paused
        QTRY_COMPARE(scalar(*backend, "select page_cursor from collection_imports").toInt(), 1);
        QCOMPARE(stateOf(*backend, id), QString("paused"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        QTest::qWait(100);
        QCOMPARE(fake->requests.size(), 1);

        const Result all = svc::pauseImports(*backend);
        QCOMPARE(all.data.toObject().value("imports").toArray().size(), 1);
        QVERIFY(svc::importAction(*backend, id, "resume").ok);
        QTRY_VERIFY(fake->pending.size() == 1);
        // Cancelled mid-request: nothing from that page is written.
        QVERIFY(svc::importAction(*backend, id, "cancel").ok);
        fake->flush();
        QTest::qWait(150);
        QCOMPARE(stateOf(*backend, id), QString("cancelled"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        QCOMPARE(fake->requests.size(), 2);
        QVERIFY(svc::importAction(*backend, id, "dismiss").ok);
        QCOMPARE(svc::getImport(*backend, id).code, QString("NOT_FOUND"));
        // Resume-all with nothing paused is fine.
        QVERIFY(svc::resumeImports(*backend).ok);
    }

    void failureCanBeRetried()
    {
        DataDir data;
        auto backend = data.open();
        auto broken = std::make_shared<bool>(true);
        install(*backend, [broken](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (*broken)
                return QByteArray("<html>nope</html>");
            return postsPage(q.queryItemValue("pid").toInt(), 5);
        });
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);
        QCOMPARE(scalar(*backend, "select error from collection_imports").toString(),
                 QString("source response was unreadable"));
        QCOMPARE(svc::getImport(*backend, id).data.toObject()
                     .value("import").toObject().value("error").toString(),
                 QString("source response was unreadable"));
        *broken = false;
        QVERIFY(svc::importAction(*backend, id, "retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 5);
    }

    // G8: a failed import that a newer attempt replaced leaves the task list.
    void newerAttemptReplacesTheFailedImport()
    {
        DataDir data;
        auto backend = data.open();
        auto broken = std::make_shared<bool>(true);
        install(*backend, [broken](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (*broken)
                return QByteArray("<html>nope</html>");
            return postsPage(q.queryItemValue("pid").toInt(), 5);
        });
        const auto listed = [&] {
            QStringList states;
            for (const QJsonValue &v : svc::jobs(*backend).data.toObject().value("imports").toArray())
                states << v.toObject().value("state").toString();
            return states;
        };
        const QString failed = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, failed), QString("failed"), 10000);
        QCOMPARE(listed(), QStringList{"failed"});
        exec(*backend, "update collection_imports set created_at = 1");

        // Imports with other filters or another operation did not do its work: it stays listed.
        *broken = false;
        const QList<QPair<QString, QJsonValue>> others{{"rating", QJsonArray{"Explicit"}},
                                                       {"media", QJsonArray{"Videos"}},
                                                       {"excludedIds", QJsonArray{"1001"}},
                                                       {"operation", "remove"}};
        for (const auto &[field, value] : others) {
            QJsonObject body = importBody("favorite", "gelbooru", "cat");
            body.insert(field, value);
            const QString other = create(*backend, body);
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, other), QString("succeeded"), 10000);
            QVERIFY2(listed() == QStringList{"failed"}, qPrintable(field));
        }

        const QString again = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, again), QString("succeeded"), 10000);
        QTRY_COMPARE(listed(), QStringList());
    }

    // The same for album sources, whose query is empty, and for the posted days.
    void anotherAlbumOrDayDoesNotReplaceTheFailedImport()
    {
        DataDir data;
        auto backend = data.open();
        const auto album = [&](const char *name) {
            return svc::createAlbum(svc::be(backend), QJsonObject{{"name", name}})
                .data.toObject().value("id").toString();
        };
        const auto fromAlbum = [](const QString &albumId) {
            QJsonObject body = importBody("favorite", "album");
            body.insert("sourceAlbumId", albumId);
            return body;
        };
        const auto listed = [&] { return svc::jobs(*backend).data.toObject().value("imports").toArray().size(); };
        const QString a = album("A");
        const QString b = album("B");
        const QString failed = create(*backend, fromAlbum(a));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, failed), QString("succeeded"), 10000);
        exec(*backend, "update collection_imports set state = 'failed', created_at = 1");
        QCOMPARE(listed(), 1);

        QJsonObject from = fromAlbum(a);
        from.insert("postedFrom", "2024-01-01");
        QJsonObject to = fromAlbum(a);
        to.insert("postedTo", "2023-12-31");
        for (const QJsonObject &body : {fromAlbum(b), from, to}) {
            const QString other = create(*backend, body);
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, other), QString("succeeded"), 10000);
            QCOMPARE(listed(), 1);
        }

        const QString again = create(*backend, fromAlbum(a));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, again), QString("succeeded"), 10000);
        QTRY_COMPARE(listed(), 0);
    }

    void crashAndResumeAddsEachPostOnce()
    {
        DataDir data;
        QString id;
        {
            auto backend = data.open();
            FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
                const int pid = q.queryItemValue("pid").toInt();
                if (pid >= 2)
                    return std::nullopt; // the process dies while this request is in flight
                return postsPage(pid, 55);
            });
            id = create(*backend, importBody("favorite", "gelbooru", "cat"));
            QTRY_VERIFY_WITH_TIMEOUT(fake->pids() == (QList<int>{0, 1, 2}), 10000);
            QCOMPARE(scalar(*backend, "select state from collection_imports").toString(), QString("leased"));
            QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 40);
            QCOMPARE(scalar(*backend, "select page_cursor from collection_imports").toInt(), 2);
            // The backend is destroyed here with the import leased and page 2 unread.
        }
        {
            auto backend = data.open();
            // Startup recovery puts the leased row back before anything runs.
            QCOMPARE(scalar(*backend, "select count(*) from collection_imports where state = 'leased'").toInt(), 0);
            FakeFetcher *fake = install(*backend, searchHandler(55));
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
            QCOMPARE(fake->pids(), (QList<int>{2})); // pages 0 and 1 are not read again
            QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 55);
            QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 55);
            QCOMPARE(scalar(*backend, "select count(*) from jobs").toInt(), 55);
            QCOMPARE(scalar(*backend, "select added_count from collection_imports").toInt(), 55);
        }
    }

    void pausedImportsStayPausedAcrossRestart()
    {
        DataDir data;
        QString id;
        {
            auto backend = data.open();
            FakeFetcher *fake = install(*backend, searchHandler(45));
            fake->hold = true;
            id = create(*backend, importBody("favorite", "gelbooru", "cat"));
            QTRY_VERIFY(fake->pending.size() == 1);
            QVERIFY(svc::importAction(*backend, id, "pause").ok);
        }
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        QTest::qWait(150);
        QCOMPARE(fake->requests.size(), 0);
        QCOMPARE(stateOf(*backend, id), QString("paused"));
        QVERIFY(svc::resumeImports(*backend).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
    }

    void gelbooruFavoritesImport()
    {
        DataDir data;
        auto backend = data.open();
        auto *service = backend->service<CollectionImportService>();
        service->setRequestGapMs(0);
        service->setRetryDelayMs(1);
        QVERIFY(svc::saveSettings(svc::be(backend), QJsonObject{{"userId", "42"}, {"apiKey", "SECRETKEY"}}).ok);
        const int total = 25;
        FakeFetcher *fake = install(*backend, [total](const QUrlQuery &q) -> std::optional<QByteArray> {
            const QString s = q.queryItemValue("s");
            if (s == "favorite") {
                const int pid = q.queryItemValue("pid").toInt();
                QJsonArray list;
                for (int i = pid * 20; i < qMin(total, (pid + 1) * 20); ++i)
                    list.append(QJsonObject{{"favorite", QString::number(5000 + i)},
                                            {"added", QString::number(1700000000 + i)}});
                QJsonObject o{{"@attributes", QJsonObject{{"count", total}}}};
                if (!list.isEmpty())
                    o.insert("favorite", list);
                return QJsonDocument(o).toJson(QJsonDocument::Compact);
            }
            const int id = q.queryItemValue("id").toInt();
            if (id == 5003) // a favorite whose post is gone
                return QByteArray("{\"@attributes\":{\"count\":0}}");
            return QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", 1}}},
                                             {"post", QJsonArray{gelbooruPost(id)}}})
                .toJson(QJsonDocument::Compact);
        });
        const Result created = svc::importFavorites(*backend, QJsonObject{{"userId", "42"}});
        QVERIFY2(created.ok, qPrintable(created.message));
        const QString id = created.data.toObject().value("import").toObject().value("id").toString();
        QCOMPARE(created.data.toObject().value("import").toObject().value("source").toString(),
                 QString("gelbooru-favorites"));
        QCOMPARE(svc::importFavorites(*backend, QJsonObject{{"userId", "42"}}).code, QString("CONFLICT"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 15000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), total - 1);
        QCOMPARE(scalar(*backend, "select count(*) from favorites where imported = 1").toInt(), total - 1);
        // The date the favorite was added is kept.
        QCOMPARE(scalar(*backend, "select favorited_at from favorites join saved_items on "
                                  "saved_items.id = favorites.item_id where remote_id = '5000'").toLongLong(),
                 1700000000LL * 1000);
        QCOMPARE(scalar(*backend, "select count(*) from favorite_import_entries").toInt(), 0);
        QVERIFY(!scalar(*backend, "select error from collection_imports").toString().contains("SECRETKEY"));
        QVERIFY(fake->requests.size() > 25);

        const Result removed = svc::removeFavoriteImports(*backend);
        QVERIFY(removed.ok);
        QCOMPARE(removed.data.toObject().value("removed").toInt(), total - 1);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
    }

    void searchWithoutPostsHasATotalOfZero()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(0));
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->pids(), QList<int>{0});
        QCOMPARE(scalar(*backend, "select total from collection_imports"), QVariant(0));
    }

    // A booru that claims a count of 0 next to its posts: every page is read, the total is unknown.
    void searchWithPostsIgnoresACountOfZero_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::newRow("Gelbooru") << "gelbooru";
        QTest::newRow("another booru") << "safebooru.org";
    }
    void searchWithPostsIgnoresACountOfZero()
    {
        QFETCH(QString, booru);
        DataDir data;
        auto backend = data.open();
        const bool other = booru != "gelbooru";
        if (other)
            addBooru(*backend, booru);
        FakeFetcher *fake =
            install(*backend, [other, booru](const QUrlQuery &q) -> std::optional<QByteArray> {
                const int pid = q.queryItemValue("pid").toInt();
                return other ? jobstest::booruPostsPage(booru, pid, 45)
                                   .replace("<posts count=\"45\"", "<posts count=\"0\"")
                             : postsPage(pid, 45).replace("\"count\":45", "\"count\":0");
            });
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("booru", booru);
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->pids(), (QList<int>{0, 1, 2}));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 45);
        QVERIFY(scalar(*backend, "select total from collection_imports").isNull());
    }

    // An empty page after others says that the list ended, not that the search has no posts.
    void countOfZeroPastTheEndKeepsTheTotal()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, [](const QUrlQuery &q) -> std::optional<QByteArray> {
            const int pid = q.queryItemValue("pid").toInt();
            return pid < 2 ? postsPage(pid, 45) : postsPage(0, 0);
        });
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(fake->pids(), (QList<int>{0, 1, 2}));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 40);
        QCOMPARE(scalar(*backend, "select total from collection_imports").toInt(), 45);
    }

    void maintenanceBlocksWritesAndPausesTheQueue()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(5));
        backend->setMaintenance(true);
        QCOMPARE(svc::createImport(*backend, importBody("favorite", "gelbooru")).code, QString("UNAVAILABLE"));
        QCOMPARE(svc::getImport(*backend, "x").code, QString("NOT_FOUND"));
        backend->setMaintenance(false);
        const QString id = create(*backend, importBody("favorite", "gelbooru"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QVERIFY(!fake->requests.isEmpty());
    }

    // G115: unfavoriting a whole search is one removal (docs/spec/Panbooru-UI-Decisions.md section
    // 26): no original goes before the undo time is over, and one undo restores every post.
    void wholeSearchRemovalIsOneUndo()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(25)); // two pages
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QStringList originals = storeOriginals(*backend);
        QCOMPARE(originals.size(), 25);

        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);

        const QString undo = svc::currentRemoval(*backend);
        QVERIFY(!undo.isEmpty());
        QCOMPARE(filesOnDisk(backend->paths().root, originals), 25);
        QVERIFY(svc::undoRemoval(*backend, undo).ok);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 25);
        QCOMPARE(scalar(*backend, "select count(*) from media_objects").toInt(), 25);
        QCOMPARE(filesOnDisk(backend->paths().root, originals), 25);
    }

    // G115: Undo while the removal is still going restores what is removed so far and ends it: the
    // rest stays too.
    void undoEndsARunningRemoval_data()
    {
        QTest::addColumn<bool>("paused");
        QTest::newRow("a page is on its way") << false;
        QTest::newRow("paused") << true;
    }
    void undoEndsARunningRemoval()
    {
        QFETCH(bool, paused);
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(65)); // four pages
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QStringList originals = storeOriginals(*backend);

        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("pid") == "2"; };
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 25);
        if (paused)
            QVERIFY(svc::importAction(*backend, removal, "pause").ok);

        const QString undo = svc::currentRemoval(*backend);
        QVERIFY(!undo.isEmpty());
        QSignalSpy changed(backend.get(), &Backend::changed);
        QVERIFY(svc::undoRemoval(*backend, undo).ok);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 65);
        QVERIFY(changed.contains(QVariantList{QString("imports")}));

        QSignalSpy idle(backend->service<CollectionImportService>(), &CollectionImportService::idle);
        fake->holdIf = {};
        fake->flush();
        QTRY_VERIFY_WITH_TIMEOUT(!idle.isEmpty(), 10000);
        QCOMPARE(stateOf(*backend, removal), QString("cancelled"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 65);
        QVERIFY(svc::currentRemoval(*backend).isEmpty());
        QCOMPARE(filesOnDisk(backend->paths().root, originals), 65);
    }

    // G115: the originals of a large removal go on the database thread, not on this one.
    void expiredRemovalDeletesFilesOffTheGuiThread()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(25));
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QStringList originals = storeOriginals(*backend);
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery(db).exec("update removal_actions set expires_at = 1");
        });
        QCOMPARE(filesOnDisk(backend->paths().root, originals), 25);
        backend->service<panbooru::backend::library::ItemService>()->currentRemoval([](const Result &) {});
        // This thread runs no events here, so nothing of it can have deleted them.
        backend->db().runBlocking([](QSqlDatabase &) {});
        QCOMPARE(filesOnDisk(backend->paths().root, originals), 0);
    }

    // G116: writes are blocked while a backup runs (docs/NATIVE-PLAN.md section 9), also the page
    // of an import that was asked for before it started: the backup has every original its
    // database names, and the page is applied afterwards.
    void pageInFlightWaitsForTheBackup()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(20));
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QStringList originals = storeOriginals(*backend);
        QCOMPARE(originals.size(), 20);
        QVERIFY(QDir().mkpath(backend->paths().originals() + "/many"));
        for (int i = 0; i < 500; ++i) { // the copy takes a while
            QFile file(backend->paths().originals() + QString("/many/%1.bin").arg(i));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("bytes") > 0);
        }

        fake->hold = true;
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE(fake->pending.size(), 1);

        int keptUntilTheEnd = -1;
        connect(backend.get(), &Backend::maintenanceChanged, this, [&](bool on) {
            if (!on)
                keptUntilTheEnd = filesOnDisk(backend->paths().root, originals);
        });
        QTemporaryDir target;
        std::optional<jobs::BackupResult> backup;
        backend->service<jobs::BackupService>()->backup(
            target.path(), backend.get(), [&](const jobs::BackupResult &r) { backup = r; });
        QVERIFY(backend->inMaintenance());
        fake->hold = false;
        fake->flush(); // applied, if at all, behind the copy of the database
        QTRY_VERIFY_WITH_TIMEOUT(backup.has_value(), 15000);
        QVERIFY2(backup->ok, qPrintable(backup->error));
        QCOMPARE(keptUntilTheEnd, 20);

        QStringList named;
        {
            QSqlDatabase db = panbooru::store::openConnection(backup->folder + "/library.sqlite",
                                                              "g116", true);
            QSqlQuery q(db);
            QVERIFY(q.exec("select relative_path from media_objects"));
            while (q.next())
                named.append(q.value(0).toString());
        }
        QSqlDatabase::removeDatabase("g116");
        QCOMPARE(named.size(), 20);
        QCOMPARE(filesOnDisk(backup->folder, named), 20);

        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
    }

    // G169: a removal that is still going when a backup starts can be undone as a whole after it,
    // however long the backup took: Undo is refused while it runs.
    void backupDoesNotUseUpTheUndoTimeOfARunningRemoval()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(65)); // four pages
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QStringList originals = storeOriginals(*backend);

        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("pid") == "2"; };
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 25);
        const QString undo = svc::currentRemoval(*backend);
        QVERIFY(!undo.isEmpty());

        const qint64 end = QDateTime::currentMSecsSinceEpoch() + 3000; // 57 s of the minute are over
        exec(*backend, QString("update removal_actions set expires_at = %1").arg(end));
        backend->setMaintenance(true);
        fake->holdIf = {};
        fake->flush();
        QTRY_VERIFY_WITH_TIMEOUT(QDateTime::currentMSecsSinceEpoch() > end, 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 25);
        backend->setMaintenance(false);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);

        QCOMPARE(filesOnDisk(backend->paths().root, originals), 65);
        QVERIFY(svc::undoRemoval(*backend, undo).ok);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 65);
    }

    // G116: the same for what else a pass writes: a favorites import's post details and an import's
    // failure.
    void otherWritesWaitForTheBackup_data()
    {
        QTest::addColumn<bool>("favorites");
        QTest::newRow("post details") << true;
        QTest::newRow("failure") << false;
    }
    void otherWritesWaitForTheBackup()
    {
        QFETCH(bool, favorites);
        DataDir data;
        auto backend = data.open();
        backend->service<CollectionImportService>()->setRequestGapMs(0);
        QVERIFY(svc::saveSettings(*backend, QJsonObject{{"userId", "42"}, {"apiKey", "SECRETKEY"}}).ok);
        FakeFetcher *fake = install(*backend, [favorites](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (!favorites)
                return QByteArray("no JSON");
            if (q.queryItemValue("s") != "favorite")
                return QJsonDocument(QJsonObject{{"post", QJsonArray{gelbooruPost(5000)}}}).toJson();
            QJsonObject page{{"@attributes", QJsonObject{{"count", 1}}}};
            if (q.queryItemValue("pid") == "0")
                page.insert("favorite", QJsonArray{QJsonObject{{"favorite", "5000"}}});
            return QJsonDocument(page).toJson();
        });
        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("s") == "post"; };
        const QString id = favorites
            ? svc::importFavorites(*backend, QJsonObject{{"userId", "42"}})
                  .data.toObject().value("import").toObject().value("id").toString()
            : create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE(fake->pending.size(), 1);
        const auto written = [&] {
            return scalar(*backend, "select (select count(*) from favorite_import_entries where metadata "
                                    "is not null) + (select count(*) from collection_imports where "
                                    "state <> 'leased')")
                .toInt();
        };
        backend->setMaintenance(true);
        fake->flush();
        QTest::qWait(100);
        QCOMPARE(written(), 0);
        backend->setMaintenance(false);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString(favorites ? "succeeded" : "failed"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), favorites ? 1 : 0);
    }

    // G119: an import whose claim cannot be stored (the disk is full) leaves the database thread
    // free for everything else.
    void claimThatCannotBeStoredDoesNotBlockTheDatabase()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, searchHandler(5));
        exec(*backend, "create trigger disk_full before update on collection_imports "
                       "when new.state = 'leased' "
                       "begin select raise(fail, 'database or disk is full'); end");
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QVERIFY(!id.isEmpty());
        QCoreApplication::processEvents(); // the queued claim

        bool answered = false;
        backend->db().run([](QSqlDatabase &) {}, this, [&answered] { answered = true; });
        const bool inTime = QTest::qWaitFor([&] { return answered; }, 5000);
        // There is room again. From here, since the database thread may be stuck.
        {
            QSqlDatabase db =
                panbooru::store::openConnection(backend->paths().database(), "g119");
            QSqlQuery q(db);
            for (int tries = 0; tries < 20 && !q.exec("drop trigger disk_full"); ++tries) {
            }
        }
        QSqlDatabase::removeDatabase("g119");
        QTRY_VERIFY_WITH_TIMEOUT(answered, 10000);
        QVERIFY2(inTime, "The database thread did not answer while the claim could not be stored");
        // The import goes on by itself.
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
    }

    // G92: deleting an album is undoable. A page that arrives while the album is gone is not
    // counted as imported: after Undo (and Retry) the import still adds its posts.
    void albumDeletedAndRestoredMidImportGetsEveryPost_data()
    {
        QTest::addColumn<int>("total");
        QTest::newRow("last page") << 5;
        QTest::newRow("more pages follow") << 45;
    }
    void albumDeletedAndRestoredMidImportGetsEveryPost()
    {
        QFETCH(int, total);
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(total));
        const QString album = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", album);
        fake->hold = true;
        const QString id = create(*backend, body);
        QTRY_COMPARE(fake->pending.size(), 1);
        QVERIFY(svc::deleteAlbum(svc::be(backend), album).ok);
        const QString removal = svc::currentRemoval(svc::be(backend));
        QVERIFY(!removal.isEmpty());
        fake->hold = false;
        fake->flush();
        const auto ended = [&] {
            const QString state = stateOf(*backend, id);
            return state == "succeeded" || state == "failed";
        };
        QTRY_VERIFY_WITH_TIMEOUT(ended(), 10000);

        QVERIFY(svc::undoRemoval(svc::be(backend), removal).ok);
        if (stateOf(*backend, id) == "failed")
            QVERIFY(svc::importAction(*backend, id, "retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), total);
    }

    // G89: an import adds a post whose download was cancelled: it downloads. A post that is there
    // already is only met again, which the user did not ask for: it stays cancelled.
    void importRestartsOnlyTheOriginalsOfPostsItAdds()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, searchHandler(3));
        QVERIFY(svc::pauseJobs(*backend).ok);
        const QString album = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", album);
        const auto importOnce = [&](const QJsonObject &draft) {
            const QString id = create(*backend, draft);
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        };
        const auto queued = [&] {
            return scalar(*backend, "select count(*) from jobs where state = 'queued'").toInt();
        };
        importOnce(body);
        QCOMPARE(queued(), 3);
        exec(*backend, "update jobs set state = 'dismissed'");
        importOnce(body); // every post is in the album
        QCOMPARE(queued(), 0);
        importOnce(importBody("favorite", "gelbooru", "cat"));
        QCOMPARE(queued(), 3);
    }

    // G96: a page whose COMMIT fails (a full disk) changed nothing, so the originals of the posts
    // it would have removed stay.
    void failedCommitKeepsTheOriginals()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, [](const QUrlQuery &) -> std::optional<QByteArray> { return std::nullopt; });
        auto *imports = backend->service<CollectionImportService>();
        QSignalSpy idle(imports, &CollectionImportService::idle);
        QTRY_VERIFY(idle.size() > 0); // the start's own look at the queue
        QDir().mkpath(backend->paths().originals());
        QStringList files;
        for (int i = 0; i < 4; ++i) {
            QVERIFY(svc::addFavorite(svc::be(backend), postBody(2000 + i)).ok);
            const QString name = QString("originals/%1.jpg").arg(2000 + i);
            QFile f(backend->paths().root + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write("x") == 1);
            files << f.fileName();
            exec(*backend, QString("insert into media_objects (id, content_hash, relative_path, state) "
                                   "values ('m%1', 'h%1', '%2', 'ready')").arg(2000 + i).arg(name));
            exec(*backend, QString("update saved_items set media_id = 'm%1' where remote_id = '%1'")
                               .arg(2000 + i));
        }
        // Stands in for the full disk: removing a favorite breaks a deferred constraint, which
        // SQLite only reports at COMMIT.
        exec(*backend, "create table t_parent (id integer primary key)");
        exec(*backend, "create table t_child (ref integer references t_parent (id) deferrable "
                       "initially deferred)");
        exec(*backend, "create trigger t_break after delete on favorites begin insert into t_child "
                       "values (1); end");
        idle.clear();
        QJsonObject body = importBody("favorite", "favorites");
        body.insert("operation", "remove");
        body.insert("sort", "Date added");
        QVERIFY(!create(*backend, body).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(idle.size() > 0, 10000);

        QCOMPARE(scalar(*backend, "select state from collection_imports").toString(), QString("failed"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 4);
        QCOMPARE(scalar(*backend, "select count(*) from media_objects where state = 'ready'").toInt(), 4);
        for (const QString &file : files)
            QVERIFY2(QFileInfo::exists(file), qPrintable(file));
    }

    // G171: an import whose failure cannot be stored either (the disk has no room at all) does not
    // stay "running" with nothing happening: once there is room, it fails or goes on by itself.
    void failureThatCannotBeStoredIsNotLeftRunning()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, [](const QUrlQuery &) -> std::optional<QByteArray> { return std::nullopt; });
        backend->service<CollectionImportService>()->setRetryDelayMs(20);
        for (int i = 0; i < 4; ++i)
            QVERIFY(svc::addFavorite(svc::be(backend), postBody(2000 + i)).ok);
        // Stands in for the full disk: the page's COMMIT fails (a deferred constraint), and so does
        // the update that marks the import as failed.
        exec(*backend, "create table t_parent (id integer primary key)");
        exec(*backend, "create table t_child (ref integer references t_parent (id) deferrable "
                       "initially deferred)");
        exec(*backend, "create trigger t_break after delete on favorites begin insert into t_child "
                       "values (1); end");
        exec(*backend, "create trigger t_full before update on collection_imports when new.state = "
                       "'failed' begin select raise(abort, 'database or disk is full'); end");
        QJsonObject body = importBody("favorite", "favorites");
        body.insert("operation", "remove");
        body.insert("sort", "Date added");
        const QString id = create(*backend, body);
        QVERIFY(!id.isEmpty());
        // The pass that removes the posts has its claim ...
        QTRY_COMPARE(scalar(*backend, "select phase || ' ' || state from collection_imports").toString(),
                     QString("save leased"));
        // ... and has tried its page.
        QCoreApplication::processEvents();
        backend->db().runBlocking([](QSqlDatabase &) {});
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 4);

        // There is room again.
        exec(*backend, "drop trigger t_break");
        exec(*backend, "drop trigger t_full");
        const auto ended = [&] {
            const QString state = stateOf(*backend, id);
            return state == "failed" || state == "succeeded";
        };
        QVERIFY2(QTest::qWaitFor(ended, 5000), qPrintable("The import is still " + stateOf(*backend, id)));
    }

    // G171: the same wherever an import fails, and only for as long as it is still going.
    void unstoredFailureIsTriedAgain_data()
    {
        QTest::addColumn<QString>("why");
        QTest::addColumn<QString>("meanwhile");
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("error");
        QTest::newRow("the source fails") << "source" << "" << "failed" << "source response was unreadable";
        QTest::newRow("the album goes with a page on its way")
            << "album" << "" << "failed" << "album was not found";
        QTest::newRow("the album is gone before the first page")
            << "gone" << "" << "failed" << "album was not found";
        QTest::newRow("cancelled meanwhile") << "source" << "cancel" << "cancelled" << "";
        QTest::newRow("paused meanwhile") << "source" << "pause" << "paused" << "";
        QTest::newRow("a backup meanwhile")
            << "source" << "backup" << "failed" << "source response was unreadable";
        QTest::newRow("the app restarts meanwhile")
            << "source" << "restart" << "failed" << "source response was unreadable";
    }
    void unstoredFailureIsTriedAgain()
    {
        QFETCH(QString, why);
        QFETCH(QString, meanwhile);
        QFETCH(QString, state);
        QFETCH(QString, error);
        DataDir data;
        auto backend = data.open();
        const auto handler = [source = why == "source"](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (source && q.queryItemValue("tags").contains("cat"))
                return QByteArray("no JSON");
            return postsPage(q.queryItemValue("pid").toInt(), 5);
        };
        FakeFetcher *fake = install(*backend, handler);
        backend->service<CollectionImportService>()->setRetryDelayMs(20);
        const QString album = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Cats"}})
                                  .data.toObject().value("id").toString();
        exec(*backend, "create trigger t_full before update on collection_imports when new.state = "
                       "'failed' begin select raise(abort, 'database or disk is full'); end");
        if (why == "gone") // as the import is stored
            exec(*backend, "create trigger t_gone after insert on collection_imports begin "
                           "delete from albums; end");
        fake->hold = true;
        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", album);
        const QString id = create(*backend, body);
        QVERIFY(!id.isEmpty());
        if (why != "gone")
            QTRY_COMPARE(fake->pending.size(), 1);
        if (why == "album")
            QVERIFY(svc::deleteAlbum(*backend, album).ok);
        fake->hold = false;
        fake->flush();
        QTest::qWait(100); // a few tries
        QCOMPARE(stateOf(*backend, id), QString(why == "gone" ? "queued" : "leased"));

        if (meanwhile == "cancel" || meanwhile == "pause")
            QVERIFY(svc::importAction(*backend, id, meanwhile).ok);
        if (meanwhile == "backup") {
            backend->setMaintenance(true);
            QTest::qWait(50);
        }
        if (meanwhile == "restart") {
            backend.reset();
            backend = data.open();
            install(*backend, handler);
            backend->service<CollectionImportService>()->setRetryDelayMs(20);
        }
        QSignalSpy changed(backend.get(), &Backend::changed);
        exec(*backend, "drop trigger t_full");
        if (meanwhile == "backup") {
            QTest::qWait(50);
            QCOMPARE(stateOf(*backend, id), QString("leased")); // nothing is written during it
            backend->setMaintenance(false);
        }
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), state, 5000);
        QCOMPARE(scalar(*backend, "select error from collection_imports").toString(), error);
        // The task cards are told, or they would go on saying "Queued".
        QTRY_VERIFY_WITH_TIMEOUT(changed.contains(QVariantList{"imports"}), 5000);
        // The next one runs.
        const QString next = create(*backend, importBody("favorite", "gelbooru", "dog"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, next), QString("succeeded"), 5000);
        QCOMPARE(stateOf(*backend, id), state);
    }

    // G159: a newer removal replaces the one of a remove import that is still going, and the
    // import's next pages do not take that back: the newer one can be undone for its whole time
    // (docs/spec/Panbooru-UI-Decisions.md section 26).
    void runningRemovalKeepsANewerUndo_data()
    {
        QTest::addColumn<bool>("album");
        QTest::addColumn<QString>("page"); // the import's page on its way then
        QTest::newRow("another favorite is removed") << false << "2";
        QTest::newRow("an album is deleted") << true << "2";
        QTest::newRow("before the import's first page") << false << "0";
        QTest::newRow("while its posted dates are looked up") << false << "dates";
    }
    void runningRemovalKeepsANewerUndo()
    {
        QFETCH(bool, album);
        QFETCH(QString, page);
        DataDir data;
        auto backend = data.open();
        const auto forDates = [](const QUrlQuery &q) {
            return !q.queryItemValue("tags", QUrl::FullyDecoded).contains("cat");
        };
        FakeFetcher *fake = install(*backend, [forDates](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (!forDates(q))
                return postsPage(q.queryItemValue("pid").toInt(), 65); // four pages
            // The walk to the first post of a day: the search's posts are the ones of 2024.
            static const QRegularExpression from("id:>=(\\d+)");
            const auto m = from.match(q.queryItemValue("tags", QUrl::FullyDecoded));
            const int first = m.hasMatch() ? m.captured(1).toInt() : 1100;
            QJsonArray posts;
            for (int id = first; id < first + q.queryItemValue("limit").toInt(); ++id) {
                QJsonObject post = gelbooruPost(id);
                if (id < 1000)
                    post.insert("created_at", "Thu Dec 14 04:00:44 -0600 2023");
                posts.append(post);
            }
            return QJsonDocument(QJsonObject{{"post", posts}}).toJson();
        });
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        // A post the search does not have, in Favorites or in an album only.
        QString albumId;
        if (album) {
            albumId = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Mine"}})
                          .data.toObject().value("id").toString();
            QVERIFY(svc::addAlbumItem(*backend, albumId, postBody(9000)).ok);
        } else {
            QVERIFY(svc::addFavorite(svc::be(backend), postBody(9000)).ok);
        }
        storeOriginals(*backend);
        const QString item =
            scalar(*backend, "select id from saved_items where remote_id = '9000'").toString();
        QVERIFY(!item.isEmpty());
        const QStringList original{"originals/" + item + ".jpg"};
        QCOMPARE(filesOnDisk(backend->paths().root, original), 1);

        const bool dates = page == "dates";
        fake->holdIf = [=](const QUrlQuery &q) {
            return dates ? forDates(q) : q.queryItemValue("pid") == page;
        };
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        if (dates)
            body.insert("postedFrom", "2024-01-01");
        QString import; // set once it is stored, after the dates are known
        backend->service<CollectionImportService>()->create(body, [&import](const Result &r) {
            import = r.data.toObject().value("import").toObject().value("id").toString();
        });
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QCOMPARE(import.isEmpty(), dates);
        QTest::qWait(2); // another millisecond

        if (album)
            QVERIFY(svc::deleteAlbum(*backend, albumId).ok);
        else
            QVERIFY(svc::removeFavorites(*backend, {item}).ok);
        const QString newer = svc::currentRemoval(*backend);
        QVERIFY(!newer.isEmpty());
        QVERIFY(newer != import);
        QCOMPARE(filesOnDisk(backend->paths().root, original), 1);

        fake->holdIf = {};
        fake->flush();
        QTRY_VERIFY_WITH_TIMEOUT(!import.isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, import), QString("succeeded"), 10000);

        QCOMPARE(scalar(*backend, "select count(*) from saved_items where remote_id = '9000'").toInt(), 1);
        QCOMPARE(filesOnDisk(backend->paths().root, original), 1);
        QVERIFY(svc::undoRemoval(*backend, newer).ok);
        QCOMPARE(scalar(*backend, album ? "select count(*) from album_items join albums on "
                                          "albums.id = album_items.album_id"
                                        : "select count(*) from favorites join saved_items on "
                                          "saved_items.id = item_id where remote_id = '9000'")
                     .toInt(),
                 1);
        // What the import removed after that is gone for good, with its files.
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(*backend, "select count(*) from media_objects").toInt(), 1);
    }

    // G159: a replaced import's posts can't be undone, also once the newer removal is no longer
    // open: an undo that brings back only the import's last pages would look like all of it.
    void replacedRemovalStaysWithoutUndo_data()
    {
        QTest::addColumn<bool>("undone");
        QTest::addColumn<bool>("restarted");
        QTest::newRow("the newer one is undone") << true << false;
        QTest::newRow("the newer one expired") << false << false;
        QTest::newRow("the app restarted since") << true << true;
    }
    void replacedRemovalStaysWithoutUndo()
    {
        QFETCH(bool, undone);
        QFETCH(bool, restarted);
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(65)); // four pages
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        QVERIFY(svc::addFavorite(svc::be(backend), postBody(9000)).ok);
        const QString item =
            scalar(*backend, "select id from saved_items where remote_id = '9000'").toString();

        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("pid") == "2"; };
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString import = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QCOMPARE(svc::currentRemoval(*backend), import);
        QTest::qWait(2); // another millisecond
        QVERIFY(svc::removeFavorites(*backend, {item}).ok);
        const QString newer = svc::currentRemoval(*backend);
        QVERIFY(newer != import);
        if (undone)
            QVERIFY(svc::undoRemoval(*backend, newer).ok);
        else
            exec(*backend, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(*backend).isEmpty());

        if (restarted) {
            backend.reset();
            backend = data.open();
            install(*backend, searchHandler(65))->holdMedia = true;
            backend->service<CollectionImportService>()->kick();
        } else {
            fake->holdIf = {};
            fake->flush();
        }
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, import), QString("succeeded"), 10000);
        QVERIFY(svc::currentRemoval(*backend).isEmpty());
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), undone ? 1 : 0);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), undone ? 1 : 0);
    }

    // G159: of two remove imports, the one started later has the undo, although the first one's
    // posts went after it was started.
    void laterRemoveImportHasTheUndo()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(25)); // two pages
        fake->holdMedia = true;
        const QString add = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, add), QString("succeeded"), 10000);
        const QString album = svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Mine"}})
                                  .data.toObject().value("id").toString();
        QVERIFY(svc::addAlbumItem(*backend, album, postBody(9000)).ok);

        fake->hold = true;
        QJsonObject body = importBody("favorite", "gelbooru", "cat");
        body.insert("operation", "remove");
        const QString first = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QTest::qWait(2); // another millisecond
        QJsonObject later = importBody("album", "album");
        later.insert("albumId", album);
        later.insert("sourceAlbumId", album);
        later.insert("operation", "remove");
        const QString second = create(*backend, later);
        fake->hold = false;
        fake->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, first), QString("succeeded"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, second), QString("succeeded"), 10000);
        QCOMPARE(svc::currentRemoval(*backend), second);
        QVERIFY(svc::undoRemoval(*backend, second).ok);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 1);
    }

    // G163: a booru that is switched off is not asked for its favorites either, and the message
    // names it, as for a whole search (AGENTS.md: "fails it with a message").
    void favoritesImportNeedsGelbooruSwitchedOn_data()
    {
        QTest::addColumn<bool>("running");
        QTest::newRow("off before it starts") << false;
        QTest::newRow("switched off while it runs") << true;
    }
    void favoritesImportNeedsGelbooruSwitchedOn()
    {
        QFETCH(bool, running);
        DataDir data;
        auto backend = data.open();
        auto *service = backend->service<CollectionImportService>();
        service->setRequestGapMs(0);
        service->setRetryDelayMs(1);
        QVERIFY(svc::saveSettings(svc::be(backend), QJsonObject{{"userId", "42"}, {"apiKey", "SECRETKEY"}}).ok);
        addBooru(*backend, "safebooru.org");
        QVERIFY(runOn(*backend, &BooruRegistry::setDefault, QString("safebooru.org")).ok);
        // The destination policy refuses API requests to a booru that is off.
        struct Fetcher : FakeFetcher {
            bool refuse = false;
            void fetch(const QUrl &url, FetchKind kind, QObject *context, Done done, qint64 max) override
            {
                if (!refuse)
                    return FakeFetcher::fetch(url, kind, context, std::move(done), max);
                requests.append(QUrlQuery(url));
                FetchResult r;
                r.error = QStringLiteral("media-only");
                r.errorCode = QStringLiteral("POLICY_REJECTED");
                QTimer::singleShot(0, context, [done = std::move(done), r] { done(r); });
            }
        };
        auto fetcher = std::make_unique<Fetcher>();
        Fetcher *fake = fetcher.get();
        backend->setFetcher(std::move(fetcher));
        fake->handler = [](const QUrlQuery &q) -> std::optional<QByteArray> {
            const int pid = q.queryItemValue("pid").toInt();
            QJsonObject o{{"@attributes", QJsonObject{{"count", 45}}}};
            QJsonArray list;
            for (int i = pid * 20; i < qMin(45, (pid + 1) * 20); ++i)
                list.append(QJsonObject{{"favorite", QString::number(5000 + i)}, {"added", "1700000000"}});
            o.insert("favorite", list);
            return QJsonDocument(o).toJson(QJsonDocument::Compact);
        };
        fake->hold = true;
        const auto switchOff = [&] {
            fake->refuse = true;
            return runOn(*backend, &BooruRegistry::setEnabled, QString("gelbooru"), false).ok;
        };
        if (!running) {
            QVERIFY(switchOff());
            const Result refused = svc::importFavorites(*backend, QJsonObject{{"userId", "42"}});
            QVERIFY2(!refused.ok, "the import was started");
            QCOMPARE(refused.message, QString("Gelbooru is switched off"));
            QCOMPARE(fake->requests.size(), 0);
            return;
        }
        const Result created = svc::importFavorites(*backend, QJsonObject{{"userId", "42"}});
        QVERIFY2(created.ok, qPrintable(created.message));
        const QString id = created.data.toObject().value("import").toObject().value("id").toString();
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
        QVERIFY(switchOff());
        fake->flush(); // the page already asked for
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("failed"), 10000);
        QCOMPARE(scalar(*backend, "select error from collection_imports").toString(),
                 QString("Gelbooru is switched off"));
        QCOMPARE(fake->requests.size(), 1); // not asked again
    }
};

QTEST_MAIN(TstCollectionImport)
#include "tst_collectionimport.moc"
