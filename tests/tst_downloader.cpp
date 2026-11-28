#include "fakehttpserver.h"

#include "net/apiclient.h"
#include "net/downloader.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace panbooru::net;

namespace
{

QByteArray pattern(qsizetype size)
{
    QByteArray bytes(size, 0);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = char((i * 17 + (i >> 9)) & 0xff);
    return bytes;
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool waitFinished(Download *d, int timeoutMs = 10000)
{
    QElapsedTimer timer;
    timer.start();
    while (d->isActive() && timer.elapsed() < timeoutMs)
        QTest::qWait(5);
    return !d->isActive();
}

} // namespace

class TstDownloader : public QObject
{
    Q_OBJECT
private slots:
    void fileNameParsing_data()
    {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<QString>("expected");
        QTest::newRow("quoted")
            << QByteArray(R"(attachment; filename="1b87204e9c3ab80adb99ef2890225340.mp4")")
            << "1b87204e9c3ab80adb99ef2890225340.mp4";
        QTest::newRow("zip") << QByteArray(R"(attachment; filename="panbooru.zip")")
                             << "panbooru.zip";
        QTest::newRow("bare") << QByteArray("attachment; filename=photo.png") << "photo.png";
        QTest::newRow("extended") << QByteArray(
                                         "attachment; filename*=UTF-8''na%C3%AFve%20file.jpg")
                                  << "naïve file.jpg";
        QTest::newRow("extended wins")
            << QByteArray(R"(attachment; filename="fallback.jpg"; filename*=UTF-8''real.jpg)")
            << "real.jpg";
        QTest::newRow("path traversal")
            << QByteArray(R"(attachment; filename="../../etc/passwd")") << "passwd";
        QTest::newRow("backslash")
            << QByteArray(R"(attachment; filename="..\\..\\evil.exe")") << "evil.exe";
        QTest::newRow("leading dot") << QByteArray(R"(attachment; filename=".bashrc")") << "bashrc";
        QTest::newRow("escaped quote")
            << QByteArray(R"(attachment; filename="a\"b.txt")") << "a\"b.txt";
        QTest::newRow("none") << QByteArray("attachment") << "";
        QTest::newRow("empty") << QByteArray() << "";
    }
    void fileNameParsing()
    {
        QFETCH(QByteArray, header);
        QFETCH(QString, expected);
        QCOMPARE(Downloader::fileNameFromDisposition(header), expected);
    }

    void uniquePaths()
    {
        QTemporaryDir dir;
        QCOMPARE(Downloader::uniquePath(dir.path(), "a.mp4"), dir.filePath("a.mp4"));
        QFile(dir.filePath("a.mp4")).open(QIODevice::WriteOnly);
        QCOMPARE(Downloader::uniquePath(dir.path(), "a.mp4"), dir.filePath("a (1).mp4"));
        QFile(dir.filePath("a (1).mp4")).open(QIODevice::WriteOnly);
        QCOMPARE(Downloader::uniquePath(dir.path(), "a.mp4"), dir.filePath("a (2).mp4"));
        QCOMPARE(Downloader::uniquePath(dir.path(), "noext"), dir.filePath("noext"));
    }

    void streamsToDiskWithProgress()
    {
        const QByteArray content = pattern(6 * 1024 * 1024);
        FakeHttpServer server([&](const FakeRequest &request) {
            FakeResponse r = serveWithRange(request, content);
            r.add("Content-Disposition", R"(attachment; filename="clip.mp4")");
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());

        Download *d = downloader.get("/api/media/REF?download=1", "fallback");
        QVERIFY(d);
        QSignalSpy changed(d, &Download::changed);
        QSignalSpy finished(d, &Download::finished);
        qint64 maxMidReceived = 0;
        connect(d, &Download::changed, d, [&]() {
            if (d->isActive())
                maxMidReceived = qMax(maxMidReceived, d->received());
        });
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
        QCOMPARE(d->name(), QStringLiteral("clip.mp4"));
        QCOMPARE(d->path(), dir.filePath("clip.mp4"));
        QCOMPARE(d->received(), qint64(content.size()));
        QCOMPARE(d->total(), qint64(content.size()));
        QCOMPARE(d->progress(), 1.0);
        QVERIFY(readFile(d->path()) == content);
        QVERIFY2(changed.count() > 1, "progress should be reported incrementally");
        QVERIFY(maxMidReceived > 0 && maxMidReceived <= content.size());
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1); // no .part left behind
        QVERIFY(!QFile::permissions(d->path()).testFlag(QFileDevice::ReadOther));
        QVERIFY(!server.requests().first().has("origin"));
        QVERIFY(!server.requests().first().header("accept").contains("json"));
    }

    void uniqueNameWhenFileExists()
    {
        const QByteArray content = pattern(2000);
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.body = content;
            r.add("Content-Disposition", R"(attachment; filename="same.bin")");
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        QFile existing(dir.filePath("same.bin"));
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.write("precious");
        existing.close();

        Download *a = downloader.get("/api/media/a", "x");
        Download *b = downloader.get("/api/media/b", "x"); // concurrent, same name
        QVERIFY(waitFinished(a));
        QVERIFY(waitFinished(b));
        QCOMPARE(readFile(dir.filePath("same.bin")), QByteArray("precious"));
        QSet<QString> paths{a->path(), b->path()};
        QCOMPARE(paths.size(), 2);
        QVERIFY(paths.contains(dir.filePath("same (1).bin")));
        QVERIFY(paths.contains(dir.filePath("same (2).bin")));
        QCOMPARE(readFile(dir.filePath("same (1).bin")), content);
    }

    void usesSuggestedNameWithoutHeader()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.body = "data";
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/a", "../../sneaky/name.png");
        QVERIFY(waitFinished(d));
        QCOMPARE(d->path(), dir.filePath("name.png"));
        QCOMPARE(readFile(d->path()), QByteArray("data"));
    }

    void rejectsPathsOutsideMediaAndOriginals()
    {
        ApiClient client;
        Downloader downloader(&client);
        QVERIFY(!downloader.get("/api/library/albums", "x"));
        QVERIFY(!downloader.get("/api/auth/session", "x"));
        QVERIFY(!downloader.get("/api/media/../auth/session", "x"));
        QVERIFY(downloader.downloads().isEmpty());
    }

    void errorStatusesBecomeFailures_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("code");
        QTest::newRow("404")
            << 404
            << QByteArray(
                   R"({"code":"NOT_FOUND","message":"Media was not found","retryable":false})")
            << "NOT_FOUND";
        QTest::newRow("403")
            << 403
            << QByteArray(
                   R"({"code":"FORBIDDEN","message":"Cross-origin request rejected","retryable":false})")
            << "FORBIDDEN";
        QTest::newRow("500") << 500 << QByteArray(R"({"status":500,"message":"Internal Error"})")
                             << "HTTP_500";
        QTest::newRow("413")
            << 413
            << QByteArray(R"({"code":"PAYLOAD_TOO_LARGE","message":"too big","retryable":false})")
            << "PAYLOAD_TOO_LARGE";
    }
    void errorStatusesBecomeFailures()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, code);
        FakeHttpServer server(
            [&](const FakeRequest &) { return FakeResponse::json(status, body); });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/x?download=1", "x");
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QCOMPARE(d->errorCode(), code);
        QCOMPARE(d->httpStatus(), status);
        QVERIFY(!d->error().isEmpty());
        QVERIFY2(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty(),
                 "no file for a failed download");
    }

    void unauthorizedClearsSession()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(
                401, R"({"code":"UNAUTHORIZED","message":"Session required","retryable":false})");
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        QSignalSpy spy(&client, &ApiClient::unauthorized);
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/x?download=1", "x");
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QCOMPARE(spy.count(), 1);
    }

    void networkDownFails()
    {
        quint16 port = 0;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            port = probe.serverPort();
        }
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(QStringLiteral("http://127.0.0.1:%1").arg(port));
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/x", "x");
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QCOMPARE(d->errorCode(), QStringLiteral("NETWORK"));
    }

    void truncatedBodyFails()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.body = QByteArray(1000, 'x');
            r.declaredLength = 5000; // promises more than it sends, then closes
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/x", "cut.bin");
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QVERIFY(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
    }

    void cancelRemovesPartialFile()
    {
        // The server sends the headers and a first part, then stalls: cancel mid-stream.
        QTcpServer raw;
        QVERIFY(raw.listen(QHostAddress::LocalHost, 0));
        QTcpSocket *peer = nullptr;
        connect(&raw, &QTcpServer::newConnection, &raw, [&]() {
            peer = raw.nextPendingConnection();
            connect(peer, &QTcpSocket::readyRead, peer, [peer]() {
                peer->readAll();
                peer->write("HTTP/1.1 200 OK\r\nContent-Length: 10000000\r\nContent-Disposition: "
                            "attachment; filename=\"big.bin\"\r\n\r\n");
                peer->write(QByteArray(200000, 'x'));
            });
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(QStringLiteral("http://127.0.0.1:%1").arg(raw.serverPort()));
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.get("/api/media/big?download=1", "big.bin");
        QSignalSpy finished(d, &Download::finished);
        QTRY_VERIFY_WITH_TIMEOUT(d->received() > 0, 5000);
        QVERIFY(d->progress() > 0 && d->progress() < 1);
        d->cancel();
        QVERIFY(waitFinished(d, 3000));
        QCOMPARE(d->state(), Download::State::Cancelled);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY2(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty(),
                 "partial file must be removed");
    }

    void exportPostsJsonAndStreamsZip()
    {
        const QByteArray zip = "PK\x03\x04" + pattern(300000);
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r;
            r.body = zip;
            r.add("Content-Type", "application/zip");
            r.add("Content-Disposition", R"(attachment; filename="panbooru.zip")");
            r.add("X-Panbooru-Export-Included", "2");
            r.add("X-Panbooru-Export-Omitted", "1");
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.exportItems(QJsonObject{{"itemIds", QJsonArray{"a", "b", "c"}}});
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(d->name(), QStringLiteral("panbooru.zip"));
        QCOMPARE(d->omitted(), 1);
        QCOMPARE(d->included(), 2);
        QVERIFY(readFile(d->path()) == zip);

        const FakeRequest request = server.requests().first();
        QCOMPARE(request.method, QByteArray("POST"));
        QCOMPARE(request.target, QByteArray("/api/library/exports"));
        QCOMPARE(request.header("content-type"), QByteArray("application/json"));
        QVERIFY(!request.has("origin"));
        QCOMPARE(QJsonDocument::fromJson(request.body).object().value("itemIds").toArray().size(),
                 3);
    }

    void exportTooLarge()
    {
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(
                413,
                R"({"code":"PAYLOAD_TOO_LARGE","message":"Export is too large","retryable":false})");
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *d = downloader.exportItems(QJsonObject{{"query", "x"}});
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QCOMPARE(d->httpStatus(), 413);
    }

    void clearFinishedKeepsActive()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.body = "x";
            return r;
        });
        QTemporaryDir dir;
        ApiClient client;
        client.setServerUrl(server.baseUrl());
        Downloader downloader(&client);
        downloader.setDirectory(dir.path());
        Download *a = downloader.get("/api/media/a", "a.bin");
        QVERIFY(waitFinished(a));
        QSignalSpy removed(&downloader, &Downloader::downloadRemoved);
        downloader.clearFinished();
        QCOMPARE(removed.count(), 1);
        QVERIFY(downloader.downloads().isEmpty());
        QVERIFY(QFile::exists(dir.filePath("a.bin"))); // the file stays
    }
};

QTEST_GUILESS_MAIN(TstDownloader)
#include "tst_downloader.moc"
