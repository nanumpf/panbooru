#include "backend/jobs/collectionimportservice.h"
#include "jobsfakes.h"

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
        const Result r = b.router().call("GET", "/api/library/imports/" + id);
        return r.data.toObject().value("import").toObject().value("state").toString();
    }
    static QString create(Backend &b, const QJsonObject &body)
    {
        const Result r = b.router().call("POST", "/api/library/imports", body);
        if (!r.ok)
            qWarning("create failed: %d %s", r.status, qPrintable(r.message));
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

        const Result view = backend->router().call("GET", "/api/library/imports/" + id);
        const QJsonObject imp = view.data.toObject().value("import").toObject();
        QCOMPARE(imp.value("destinationName").toString(), QString("Favorites"));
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
        const Result album = backend->router().call("POST", "/api/library/albums", QJsonObject{{"name", "Cats"}});
        QVERIFY(album.ok);
        const QString albumId = album.data.toObject().value("id").toString();

        QJsonObject body = importBody("album", "gelbooru", "cat");
        body.insert("albumId", albumId);
        body.insert("excludedIds", QJsonArray{"1003"});
        const QString id = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 24);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
        const QJsonObject view = backend->router().call("GET", "/api/library/imports/" + id)
                                     .data.toObject().value("import").toObject();
        QCOMPARE(view.value("destinationName").toString(), QString("Cats"));

        body.insert("operation", "remove");
        body.remove("excludedIds");
        const QString removal = create(*backend, body);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, removal), QString("succeeded"), 10000);
        // 1003 was never added; the other 24 are removed (items with no home are purged).
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 0);
        QCOMPARE(scalar(*backend, "select added_count from collection_imports where id = '" + removal + "'").toInt(), 24);
        // The last removal stays held for the global Undo, so exactly one item is still stored.
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(*backend, "select count(*) from removal_memberships").toInt(), 1);
    }

    void localSourcesUseTheLibrary()
    {
        DataDir data;
        auto backend = data.open();
        install(*backend, [](const QUrlQuery &) -> std::optional<QByteArray> { return std::nullopt; });
        for (int i = 0; i < 30; ++i) {
            QJsonObject p = postBody(2000 + i);
            p.insert("tags", QJsonArray{(i % 2) ? "odd" : "even", "all"});
            QVERIFY(backend->router().call("POST", "/api/library/favorites", p).ok);
        }
        const QString albumId = backend->router().call("POST", "/api/library/albums", QJsonObject{{"name", "Odd"}})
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

    void validationAndNotFound()
    {
        DataDir data;
        auto backend = data.open();
        Router &r = backend->router();
        QCOMPARE(r.call("POST", "/api/library/imports", QJsonObject{}).status, 400);
        QCOMPARE(r.call("POST", "/api/library/imports", importBody("album", "favorites")).status, 400); // no albumId
        QJsonObject missing = importBody("album", "favorites");
        missing.insert("albumId", "nope");
        QCOMPARE(r.call("POST", "/api/library/imports", missing).status, 404);
        QJsonObject dateAdded = importBody("favorite", "gelbooru");
        dateAdded.insert("sort", "Date added");
        QCOMPARE(r.call("POST", "/api/library/imports", dateAdded).status, 400);
        QJsonObject operation = importBody("favorite", "gelbooru");
        operation.insert("operation", "swap");
        QCOMPARE(r.call("POST", "/api/library/imports", operation).status, 400);
        QCOMPARE(r.call("POST", "/api/library/imports", importBody("favorite", "gelbooru-favorites")).status, 400);

        const Result get = r.call("GET", "/api/library/imports/does-not-exist");
        QCOMPARE(get.status, 404);
        QCOMPARE(get.code, QString("NOT_FOUND"));
        QCOMPARE(get.message, QString("Import was not found"));
        QCOMPARE(r.call("POST", "/api/library/imports/does-not-exist/pause").status, 404);
        QCOMPARE(r.call("POST", "/api/library/imports/does-not-exist/dismiss").status, 404);
        // No credentials saved: a favorites import is refused.
        QJsonObject user{{"userId", "123"}};
        QCOMPARE(r.call("POST", "/api/library/gelbooru-favorite-imports", user).status, 400);
    }

    void pauseResumeCancel()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        fake->hold = true;
        const QString id = create(*backend, importBody("favorite", "gelbooru", "cat"));
        QTRY_VERIFY(fake->requests.size() == 1 && fake->pending.size() == 1);

        const Result paused = backend->router().call("POST", "/api/library/imports/" + id + "/pause");
        QVERIFY(paused.ok);
        QCOMPARE(paused.data.toObject().value("import").toObject().value("state").toString(), QString("paused"));
        fake->flush(); // the page already read is still applied, then the import stays paused
        QTRY_COMPARE(scalar(*backend, "select page_cursor from collection_imports").toInt(), 1);
        QCOMPARE(stateOf(*backend, id), QString("paused"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        QTest::qWait(100);
        QCOMPARE(fake->requests.size(), 1);

        const Result all = backend->router().call("POST", "/api/library/imports/pause-all");
        QCOMPARE(all.data.toObject().value("imports").toArray().size(), 1);
        QVERIFY(backend->router().call("POST", "/api/library/imports/" + id + "/resume").ok);
        QTRY_VERIFY(fake->pending.size() == 1);
        // Cancelled mid-request: nothing from that page is written.
        QVERIFY(backend->router().call("POST", "/api/library/imports/" + id + "/cancel").ok);
        fake->flush();
        QTest::qWait(150);
        QCOMPARE(stateOf(*backend, id), QString("cancelled"));
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 20);
        QCOMPARE(fake->requests.size(), 2);
        QVERIFY(backend->router().call("POST", "/api/library/imports/" + id + "/dismiss").ok);
        QCOMPARE(backend->router().call("GET", "/api/library/imports/" + id).status, 404);
        // Resume-all with nothing paused is fine.
        QVERIFY(backend->router().call("POST", "/api/library/imports/resume-all").ok);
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
        QCOMPARE(backend->router().call("GET", "/api/library/imports/" + id).data.toObject()
                     .value("import").toObject().value("error").toString(),
                 QString("source response was unreadable"));
        *broken = false;
        QVERIFY(backend->router().call("POST", "/api/library/imports/" + id + "/retry").ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 5);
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
            QVERIFY(backend->router().call("POST", "/api/library/imports/" + id + "/pause").ok);
        }
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(45));
        QTest::qWait(150);
        QCOMPARE(fake->requests.size(), 0);
        QCOMPARE(stateOf(*backend, id), QString("paused"));
        QVERIFY(backend->router().call("POST", "/api/library/imports/resume-all").ok);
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
        QVERIFY(backend->router().call("POST", "/api/settings/gelbooru",
                                       QJsonObject{{"userId", "42"}, {"apiKey", "SECRETKEY"}}).ok);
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
        const Result created = backend->router().call("POST", "/api/library/gelbooru-favorite-imports",
                                                      QJsonObject{{"userId", "42"}});
        QVERIFY2(created.ok, qPrintable(created.message));
        const QString id = created.data.toObject().value("import").toObject().value("id").toString();
        QCOMPARE(created.data.toObject().value("import").toObject().value("source").toString(),
                 QString("gelbooru-favorites"));
        QCOMPARE(backend->router().call("POST", "/api/library/gelbooru-favorite-imports",
                                        QJsonObject{{"userId", "42"}}).status, 409);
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

        const Result removed = backend->router().call("POST", "/api/library/gelbooru-favorite-imports/remove");
        QVERIFY(removed.ok);
        QCOMPARE(removed.data.toObject().value("removed").toInt(), total - 1);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 0);
    }

    void maintenanceBlocksWritesAndPausesTheQueue()
    {
        DataDir data;
        auto backend = data.open();
        FakeFetcher *fake = install(*backend, searchHandler(5));
        backend->setMaintenance(true);
        QCOMPARE(backend->router().call("POST", "/api/library/imports", importBody("favorite", "gelbooru")).status, 503);
        QCOMPARE(backend->router().call("GET", "/api/library/imports/x").status, 404);
        backend->setMaintenance(false);
        const QString id = create(*backend, importBody("favorite", "gelbooru"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*backend, id), QString("succeeded"), 10000);
        QVERIFY(!fake->requests.isEmpty());
    }
};

QTEST_MAIN(TstCollectionImport)
#include "tst_collectionimport.moc"
