#include "backendtestutil.h"
#include "jobsfakes.h"
#include "searchdownloadscontroller.h"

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
