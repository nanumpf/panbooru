#include "fakehttpserver.h"

#include "net/apiclient.h"
#include "net/cookiejar.h"
#include "net/streamproxy.h"

#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::net;

namespace
{

struct RawReply {
    int status = 0;
    QHash<QByteArray, QByteArray> headers;
    QByteArray body;
    bool closed = false;
};

/// A bare TCP client, like the one inside QMediaPlayer: sends a request, reads until close.
RawReply rawRequest(const QUrl &url, const QByteArray &method,
                    const QList<QPair<QByteArray, QByteArray>> &headers = {}, int timeoutMs = 5000)
{
    RawReply out;
    QTcpSocket socket;
    socket.connectToHost(url.host(), quint16(url.port()));
    if (!socket.waitForConnected(2000))
        return out;
    QByteArray request = method + " " + url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority) +
                         " HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    for (const auto &header : headers)
        request += header.first + ": " + header.second + "\r\n";
    request += "\r\n";
    socket.write(request);
    QByteArray all;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QTest::qWait(5);
        all += socket.readAll();
        if (socket.state() != QAbstractSocket::ConnectedState) {
            all += socket.readAll();
            out.closed = true;
            break;
        }
    }
    const qsizetype end = all.indexOf("\r\n\r\n");
    if (end < 0)
        return out;
    const QList<QByteArray> lines = all.left(end).split('\n');
    out.status = lines.value(0).split(' ').value(1).toInt();
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon > 0)
            out.headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }
    out.body = all.mid(end + 4);
    return out;
}

QByteArray pattern(qsizetype size)
{
    QByteArray bytes(size, 0);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = char((i * 31 + (i >> 8)) & 0xff);
    return bytes;
}

} // namespace

class TstStreamProxy : public QObject
{
    Q_OBJECT
private slots:
    void allowedPaths_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("allowed");
        QTest::newRow("media") << "/api/media/abc_DEF-123" << true;
        QTest::newRow("media query") << "/api/media/abc?recipe=thumb" << true;
        QTest::newRow("original") << "/api/library/originals/0f96fa9f-5f4c-4c1c-a6ee-45ce40fbf9c8"
                                  << true;
        QTest::newRow("original download") << "/api/library/originals/x?download=1" << true;
        QTest::newRow("empty media") << "/api/media/" << false;
        QTest::newRow("albums") << "/api/library/albums" << false;
        QTest::newRow("auth") << "/api/auth/session" << false;
        QTest::newRow("export") << "/api/library/exports" << false;
        QTest::newRow("dot dot") << "/api/media/../auth/session" << false;
        QTest::newRow("dot dot original") << "/api/library/originals/../albums" << false;
        QTest::newRow("encoded dot") << "/api/media/%2e%2e/auth" << false;
        QTest::newRow("encoded slash") << "/api/media/a%2Fb" << false;
        QTest::newRow("backslash") << "/api/media/a\\b" << false;
        QTest::newRow("absolute url") << "http://evil.test/api/media/x" << false;
        QTest::newRow("no leading slash") << "api/media/x" << false;
    }
    void allowedPaths()
    {
        QFETCH(QString, path);
        QFETCH(bool, allowed);
        QCOMPARE(StreamProxy::isAllowedPath(path), allowed);
    }

    void urlIsLoopbackWithTokenAndOnlyForAllowedPaths()
    {
        ApiClient client;
        StreamProxy proxy(&client);
        QVERIFY(proxy.urlFor("/api/library/albums").isEmpty());
        const QUrl url = proxy.urlFor("/api/media/abc?recipe=thumb");
        QVERIFY(url.isValid());
        QCOMPARE(url.host(), QStringLiteral("127.0.0.1"));
        QVERIFY(url.port() > 0);
        QVERIFY(url.path().endsWith("/api/media/abc"));
        QCOMPARE(url.query(), QStringLiteral("recipe=thumb"));
        // 32 hex characters of per-run token between host and the API path.
        QRegularExpression re(R"(^/[0-9a-f]{32}/api/media/abc$)");
        QVERIFY2(re.match(url.path()).hasMatch(), qPrintable(url.path()));
        ApiClient client2;
        StreamProxy other(&client2);
        QVERIFY(other.urlFor("/api/media/abc").path() != url.path());
    }

    void forwardsRangeCookieAndNeverOrigin()
    {
        const QByteArray content = pattern(100000);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        // Put a session cookie into the jar the way a login would.
        QNetworkCookie cookie("panbooru_session", "sesssion-value");
        cookie.setPath("/");
        cookie.setDomain("127.0.0.1");
        client.cookieJar()->insertCookie(cookie);

        StreamProxy proxy(&client);
        const QUrl url = proxy.urlFor("/api/media/REF");
        QVERIFY(url.isValid());

        const RawReply full = rawRequest(url, "GET");
        QCOMPARE(full.status, 200);
        QCOMPARE(full.body, content);
        QCOMPARE(full.headers.value("content-length"), QByteArray::number(content.size()));
        QCOMPARE(full.headers.value("accept-ranges"), QByteArray("bytes"));
        QCOMPARE(full.headers.value("content-type"), QByteArray("video/mp4"));

        const RawReply partial = rawRequest(url, "GET", {{"Range", "bytes=1000-1999"}});
        QCOMPARE(partial.status, 206);
        QCOMPARE(partial.body, content.mid(1000, 1000));
        QCOMPARE(partial.headers.value("content-range"), QByteArray("bytes 1000-1999/100000"));

        const RawReply tail = rawRequest(url, "GET", {{"Range", "bytes=99990-"}});
        QCOMPARE(tail.status, 206);
        QCOMPARE(tail.body, content.mid(99990));

        const RawReply bad = rawRequest(url, "GET", {{"Range", "bytes=999999999-"}});
        QCOMPARE(bad.status, 416);
        QCOMPARE(bad.headers.value("content-range"), QByteArray("bytes */100000"));

        QVERIFY(server.requests().size() >= 4);
        for (const FakeRequest &request : server.requests()) {
            QVERIFY(!request.has("origin"));
            QVERIFY2(request.header("cookie").contains("panbooru_session=sesssion-value"),
                     "session cookie must be added");
            QCOMPARE(request.target, QByteArray("/api/media/REF"));
        }
        QCOMPARE(server.requests().at(1).header("range"), QByteArray("bytes=1000-1999"));
    }

    void headRequest()
    {
        const QByteArray content = pattern(5000);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        const RawReply reply = rawRequest(proxy.urlFor("/api/library/originals/item-1"), "HEAD");
        QCOMPARE(reply.status, 200);
        QCOMPARE(reply.headers.value("content-length"), QByteArray("5000"));
        QVERIFY(reply.body.isEmpty());
        QCOMPARE(server.requests().last().method, QByteArray("HEAD"));
    }

    void rejectsWithoutTokenAndForbiddenPaths()
    {
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, R"({"data":{}})"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        const QUrl good = proxy.urlFor("/api/media/x");
        const quint16 port = quint16(good.port());

        QCOMPARE(
            rawRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/api/media/x").arg(port)), "GET")
                .status,
            404);
        QCOMPARE(rawRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/%2/api/media/x")
                                     .arg(port)
                                     .arg(QString(32, '0'))),
                            "GET")
                     .status,
                 404);
        const QString prefix = good.path().left(33); // "/<token>"
        QCOMPARE(
            rawRequest(
                QUrl(
                    QStringLiteral("http://127.0.0.1:%1%2/api/auth/session").arg(port).arg(prefix)),
                "GET")
                .status,
            403);
        QCOMPARE(rawRequest(QUrl(QStringLiteral("http://127.0.0.1:%1%2/api/library/albums")
                                     .arg(port)
                                     .arg(prefix)),
                            "GET")
                     .status,
                 403);
        QCOMPARE(rawRequest(good, "POST").status, 405);
        QCOMPARE(rawRequest(good, "DELETE").status, 405);
        QVERIFY2(server.requests().isEmpty(), "nothing may reach the server for rejected requests");
    }

    void upstreamErrorsPassThrough()
    {
        FakeHttpServer server([](const FakeRequest &request) {
            if (request.target.contains("missing"))
                return FakeResponse::json(
                    404,
                    R"({"code":"NOT_FOUND","message":"Media was not found","retryable":false})");
            return FakeResponse::json(
                401, R"({"code":"UNAUTHORIZED","message":"Session required","retryable":false})");
        });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);
        StreamProxy proxy(&client);
        QCOMPARE(rawRequest(proxy.urlFor("/api/media/missing"), "GET").status, 404);
        QCOMPARE(rawRequest(proxy.urlFor("/api/media/other"), "GET").status, 401);
        QCOMPARE(spy.count(), 1);
    }

    void serverDownIsBadGateway()
    {
        quint16 port = 0;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            port = probe.serverPort();
        }
        ApiClient client;
        client.setServerUrl(QStringLiteral("http://127.0.0.1:%1").arg(port));
        StreamProxy proxy(&client);
        QCOMPARE(rawRequest(proxy.urlFor("/api/media/x"), "GET").status, 502);
    }

    void streamsLargeBodyWithoutLoss()
    {
        const QByteArray content = pattern(8 * 1024 * 1024);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        const RawReply reply = rawRequest(proxy.urlFor("/api/media/big"), "GET", {}, 20000);
        QCOMPARE(reply.status, 200);
        QCOMPARE(reply.body.size(), content.size());
        QVERIFY(reply.body == content);
    }

    void playerDisconnectAbortsUpstream()
    {
        // A seek makes the player drop its connection mid-body; the proxy must free it.
        const QByteArray content = pattern(8 * 1024 * 1024);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        const QUrl url = proxy.urlFor("/api/media/big");
        {
            QTcpSocket socket;
            socket.connectToHost(url.host(), quint16(url.port()));
            QVERIFY(socket.waitForConnected(2000));
            socket.write("GET " + url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority) +
                         " HTTP/1.1\r\nHost: x\r\n\r\n");
            QTRY_VERIFY_WITH_TIMEOUT(socket.bytesAvailable() > 0 ||
                                         (socket.waitForReadyRead(10), socket.bytesAvailable() > 0),
                                     3000);
            socket.disconnectFromHost();
        }
        QTRY_COMPARE_WITH_TIMEOUT(proxy.activeConnections(), 0, 3000);
    }

    void destroyingProxyWithLiveConnectionsIsSafe()
    {
        // Regression: Connection destructors touched the owner's (already destroyed) QSet.
        const QByteArray content = pattern(8 * 1024 * 1024);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QList<QTcpSocket *> sockets;
        {
            StreamProxy proxy(&client);
            const QUrl url = proxy.urlFor("/api/media/big");
            for (int i = 0; i < 6; ++i) {
                auto *socket = new QTcpSocket;
                socket->connectToHost(url.host(), quint16(url.port()));
                QVERIFY(socket->waitForConnected(2000));
                socket->write("GET " + url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority) +
                              " HTTP/1.1\r\nHost: x\r\n\r\n");
                sockets << socket;
            }
            QTRY_COMPARE_WITH_TIMEOUT(proxy.activeConnections(), 6, 3000);
        } // proxy destroyed mid-stream
        QTest::qWait(50);
        qDeleteAll(sockets);
    }

    void concurrentEarlyCloseAndRapidHeadGet()
    {
        const QByteArray content = pattern(4 * 1024 * 1024);
        FakeHttpServer server(
            [&](const FakeRequest &request) { return serveWithRange(request, content); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        const QUrl url = proxy.urlFor("/api/media/big");
        const QByteArray target = url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority);
        for (int round = 0; round < 5; ++round) {
            QList<QTcpSocket *> sockets;
            for (int i = 0; i < 8; ++i) {
                auto *socket = new QTcpSocket;
                socket->connectToHost(url.host(), quint16(url.port()));
                QVERIFY(socket->waitForConnected(2000));
                const QByteArray method = i % 2 ? "HEAD" : "GET";
                socket->write(method + " " + target +
                              " HTTP/1.1\r\nHost: x\r\nRange: bytes=0-\r\n\r\n");
                sockets << socket;
            }
            QTest::qWait(round * 5); // sometimes before any byte arrives, sometimes mid-body
            for (int i = 0; i < sockets.size(); i += 2)
                sockets[i]->abort(); // early close
            QTest::qWait(20);
            qDeleteAll(sockets);
        }
        QTRY_COMPARE_WITH_TIMEOUT(proxy.activeConnections(), 0, 5000);
        // Still healthy afterwards.
        QCOMPARE(rawRequest(url, "HEAD").status, 200);
    }

    void usableFromAnotherThread()
    {
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        StreamProxy proxy(&client);
        QUrl url;
        QThread *thread = QThread::create([&]() { url = proxy.urlFor("/api/media/x"); });
        thread->start();
        QTRY_VERIFY_WITH_TIMEOUT(thread->isFinished(), 5000);
        thread->deleteLater();
        QVERIFY(url.isValid());
        QCOMPARE(rawRequest(url, "GET").status, 200);
    }
};

QTEST_GUILESS_MAIN(TstStreamProxy)
#include "tst_streamproxy.moc"
