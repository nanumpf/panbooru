#include "backend/net/gelboorufetcher.h"
#include "backendaccess.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "sourcecontroller.h"

#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
QByteArray fixture(const QString &name)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/gelbooru/" + name);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(name));
    return f.readAll();
}
} // namespace

class TstSourceController : public QObject
{
    Q_OBJECT

    static void attach(TestBackend &tb, FakeHttpServer &server)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
    }

private slots:
    void searchDeliversPostsAndTotal()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        const int token = c.search("video", 0, QVariantList{"General", "Sensitive"});
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.at(0).at(0).toInt(), token);
        QVERIFY(spy.at(0).at(1).toBool());
        QCOMPARE(spy.at(0).at(2).toList().size(), 2);
        QCOMPARE(spy.at(0).at(3).toDouble(), 14684182.0);
        const QByteArray target = server.requests().first().target;
        QVERIFY(target.contains("explicit"));
        QVERIFY(!server.requests().first().has("origin"));
    }

    void cancelledSearchNeverAnswers()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        const int stale = c.search("a", 0);
        c.cancel(stale);
        const int fresh = c.search("b", 0);
        QVERIFY(spy.wait(5000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), fresh);
    }

    void failedSearchReportsNotOk()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(400, "{}"); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        c.search("x", 0);
        QVERIFY(spy.wait(5000));
        QVERIFY(!spy.at(0).at(1).toBool());
    }

    void suggestIgnoresShortAndSupersedes()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("autocomplete.json"));
        });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::suggestionsReady);
        c.suggest("1girl -h");
        QVERIFY(spy.wait(2000));
        QCOMPARE(spy.at(0).at(1).toList().size(), 0);
        QVERIFY(server.requests().isEmpty());
        spy.clear();
        c.suggest("ha");
        const int latest = c.suggest("hat");
        QVERIFY(spy.wait(5000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), latest);
        QVERIFY(!spy.at(0).at(1).toList().isEmpty());
    }

    void postById()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("post-single.json"));
        });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy post(&c, &SourceController::postFinished);
        c.post("15358368");
        QVERIFY(post.wait(5000));
        QVERIFY(post.at(0).at(1).toBool());
        QVERIFY(!post.at(0).at(3).toMap().value("id").toString().isEmpty());
    }

    void rateLimitStartsClear()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QVERIFY(!c.rateLimited());
        c.refreshStatus();
        QTest::qWait(200);
        QVERIFY(!c.rateLimited());
        QCOMPARE(c.retryAfterMs(), 0);
    }
};

QTEST_MAIN(TstSourceController)
#include "tst_sourcecontroller.moc"
