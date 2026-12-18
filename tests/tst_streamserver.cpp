// MediaStreamServer: remote videos play while they download, over 127.0.0.1.

#include "backend/media/derivativeservice.h"
#include "backend/media/streamserver.h"
#include "mediatestutil.h"

#include <QTcpSocket>

using namespace panbooru::backend;
using mt::Env;

namespace
{
struct Response {
    int status = 0;
    QHash<QByteArray, QByteArray> headers; ///< lower-case names
    QByteArray body;
    bool closed = false;   ///< the server closed the connection
    bool complete = false; ///< the whole announced body arrived
};

QByteArray pattern(int n)
{
    QByteArray out(n, Qt::Uninitialized);
    for (int i = 0; i < n; ++i)
        out[i] = char(i * 7 + i / 251);
    return out;
}

/// Reads one response from `socket` (sent already), waiting up to `waitMs` for its body.
Response readResponse(QTcpSocket &socket, bool head = false, int waitMs = 3000)
{
    Response r;
    QByteArray buf;
    QElapsedTimer timer;
    timer.start();
    qsizetype bodyStart = -1;
    qint64 length = -1;
    while (timer.elapsed() < waitMs) {
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(50)) {
            if (socket.state() != QAbstractSocket::ConnectedState) {
                r.closed = true;
                break;
            }
        }
        buf += socket.readAll();
        if (bodyStart < 0) {
            const qsizetype end = buf.indexOf("\r\n\r\n");
            if (end < 0)
                continue;
            const QList<QByteArray> lines = buf.left(end).split('\n');
            r.status = lines.value(0).split(' ').value(1).toInt();
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const qsizetype colon = lines[i].indexOf(':');
                r.headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
            }
            bodyStart = end + 4;
            length = head ? 0 : r.headers.value("content-length", "0").toLongLong();
        }
        r.body = buf.mid(bodyStart);
        if (r.body.size() >= length) {
            r.body.truncate(length);
            r.complete = true;
            break;
        }
    }
    if (bodyStart >= 0 && !r.complete)
        r.body = buf.mid(bodyStart);
    return r;
}

Response request(QTcpSocket &socket, const QUrl &url, const QByteArray &method = "GET",
                 const QByteArray &extra = {}, int waitMs = 3000)
{
    socket.write(method + ' ' + url.path().toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" + extra + "\r\n");
    return readResponse(socket, method == "HEAD", waitMs);
}

bool connectTo(QTcpSocket &socket, const QUrl &url)
{
    socket.connectToHost(QHostAddress::LocalHost, quint16(url.port()));
    return socket.waitForConnected(2000);
}
} // namespace

class TestStreamServer : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }

    /// A source over `path` holding the first `have` bytes of `all`.
    static std::shared_ptr<StreamSource> growing(const QString &path, const QByteArray &all, int have)
    {
        QFile f(path);
        openForWrite(f);
        f.write(all.left(have));
        f.close();
        auto source = std::make_shared<StreamSource>(path, all.size(), QStringLiteral("video/mp4"));
        source->addRange(0, have);
        return source;
    }

private slots:
    void servesLoopbackOnlyWithUnguessableTokens()
    {
        Env env(newDir());
        auto *server = env.svc<MediaStreamServer>();
        const QByteArray all = pattern(1000);
        const QUrl a = server->publish(growing(env.dir + "/a.part", all, 1000), "mp4");
        const QUrl b = server->publish(growing(env.dir + "/b.part", all, 1000), "mp4");
        QCOMPARE(a.scheme(), QString("http"));
        QCOMPARE(a.host(), QString("127.0.0.1"));
        QVERIFY(a.path().endsWith(".mp4"));
        QCOMPARE(a.path().size(), 1 + 32 + 4); // 128-bit token
        QVERIFY(a != b);

        QTcpSocket s;
        QVERIFY(connectTo(s, a));
        QCOMPARE(request(s, QUrl("http://127.0.0.1/0123456789abcdef0123456789abcdef.mp4")).status, 404);
        // Keep-alive: the same connection serves the next request.
        const Response ok = request(s, a);
        QCOMPARE(ok.status, 200);
        QCOMPARE(ok.headers.value("content-type"), QByteArray("video/mp4"));
        QCOMPARE(ok.headers.value("accept-ranges"), QByteArray("bytes"));
        QCOMPARE(ok.body, all);
        const Response post = request(s, a, "POST");
        QCOMPARE(post.status, 405);
    }

    void byteRanges()
    {
        Env env(newDir());
        auto *server = env.svc<MediaStreamServer>();
        const QByteArray all = pattern(1000);
        const QUrl url = server->publish(growing(env.dir + "/v.part", all, 1000), "mp4");
        QTcpSocket s;
        QVERIFY(connectTo(s, url));

        Response r = request(s, url, "GET", "Range: bytes=0-1\r\n");
        QCOMPARE(r.status, 206);
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes 0-1/1000"));
        QCOMPARE(r.body, all.left(2));

        r = request(s, url, "GET", "Range: bytes=900-\r\n");
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes 900-999/1000"));
        QCOMPARE(r.body, all.mid(900));

        r = request(s, url, "GET", "Range: bytes=-10\r\n");
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes 990-999/1000"));
        QCOMPARE(r.body, all.right(10));

        r = request(s, url, "GET", "Range: bytes=500-5000\r\n");
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes 500-999/1000"));
        QCOMPARE(r.body, all.mid(500));

        r = request(s, url, "GET", "Range: bytes=1000-\r\n");
        QCOMPARE(r.status, 416);
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes */1000"));

        r = request(s, url, "HEAD");
        QCOMPARE(r.status, 200);
        QCOMPARE(r.headers.value("content-length"), QByteArray("1000"));
        QVERIFY(r.body.isEmpty());
        QCOMPARE(request(s, url, "GET", "Range: bytes=10-11\r\n").body, all.mid(10, 2)); // still in sync
    }

    // A range beyond what is on disk waits for the download, and the file may move to its final
    // name when the download completes.
    void waitsForTheDownloadAndFollowsTheRename()
    {
        Env env(newDir());
        auto *server = env.svc<MediaStreamServer>();
        const QByteArray all = pattern(300 * 1024);
        const QString part = env.dir + "/v.mp4.1.part";
        auto source = growing(part, all, 1000);
        const QUrl url = server->publish(source, "mp4");
        QTcpSocket s;
        QVERIFY(connectTo(s, url));

        Response early = request(s, url, "GET", "Range: bytes=0-\r\n", 300);
        QCOMPARE(early.status, 206);
        QCOMPARE(early.headers.value("content-length"), QByteArray::number(all.size()));
        QVERIFY(!early.complete);
        QCOMPARE(early.body, all.left(1000));

        { // more arrives
            QFile f(part);
            QVERIFY(f.open(QIODevice::Append));
            f.write(all.mid(1000, 100 * 1024));
        }
        source->addRange(1000, 100 * 1024);
        // ...then the rest, under the final name.
        QFile::rename(part, env.dir + "/v.mp4");
        {
            QFile f(env.dir + "/v.mp4");
            QVERIFY(f.open(QIODevice::Append));
            f.write(all.mid(1000 + 100 * 1024));
        }
        source->finish(env.dir + "/v.mp4");
        // The rest of the same response body follows.
        QByteArray got = early.body;
        QElapsedTimer t;
        t.start();
        while (got.size() < all.size() && t.elapsed() < 3000) {
            s.waitForReadyRead(50);
            got += s.readAll();
        }
        QCOMPARE(got.size(), all.size());
        QCOMPARE(got, all);
    }

    void failedDownloadCutsTheResponse()
    {
        Env env(newDir());
        auto *server = env.svc<MediaStreamServer>();
        const QByteArray all = pattern(5000);
        auto source = growing(env.dir + "/v.part", all, 100);
        const QUrl url = server->publish(source, "mp4");
        QTcpSocket s;
        QVERIFY(connectTo(s, url));
        const Response r = request(s, url, "GET", {}, 200);
        QCOMPARE(r.status, 200);
        QVERIFY(!r.complete);
        source->fail();
        QTRY_COMPARE(s.state(), QAbstractSocket::UnconnectedState);

        QTcpSocket again;
        QVERIFY(connectTo(again, url));
        QCOMPARE(request(again, url).status, 404);
    }

    // DerivativeService offers the stream as soon as the first bytes of a raw remote download are
    // on disk; a second request joining the download gets it too. The stream fails with the
    // download.
    void derivativeServiceStreamsRawDownloads()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/clip.mp4";
        const QByteArray bytes = pattern(4096);
        env.fetcher->files[url] = bytes;
        env.fetcher->stall.insert(url); // half on disk, then waits
        auto *svc = env.svc<DerivativeService>();
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QObject context;

        QUrl streamed;
        QString code;
        DerivativeService::Request req{ref, Recipe::None, 0, {}, [&](const QUrl &u) { streamed = u; }};
        const quint64 id = svc->request(req, &context, [&](const DerivativeService::Result &r) { code = r.code; });
        QTRY_VERIFY(streamed.isValid());
        QVERIFY(streamed.path().endsWith(".mp4"));

        QUrl joined;
        DerivativeService::Request join{ref, Recipe::None, 0, {}, [&](const QUrl &u) { joined = u; }};
        const quint64 id2 = svc->request(join, &context, [](const DerivativeService::Result &) {});
        QTRY_COMPARE(joined, streamed);
        QCOMPARE(env.fetcher->rangeOffsets, QList<qint64>{0});

        QTcpSocket s;
        QVERIFY(connectTo(s, streamed));
        const Response r = request(s, streamed, "GET", "Range: bytes=0-2047\r\n");
        QCOMPARE(r.status, 206);
        QCOMPARE(r.headers.value("content-range"), QByteArray("bytes 0-2047/4096"));
        QCOMPARE(r.body, bytes.left(2048));

        const Response pending = request(s, streamed, "GET", {}, 200); // waits for the rest
        QCOMPARE(pending.status, 200);
        QVERIFY(!pending.complete);
        svc->cancel(id);
        svc->cancel(id2);
        QTRY_COMPARE(code, QString("CANCELLED"));
        QTRY_COMPARE(s.state(), QAbstractSocket::UnconnectedState);
        QTcpSocket again;
        QVERIFY(connectTo(again, streamed));
        QCOMPARE(request(again, streamed).status, 404);
    }

    // Bytes on disk behind a gap are served, the gap is waited for, and the source learns where.
    void servesWhatIsThereAndReportsTheWait()
    {
        Env env(newDir());
        auto *server = env.svc<MediaStreamServer>();
        const QByteArray all = pattern(5000);
        const QString path = env.dir + "/v.part";
        auto source = std::make_shared<StreamSource>(path, all.size(), QStringLiteral("video/mp4"));
        {
            QFile f(path);
            openForWrite(f);
            f.write(QByteArray(4000, '\0')); // a hole
            f.write(all.mid(4000));
        }
        source->addRange(4000, 1000);
        const QUrl url = server->publish(source, "mp4");
        QTcpSocket tail;
        QVERIFY(connectTo(tail, url));
        QCOMPARE(request(tail, url, "GET", "Range: bytes=4000-\r\n").body, all.mid(4000));
        QVERIFY(source->demands().isEmpty());
        QTcpSocket middle;
        QVERIFY(connectTo(middle, url));
        QVERIFY(request(middle, url, "GET", "Range: bytes=2000-\r\n", 200).body.isEmpty());
        QCOMPARE(source->demands(), QList<qint64>{2000});
        middle.abort();
        QTRY_VERIFY(source->demands().isEmpty());
    }

    // Coming back to a video that was left half way carries on where it stopped.
    void leavingAVideoKeepsItsBytes()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/back.mp4";
        const QByteArray bytes = pattern(400 * 1024);
        env.fetcher->files[url] = bytes;
        env.fetcher->stall.insert(url);
        auto *svc = env.svc<DerivativeService>();
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QObject context;
        qint64 have = 0;
        DerivativeService::Request req;
        req.ref = ref;
        req.progress = [&](qint64 got, qint64) { have = got; };
        const quint64 id = svc->request(req, &context, [](const DerivativeService::Result &) {});
        QTRY_COMPARE(have, bytes.size() / 2);
        svc->cancel(id);
        env.fetcher->stall.clear();
        env.fetcher->rangeOffsets.clear();

        QUrl streamed;
        DerivativeService::Result result;
        DerivativeService::Request again{ref, Recipe::None, 0, {}, [&](const QUrl &u) { streamed = u; }};
        svc->request(again, &context, [&](const DerivativeService::Result &r) { result = r; });
        QTRY_VERIFY(result.ok);
        QVERIFY(streamed.isValid());
        QCOMPARE(env.fetcher->rangeOffsets, QList<qint64>{bytes.size() / 2});
        QFile f(result.path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), bytes);
    }

    void cachedFilesAreNotStreamed()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/done.mp4";
        env.fetcher->files[url] = pattern(2048);
        auto *svc = env.svc<DerivativeService>();
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QObject context;
        for (int round = 0; round < 2; ++round) {
            bool streamed = false;
            bool done = false;
            DerivativeService::Request req{ref, Recipe::None, 0, {}, [&](const QUrl &) { streamed = true; }};
            svc->request(req, &context, [&](const DerivativeService::Result &r) {
                QVERIFY(r.ok);
                done = true;
            });
            QTRY_VERIFY(done);
            if (round == 1)
                QVERIFY(!streamed); // on disk: the file itself
        }
    }

    // Bug hunt F16: stopping the server while a client keeps its keep-alive connection open.
    // StreamWorker::shutdown() aborts the socket, whose synchronous `disconnected` drops (frees)
    // the Conn that shutdown() then uses and deletes again.
    void stopWithAnOpenKeepAliveConnection()
    {
        QTcpSocket s; // outlives the server
        auto env = std::make_unique<Env>(newDir());
        auto *server = env->svc<MediaStreamServer>();
        const QByteArray all = pattern(1000);
        const QUrl url = server->publish(growing(env->dir + "/k.part", all, 1000), "mp4");
        QVERIFY(connectTo(s, url));
        const Response r = request(s, url, "GET", "Range: bytes=0-1\r\n");
        QCOMPARE(r.status, 206);
        QCOMPARE(s.state(), QAbstractSocket::ConnectedState);
        server->stop(); // the server's socket is still connected here
        env.reset();
        QVERIFY(true);
    }
};

QTEST_GUILESS_MAIN(TestStreamServer)
#include "tst_streamserver.moc"
