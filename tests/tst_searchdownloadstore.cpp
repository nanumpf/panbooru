#include "backend/downloads/searchdownloadstore.h"
#include "jobsfakes.h"

#include <QtTest>

using namespace panbooru;
using namespace panbooru::backend::downloads;

// The DB side of search downloads (docs/features/search-downloads.md).
class TstSearchDownloadStore : public QObject
{
    Q_OBJECT

    static NewDownload draft(bool safe = false)
    {
        NewDownload d;
        d.name = QStringLiteral("blue_sky");
        d.folder = QStringLiteral("/tmp/somewhere/blue_sky");
        d.tags = QStringLiteral("blue_sky");
        d.search = QJsonObject{{"source", "gelbooru"}, {"query", "blue_sky"}};
        d.options = QJsonObject{{"template", "{id}.{ext}"}, {"sidecars", QJsonArray{"json"}}, {"limit", 0}, {"videos", true}};
        d.excludedIds = {QStringLiteral("7")};
        d.toId = 500;
        d.safe = safe;
        return d;
    }

    static core::DownloadedPost written(const QString &id, qint64 size)
    {
        core::DownloadedPost p;
        p.id = id;
        p.md5 = QStringLiteral("m") + id;
        p.sha256 = QStringLiteral("s") + id;
        p.mime = QStringLiteral("image/jpeg");
        p.rating = QStringLiteral("general");
        p.score = 1;
        p.width = 2;
        p.height = 3;
        p.size = size;
        p.tags = {{QStringLiteral("artist"), {QStringLiteral("a")}}};
        p.file = id + QStringLiteral(".jpg");
        p.sidecars = {id + QStringLiteral(".jpg.json")};
        return p;
    }

    template <class F> static void onDb(backend::Backend &b, F &&f)
    {
        b.db().runBlocking([&](QSqlDatabase &db) { f(db); });
    }

private slots:
    void insertClaimRecover()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            QVERIFY(!id.isEmpty());
            auto row = readDownload(db, id);
            QVERIFY(row);
            QCOMPARE(row->state, QStringLiteral("queued"));
            QCOMPARE(row->toId, std::optional<qint64>(500));
            QVERIFY(!row->fromId);
            QVERIFY(row->excluded.contains("7"));
            QCOMPARE(row->templateText(), QStringLiteral("{id}.{ext}"));
            QCOMPARE(row->sidecarKinds(), QStringList({"json"}));
            QCOMPARE(row->limit(), 0);
            QVERIFY(row->videos());
            const auto claimed = claimNextDownload(db, 2);
            QVERIFY(claimed);
            QCOMPARE(claimed->id, id);
            QCOMPARE(claimed->state, QStringLiteral("running"));
            QVERIFY(!claimNextDownload(db, 3));
            QCOMPARE(recoverRunning(db), 1);
            QCOMPARE(readDownload(db, id)->state, QStringLiteral("queued"));
        });
    }

    void claimSkipsRowsBeingRemoved()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString first = insertDownload(db, draft(), 1);
            const QString second = insertDownload(db, draft(), 2);
            QVERIFY(!claimNextDownload(db, 3, {first, second}));
            const auto claimed = claimNextDownload(db, 3, {first});
            QVERIFY(claimed);
            QCOMPARE(claimed->id, second);
            QCOMPARE(readDownload(db, first)->state, QStringLiteral("queued"));
        });
    }

    void recordAndView()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            recordWritten(db, id, written("1", 100), 2);
            recordWritten(db, id, written("2", 50), 2);
            recordSkipped(db, id, 3, QJsonObject{{"rating", "general"}}, QStringLiteral("not found"), 2);
            QVERIFY(isRecorded(db, id, 1));
            QVERIFY(isRecorded(db, id, 3));
            QVERIFY(!isRecorded(db, id, 4));
            QCOMPARE(recordedNames(db, id), QSet<QString>({"1.jpg", "2.jpg"}));
            const QJsonObject v = downloadView(db, *readDownload(db, id));
            QCOMPARE(v.value("id").toString(), id);
            QCOMPARE(v.value("name").toString(), QStringLiteral("blue_sky"));
            QCOMPARE(v.value("folderName").toString(), QStringLiteral("blue_sky"));
            QCOMPARE(v.value("state").toString(), QStringLiteral("queued"));
            QCOMPARE(v.value("written").toInt(), 2);
            QCOMPARE(v.value("skipped").toInt(), 1);
            QCOMPARE(v.value("bytes").toInteger(), 150);
            QVERIFY(!v.contains("folder"));
        });
    }

    void namesAreCaseFolded()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            core::DownloadedPost p = written("1", 1);
            p.file = QStringLiteral("Kantoku.JPG");
            recordWritten(db, id, p, 2);
            QCOMPARE(recordedNames(db, id), QSet<QString>({"kantoku.jpg"}));
        });
    }

    void totalHonorsLimit()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            NewDownload d = draft();
            d.options.insert("limit", 30);
            const QString id = insertDownload(db, d, 1);
            claimNextDownload(db, 1);
            QVERIFY(commitBatch(db, id, 900, 1204, false, 2));
            QCOMPARE(downloadView(db, *readDownload(db, id)).value("total").toInt(), 30);
            QCOMPARE(readDownload(db, id)->cursor, std::optional<qint64>(900));
        });
    }

    void commitOnlyWhileRunning()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            claimNextDownload(db, 1);
            QVERIFY(setState(db, id, QStringLiteral("queued|running"), QStringLiteral("paused"), {}, 2));
            QVERIFY(!commitBatch(db, id, 10, 100, false, 3));
            QVERIFY(!setState(db, id, QStringLiteral("running"), QStringLiteral("done"), {}, 3));
            QVERIFY(setState(db, id, QStringLiteral("paused"), QStringLiteral("queued"), {}, 3));
            claimNextDownload(db, 4);
            QVERIFY(commitBatch(db, id, 10, 100, true, 5));
            QCOMPARE(readDownload(db, id)->state, QStringLiteral("done"));
        });
    }

    void failedKeepsError()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            claimNextDownload(db, 1);
            QVERIFY(setState(db, id, QStringLiteral("running"), QStringLiteral("failed"),
                             QStringLiteral("Disk full"), 2));
            QCOMPARE(downloadView(db, *readDownload(db, id)).value("error").toString(), QStringLiteral("Disk full"));
            QVERIFY(setState(db, id, QStringLiteral("failed"), QStringLiteral("queued"), {}, 3));
            QVERIFY(readDownload(db, id)->error.isEmpty());
        });
    }

    void queueSkippedFlow()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            claimNextDownload(db, 1);
            recordWritten(db, id, written("1", 1), 2);
            recordSkipped(db, id, 2, {}, QStringLiteral("x"), 2);
            recordSkipped(db, id, 3, {}, QStringLiteral("x"), 2);
            QVERIFY(commitBatch(db, id, 1, 3, true, 3));
            QCOMPARE(queueSkipped(db, id, 4), 2);
            const auto row = readDownload(db, id);
            QCOMPARE(row->state, QStringLiteral("queued"));
            QCOMPARE(row->phase, QStringLiteral("skipped"));
            QCOMPARE(retryPostIds(db, id, 10), QList<qint64>({2, 3}));
            QCOMPARE(retryPostIds(db, id, 1).size(), 1);
            QVERIFY(!isRecorded(db, id, 2));
            QCOMPARE(downloadView(db, *row).value("skipped").toInt(), 0);
        });
    }

    void safeListing()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            insertDownload(db, draft(false), 1);
            insertDownload(db, draft(true), 2);
            QCOMPARE(listDownloads(db, false).size(), 2);
            QCOMPARE(listDownloads(db, true).size(), 1);
        });
    }

    void manifestHasOnlyWritten()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            recordWritten(db, id, written("1", 10), 2);
            recordSkipped(db, id, 2, {}, QStringLiteral("x"), 2);
            const core::DownloadManifest m = manifestFor(db, *readDownload(db, id));
            QCOMPARE(m.name, QStringLiteral("blue_sky"));
            QCOMPARE(m.search.value("query").toString(), QStringLiteral("blue_sky"));
            QCOMPARE(m.posts.size(), 1);
            const core::DownloadedPost &p = m.posts.first();
            QCOMPARE(p.file, QStringLiteral("1.jpg"));
            QCOMPARE(p.sha256, QStringLiteral("s1"));
            QCOMPARE(p.size, 10);
            QCOMPARE(p.rating, QStringLiteral("general"));
            QCOMPARE(p.width, 2.0);
            QCOMPARE(p.tags, written("1", 10).tags);
            QCOMPARE(p.sidecars, QStringList({"1.jpg.json"}));
        });
    }

    void deleteRemovesFiles()
    {
        jobstest::DataDir data;
        auto b = data.open();
        onDb(*b, [](QSqlDatabase &db) {
            const QString id = insertDownload(db, draft(), 1);
            recordWritten(db, id, written("1", 10), 2);
            deleteDownload(db, id);
            QVERIFY(!readDownload(db, id));
            QVERIFY(!isRecorded(db, id, 1));
        });
    }
};

QTEST_MAIN(TstSearchDownloadStore)
#include "tst_searchdownloadstore.moc"
