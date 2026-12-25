#include "backendtestutil.h"
#include "jobsfakes.h"
#include "backend/source/booruregistry.h"
#include "savedsearchescontroller.h"
#include "searchdownloadscontroller.h"

#include <QJSEngine>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace panbooru;

// SearchDownloadsController: starting a download and the sheet's name and folder previews.
class TstSearchDownloadsController : public QObject
{
    Q_OBJECT

    static QVariantMap post(int id, const QString &rating = "general")
    {
        return {
            {"remoteId", QString::number(id)},
            {"tags", QStringList{"cat", "blue_sky"}},
            {"rating", rating},
            {"score", 3},
            {"width", 100},
            {"height", 200},
            {"mediaType", "image"},
            {"fileUrl", QStringLiteral("https://img3.gelbooru.com/images/ab/cd/%1.jpg").arg(id)}};
    }
    static QVariantList posts() { return {post(3), post(2), post(1)}; }

private slots:
    void startEmitsStarted()
    {
        jobstest::DataDir data;
        auto b = data.open();
        auto fake = std::make_unique<FakeFetcher>();
        fake->holdMedia = true;
        fake->handler = [](const QUrlQuery &) {
            return std::optional<QByteArray>("{\"@attributes\":{\"count\":0}}");
        };
        b->setFetcher(std::move(fake));
        SearchDownloadsController c(b.get());
        QSignalSpy started(&c, &SearchDownloadsController::started);
        QSignalSpy failed(&c, &SearchDownloadsController::startFailed);
        QTemporaryDir out;
        c.start({{"source", "gelbooru"},
                 {"query", "cat"},
                 {"rating", QVariantList()},
                 {"media", QVariantList()},
                 {"name", "cat"},
                 {"folder", out.path() + "/cat"},
                 {"template", "{id}.{ext}"},
                 {"sidecars", QVariantList{"json"}},
                 {"limit", 0},
                 {"videos", true}});
        QTRY_COMPARE(started.count() + failed.count(), 1);
        QCOMPARE(failed.count(), 0);
        const QVariantMap view = started.first().at(0).toMap();
        QVERIFY(!view.value("id").toString().isEmpty());
        QCOMPARE(view.value("name").toString(), QStringLiteral("cat"));
        QVERIFY(!view.contains("folder"));
    }

    void startFailsWithoutFolder()
    {
        jobstest::DataDir data;
        auto b = data.open();
        SearchDownloadsController c(b.get());
        QSignalSpy started(&c, &SearchDownloadsController::started);
        QSignalSpy failed(&c, &SearchDownloadsController::startFailed);
        c.start({{"source", "gelbooru"}, {"query", "cat"}, {"folder", ""}});
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.first().at(0).toString(), QStringLiteral("Choose a folder"));
        QCOMPARE(started.count(), 0);
    }

    void previewNamesDefault()
    {
        SearchDownloadsController c;
        const QVariantMap r = c.previewNames("{id}.{ext}", posts());
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("names").toStringList(), QStringList({"3.jpg", "2.jpg", "1.jpg"}));
        QVERIFY(r.value("unique").toBool());
    }

    void previewNamesRepeat()
    {
        SearchDownloadsController c;
        const QVariantMap r = c.previewNames("{rating}.{ext}", posts());
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("names").toStringList().first(), QStringLiteral("general.jpg"));
        QVERIFY(!r.value("unique").toBool());
    }

    void previewNamesBadTemplate()
    {
        SearchDownloadsController c;
        const QVariantMap r = c.previewNames("{nope}", posts());
        QVERIFY(!r.value("ok").toBool());
        QCOMPARE(r.value("error").toString(), QStringLiteral("Unknown token {nope}"));
    }

    // The sheet's names use the request's booru: its tag categories and the bare ids of its keys.
    void previewNamesAskTheRequestsBooru()
    {
        jobstest::DataDir data;
        auto b = data.open();
        for (const auto &profile : core::knownBoorus())
            if (profile.id == "safebooru.org")
                QVERIFY(runOn(*b, &backend::BooruRegistry::add, profile, QByteArray()).ok);
        auto fake = std::make_unique<FakeFetcher>();
        FakeFetcher *raw = fake.get();
        fake->handler = [](const QUrlQuery &q) {
            const bool cat = q.queryItemValue("name") == QLatin1String("cat");
            return std::optional<QByteArray>(jobstest::booruTagsXml(
                cat ? QList<std::pair<QString, int>>{{"cat", 4}}
                    : QList<std::pair<QString, int>>{}));
        };
        b->setFetcher(std::move(fake));
        SearchDownloadsController c(b.get());
        QJSEngine engine;
        QJSEngine::setObjectOwnership(&c, QJSEngine::CppOwnership);
        engine.newQObject(&c);
        const QJSValue callback =
            engine.evaluate("var result = null; (function (r) { result = r; })");
        QVariantMap one{{"id", "safebooru.org:3"},
                        {"tags", QStringList{"cat", "sky"}},
                        {"rating", "general"},
                        {"mediaType", "image"}};
        c.previewNamesAsync("{character}_{id}.{ext}", {one}, "safebooru.org", callback);
        QTRY_VERIFY(engine.globalObject().property("result").isObject());
        QCOMPARE(engine.globalObject().property("result").toVariant().toMap().value("names")
                     .toStringList(),
                 QStringList({"cat_3.jpg"}));
        QVERIFY(!raw->urls.isEmpty());
        for (const QUrl &url : raw->urls)
            QCOMPARE(url.host(), QStringLiteral("safebooru.org"));
    }

    // G44: the Saved page hands the sheet a saved search's loaded preview posts: the names shown
    // are those posts' names, as they are for Explore's posts.
    void previewNamesOfASavedSearchsPosts()
    {
        jobstest::DataDir data;
        auto b = data.open();
        for (const auto &profile : core::knownBoorus())
            if (profile.id == "safebooru.org")
                QVERIFY(runOn(*b, &backend::BooruRegistry::add, profile, QByteArray()).ok);
        auto fake = std::make_unique<FakeFetcher>();
        fake->handler = [](const QUrlQuery &) {
            return std::optional<QByteArray>(jobstest::booruPostsXml(
                2, {jobstest::booruPostXml("safebooru.org", 12).replace("/12.jpg", "/12.webm"),
                    jobstest::booruPostXml("safebooru.org", 11)}));
        };
        b->setFetcher(std::move(fake));
        SavedSearchesController saved(b.get());
        QVariantList picks;
        saved.loadPreview({{"query", "cat"}, {"booru", "safebooru.org"}},
                          [&](const QVariantList &p) { picks = p; });
        QTRY_COMPARE(picks.size(), 2);
        SearchDownloadsController c(b.get());
        const QVariantMap r = c.previewNames("{id}.{ext}", picks);
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("names").toStringList(), QStringList({"12.webm", "11.jpg"}));
        for (const char *field : {"md5", "rating", "score", "width", "height"})
            QVERIFY2(picks.first().toMap().contains(field), field);
    }

    // G121: the QML functions given to these calls stay on the GUI thread. The engine's value
    // storage is not thread-safe: copying or freeing one on a database or pool thread corrupts it
    // (app::replyOn; the same as sizeCallbackStaysOnItsThread in tst_viewersupport).
    void callbacksStayOnTheirThread_data()
    {
        QTest::addColumn<QString>("call");
        QTest::newRow("file names") << "names";
        QTest::newRow("folder preview") << "preview";
        QTest::newRow("folder import") << "import";
    }
    void callbacksStayOnTheirThread()
    {
        QFETCH(QString, call);
        jobstest::DataDir data;
        auto b = data.open();
        b->setFetcher(std::make_unique<FakeFetcher>());
        const QString now = QString::number(QDateTime::currentMSecsSinceEpoch());
        for (const char *tag : {"cat", "blue_sky"})
            jobstest::exec(*b, QString("insert into source_tags (source, name, category, count, "
                                       "fetched_at) values ('gelbooru', '%1', 'general', 1, %2)")
                                   .arg(QLatin1String(tag), now));
        SearchDownloadsController c(b.get());
        QJSEngine engine;
        QJSEngine::setObjectOwnership(&c, QJSEngine::CppOwnership);
        const QJSValue self = engine.newQObject(&c);
        engine.evaluate("var calls = 0; function answered(r) { ++calls; }");
        const QJSValue answered = engine.evaluate("answered");
        const QUrl folder = QUrl::fromLocalFile(data.dir.path() + "/no-download");
        constexpr int count = 4000;
        QList<QJSValue> churn;
        for (int i = 0; i < count; ++i) {
            if (call == "names")
                c.previewNamesAsync("{id}.{ext}", {post(1)}, "gelbooru", answered);
            else if (call == "preview")
                c.previewImport(folder, answered);
            else
                c.importFolder(folder, "favorites", {}, answered);
            churn.append(engine.newObject());
            if (churn.size() > 300)
                churn.clear();
            if (i % 50 == 0)
                QCoreApplication::processEvents();
        }
        QTRY_COMPARE_WITH_TIMEOUT(engine.evaluate("calls").toInt(), count, 20000);
    }

    void viewRequestCarriesTheViewsFilters()
    {
        SearchDownloadsController c;
        const QVariantMap view{{"id", "v1"},
                               {"query", "blue_sky"},
                               {"applied", QVariantMap{{"query", "blue_sky"},
                                                       {"rating", QStringList{"general"}},
                                                       {"media", QStringList{"video"}},
                                                       {"sort", "score"},
                                                       {"postedFrom", "2024-01-01"}}}};
        const QVariantMap r = c.viewRequest(view);
        QCOMPARE(r.value("source").toString(), QStringLiteral("gelbooru"));
        QCOMPARE(r.value("query").toString(), QStringLiteral("blue_sky"));
        QCOMPARE(r.value("rating").toStringList(), QStringList({"general"}));
        QCOMPARE(r.value("media").toStringList(), QStringList({"video"}));
        QCOMPARE(r.value("postedFrom").toString(), QStringLiteral("2024-01-01"));
        QVERIFY(!r.value("timeZone").toString().isEmpty());
        QVERIFY(!r.contains("sort"));
        QVERIFY(!r.contains("multi"));
        // A Multi-Booru view says so, and the service refuses it.
        QVariantMap multi = view;
        multi.insert("multi", true);
        QCOMPARE(c.viewRequest(multi).value("multi").toBool(), true);
    }

    void folderFor()
    {
        SearchDownloadsController c;
        QCOMPARE(c.folderFor(QUrl("file:///tmp/x"), "a:b"), QStringLiteral("/tmp/x/a_b"));
        QCOMPARE(c.displayFolder(QDir::homePath() + "/Downloads/cat"),
                 QStringLiteral("~/Downloads/cat"));
        QCOMPARE(c.displayFolder("/Volumes/Disk/cat"), QStringLiteral("/Volumes/Disk/cat"));
    }
};

QTEST_MAIN(TstSearchDownloadsController)
#include "tst_searchdownloadscontroller.moc"
