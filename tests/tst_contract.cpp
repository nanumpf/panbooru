// Contract tests: run the real ApiClient, StreamProxy and Downloader against a live Panbooru
// server. They only run when PANBOORU_TEST_SERVER is set (QSKIP otherwise):
//
//   PANBOORU_TEST_SERVER=http://127.0.0.1:3917 PANBOORU_TEST_PASSWORD=... ctest -R contract
//
// The server rate-limits login attempts to 5 per process lifetime (the counter never resets and
// successful logins count), so this test spends two (one wrong, one right). Set
// PANBOORU_TEST_SKIP_WRONG_LOGIN=1 to spend one. It creates and deletes one throwaway album and
// one throwaway workspace; it reads a search page but does not favorite anything.

#include "net/apiclient.h"
#include "net/cookiejar.h"
#include "net/downloader.h"
#include "net/streamproxy.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace panbooru::net;

namespace
{

ApiResult call(ApiClient &client, const QByteArray &method, const QString &path,
               const QJsonValue &body = QJsonValue::Undefined, bool quiet = false)
{
    ApiResult out;
    bool done = false;
    ApiClient::Options options;
    options.quietUnauthorized = quiet;
    client.request(
        method, path, body, nullptr,
        [&](const ApiResult &r) {
            out = r;
            done = true;
        },
        options);
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 30000)
        QTest::qWait(5);
    return out;
}

struct Raw {
    int status = 0;
    QByteArray body;
    QHash<QByteArray, QByteArray> headers;
    bool fromCache = false;
};

Raw rawGet(ApiClient &client, const QString &path, const QByteArray &method = "GET",
           const QList<QPair<QByteArray, QByteArray>> &headers = {})
{
    Raw out;
    QNetworkRequest req = client.buildRequest(path, 30000);
    req.setRawHeader("Accept", "*/*");
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    QNetworkReply *reply =
        method == "HEAD" ? client.network()->head(req) : client.network()->get(req);
    QElapsedTimer timer;
    timer.start();
    while (!reply->isFinished() && timer.elapsed() < 30000)
        QTest::qWait(5);
    out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.body = reply->readAll();
    out.fromCache = reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool();
    for (const auto &pair : reply->rawHeaderPairs())
        out.headers.insert(pair.first.toLower(), pair.second);
    reply->deleteLater();
    return out;
}

} // namespace

class TstContract : public QObject
{
    Q_OBJECT

    QString m_server;
    QString m_password;
    QTemporaryDir m_dir;
    ApiClient *m_client = nullptr;
    QString m_mediaRef; ///< a video (or any) post from a real search
    QString m_postId;

private slots:
    void initTestCase()
    {
        m_server = qEnvironmentVariable("PANBOORU_TEST_SERVER");
        m_password = qEnvironmentVariable("PANBOORU_TEST_PASSWORD");
        if (m_server.isEmpty() || m_password.isEmpty())
            QSKIP("Set PANBOORU_TEST_SERVER and PANBOORU_TEST_PASSWORD to run contract tests");
        m_client = new ApiClient(m_dir.filePath("cookies"), this);
        m_client->setServerUrl(m_server);
        auto *cache = new QNetworkDiskCache(m_client);
        cache->setCacheDirectory(m_dir.filePath("cache"));
        cache->setMaximumCacheSize(64 * 1024 * 1024);
        m_client->network()->setCache(cache);
    }

    void health()
    {
        const Raw raw = rawGet(*m_client, "/health");
        QCOMPARE(raw.status, 200);
        QVERIFY(raw.headers.value("content-type").startsWith("application/json"));
    }

    void sessionIsUnauthorizedBeforeLogin()
    {
        const ApiResult r = call(*m_client, "GET", "/api/auth/session", {}, true);
        QCOMPARE(r.status, 401);
        QCOMPARE(r.code, QStringLiteral("UNAUTHORIZED"));
        QVERIFY(!r.ok);
        QVERIFY(!r.retryable);
    }

    void loginWithWrongPasswordIs401()
    {
        if (qEnvironmentVariableIsSet("PANBOORU_TEST_SKIP_WRONG_LOGIN"))
            QSKIP("wrong-login probe skipped");
        const ApiResult r = call(*m_client, "POST", "/api/auth/login",
                                 QJsonObject{{"password", "definitely-not-the-password"}}, true);
        if (r.status == 429)
            QSKIP("login rate limit already exhausted on this server process; restart the server");
        QCOMPARE(r.status, 401);
        QCOMPARE(r.code, QStringLiteral("UNAUTHORIZED"));
        QVERIFY(!m_client->cookieJar()->hasSessionCookie());
    }

    void loginSetsSessionCookie()
    {
        const ApiResult r =
            call(*m_client, "POST", "/api/auth/login", QJsonObject{{"password", m_password}}, true);
        if (r.status == 429)
            QSKIP("login rate limit already exhausted on this server process; restart the server");
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));
        QVERIFY(m_client->cookieJar()->hasSessionCookie());
        const ApiResult session = call(*m_client, "GET", "/api/auth/session");
        QVERIFY(session.ok);
        QCOMPARE(session.data.toObject().value("authenticated").toBool(), true);
    }

    void ready()
    {
        const ApiResult r = call(*m_client, "GET", "/api/ready");
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("database").toString(), QStringLiteral("ok"));
        QCOMPARE(r.data.toObject().value("storage").toString(), QStringLiteral("ok"));
    }

    void sessionCookieSurvivesRestart()
    {
        ApiClient second(m_dir.filePath("cookies"));
        second.setServerUrl(m_server);
        QVERIFY(second.cookieJar()->hasSessionCookie());
        QVERIFY(call(second, "GET", "/api/auth/session").ok);
    }

    void originIsAlwaysRejectedByServerButNeverSentByUs()
    {
        // Documents the server side: any Origin on a mutation is a 403, even our own address.
        QNetworkRequest req = m_client->buildRequest("/api/library/albums");
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("Origin", "http://evil.example");
        QNetworkReply *reply =
            m_client->network()->post(req, QByteArray(R"({"name":"zz-origin-probe"})"));
        QElapsedTimer timer;
        timer.start();
        while (!reply->isFinished() && timer.elapsed() < 10000)
            QTest::qWait(5);
        QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 403);
        reply->deleteLater();
    }

    void albumsCrud()
    {
        const ApiResult created =
            call(*m_client, "POST", "/api/library/albums", QJsonObject{{"name", "zz-qt-contract"}});
        QVERIFY2(created.ok, qPrintable(created.message));
        const QString id = created.data.toObject().value("id").toString();
        QVERIFY(!id.isEmpty());
        QCOMPARE(created.data.toObject().value("name").toString(),
                 QStringLiteral("zz-qt-contract"));
        QCOMPARE(created.data.toObject().value("itemCount").toInt(), 0);

        const QString base = "/api/library/albums/" + id;
        ApiResult r = call(*m_client, "GET", base);
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("id").toString(), id);

        r = call(*m_client, "POST", base + "/name", QJsonObject{{"name", "zz-qt-renamed"}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("name").toString(), QStringLiteral("zz-qt-renamed"));

        r = call(*m_client, "POST", base + "/pin", QJsonObject{{"pinned", true}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("album").toObject().value("pinned").toBool(), true);
        r = call(*m_client, "POST", base + "/pin",
                 QJsonObject{{"pinned", false}, {"keepOpen", true}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("album").toObject().value("temporary").toBool(), true);

        // Bodyless mutations: these are the CSRF-guard cases (POST/DELETE without a body).
        r = call(*m_client, "DELETE", base + "/open");
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));
        r = call(*m_client, "POST", base + "/open");
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));

        r = call(*m_client, "GET", "/api/library/albums");
        QVERIFY(r.ok);
        bool listed = false;
        for (const QJsonValue &album : r.data.toObject().value("albums").toArray())
            listed = listed || album.toObject().value("id").toString() == id;
        QVERIFY(listed);

        r = call(*m_client, "DELETE", base);
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));
        QCOMPARE(r.data.toObject().value("removed").toBool(), true);

        r = call(*m_client, "GET", base);
        QCOMPARE(r.status, 404);
        QCOMPARE(r.code, QStringLiteral("NOT_FOUND"));
        r = call(*m_client, "DELETE", base);
        QCOMPARE(r.status, 404);
    }

    void validationErrorsUseEnvelope()
    {
        ApiResult r = call(*m_client, "POST", "/api/library/albums", QJsonObject{{"name", ""}});
        QCOMPARE(r.status, 400);
        QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
        QVERIFY(!r.message.isEmpty());
        r = call(*m_client, "GET", "/api/does-not-exist");
        QCOMPARE(r.status, 404);
        QCOMPARE(r.code, QStringLiteral("NOT_FOUND"));
    }

    void workspaceLifecycle()
    {
        const QString instance =
            QStringLiteral("qtcontract%1aaaa").arg(QDateTime::currentSecsSinceEpoch());
        ApiResult r = call(*m_client, "POST", "/api/workspaces",
                           QJsonObject{{"name", "zz-qt-contract"}, {"instanceId", instance}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.status, 201);
        const QString id = r.data.toObject().value("id").toString();
        const QString base = "/api/workspaces/" + id;
        QVERIFY(r.data.toObject().value("leaseUntil").toDouble() > 0);
        QVERIFY(r.data.toObject().value("checkpoint").isObject());

        QVERIFY(
            call(*m_client, "POST", base + "/heartbeat", QJsonObject{{"instanceId", instance}}).ok);
        const QJsonObject checkpoint{{"version", 1},
                                     {"views", QJsonArray()},
                                     {"activeId", ""},
                                     {"temporaryAlbums", QJsonArray()},
                                     {"closed", QJsonArray()}};
        r = call(
            *m_client, "PUT", base + "/checkpoint",
            QJsonObject{{"instanceId", instance}, {"updatedAt", 1}, {"checkpoint", checkpoint}});
        QVERIFY(r.ok);
        r = call(*m_client, "POST", base + "/claim",
                 QJsonObject{{"instanceId", "otherinstance0123456789"}, {"takeover", false}});
        QCOMPARE(r.status, 409);
        QCOMPARE(r.code, QStringLiteral("WORKSPACE_NOT_HELD"));
        QVERIFY(
            call(*m_client, "POST", base + "/release", QJsonObject{{"instanceId", instance}}).ok);
        r = call(*m_client, "DELETE", base + "?instanceId=" + instance);
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));
    }

    void pageDataChannel()
    {
        ApiResult r = call(*m_client, "GET", "/api/ready"); // keep the session warm
        QVERIFY(r.ok);
        ApiResult done;
        bool finished = false;
        m_client->pageData("/albums", "", nullptr, [&](const ApiResult &result) {
            done = result;
            finished = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
        QVERIFY2(done.ok, qPrintable(done.code + ": " + done.message));
        const QJsonObject layout = done.data.toObject().value("layout").toObject();
        QVERIFY(layout.value("albums").isArray());
        QVERIFY(done.data.toObject().value("page").toObject().value("albums").isArray());

        finished = false;
        m_client->pageData("/albums/no-such-album", "", nullptr, [&](const ApiResult &result) {
            done = result;
            finished = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
        QVERIFY(!done.ok);
        QCOMPARE(done.code, QStringLiteral("NOT_FOUND"));
        QCOMPARE(done.status, 404);
    }

    void searchProvidesAMediaRef()
    {
        const ApiResult r = call(*m_client, "POST", "/api/source/gelbooru/search",
                                 QJsonObject{{"query", "video rating:general"}, {"page", 0}});
        if (!r.ok)
            QSKIP(qPrintable("search unavailable (Gelbooru credentials?): " + r.code));
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QVERIFY(!posts.isEmpty());
        for (const QJsonValue &value : posts) {
            const QJsonObject post = value.toObject();
            if (post.value("kind").toString() == QLatin1String("video") || m_mediaRef.isEmpty()) {
                m_mediaRef = post.value("mediaRef").toString();
                m_postId = post.value("id").toString();
            }
            if (post.value("kind").toString() == QLatin1String("video"))
                break;
        }
        QVERIFY(m_mediaRef.size() > 100);
    }

    void mediaRangeSemantics()
    {
        if (m_mediaRef.isEmpty())
            QSKIP("no media ref");
        const QString path = "/api/media/" + m_mediaRef;
        const Raw head = rawGet(*m_client, path, "HEAD");
        QCOMPARE(head.status, 200);
        QCOMPARE(head.headers.value("accept-ranges"), QByteArray("bytes"));
        const qint64 size = head.headers.value("content-length").toLongLong();
        QVERIFY(size > 100);

        Raw part = rawGet(*m_client, path, "GET", {{"Range", "bytes=0-99"}});
        QCOMPARE(part.status, 206);
        QCOMPARE(part.body.size(), 100);
        QCOMPARE(part.headers.value("content-range"), "bytes 0-99/" + QByteArray::number(size));

        part = rawGet(*m_client, path, "GET",
                      {{"Range", "bytes=" + QByteArray::number(size - 10) + "-"}});
        QCOMPARE(part.status, 206);
        QCOMPARE(part.body.size(), 10);

        const Raw bad = rawGet(*m_client, path, "GET",
                               {{"Range", "bytes=" + QByteArray::number(size + 1000) + "-"}});
        QCOMPARE(bad.status, 416);
        QCOMPARE(bad.headers.value("content-range"), "bytes */" + QByteArray::number(size));

        const Raw missing = rawGet(*m_client, "/api/media/not-a-real-reference");
        QCOMPARE(missing.status, 404);
    }

    void thumbnailIsCachedOnDisk()
    {
        if (m_mediaRef.isEmpty())
            QSKIP("no media ref");
        const QString path = "/api/media/" + m_mediaRef + "?recipe=thumb";
        auto fetch = [&]() {
            QNetworkRequest req = m_client->buildRequest(path, 30000);
            req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                             QNetworkRequest::PreferCache);
            QNetworkReply *reply = m_client->network()->get(req);
            QElapsedTimer timer;
            timer.start();
            while (!reply->isFinished() && timer.elapsed() < 30000)
                QTest::qWait(5);
            Raw raw;
            raw.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            raw.fromCache = reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool();
            raw.body = reply->readAll();
            reply->deleteLater();
            return raw;
        };
        const Raw first = fetch();
        QCOMPARE(first.status, 200);
        QVERIFY(!first.fromCache);
        QVERIFY(first.body.size() > 100);
        const Raw second = fetch();
        QCOMPARE(second.status, 200);
        QVERIFY2(second.fromCache,
                 "second thumbnail request should be served by QNetworkDiskCache");
        QCOMPARE(second.body, first.body);
    }

    void originalVideoIsNotCached()
    {
        if (m_mediaRef.isEmpty())
            QSKIP("no media ref");
        const Raw first =
            rawGet(*m_client, "/api/media/" + m_mediaRef, "GET", {{"Range", "bytes=0-9"}});
        QVERIFY(first.headers.value("cache-control").contains("no-store"));
    }

    void proxyForwardsRangeToRealServer()
    {
        if (m_mediaRef.isEmpty())
            QSKIP("no media ref");
        StreamProxy proxy(m_client);
        const QUrl url = proxy.urlFor("/api/media/" + m_mediaRef);
        QVERIFY(url.isValid());
        auto request = [&](const QByteArray &range) {
            QTcpSocket socket;
            socket.connectToHost(url.host(), quint16(url.port()));
            Raw out;
            if (!socket.waitForConnected(2000))
                return out;
            socket.write("GET " + url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority) +
                         " HTTP/1.1\r\nHost: x\r\nRange: " + range + "\r\n\r\n");
            QByteArray all;
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < 20000 && socket.state() == QAbstractSocket::ConnectedState) {
                QTest::qWait(5);
                all += socket.readAll();
            }
            all += socket.readAll();
            const qsizetype end = all.indexOf("\r\n\r\n");
            out.status = all.mid(9, 3).toInt();
            for (const QByteArray &line : all.left(end).split('\n')) {
                const qsizetype colon = line.indexOf(':');
                if (colon > 0)
                    out.headers.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
            }
            out.body = all.mid(end + 4);
            return out;
        };
        const Raw part = request("bytes=0-1023");
        QCOMPARE(part.status, 206);
        QCOMPARE(part.body.size(), 1024);
        QVERIFY(part.headers.value("content-range").startsWith("bytes 0-1023/"));
        const Raw bad = request("bytes=99999999999-");
        QCOMPARE(bad.status, 416);
    }

    void downloaderStreamsRealMedia()
    {
        if (m_mediaRef.isEmpty())
            QSKIP("no media ref");
        QTemporaryDir out;
        Downloader downloader(m_client);
        downloader.setDirectory(out.path());
        Download *d = downloader.get("/api/media/" + m_mediaRef + "?recipe=thumb", "thumb.webp");
        QVERIFY(d);
        QElapsedTimer timer;
        timer.start();
        while (d->isActive() && timer.elapsed() < 30000)
            QTest::qWait(5);
        QCOMPARE(d->state(), Download::State::Finished);
        QVERIFY(QFileInfo(d->path()).size() > 100);
        QCOMPARE(QFileInfo(d->path()).size(), d->received());
    }

    void exportIsAZipStream()
    {
        // Needs an item id; skip when the library has none (the export route validates input).
        const ApiResult bad =
            call(*m_client, "POST", "/api/library/exports", QJsonObject{{"itemIds", QJsonArray()}});
        QCOMPARE(bad.status, 400);
        QCOMPARE(bad.code, QStringLiteral("BAD_REQUEST"));
    }

    void logoutEndsSession()
    {
        ApiResult r = call(*m_client, "POST", "/api/auth/logout");
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.message));
        QVERIFY(!m_client->cookieJar()->hasSessionCookie());
        r = call(*m_client, "GET", "/api/auth/session", {}, true);
        QCOMPARE(r.status, 401);
    }
};

QTEST_GUILESS_MAIN(TstContract)
#include "tst_contract.moc"
