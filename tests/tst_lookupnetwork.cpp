// The one POST of image lookup: which address it may reach, that nothing else reaches it, and what
// goes over the wire.

#include "backend/net/gelboorufetcher.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"

#include <QtTest>

using namespace panbooru::backend;

namespace
{
const QUrl kSauce(QStringLiteral("https://saucenao.com/search.php"));

struct Waiting {
    FetchResult result;
    bool done = false;
};

FetchResult post(GelbooruFetcher &f, const QUrl &url, FetchKind kind = FetchKind::ImageLookup,
                 const QByteArray &body = "body", qint64 max = 1 << 20)
{
    QObject context;
    Waiting w;
    f.post(url, kind, "multipart/form-data; boundary=x", body, &context, [&](const FetchResult &r) {
        w.result = r;
        w.done = true;
    }, max);
    if (!QTest::qWaitFor([&] { return w.done; }, 10000))
        qFatal("no answer");
    return w.result;
}

FetchResult get(GelbooruFetcher &f, const QUrl &url, FetchKind kind)
{
    QObject context;
    Waiting w;
    f.fetch(url, kind, &context, [&](const FetchResult &r) {
        w.result = r;
        w.done = true;
    });
    if (!QTest::qWaitFor([&] { return w.done; }, 10000))
        qFatal("no answer");
    return w.result;
}
} // namespace

class TstLookupNetwork : public QObject
{
    Q_OBJECT
private slots:
    void onlyTheOneAddress_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<bool>("ok");
        QTest::newRow("exact") << "https://saucenao.com/search.php" << true;
        QTest::newRow("http") << "http://saucenao.com/search.php" << false;
        QTest::newRow("other path") << "https://saucenao.com/user.php" << false;
        QTest::newRow("no path") << "https://saucenao.com" << false;
        QTest::newRow("dots") << "https://saucenao.com/x/../search.php" << false;
        QTest::newRow("same address") << "https://saucenao.com/%73earch.php" << true; // QUrl decodes it
        QTest::newRow("encoded") << "https://saucenao.com/search%2Ephp%2F" << false;
        QTest::newRow("query") << "https://saucenao.com/search.php?api_key=1" << false;
        QTest::newRow("empty query") << "https://saucenao.com/search.php?" << false;
        QTest::newRow("fragment") << "https://saucenao.com/search.php#a" << false;
        QTest::newRow("port") << "https://saucenao.com:8443/search.php" << false;
        QTest::newRow("user") << "https://a@saucenao.com/search.php" << false;
        QTest::newRow("subdomain") << "https://www.saucenao.com/search.php" << false;
        QTest::newRow("trailing dot") << "https://saucenao.com./search.php" << false;
        QTest::newRow("lookalike") << "https://evilsaucenao.com/search.php" << false;
        QTest::newRow("gelbooru") << "https://gelbooru.com/index.php" << false;
        QTest::newRow("empty") << "" << false;
    }
    void onlyTheOneAddress()
    {
        QFETCH(QString, url);
        QFETCH(bool, ok);
        // The boorus' destinations make no difference: not none, not one that names the host.
        DestinationOptions named;
        named.booru = "saucenao.com";
        named.apiHosts = {"saucenao.com", "www.saucenao.com", "evilsaucenao.com"};
        named.mediaDomains = {"saucenao.com"};
        named.iconHost = "saucenao.com";
        for (const QList<DestinationOptions> &all :
             {QList<DestinationOptions>{}, QList<DestinationOptions>{DestinationOptions()},
              QList<DestinationOptions>{named}})
            QCOMPARE(route(QUrl(url), FetchKind::ImageLookup, all).verdict.ok, ok);
    }

    void noOtherKindReachesIt()
    {
        DestinationOptions named;
        named.booru = "saucenao.com";
        named.apiHosts = {"saucenao.com", "img.saucenao.com"};
        named.apiPath = "/search.php";
        named.extraApiPaths = {"/index.php"};
        named.mediaHosts = {"saucenao.com", "img1.saucenao.com"};
        named.mediaShardSuffixes = {"saucenao.com"};
        named.mediaDomains = {"saucenao.com"};
        named.iconHost = "saucenao.com";
        const QList<DestinationOptions> all{DestinationOptions(), named};
        QVERIFY(!route(kSauce, FetchKind::Api, all).verdict.ok);
        QVERIFY(!route(QUrl("https://saucenao.com/index.php"), FetchKind::Api, all).verdict.ok);
        QVERIFY(!route(QUrl("https://img.saucenao.com/index.php"), FetchKind::Api, all).verdict.ok);
        for (const char *host : {"saucenao.com", "img1.saucenao.com"})
            QVERIFY(!route(QUrl(QString("https://%1/images/aa/bb/x.jpg").arg(host)),
                           FetchKind::Media, all).verdict.ok);
        QVERIFY(!route(QUrl("https://saucenao.com/favicon.ico"), FetchKind::Icon, all).verdict.ok);
        // Gelbooru is still where it was.
        QVERIFY(route(QUrl("https://gelbooru.com/index.php"), FetchKind::Api, all).verdict.ok);
    }

    void theKindAndTheMethodBelongTogether()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QCOMPARE(get(f, kSauce, FetchKind::ImageLookup).errorCode, "POLICY_REJECTED");
        QCOMPARE(post(f, QUrl("https://gelbooru.com/index.php"), FetchKind::Api).errorCode,
                 "POLICY_REJECTED");
        QCOMPARE(post(f, kSauce, FetchKind::Api).errorCode, "POLICY_REJECTED");
        QTemporaryDir dir;
        Waiting w;
        QObject context;
        const auto done = [&](const FetchResult &r) { w.result = r; w.done = true; };
        f.download(kSauce, FetchKind::ImageLookup, dir.filePath("x"), &context, {}, done);
        QTRY_VERIFY(w.done);
        QCOMPARE(w.result.errorCode, "POLICY_REJECTED");
        w = {};
        f.fetchRange(kSauce, FetchKind::ImageLookup, 0, 10, 1000, &context, {}, done);
        QTRY_VERIFY(w.done);
        QCOMPARE(w.result.errorCode, "POLICY_REJECTED");
        QCOMPARE(server.requests().size(), 0);
    }

    void whatIsSent()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{\"a\":1}"); });
        GelbooruFetcher f;
        f.setDestinations({}); // no booru at all
        f.setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        const QByteArray body("a\0b\r\nc", 6);
        const FetchResult r = post(f, kSauce, FetchKind::ImageLookup, body);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.body, "{\"a\":1}");
        QCOMPARE(server.requests().size(), 1);
        const FakeRequest sent = server.requests().first();
        QCOMPARE(sent.method, "POST");
        QCOMPARE(sent.target, "/search.php");
        QCOMPARE(sent.body, body);
        QCOMPARE(sent.header("content-type"), "multipart/form-data; boundary=x");
        for (const char *name : {"referer", "cookie", "origin", "authorization"})
            QVERIFY2(!sent.has(name), name);
    }

    void repliesAreChecked()
    {
        FakeResponse answer;
        FakeHttpServer server([&](const FakeRequest &) { return answer; });
        GelbooruFetcher f;
        f.setBackoff(1, 1);
        f.setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        answer.status = 302;
        answer.add("Location", server.baseUrl().toLatin1() + "/elsewhere");
        QCOMPARE(post(f, kSauce).errorCode, "POLICY_REJECTED");
        QCOMPARE(server.requests().size(), 1); // the image went nowhere else

        answer = FakeResponse::json(200, QByteArray(2000, 'x'));
        QCOMPARE(post(f, kSauce, FetchKind::ImageLookup, "b", 1000).errorCode, "TOO_LARGE");

        // Which limit was reached stands in the body.
        answer = FakeResponse::json(429, "{\"why\":1}");
        FetchResult r = post(f, kSauce);
        QCOMPARE(r.errorCode, "RATE_LIMITED");
        QCOMPARE(r.status, 429);
        QCOMPARE(r.body, "{\"why\":1}");
        QTest::qWait(20);
        answer = FakeResponse::json(403, "{\"no\":1}");
        r = post(f, kSauce);
        QCOMPARE(r.status, 403);
        QCOMPARE(r.body, "{\"no\":1}");
    }

    void itsBackoffIsItsOwn()
    {
        FakeHttpServer server([](const FakeRequest &q) {
            return FakeResponse::json(q.method == "POST" ? 429 : 200, "{}");
        });
        GelbooruFetcher f;
        f.setBackoff(60'000, 60'000);
        f.setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QCOMPARE(post(f, kSauce).errorCode, "RATE_LIMITED");
        QVERIFY(get(f, QUrl("https://gelbooru.com/index.php?a=1"), FetchKind::Api).ok());
        const FetchResult again = post(f, kSauce);
        QCOMPARE(again.errorCode, "RATE_LIMITED");
        QVERIFY(again.retryAfterMs > 0);
        QCOMPARE(server.requests().size(), 2); // not asked again while it waits
    }

    void dnsAnswersAreChecked()
    {
        GelbooruFetcher f;
        f.setTestResolver([](const QString &) { return QList<QHostAddress>{QHostAddress("10.0.0.7")}; });
        QCOMPARE(post(f, kSauce).errorCode, "POLICY_REJECTED");
    }

    void aborting()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        QObject context;
        Waiting w;
        const auto done = [&](const FetchResult &r) { w.result = r; w.done = true; };
        auto abort = f.post(kSauce, FetchKind::ImageLookup, "x/y", "b", &context, done, 1000);
        QTRY_COMPARE(server.requests().size(), 1);
        abort();
        QTRY_VERIFY(w.done);
        QCOMPARE(w.result.errorCode, "ABORTED");
        abort(); // harmless
        // Before anything was sent.
        w = {};
        f.post(kSauce, FetchKind::ImageLookup, "x/y", "b", &context, done, 1000)();
        QTRY_VERIFY(w.done);
        QCOMPARE(w.result.errorCode, "ABORTED");
        QCOMPARE(server.requests().size(), 1);
    }
};

QTEST_GUILESS_MAIN(TstLookupNetwork)
#include "tst_lookupnetwork.moc"
