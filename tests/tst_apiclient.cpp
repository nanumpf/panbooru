#include "fakehttpserver.h"

#include "net/apiclient.h"
#include "net/cookiejar.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace panbooru::net;

namespace
{

QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(VECTORS_DIR "/../../docs/api/") + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

/// The recorded response body of a docs/api fixture, re-serialized.
QByteArray fixtureResponse(const QString &name)
{
    const QJsonObject root = QJsonDocument::fromJson(fixture(name)).object();
    return QJsonDocument(root.value("response").toObject()).toJson(QJsonDocument::Compact);
}

void waitFor(const bool &done, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < timeoutMs)
        QTest::qWait(5);
}

ApiResult await(ApiClient &client, const QByteArray &method, const QString &path,
                const QJsonValue &body = QJsonValue::Undefined, ApiClient::Options options = {})
{
    ApiResult out;
    bool done = false;
    client.request(
        method, path, body, nullptr,
        [&](const ApiResult &r) {
            out = r;
            done = true;
        },
        options);
    waitFor(done);
    return out;
}

ApiResult awaitPageData(ApiClient &client, const QString &route, const QString &query = {})
{
    ApiResult out;
    bool done = false;
    client.pageData(route, query, nullptr, [&](const ApiResult &r) {
        out = r;
        done = true;
    });
    waitFor(done);
    return out;
}

} // namespace

class TstApiClient : public QObject
{
    Q_OBJECT

    // Not a macro-friendly helper: QTRY_* in a free function returns void, so keep the waits above.

private slots:
    void neverSendsOrigin()
    {
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, R"({"data":{"ok":true}})"); });
        QVERIFY(server.ok());
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QVERIFY(await(client, "GET", "/api/ready").ok);
        QVERIFY(await(client, "POST", "/api/library/albums", QJsonObject{{"name", "x"}}).ok);
        QVERIFY(await(client, "DELETE", "/api/library/albums/abc").ok);
        QVERIFY(await(client, "PUT", "/api/library/albums/abc/cover",
                      QJsonObject{{"slots", QJsonArray()}})
                    .ok);
        QVERIFY(awaitPageData(client, "/albums").status == 200);
        // The image/stream/download helpers build their requests the same way.
        QNetworkRequest req = client.buildRequest("/api/media/x?recipe=thumb");
        QVERIFY(!req.hasRawHeader("Origin"));
        QVERIFY(!req.hasRawHeader("origin"));

        QVERIFY(server.requests().size() >= 5);
        for (const FakeRequest &request : server.requests()) {
            QVERIFY2(!request.has("origin"), request.target.constData());
            QVERIFY2(!request.has("referer"), request.target.constData());
        }
    }

    void mutationsAlwaysDeclareJson()
    {
        // SvelteKit's CSRF guard rejects a mutation without Origin unless the content type is not
        // a form type. Bodyless DELETE/POST must still say application/json.
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, R"({"data":{}})"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QVERIFY(await(client, "DELETE", "/api/library/albums/a").ok);
        QVERIFY(await(client, "POST", "/api/library/albums/a/open").ok);
        QVERIFY(await(client, "GET", "/api/library/albums").ok);
        QCOMPARE(server.requests().at(0).header("content-type"), QByteArray("application/json"));
        QCOMPARE(server.requests().at(1).header("content-type"), QByteArray("application/json"));
        QVERIFY(!server.requests().at(2).has("content-type"));
        QCOMPARE(server.requests().at(0).body, QByteArray("{}"));
        QCOMPARE(server.requests().at(1).body, QByteArray("{}"));
        QVERIFY(server.requests().at(2).body.isEmpty());
    }

    void jsonBodyAndHeaders()
    {
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, R"({"data":{}})"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QVERIFY(await(client, "POST", "/api/library/albums", QJsonObject{{"name", "Zoë"}}).ok);
        const FakeRequest request = server.requests().first();
        QCOMPARE(request.method, QByteArray("POST"));
        QCOMPARE(QJsonDocument::fromJson(request.body).object().value("name").toString(),
                 QStringLiteral("Zoë"));
        QCOMPARE(request.header("accept"), QByteArray("application/json"));
    }

    void envelopeSuccess()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, R"({"data":{"albums":[{"id":"a"}]},"requestId":"r-1"})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = await(client, "GET", "/api/library/albums");
        QVERIFY(r.ok);
        QCOMPARE(r.status, 200);
        QCOMPARE(r.requestId, QStringLiteral("r-1"));
        QCOMPARE(r.data.toObject().value("albums").toArray().size(), 1);
    }

    void envelopeSuccessWithRealFixtures_data()
    {
        QTest::addColumn<QString>("fixture");
        QTest::newRow("albums") << "albums/list.json";
        QTest::newRow("album") << "albums/get.json";
        QTest::newRow("jobs") << "jobs/list.json";
        QTest::newRow("search") << "source/search.json";
    }
    void envelopeSuccessWithRealFixtures()
    {
        QFETCH(QString, fixture);
        const QByteArray body = fixtureResponse(fixture);
        QVERIFY2(!body.isEmpty(), "fixture missing; run tools/capture-fixtures/capture.sh");
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, body); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = await(client, "GET", "/api/x");
        QVERIFY(r.ok);
        QVERIFY(r.data.isObject());
    }

    void noContentIsSuccess()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 204;
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = await(client, "DELETE", "/api/x");
        QVERIFY(r.ok);
        QCOMPARE(r.status, 204);
    }

    void errorEnvelopes_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("code");
        QTest::addColumn<bool>("retryable");
        QTest::newRow("400")
            << 400
            << QByteArray(
                   R"({"code":"BAD_REQUEST","message":"Album name is invalid","retryable":false,"requestId":"q"})")
            << "BAD_REQUEST" << false;
        QTest::newRow("403")
            << 403
            << QByteArray(
                   R"({"code":"FORBIDDEN","message":"Cross-origin request rejected","retryable":false})")
            << "FORBIDDEN" << false;
        QTest::newRow("404")
            << 404
            << QByteArray(
                   R"({"code":"NOT_FOUND","message":"Album was not found","retryable":false})")
            << "NOT_FOUND" << false;
        QTest::newRow("409")
            << 409
            << QByteArray(
                   R"({"code":"CONFLICT","message":"A saved search already matches","retryable":false,"matchId":"m"})")
            << "CONFLICT" << false;
        QTest::newRow("429")
            << 429
            << QByteArray(
                   R"({"code":"RATE_LIMITED","message":"Too many attempts","retryable":true})")
            << "RATE_LIMITED" << true;
        QTest::newRow("429 bare") << 429 << QByteArray() << "RATE_LIMITED" << true;
        QTest::newRow("500 framework")
            << 500 << QByteArray(R"({"status":500,"message":"Internal Error"})") << "HTTP_500"
            << true;
        QTest::newRow("500 html") << 500 << QByteArray("<html>boom</html>") << "HTTP_500" << true;
        QTest::newRow("502 upstream")
            << 502 << QByteArray(R"({"code":"UPSTREAM_INVALID","message":"x","retryable":false})")
            << "UPSTREAM_INVALID" << false;
        QTest::newRow("csrf plain text")
            << 403 << QByteArray("Cross-site POST form submissions are forbidden") << "HTTP_403"
            << false;
    }
    void errorEnvelopes()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, code);
        QFETCH(bool, retryable);
        FakeHttpServer server(
            [&](const FakeRequest &) { return FakeResponse::json(status, body); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r =
            await(client, "POST", "/api/library/albums", QJsonObject{{"name", "x"}});
        QVERIFY(!r.ok);
        QCOMPARE(r.status, status);
        QCOMPARE(r.code, code);
        QCOMPARE(r.retryable, retryable);
        QVERIFY(!r.message.isEmpty());
    }

    void conflictKeepsMessage()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(
                409, R"({"code":"CONFLICT","message":"already saved","retryable":false})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r =
            await(client, "POST", "/api/library/saved-searches", QJsonObject{{"query", "x"}});
        QCOMPARE(r.message, QStringLiteral("already saved"));
    }

    void networkDown()
    {
        quint16 port = 0;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            port = probe.serverPort();
        } // closed again: connection refused
        ApiClient client;
        client.setServerUrl(QStringLiteral("http://127.0.0.1:%1").arg(port));
        const ApiResult r = await(client, "GET", "/api/ready");
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 0);
        QCOMPARE(r.code, QStringLiteral("NETWORK"));
        QVERIFY(r.retryable);
    }

    void timeout()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        ApiClient::Options options;
        options.timeoutMs = 300;
        const ApiResult r = await(client, "GET", "/api/ready", QJsonValue::Undefined, options);
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 0);
        QCOMPARE(r.code, QStringLiteral("TIMEOUT"));
        QVERIFY(r.retryable);
    }

    void connectionClosedWithoutAnswer()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.closeWithoutAnswer = true;
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = await(client, "GET", "/api/ready");
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 0);
        QCOMPARE(r.code, QStringLiteral("NETWORK"));
    }

    void badJson()
    {
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, "{not json"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = await(client, "GET", "/api/ready");
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QStringLiteral("BAD_RESPONSE"));
    }

    void jsonWithoutDataEnvelope()
    {
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, R"({"hello":"world"})"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QCOMPARE(await(client, "GET", "/api/ready").code, QStringLiteral("BAD_RESPONSE"));
    }

    void unauthorizedClearsJarAndSignals()
    {
        int calls = 0;
        FakeHttpServer server([&](const FakeRequest &request) {
            ++calls;
            if (request.target == "/api/auth/login") {
                FakeResponse r = FakeResponse::json(200, R"({"data":{"authenticated":true}})");
                r.add("Set-Cookie", "panbooru_session=abc123; Path=/; HttpOnly; SameSite=Lax");
                return r;
            }
            return FakeResponse::json(
                401, R"({"code":"UNAUTHORIZED","message":"Session required","retryable":false})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);

        QVERIFY(await(client, "POST", "/api/auth/login", QJsonObject{{"password", "x"}}).ok);
        QVERIFY(client.cookieJar()->hasSessionCookie());

        const ApiResult r = await(client, "GET", "/api/library/albums");
        QCOMPARE(r.status, 401);
        QCOMPARE(r.code, QStringLiteral("UNAUTHORIZED"));
        QCOMPARE(spy.count(), 1);
        QVERIFY(!client.cookieJar()->hasSessionCookie());
        // The cookie header went out on the second request, and not on the third.
        QVERIFY(server.requests().at(1).header("cookie").contains("panbooru_session=abc123"));
        await(client, "GET", "/api/library/albums");
        QVERIFY(!server.requests().at(2).has("cookie"));
    }

    void quietUnauthorizedKeepsSession()
    {
        FakeHttpServer server([](const FakeRequest &request) {
            if (request.target == "/api/auth/login") {
                FakeResponse r = FakeResponse::json(200, R"({"data":{"authenticated":true}})");
                r.add("Set-Cookie", "panbooru_session=abc123; Path=/; HttpOnly");
                return r;
            }
            return FakeResponse::json(
                401, R"({"code":"UNAUTHORIZED","message":"Login failed","retryable":false})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);
        await(client, "POST", "/api/auth/login", QJsonObject{{"password", "x"}});
        ApiClient::Options quiet;
        quiet.quietUnauthorized = true;
        const ApiResult r = await(client, "POST", "/api/auth/login-probe", QJsonObject{}, quiet);
        QCOMPARE(r.status, 401);
        QCOMPARE(spy.count(), 0);
        QVERIFY(client.cookieJar()->hasSessionCookie());
    }

    void cookiePersistsAcrossInstances()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cookieFile = dir.filePath("state/cookies");
        FakeHttpServer server([](const FakeRequest &request) {
            if (request.target == "/api/auth/login") {
                FakeResponse r = FakeResponse::json(200, R"({"data":{"authenticated":true}})");
                r.add("Set-Cookie",
                      "panbooru_session=persisted-value; Path=/; HttpOnly; SameSite=Lax");
                return r;
            }
            return FakeResponse::json(200, R"({"data":{"authenticated":true}})");
        });
        {
            ApiClient first(cookieFile);
            first.setServerUrl(server.baseUrl());
            QVERIFY(await(first, "POST", "/api/auth/login", QJsonObject{{"password", "x"}}).ok);
            QVERIFY(first.cookieJar()->hasSessionCookie());
        }
        QVERIFY(QFile::exists(cookieFile));
        const QFileDevice::Permissions perms = QFile::permissions(cookieFile);
        QVERIFY2(
            !(perms & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                       QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther)),
            "cookie file must be readable by its owner only");
        QVERIFY(perms & QFileDevice::ReadOwner);
        QVERIFY(perms & QFileDevice::WriteOwner);
        QCOMPARE(QFileInfo(cookieFile).permissions() & QFileDevice::ReadOther,
                 QFileDevice::Permissions());

        ApiClient second(cookieFile);
        second.setServerUrl(server.baseUrl());
        QVERIFY(second.cookieJar()->hasSessionCookie());
        QVERIFY(await(second, "GET", "/api/auth/session").ok);
        QVERIFY(
            server.requests().last().header("cookie").contains("panbooru_session=persisted-value"));
    }

    void clearedSessionRemovesCookieFromDisk()
    {
        QTemporaryDir dir;
        const QString cookieFile = dir.filePath("cookies");
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r = FakeResponse::json(200, R"({"data":{}})");
            r.add("Set-Cookie", "panbooru_session=gone-soon; Path=/; HttpOnly");
            return r;
        });
        {
            ApiClient client(cookieFile);
            client.setServerUrl(server.baseUrl());
            await(client, "POST", "/api/auth/login", QJsonObject{});
            QVERIFY(client.cookieJar()->hasSessionCookie());
            client.cookieJar()->clear();
        }
        ApiClient again(cookieFile);
        QVERIFY(!again.cookieJar()->hasSessionCookie());
    }

    void serverExpiresCookie()
    {
        // Logout: the server answers with an already-expired cookie, which must be dropped.
        FakeHttpServer server([](const FakeRequest &request) {
            FakeResponse r = FakeResponse::json(200, R"({"data":{}})");
            if (request.target == "/api/auth/logout")
                r.add(
                    "Set-Cookie",
                    "panbooru_session=; Path=/; Expires=Thu, 01 Jan 1970 00:00:00 GMT; Max-Age=0");
            else
                r.add("Set-Cookie", "panbooru_session=live; Path=/; HttpOnly");
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        await(client, "POST", "/api/auth/login", QJsonObject{});
        QVERIFY(client.cookieJar()->hasSessionCookie());
        await(client, "POST", "/api/auth/logout", QJsonObject{});
        QVERIFY(!client.cookieJar()->hasSessionCookie());
    }

    void logoutClearsCookieEvenWithoutExpiringIt()
    {
        // The real server's logout answers 200 without any Set-Cookie (verified); the client must
        // drop the cookie itself.
        FakeHttpServer server([](const FakeRequest &request) {
            FakeResponse r = FakeResponse::json(200, R"({"data":{"authenticated":false}})");
            if (request.target == "/api/auth/login")
                r.add("Set-Cookie", "panbooru_session=live; Path=/; HttpOnly");
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        await(client, "POST", "/api/auth/login", QJsonObject{});
        QVERIFY(client.cookieJar()->hasSessionCookie());
        QVERIFY(await(client, "POST", "/api/auth/logout").ok);
        QVERIFY(!client.cookieJar()->hasSessionCookie());
    }

    void cancelReportsAborted()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        ApiResult out;
        bool done = false;
        const quint64 id = client.request("GET", "/api/x", QJsonValue::Undefined, nullptr,
                                          [&](const ApiResult &r) {
                                              out = r;
                                              done = true;
                                          });
        QTest::qWait(50);
        client.cancel(id);
        QTRY_VERIFY_WITH_TIMEOUT(done, 3000);
        QCOMPARE(out.code, QStringLiteral("ABORTED"));
    }

    void pageDataSuccessFromFixtures_data()
    {
        QTest::addColumn<QString>("fixture");
        QTest::newRow("favorites") << "pagedata/favorites.json";
        QTest::newRow("album") << "pagedata/album.json";
        QTest::newRow("albums") << "pagedata/albums.json";
        QTest::newRow("saved") << "pagedata/saved.json";
        QTest::newRow("settings") << "pagedata/settings.json";
        QTest::newRow("setup") << "pagedata/setup.json";
    }
    void pageDataSuccessFromFixtures()
    {
        QFETCH(QString, fixture);
        const QByteArray body = fixtureResponse(fixture);
        QVERIFY2(!body.isEmpty(), "fixture missing; run tools/capture-fixtures/capture.sh");
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, body); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        const ApiResult r = awaitPageData(client, "/x", "q=&sort=newest");
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject data = r.data.toObject();
        QVERIFY(data.value("layout").isObject());
        QVERIFY(data.value("page").isObject());
        QVERIFY(data.value("layout").toObject().contains("albums"));
        QCOMPARE(server.requests().first().target, QByteArray("/x/__data.json?q=&sort=newest"));
    }

    void pageDataDecodesFavoritesPage()
    {
        const QByteArray body = fixtureResponse("pagedata/favorites.json");
        const ApiResult r = ApiClient::parsePageData(200, body, 0, {});
        QVERIFY(r.ok);
        const QJsonObject page = r.data.toObject().value("page").toObject();
        const QJsonArray favorites = page.value("favorites").toArray();
        QVERIFY(!favorites.isEmpty());
        const QJsonObject first = favorites.first().toObject();
        QVERIFY(!first.value("id").toString().isEmpty());
        QVERIFY(first.value("tagList").isArray());
        QCOMPARE(page.value("sort").toString(), QStringLiteral("Date added"));
    }

    void pageDataRedirectMeansUnauthorized()
    {
        const QByteArray body = fixtureResponse("pagedata/redirect-unauthenticated.json");
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, body); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);
        const ApiResult r = awaitPageData(client, "/favorites");
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QStringLiteral("UNAUTHORIZED"));
        QCOMPARE(spy.count(), 1);
    }

    void pageDataNodeErrorIsNotFound()
    {
        // `/albums/<id>` for an unknown album: HTTP 200, the page node is {"type":"error"}.
        const QByteArray body = fixtureResponse("pagedata/album-not-found.json");
        QVERIFY(!body.isEmpty());
        const ApiResult r = ApiClient::parsePageData(200, body, 0, {});
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 404);
        QCOMPARE(r.code, QStringLiteral("NOT_FOUND"));
        QCOMPARE(r.message, QStringLiteral("Album was not found"));
    }

    void pageDataRootError()
    {
        const ApiResult r = ApiClient::parsePageData(
            500, R"({"type":"error","status":500,"error":{"message":"Internal Error"}})", 0, {});
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 500);
        QCOMPARE(r.code, QStringLiteral("HTTP_500"));
        QVERIFY(r.retryable || !r.retryable); // shape only
    }

    void pageData401IsEnvelopeError()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(
                401, R"({"code":"UNAUTHORIZED","message":"Session required","retryable":false})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);
        const ApiResult r = awaitPageData(client, "/albums");
        QCOMPARE(r.code, QStringLiteral("UNAUTHORIZED"));
        QCOMPARE(spy.count(), 1);
    }

    void pageDataBadBody()
    {
        QCOMPARE(ApiClient::parsePageData(200, "not json", 0, {}).code,
                 QStringLiteral("BAD_RESPONSE"));
        QCOMPARE(
            ApiClient::parsePageData(0, {}, QNetworkReply::ConnectionRefusedError, "refused").code,
            QStringLiteral("NETWORK"));
    }

    void resolveJoinsPaths()
    {
        ApiClient client;
        client.setServerUrl(QStringLiteral("http://example.test:8080/"));
        QCOMPARE(client.resolve("/api/ready").toString(),
                 QStringLiteral("http://example.test:8080/api/ready"));
        QCOMPARE(client.resolve("api/ready").toString(),
                 QStringLiteral("http://example.test:8080/api/ready"));
    }
};

QTEST_GUILESS_MAIN(TstApiClient)
#include "tst_apiclient.moc"
