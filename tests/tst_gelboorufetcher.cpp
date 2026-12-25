#include "backend/net/gelboorufetcher.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"

#include <QEventLoop>
#include <QLocale>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
const QUrl kApi(QStringLiteral("https://gelbooru.com/index.php?page=dapi&json=1"));
const QUrl kMedia(QStringLiteral("https://img3.gelbooru.com/images/0a/1b/x.jpg"));
const QUrl kTbibApi(QStringLiteral("https://tbib.org/index.php?page=dapi"));
const QUrl kTbibTag(QStringLiteral("https://tbib.org/index.php?page=dapi&s=tag&q=index&name=cat"));
const QUrl kTbibMedia(QStringLiteral("https://tbib.org/images/9516/eaefbf.png"));

panbooru::core::BooruProfile profile(const QString &id)
{
    for (const auto &p : panbooru::core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru");
}

/// Gelbooru plus TBIB.
QList<DestinationOptions> twoBoorus()
{
    return {DestinationOptions::forProfile(panbooru::core::gelbooruProfile()),
            DestinationOptions::forProfile(profile("tbib.org"))};
}

FetchResult run(GelbooruFetcher &f, const QUrl &url, FetchKind kind = FetchKind::Api,
                qint64 max = 1 << 20)
{
    QEventLoop loop;
    FetchResult out;
    bool done = false;
    f.fetch(url, kind, &loop, [&](const FetchResult &r) {
        out = r;
        done = true;
        loop.quit();
    }, max);
    if (!done)
        QTimer::singleShot(10000, &loop, &QEventLoop::quit), loop.exec();
    return out;
}
} // namespace

class TstGelbooruFetcher : public QObject
{
    Q_OBJECT
private slots:
    void policyRejectionsNeverTouchTheNetwork()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        QVERIFY(server.ok());
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        const QStringList bad{"http://gelbooru.com/index.php",
                              "https://u:p@gelbooru.com/index.php",
                              "https://gelbooru.com:8443/index.php",
                              "https://127.0.0.1/index.php",
                              "https://evil.test/index.php",
                              "https://gelbooru.com/etc.php"};
        for (const QString &u : bad) {
            const FetchResult r = run(f, QUrl(u));
            QCOMPARE(r.errorCode, QString("POLICY_REJECTED"));
            QCOMPARE(r.status, 0);
            QVERIFY(!r.ok());
        }
        QCOMPARE(run(f, QUrl("https://img3.gelbooru.com/images/0a/1b/x.jpg?x=1"), FetchKind::Media)
                     .errorCode,
                 QString("POLICY_REJECTED"));
        QCOMPARE(server.requests().size(), 0);
    }

    void dnsAnswersAreChecked()
    {
        GelbooruFetcher f;
        QStringList asked;
        f.setTestResolver([&](const QString &host) {
            asked << host;
            return QList<QHostAddress>{QHostAddress("93.184.216.34"), QHostAddress("10.0.0.7")};
        });
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("POLICY_REJECTED"));
        QVERIFY(r.error.contains("address"));
        QVERIFY(!r.hostUnreached); // refused, not unreachable
        QCOMPARE(asked, QStringList{"gelbooru.com"});

        f.setTestResolver([](const QString &) { return QList<QHostAddress>{QHostAddress("::1")}; });
        QCOMPARE(run(f, kApi).errorCode, QString("POLICY_REJECTED"));
        f.setTestResolver([](const QString &) { return QList<QHostAddress>{}; });
        QVERIFY(run(f, kApi).error.contains("dns"));
        QVERIFY(run(f, kApi).hostUnreached);
    }

    // G125: a lookup without an answer (no network) is a passing failure, not a destination the
    // policy refuses; callers give up for good on the latter.
    void failedLookupIsNoPolicyRejection()
    {
        GelbooruFetcher f;
        f.setTestResolver([](const QString &) { return QList<QHostAddress>{}; });
        const FetchResult r = run(f, kApi);
        QVERIFY(!r.ok());
        QVERIFY2(r.errorCode != "POLICY_REJECTED", qPrintable(r.error));
    }

    void okRequestHasNoOriginOrCookies()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, R"({"post":[]})");
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kApi);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.body, QByteArray(R"({"post":[]})"));
        QCOMPARE(server.requests().size(), 1);
        const FakeRequest &req = server.requests().first();
        QCOMPARE(req.method, QByteArray("GET"));
        QVERIFY(req.target.startsWith("/index.php?page=dapi&json=1"));
        QVERIFY(!req.has("origin"));
        QVERIFY(!req.has("cookie"));
        QVERIFY(!req.has("authorization"));
        QVERIFY(!req.has("referer"));
        QCOMPARE(req.header("host"), QByteArray("127.0.0.1:%1").replace("%1", QByteArray::number(server.port())));
    }

    void mediaRequestsCarryGelbooruReferer()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "x"); });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kMedia, FetchKind::Media);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(server.requests().size(), 1);
        const FakeRequest &req = server.requests().first();
        QCOMPARE(req.header("referer"), QByteArray("https://gelbooru.com/"));
        QVERIFY(!req.has("origin"));
        QVERIFY(!req.has("cookie"));
    }

    void redirectsAreRefused()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 302;
            r.add("Location", "http://127.0.0.1:1/secret");
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("POLICY_REJECTED"));
        QVERIFY(r.error.contains("redirect"));
        QCOMPARE(server.requests().size(), 1); // never followed
    }

    void sizeCap()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, QByteArray(5000, 'a'));
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kApi, FetchKind::Api, 1000);
        QCOMPARE(r.errorCode, QString("TOO_LARGE"));
        QVERIFY(r.body.isEmpty());
        QVERIFY(run(f, kApi, FetchKind::Api, 10000).ok());
    }

    void timeout()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setTransferTimeoutMs(300);
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("TIMEOUT"));
        // A timeout is not a rate limit.
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
        QVERIFY(!r.hostUnreached); // the request went out
    }

    /// G97: a host that lets the connection attempt time out was never asked for anything.
    void connectTimeoutIsUnreached()
    {
        QTcpServer silent; // accepts, but its TLS handshake never ends: no request can go out
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com",
                              QUrl(QString("https://127.0.0.1:%1").arg(silent.serverPort())));
        f.setTransferTimeoutMs(300);
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("TIMEOUT"));
        QVERIFY(r.hostUnreached);
    }

    void networkError()
    {
        quint16 port;
        {
            FakeHttpServer gone([](const FakeRequest &) { return FakeResponse(); });
            port = gone.port();
        }
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(QString("http://127.0.0.1:%1").arg(port)));
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("NETWORK"));
        QVERIFY(r.hostUnreached);
    }

    /// Boorus' API requests are spaced, Gelbooru's to its own budget; media are not.
    void otherBoorusApiIsPaced()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setTestApiPacing(400, 2, 50); // two at once, then one every 400 ms
        const auto timeFor = [&](const QUrl &url, FetchKind kind, int count) {
            QElapsedTimer timer;
            timer.start();
            int done = 0;
            for (int i = 0; i < count; ++i)
                f.fetch(url, kind, this, [&](const FetchResult &r) { done += r.ok() ? 1 : 0; });
            if (!QTest::qWaitFor([&] { return done == count; }, 5000))
                return qint64(-1);
            return timer.elapsed();
        };
        // The third to fifth wait 400, 800 and 1200 ms; Gelbooru's fifth 200 ms.
        const qint64 paced = timeFor(kTbibApi, FetchKind::Api, 5);
        QVERIFY2(paced >= 1180 && paced < 4000, qPrintable(QString::number(paced)));
        const qint64 gelbooru = timeFor(kApi, FetchKind::Api, 5);
        QVERIFY2(gelbooru >= 180 && gelbooru < 1000, qPrintable(QString::number(gelbooru)));
        const qint64 media = timeFor(kTbibMedia, FetchKind::Media, 5);
        QVERIFY2(media >= 0 && media < 1000, qPrintable(QString::number(media)));
    }

    void searchesGoBeforeWaitingTagLookups()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        f.setTestApiPacing(100, 1, 50);
        int done = 0;
        const auto count = [&](const FetchResult &r) { done += r.ok() ? 1 : 0; };
        for (int i = 0; i < 4; ++i)
            f.fetch(kTbibTag, FetchKind::Api, this, count);
        f.fetch(kTbibApi, FetchKind::Api, this, count);
        QTRY_COMPARE(done, 5);
        // The first lookup had its turn at once; the search takes the next one.
        QVERIFY(server.requests().at(0).target.contains("s=tag"));
        QVERIFY(!server.requests().at(1).target.contains("s=tag"));
    }

    void refusedTagLookupsDoNotHoldUpSearches()
    {
        FakeHttpServer server([](const FakeRequest &r) {
            if (!r.target.contains("s=tag"))
                return FakeResponse::json(200, "{}");
            FakeResponse refused;
            refused.status = 429;
            refused.add("Retry-After", "30");
            return refused;
        });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        QCOMPARE(run(f, kTbibTag).errorCode, QString("RATE_LIMITED"));
        QVERIFY(run(f, kTbibApi).ok());
        QVERIFY(!f.rateLimit(FetchKind::Api, "tbib.org").limited);
        // The search that went through does not end the lookups' wait.
        QCOMPARE(run(f, kTbibTag).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(server.requests().size(), 2);
    }

    /// A booru with a known budget never gets more in a window than its share of it.
    void budgetBooruStaysWithinItsBudget()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setDestinations({DestinationOptions::forProfile(panbooru::core::gelbooruProfile()),
                           DestinationOptions::forProfile(profile("rule34.xxx"))});
        f.setTestHostOverride("api.rule34.xxx", QUrl(server.baseUrl()));
        // 60 per 1.2 s: 54 of them, 4 at once and then one every 24 ms.
        f.setTestBudgetWindowMs(1200);
        const QUrl api("https://api.rule34.xxx/index.php?page=dapi&s=post&q=index");
        QList<qint64> sentAt;
        QElapsedTimer timer;
        timer.start();
        int done = 0;
        for (int i = 0; i < 70; ++i)
            f.fetch(api, FetchKind::Api, this, [&](const FetchResult &r) {
                done += r.ok() ? 1 : 0;
                sentAt.append(timer.elapsed());
            });
        QTRY_COMPARE_WITH_TIMEOUT(done, 70, 10000);
        // Answers come back in order: the 55th answer is at least a window after the first.
        std::sort(sentAt.begin(), sentAt.end());
        for (qsizetype i = 54; i < sentAt.size(); ++i)
            QVERIFY2(sentAt.at(i) - sentAt.at(i - 54) >= 1150,
                     qPrintable(QString("%1: %2 ms").arg(i).arg(sentAt.at(i) - sentAt.at(i - 54))));
    }

    /// Gelbooru allows 10 requests per second: no second ever holds more than 9 of ours, searches
    /// and tag lookups together, however many are asked at once.
    void gelbooruStaysWithinItsSecond()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setTestBudgetWindowMs(GelbooruFetcher::kSecondWindowMs);
        const QUrl tag("https://gelbooru.com/index.php?page=dapi&s=tag&q=index&names=cat");
        QList<qint64> answeredAt;
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 24; ++i)
            f.fetch(i % 3 ? kApi : tag, FetchKind::Api, this, [&](const FetchResult &r) {
                QVERIFY(r.ok());
                answeredAt.append(timer.elapsed());
            });
        QTRY_COMPARE_WITH_TIMEOUT(answeredAt.size(), 24, 10000);
        for (qsizetype i = 9; i < answeredAt.size(); ++i)
            QVERIFY2(answeredAt.at(i) - answeredAt.at(i - 9) >= 950,
                     qPrintable(QString("%1: %2 ms").arg(i).arg(answeredAt.at(i) - answeredAt.at(i - 9))));
    }

    /// Its 429 is over with the second: the request is asked again instead of failing, and one
    /// that stays refused is reported.
    void gelbooru429IsAskedAgain()
    {
        int refusals = 2;
        FakeHttpServer server([&](const FakeRequest &) {
            if (refusals-- > 0) {
                FakeResponse refused;
                refused.status = 429;
                return refused;
            }
            return FakeResponse::json(200, "{}");
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setTestApiPacing(1, 8, 20);
        QVERIFY(run(f, kApi).ok());
        QCOMPARE(server.requests().size(), 3);
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
        refusals = 100;
        QCOMPARE(run(f, kApi).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(server.requests().size(), 6);
        QVERIFY(f.rateLimit(FetchKind::Api).limited);
    }

    /// Its 429 has no Retry-After: everything waits out the minute, lookups and searches alike.
    void budgetBooru429WaitsTheWindowForEverything()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse refused;
            refused.status = 429;
            return refused;
        });
        GelbooruFetcher f;
        f.setDestinations({DestinationOptions::forProfile(profile("rule34.xxx"))});
        f.setTestHostOverride("api.rule34.xxx", QUrl(server.baseUrl()));
        f.setTestApiPacing(1, 8, 20);
        const QUrl tag("https://api.rule34.xxx/index.php?page=dapi&s=tag&q=index&name=cat");
        const QUrl search("https://api.rule34.xxx/index.php?page=dapi&s=post&q=index");
        const FetchResult r = run(f, tag);
        QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
        QVERIFY2(r.retryAfterMs > 55000, qPrintable(QString::number(r.retryAfterMs)));
        QVERIFY(f.rateLimit(FetchKind::Api, "rule34.xxx").limited);
        QCOMPARE(run(f, search).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(server.requests().size(), 1);
    }

    /// A post request for tag info only is a tag lookup: searches go first.
    void tagInfoRequestsAreTagLookups()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        f.setTestApiPacing(100, 1, 50);
        int done = 0;
        const auto count = [&](const FetchResult &r) { done += r.ok() ? 1 : 0; };
        const QUrl info("https://tbib.org/index.php?page=dapi&s=post&q=index&id=1&json=1"
                        "&fields=tag_info");
        for (int i = 0; i < 3; ++i)
            f.fetch(info, FetchKind::Api, this, count);
        f.fetch(kTbibApi, FetchKind::Api, this, count);
        QTRY_COMPARE(done, 4);
        QVERIFY(server.requests().at(0).target.contains("tag_info"));
        QVERIFY(!server.requests().at(1).target.contains("tag_info"));
    }

    void refusedSearchesHoldUpTagLookups()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse refused;
            refused.status = 429;
            refused.add("Retry-After", "30");
            return refused;
        });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        QCOMPARE(run(f, kTbibApi).errorCode, QString("RATE_LIMITED"));
        const FetchResult r = run(f, kTbibTag);
        QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
        QVERIFY(r.retryAfterMs > 25000);
        QCOMPARE(server.requests().size(), 1);
    }

    /// xbooru.com answers too many requests with a 404: asked again, twice at most.
    void otherBoorus404IsAskedAgain()
    {
        int failing = 1;
        FakeHttpServer server([&](const FakeRequest &) {
            return failing-- > 0 ? FakeResponse::json(404, "nope") : FakeResponse::json(200, "{}");
        });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        f.setTestApiPacing(1, 8, 20);
        QVERIFY(run(f, kTbibApi).ok());
        QCOMPARE(server.requests().size(), 2);

        failing = 100;
        const FetchResult r = run(f, kTbibApi);
        QCOMPARE(r.errorCode, QString("HTTP_404"));
        QCOMPARE(server.requests().size(), 2 + 1 + GelbooruFetcher::kBusyRetries);
        QVERIFY(!f.rateLimit(FetchKind::Api, "tbib.org").limited);
    }

    void httpErrorKeepsStatus()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(404, "{}"); });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.status, 404);
        QCOMPARE(r.errorCode, QString("HTTP_404"));
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
    }

    void rateLimitBacksOffAndRecovers()
    {
        int mode = 429;
        FakeHttpServer server([&](const FakeRequest &) {
            if (mode == 200)
                return FakeResponse::json(200, "{}");
            FakeResponse r;
            r.status = mode;
            if (mode == 429)
                r.add("Retry-After", "30");
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setBackoff(50, 400);

        FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
        QVERIFY(r.retryAfterMs > 25000 && r.retryAfterMs <= 30000);
        QCOMPARE(server.requests().size(), 1);
        QVERIFY(f.rateLimit(FetchKind::Api).limited);
        QVERIFY(!f.rateLimit(FetchKind::Media).limited); // independent per kind

        // While limited the fetcher answers locally; nothing reaches the server (no loop).
        for (int i = 0; i < 3; ++i) {
            r = run(f, kApi);
            QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
            QCOMPARE(r.status, 429);
            QVERIFY(r.retryAfterMs > 0);
        }
        QCOMPARE(server.requests().size(), 1);
    }

    // G23: servers may give Retry-After as an HTTP date (RFC 9110), which always ends in "GMT".
    void retryAfterAsAnHttpDateIsKept()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 429;
            const QDateTime until = QDateTime::currentDateTimeUtc().addSecs(60);
            r.add("Retry-After",
                  QLocale::c().toString(until, "ddd, dd MMM yyyy hh:mm:ss").toLatin1() + " GMT");
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kApi);
        QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
        QVERIFY2(r.retryAfterMs > 50000 && r.retryAfterMs <= 60000,
                 qPrintable(QString("waits %1 ms").arg(r.retryAfterMs)));
    }

    void fiveHundredBacksOffExponentially()
    {
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.status = 503;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setBackoff(40, 160);
        QCOMPARE(run(f, kApi).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(f.rateLimit(FetchKind::Api).consecutiveFailures, 1);
        QTest::qWait(60);
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
        QCOMPARE(run(f, kApi).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(f.rateLimit(FetchKind::Api).consecutiveFailures, 2);
        const qint64 second = f.rateLimit(FetchKind::Api).retryAfterMs;
        QVERIFY2(second > 40 && second <= 80, qPrintable(QString::number(second)));
        QTest::qWait(100);
        run(f, kApi);
        run(f, kApi); // limited locally or failing again: never above the cap
        QVERIFY(f.rateLimit(FetchKind::Api).retryAfterMs <= 160);
    }

    void burstCountsAsOneFailure()
    {
        // Gelbooru answers a burst with a run of 429s. Requests already in flight together are
        // one failure: before, each one doubled the wait and the API stayed locked at the cap.
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.status = 429;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setBackoff(1000, 60000);
        QEventLoop loop;
        int pending = 6;
        for (int i = 0; i < 6; ++i)
            f.fetch(kApi, FetchKind::Api, &loop, [&](const FetchResult &r) {
                QCOMPARE(r.errorCode, QString("RATE_LIMITED"));
                if (--pending == 0)
                    loop.quit();
            });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
        QCOMPARE(pending, 0);
        QCOMPARE(server.requests().size(), 6);
        const auto limit = f.rateLimit(FetchKind::Api);
        QCOMPARE(limit.consecutiveFailures, 1);
        QVERIFY2(limit.retryAfterMs <= 1000, qPrintable(QString::number(limit.retryAfterMs)));
    }

    void successClearsState()
    {
        int mode = 503;
        FakeHttpServer server([&](const FakeRequest &) {
            if (mode == 200)
                return FakeResponse::json(200, "{}");
            FakeResponse r;
            r.status = mode;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        f.setBackoff(30, 30);
        QSignalSpy spy(&f, &GelbooruFetcher::rateLimitChanged);
        QCOMPARE(run(f, kApi).errorCode, QString("RATE_LIMITED"));
        QTest::qWait(50);
        mode = 200;
        QVERIFY(run(f, kApi).ok());
        QCOMPARE(f.rateLimit(FetchKind::Api).consecutiveFailures, 0);
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
        QCOMPARE(spy.size(), 2); // limited, then cleared
    }

    void downloadWritesFileAndReportsProgress()
    {
        const QByteArray payload(70000, 'x');
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.add("Content-Type", "image/jpeg");
            r.body = payload;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        QTemporaryDir dir;
        const QString dest = dir.filePath("out.bin");
        QEventLoop loop;
        FetchResult res;
        qint64 lastReceived = 0;
        f.download(kMedia, FetchKind::Media, dest, &loop,
                   [&](qint64 got, qint64) { lastReceived = got; },
                   [&](const FetchResult &r) {
                       res = r;
                       loop.quit();
                   });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
        QVERIFY2(res.ok(), qPrintable(res.error));
        QVERIFY(res.body.isEmpty());
        QFile file(dest);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
        QCOMPARE(lastReceived, qint64(payload.size()));
    }

    // Gelbooru's image hosts slow a connection to a crawl once it has carried a few tens of MB:
    // media moves to fresh connections (a new manager) after a byte budget, and a retired
    // manager goes away once its replies are done.
    void mediaMovesToFreshConnectionsAfterBudget()
    {
        const QByteArray payload(70000, 'x');
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.body = payload;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        f.setTestMediaConnectionBudget(100000);
        QTemporaryDir dir;
        auto download = [&](const QString &name) {
            QEventLoop loop;
            FetchResult res;
            f.download(kMedia, FetchKind::Media, dir.filePath(name), &loop, {},
                       [&](const FetchResult &r) {
                           res = r;
                           loop.quit();
                       });
            QTimer::singleShot(10000, &loop, &QEventLoop::quit);
            loop.exec();
            return res;
        };
        QVERIFY(download("a").ok());
        QCOMPARE(f.testMediaGeneration(), 0);
        QVERIFY(download("b").ok()); // 140 KB through the first manager: it retires
        QVERIFY(download("c").ok());
        QCOMPARE(f.testMediaGeneration(), 1);
        // The one in use and its successor, which is opened ahead with a request for one byte
        // once half the budget is used up.
        QTRY_COMPARE(f.testMediaManagers(), 2);
        const auto warmUps = [&] {
            return std::count_if(server.requests().cbegin(), server.requests().cend(),
                                 [](const FakeRequest &r) { return r.header("range") == "bytes=0-0"; });
        };
        QTRY_COMPARE(warmUps(), 2);
    }

    // Video data fills a connection, and a skip must not wait behind it: parts of videos have a
    // second connection, opened before it is needed.
    void partsOfVideosHaveASecondConnection()
    {
        FakeHttpServer server([&](const FakeRequest &request) {
            FakeResponse r;
            r.hang = request.header("range") != "bytes=0-0";
            r.status = 206;
            r.add("Content-Range", "bytes 0-0/1000");
            r.body = "x";
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        QObject context;
        QList<std::function<void()>> aborts;
        for (int i = 0; i < 3; ++i)
            aborts.append(f.fetchRange(kMedia, FetchKind::Media, 100 * (i + 1), 10, 60000, &context, [](const auto &) {},
                                       [](const FetchResult &) {}));
        QTRY_COMPARE(server.requests().size(), 4); // and one for a single byte: the second connection
        QCOMPARE(f.testMediaManagers(), 2);
        QCOMPARE(f.testRangedRequests(), (QList<int>{2, 1}));
        for (const auto &abort : aborts)
            abort();
        QTRY_COMPARE(f.testRangedRequests(), (QList<int>{0, 0}));
    }

    // G22: a connection opened ahead asks for one byte. A server without range support answers
    // with the whole file, which must not be downloaded a second time for nothing.
    void warmUpDoesNotDownloadTheWholeFile()
    {
        constexpr qint64 kFile = 64 * 1024 * 1024;
        const QByteArray block(256 * 1024, 'x');
        qint64 warmSent = 0;
        bool warmAsked = false, warmClosed = false;
        QTcpServer server; // answers `Range` with 200 and the file, at the client's pace
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const QByteArray head = socket->readAll().toLower();
                if (!head.contains("range: bytes=0-0\r\n"))
                    return; // the part of the video itself: left unanswered
                warmAsked = true;
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: " +
                              QByteArray::number(kFile) + "\r\n\r\n");
                const auto more = [&, socket] {
                    while (warmSent < kFile && socket->bytesToWrite() < block.size()) {
                        socket->write(block);
                        warmSent += block.size();
                    }
                };
                connect(socket, &QTcpSocket::bytesWritten, socket, more);
                connect(socket, &QTcpSocket::disconnected, socket, [&] { warmClosed = true; });
                more();
            });
        });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com",
                              QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort())));
        QObject context;
        const auto abort = f.fetchRange(kMedia, FetchKind::Media, 0, 1000, 60000, &context,
                                        [](const auto &) {}, [](const FetchResult &) {});
        QTRY_VERIFY(warmAsked);
        // Over once the file went out or the client hung up (or stopped reading).
        (void)QTest::qWaitFor([&] { return warmSent >= kFile || warmClosed; }, 10000);
        abort();
        QVERIFY2(warmSent < kFile / 2, qPrintable(QString("%1 MB of a %2 MB file sent for one byte")
                                                      .arg(warmSent >> 20).arg(kFile >> 20)));
    }

    // The destination is opened on the first data; a successful empty body still leaves a file.
    void emptyDownloadCreatesEmptyFile()
    {
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse(); });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        QTemporaryDir dir;
        const QString dest = dir.filePath("out.bin");
        QEventLoop loop;
        FetchResult res;
        f.download(kMedia, FetchKind::Media, dest, &loop, {}, [&](const FetchResult &r) {
            res = r;
            loop.quit();
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
        QVERIFY2(res.ok(), qPrintable(res.error));
        QVERIFY(QFile::exists(dest));
        QCOMPARE(QFileInfo(dest).size(), 0);
    }

    void downloadCancelAndFailureLeaveNoFile()
    {
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.status = 404;
            return r;
        });
        GelbooruFetcher f;
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        QTemporaryDir dir;
        const QString dest = dir.filePath("out.bin");
        QEventLoop loop;
        FetchResult res;
        f.download(kMedia, FetchKind::Media, dest, &loop, {}, [&](const FetchResult &r) {
            res = r;
            loop.quit();
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
        QCOMPARE(res.status, 404);
        QVERIFY(!QFile::exists(dest));

        // Cancelled before it starts: nothing hits the network.
        const int before = server.requests().size();
        QEventLoop loop2;
        f.download(kMedia, FetchKind::Media, dest, &loop2, {}, [&](const FetchResult &r) {
            res = r;
            loop2.quit();
        }, [] { return true; });
        QTimer::singleShot(10000, &loop2, &QEventLoop::quit);
        loop2.exec();
        QCOMPARE(res.errorCode, QString("ABORTED"));
        QCOMPARE(server.requests().size(), before);
    }

    // ---- several boorus ----

    void onlyGelbooruUntilDestinationsAreSet()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        QCOMPARE(run(f, kTbibApi).errorCode, QString("POLICY_REJECTED"));
        QCOMPARE(run(f, kTbibMedia, FetchKind::Media).errorCode, QString("POLICY_REJECTED"));
        QCOMPARE(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).errorCode,
                 QString("POLICY_REJECTED"));
        QCOMPARE(server.requests().size(), 0);

        f.setDestinations(twoBoorus());
        QVERIFY(run(f, kTbibApi).ok());
        QVERIFY(run(f, kTbibMedia, FetchKind::Media).ok());
        QVERIFY(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).ok());
        QCOMPARE(server.requests().size(), 3);

        // Taking a booru away refuses it again; no destinations refuse everything.
        f.setDestinations({DestinationOptions()});
        QCOMPARE(run(f, kTbibApi).errorCode, QString("POLICY_REJECTED"));
        f.setDestinations({});
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QCOMPARE(run(f, kApi).errorCode, QString("POLICY_REJECTED"));
        QCOMPARE(server.requests().size(), 3);
    }

    void dnsIsCheckedForEveryBooru()
    {
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        QStringList asked;
        f.setTestResolver([&](const QString &host) {
            asked << host;
            return QList<QHostAddress>{QHostAddress("10.0.0.7")};
        });
        const FetchResult r = run(f, kTbibMedia, FetchKind::Media);
        QCOMPARE(r.errorCode, QString("POLICY_REJECTED"));
        QVERIFY(r.error.contains("address"));
        QCOMPARE(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).errorCode,
                 QString("POLICY_REJECTED"));
        QCOMPARE(asked, (QStringList{"tbib.org", "tbib.org"}));
    }

    void redirectsAreRefusedForEveryBooru()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 301;
            r.add("Location", "https://gelbooru.com/index.php");
            return r;
        });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        const FetchResult r = run(f, kTbibMedia, FetchKind::Media);
        QCOMPARE(r.errorCode, QString("POLICY_REJECTED"));
        QVERIFY(r.error.contains("redirect"));
        QCOMPARE(server.requests().size(), 1);
    }

    // Overrides for several hosts each send their own host's requests to their own target.
    void overridesPerHost()
    {
        FakeHttpServer gelbooru([](const FakeRequest &) { return FakeResponse::json(200, "g"); });
        FakeHttpServer tbib([](const FakeRequest &) { return FakeResponse::json(200, "t"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        f.setTestHostOverride("tbib.org", QUrl(tbib.baseUrl()));
        QCOMPARE(run(f, kApi).body, QByteArray("g"));
        QCOMPARE(run(f, kTbibApi).body, QByteArray("t"));
        QCOMPARE(gelbooru.requests().size(), 1);
        QCOMPARE(tbib.requests().size(), 1);
        // Policy still runs on the original URL first.
        QCOMPARE(run(f, QUrl("https://tbib.org/other.php")).errorCode, QString("POLICY_REJECTED"));
        QCOMPARE(tbib.requests().size(), 1);
    }

    void backoffIsPerBooru()
    {
        FakeHttpServer tbib([](const FakeRequest &) {
            FakeResponse r;
            r.status = 429;
            r.add("Retry-After", "30");
            return r;
        });
        FakeHttpServer gelbooru([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("tbib.org", QUrl(tbib.baseUrl()));
        f.setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        f.setTestHostOverride("img3.gelbooru.com", QUrl(gelbooru.baseUrl()));

        QCOMPARE(run(f, kTbibApi).errorCode, QString("RATE_LIMITED"));
        QVERIFY(f.rateLimit(FetchKind::Api, "tbib.org").limited);
        QVERIFY(!f.rateLimit(FetchKind::Media, "tbib.org").limited);
        QVERIFY(!f.rateLimit(FetchKind::Api).limited);
        QVERIFY(!f.rateLimit(FetchKind::Api, "gelbooru").limited);

        // TBIB answers locally while limited; Gelbooru is still called.
        QCOMPARE(run(f, kTbibApi).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(tbib.requests().size(), 1);
        QVERIFY(run(f, kApi).ok());
        QVERIFY(run(f, kMedia, FetchKind::Media).ok());
        QCOMPARE(gelbooru.requests().size(), 2);

        // TBIB's media and icon have their own state.
        QCOMPARE(run(f, kTbibMedia, FetchKind::Media).errorCode, QString("RATE_LIMITED"));
        QCOMPARE(tbib.requests().size(), 2);
        QVERIFY(f.rateLimit(FetchKind::Media, "tbib.org").limited);
        QVERIFY(!f.rateLimit(FetchKind::Icon, "tbib.org").limited);
        QCOMPARE(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).errorCode,
                 QString("RATE_LIMITED"));
        QCOMPARE(tbib.requests().size(), 3);
        QVERIFY(f.rateLimit(FetchKind::Icon, "tbib.org").limited);
        QVERIFY(!f.rateLimit(FetchKind::Media).limited);
    }

    void refererOnlyForGelbooru()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "x"); });
        GelbooruFetcher f;
        f.setDestinations(twoBoorus());
        f.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        QVERIFY(run(f, kMedia, FetchKind::Media).ok());
        QVERIFY(run(f, kTbibMedia, FetchKind::Media).ok());
        QVERIFY(run(f, kTbibApi).ok());
        QVERIFY(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).ok());
        QCOMPARE(server.requests().size(), 4);
        QCOMPARE(server.requests().at(0).header("referer"), QByteArray("https://gelbooru.com/"));
        for (int i = 1; i < 4; ++i) {
            const FakeRequest &req = server.requests().at(i);
            QVERIFY(!req.has("referer"));
            QVERIFY(!req.has("origin"));
            QVERIFY(!req.has("cookie"));
            QVERIFY(!req.has("authorization"));
        }
    }

    void mediaOnlyBooruStillDownloads()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "x"); });
        GelbooruFetcher f;
        auto off = DestinationOptions::forProfile(profile("tbib.org"));
        off.mediaOnly = true;
        f.setDestinations({DestinationOptions(), off});
        f.setTestHostOverride("tbib.org", QUrl(server.baseUrl()));
        QVERIFY(run(f, kTbibMedia, FetchKind::Media).ok());
        QCOMPARE(run(f, kTbibApi).errorCode, QString("POLICY_REJECTED"));
        QCOMPARE(run(f, QUrl("https://tbib.org/favicon.ico"), FetchKind::Icon).errorCode,
                 QString("POLICY_REJECTED"));
        QCOMPARE(server.requests().size(), 1);
    }

    void callbackSkippedWhenContextDies()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        GelbooruFetcher f;
        f.setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        bool called = false;
        auto *ctx = new QObject;
        f.fetch(kApi, FetchKind::Api, ctx, [&](const FetchResult &) { called = true; });
        delete ctx;
        QTest::qWait(300);
        QVERIFY(!called);
    }
};

QTEST_MAIN(TstGelbooruFetcher)
#include "tst_gelboorufetcher.moc"
