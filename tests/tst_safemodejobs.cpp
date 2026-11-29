// Safe mode in exports, the job list, collection imports and the originals route
// (docs/SAFE-MODE-PLAN.md section 4, "Exports and bulk actions").

#include "backend/jobs/collectionimportservice.h"
#include "backend/jobs/exportservice.h"
#include "backend/jobs/zipwriter.h"
#include "backendtestutil.h"
#include "safemodefixture.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

using namespace panbooru::backend;
using namespace safefx;

namespace
{
template <class F> bool waitFor(F cond, int ms = 8000)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms)
        QTest::qWait(10);
    return cond();
}

/// File label the export reports for an item without a stored original.
QString label(const Item &it)
{
    return it.remoteId + ".png";
}

QStringList labels(const QList<Item> &items)
{
    QStringList out;
    for (const Item &it : items)
        out.append(label(it));
    out.sort();
    return out;
}
} // namespace

class TstSafeModeJobs : public QObject
{
    Q_OBJECT

    ExportOutcome exportRun(TestBackend &tb, const QJsonObject &body, const QString &name = "x.zip")
    {
        ExportOutcome out;
        bool done = false;
        tb.backend->service<ExportService>()->run(body, tb.dir.path() + "/out/" + name, this,
                                                  [](qint64, qint64) {}, [&](const ExportOutcome &o) {
                                                      out = o;
                                                      done = true;
                                                  });
        if (!waitFor([&] { return done; }))
            qFatal("export did not finish");
        out.omitted.sort();
        return out;
    }

private slots:
    void wholeQueryFavorites()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        const QJsonObject body{{"source", "favorites"}};

        const ExportOutcome off = exportRun(tb, body);
        QVERIFY2(off.ok, qPrintable(off.code));
        QCOMPARE(off.omitted, labels(L.all()));

        tb.backend->setSafeMode(true);
        const ExportOutcome on = exportRun(tb, body);
        QVERIFY2(on.ok, qPrintable(on.code));
        QCOMPARE(on.omitted, labels(L.safeItems()));

        // excludedIds still apply on top of the filter.
        const ExportOutcome excluded =
            exportRun(tb, QJsonObject{{"source", "favorites"}, {"excludedIds", QJsonArray{L.g1.id}}});
        QCOMPARE(excluded.omitted, labels({L.g2, L.gCaps}));
    }

    void wholeQueryAlbum()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        const auto album = [](const QString &id) {
            return QJsonObject{{"source", "album"}, {"sourceAlbumId", id}};
        };

        QCOMPARE(exportRun(tb, album(L.marked)).omitted, labels({L.g1, L.e, L.q}));
        QCOMPARE(exportRun(tb, album(L.unmarked)).omitted, labels({L.g1, L.s}));

        tb.backend->setSafeMode(true);
        QCOMPARE(exportRun(tb, album(L.marked)).omitted, labels({L.g1}));
        // A marked album with only unsafe members is an empty selection.
        QCOMPARE(exportRun(tb, album(L.markedEmpty)).status, 400);
        const ExportOutcome hidden = exportRun(tb, album(L.unmarked));
        QVERIFY(!hidden.ok);
        QCOMPARE(hidden.status, 404);
        QCOMPARE(hidden.code, QString("NOT_FOUND"));
        QCOMPARE(exportRun(tb, album(L.unmarkedEmpty)).status, 404);
    }

    void explicitIdsAreFiltered()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        QJsonArray all;
        for (const Item &it : L.all())
            all.append(it.id);
        all.append(L.e.remoteId); // a remote id of an unsafe item
        all.append(L.g2.remoteId);
        all.append("no-such-id");

        const ExportOutcome off = exportRun(tb, QJsonObject{{"itemIds", all}});
        QVERIFY(off.ok);
        QStringList expected = labels(L.all()) + QStringList{label(L.e), label(L.g2), "no-such-id"};
        expected.sort();
        QCOMPARE(off.omitted, expected);

        tb.backend->setSafeMode(true);
        const ExportOutcome on = exportRun(tb, QJsonObject{{"itemIds", all}});
        QVERIFY(on.ok);
        expected = labels(L.safeItems()) + QStringList{label(L.g2), "no-such-id"};
        expected.sort();
        QCOMPARE(on.omitted, expected);

        // Only hidden ids: the same answer as an empty selection.
        const ExportOutcome hiddenOnly =
            exportRun(tb, QJsonObject{{"itemIds", QJsonArray{L.e.id, L.s.id, L.q.remoteId}}});
        QVERIFY(!hiddenOnly.ok);
        QCOMPARE(hiddenOnly.status, 400);
    }

    void archiveManifestNamesVisibleAlbumsOnly()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        const auto albumsOfG1 = [&](const QString &name) {
            const ExportOutcome o =
                exportRun(tb, QJsonObject{{"itemIds", QJsonArray{L.g1.id}}, {"archive", true}}, name);
            if (!o.ok)
                return QStringList{"failed"};
            ZipReader zip;
            if (!zip.open(o.path))
                return QStringList{"unreadable"};
            bool ok = false;
            const QJsonObject manifest = QJsonDocument::fromJson(zip.readByName("manifest.json", &ok)).object();
            QStringList out;
            for (const QJsonValue &v :
                 manifest.value("items").toArray().at(0).toObject().value("albums").toArray())
                out.append(v.toString());
            return out;
        };
        QCOMPARE(albumsOfG1("a.zip"), (QStringList{"Marked", "Unmarked"}));
        tb.backend->setSafeMode(true);
        QCOMPARE(albumsOfG1("b.zip"), QStringList{"Marked"});
    }

    void jobListHidesUnsafeItems()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        int n = 0;
        for (const Item &it : {L.g1, L.e, L.blank})
            sql(*tb.backend,
                "insert into jobs (id, kind, item_id, dedup_key, state, attempts, progress, error, file_url) "
                "values (?, 'original', ?, ?, 'failed', 5, 0, 'unavailable', ?)",
                {QString("job-%1").arg(++n), it.id, "original:" + it.id, it.fileUrl});
        const auto itemIds = [&] {
            const Result r = tb.call("GET", "/api/library/jobs");
            return ids(r.data.toObject().value("jobs").toArray(), "itemId");
        };
        QCOMPARE(itemIds(), (QStringList{L.g1.id, L.e.id, L.blank.id}));
        tb.backend->setSafeMode(true);
        QCOMPARE(itemIds(), QStringList{L.g1.id});
    }

    void importsWithHiddenAlbums()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        const auto create = [&](const QJsonObject &draft) {
            return tb.call("POST", "/api/library/imports", draft);
        };
        const QJsonObject toUnmarked{{"destination", "album"}, {"albumId", L.unmarked}, {"source", "favorites"}};
        const QJsonObject toMarked{{"destination", "album"}, {"albumId", L.marked}, {"source", "favorites"}};
        const QJsonObject fromUnmarked{
            {"destination", "favorite"}, {"source", "album"}, {"sourceAlbumId", L.unmarked}};
        const Result a = create(toUnmarked);
        const Result b = create(toMarked);
        QVERIFY2(a.ok && b.ok, qPrintable(a.message + b.message));
        const QString hiddenImport = a.data.toObject().value("import").toObject().value("id").toString();
        const QString visibleImport = b.data.toObject().value("import").toObject().value("id").toString();
        // Keep both open so the list shows them.
        QTRY_VERIFY(!tb.backend->service<CollectionImportService>()->busy());
        sql(*tb.backend, "update collection_imports set state = 'paused'");

        const auto listed = [&] {
            QStringList out = ids(tb.call("GET", "/api/library/jobs").data.toObject().value("imports").toArray());
            out.sort();
            return out;
        };
        QStringList both{hiddenImport, visibleImport};
        both.sort();
        QCOMPARE(listed(), both);

        tb.backend->setSafeMode(true);
        QCOMPARE(listed(), QStringList{visibleImport});
        QCOMPARE(tb.call("GET", "/api/library/imports/" + hiddenImport).status, 404);
        QVERIFY(tb.call("GET", "/api/library/imports/" + visibleImport).ok);
        QCOMPARE(tb.call("POST", "/api/library/imports/" + hiddenImport + "/resume").status, 404);
        QCOMPARE(tb.call("POST", "/api/library/imports/" + hiddenImport + "/dismiss").status, 404);
        QCOMPARE(scalar(*tb.backend, "select state from collection_imports where id = ?", {hiddenImport})
                     .toString(),
                 QString("paused"));
        const Result pausedAll = tb.call("POST", "/api/library/imports/pause-all");
        QCOMPARE(ids(pausedAll.data.toObject().value("imports").toArray()), QStringList{visibleImport});

        // Hidden albums are not found as source or destination of a new import.
        QCOMPARE(create(toUnmarked).status, 404);
        QCOMPARE(create(fromUnmarked).status, 404);
        QVERIFY(create(toMarked).ok);

        tb.backend->setSafeMode(false);
        QVERIFY(create(fromUnmarked).ok);
    }

    void removeImportedFavoritesOnlyVisible()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        sql(*tb.backend, "update favorites set imported = 1 where item_id in (?, ?)", {L.g1.id, L.e.id});
        tb.backend->setSafeMode(true);
        const Result r = tb.call("POST", "/api/library/gelbooru-favorite-imports/remove");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("removed").toInt(), 1);
        QCOMPARE(scalar(*tb.backend, "select count(*) from favorites where item_id = ?", {L.g1.id}).toInt(), 0);
        QCOMPARE(scalar(*tb.backend, "select count(*) from favorites where item_id = ?", {L.e.id}).toInt(), 1);
    }

    void originalsRoute()
    {
        TestBackend tb;
        const Library L = buildLibrary(*tb.backend);
        QVERIFY(tb.call("GET", "/api/library/originals/" + L.e.id).ok);
        tb.backend->setSafeMode(true);
        QCOMPARE(tb.call("GET", "/api/library/originals/" + L.e.id).status, 404);
        QVERIFY(tb.call("GET", "/api/library/originals/" + L.g1.id).ok);
    }
};

QTEST_MAIN(TstSafeModeJobs)
#include "tst_safemodejobs.moc"
