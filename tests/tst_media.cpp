#include "mediatestutil.h"
#include "apibridge.h"

#include "backend/jobs/exportservice.h"
#include "backend/jobs/zipwriter.h"
#include "backend/media/derivativeservice.h"

#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#endif

using namespace mt;
using Svc = panbooru::backend::DerivativeService;

class TstMedia : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }

    static Svc::Result derive(Env &env, const QString &ref, Recipe recipe)
    {
        Svc::Result out;
        bool done = false;
        Svc::Request req;
        req.ref = ref;
        req.recipe = recipe;
        env.svc<Svc>()->request(req, env.backend.get(), [&](const Svc::Result &r) {
            out = r;
            done = true;
        });
        waitFor([&] { return done; });
        return out;
    }
    static QSize sizeOf(const QString &path) { return QImage(path).size(); }
    static qint64 localSize(Env &env, const QString &ref)
    {
        qint64 out = -2;
        env.svc<Svc>()->localSize(ref, env.backend.get(), [&](qint64 bytes) { out = bytes; });
        waitFor([&] { return out != -2; });
        return out;
    }
    static QString localFile(Env &env, const QString &ref)
    {
        bool done = false;
        QString out;
        env.svc<Svc>()->localFile(ref, env.backend.get(), [&](const QString &path) {
            out = path;
            done = true;
        });
        waitFor([&] { return done; });
        return out;
    }

private slots:
    void formatIsReported()
    {
        qInfo() << "WebP writable:" << webpWritable()
                << "formats:" << QImageWriter::supportedImageFormats();
        QVERIFY(true);
    }

    void thumbFitsInsideAndIsCached()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/big.png";
        env.fetcher->files[url] = encode(gradient(1000, 500), "png");
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        const auto r = derive(env, ref, Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code + r.error));
        QCOMPARE(sizeOf(r.path), QSize(320, 160));
        QCOMPARE(QSize(r.width, r.height), QSize(320, 160));
        QVERIFY(r.path.contains("/derivatives/thumb-v1/"));
        QVERIFY(r.path.endsWith(".jpg")); // opaque thumbs are JPEG (bench_thumbdecode)
        int rows = 0;
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.exec("select count(*) from derivatives where recipe = 'thumb-v1'");
            q.next();
            rows = q.value(0).toInt();
        });
        QCOMPARE(rows, 1);
        const auto again = derive(env, ref, Recipe::Thumb);
        QVERIFY(again.ok);
        QCOMPARE(again.path, r.path);
        QCOMPARE(env.fetcher->fetches, 1);
        // A fresh backend over the same data reads the row, not the network. The ref resolves
        // once loaded from remote_media (what opening a workspace does for its checkpoint).
        Env second(env.dir.isEmpty() ? newDir() : env.dir);
        QCOMPARE(derive(second, ref, Recipe::Thumb).code, QString("NOT_FOUND"));
        second.backend->db().runBlocking([&](QSqlDatabase &c) {
            second.backend->remoteMedia().load(c, {ref}, QDateTime::currentMSecsSinceEpoch());
        });
        QCOMPARE(second.backend->remoteMedia().url(ref), QUrl(url));
        const auto cached = derive(second, ref, Recipe::Thumb);
        QVERIFY(cached.ok);
        QCOMPARE(second.fetcher->fetches, 0);
    }

    // G107: a purged item's ref still shows the post, from upstream; in a safe workspace only
    // when the post was handed out as General.
    void purgedItemIsServedFromUpstream()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/gone.png";
        const QString preview = "https://img.example/thumbnails/aa/bb/gone.jpg";
        env.fetcher->files[url] = encode(gradient(1000, 500), "png");
        env.fetcher->files[preview] = encode(gradient(200, 100), "jpg");
        const auto purge = [&](const QString &item) {
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                RemoteMedia::rememberItem(c, item, "gelbooru", {url, preview},
                                          QDateTime::currentMSecsSinceEpoch());
            });
        };
        QCOMPARE(derive(env, "i:gone", Recipe::Thumb).code, QString("NOT_FOUND"));
        purge("gone");
        purge("safe");
        const auto thumb = derive(env, "i:gone", Recipe::Thumb);
        QVERIFY2(thumb.ok, qPrintable(thumb.code + thumb.error));
        QCOMPARE(sizeOf(thumb.path), QSize(200, 100)); // the upstream preview
        QCOMPARE(sizeOf(derive(env, "i:gone", Recipe::Display).path), QSize(1000, 500));
        env.backend->ratings().rememberRef("i:gone", "explicit");
        env.backend->ratings().rememberRef("i:safe", "general");
        env.backend->setSafeMode(true);
        QCOMPARE(derive(env, "i:unknown", Recipe::Thumb).code, QString("NOT_FOUND"));
        QCOMPARE(derive(env, "i:gone", Recipe::Display).code, QString("NOT_FOUND"));
        QVERIFY(derive(env, "i:safe", Recipe::Display).ok);
        env.backend->setSafeMode(false);
    }

    // G107: with the booru an item was saved from removed, its file comes from another booru whose
    // post of it was shown.
    void purgedItemIsServedFromAnAddedBooru()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/copy.png";
        env.fetcher->files[url] = encode(gradient(1000, 500), "png");
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            RemoteMedia::rememberItem(c, "x", "a-removed.org", {"https://gone.example/a.png", {}}, now);
            RemoteMedia::rememberItem(c, "x", "gelbooru", {url, {}}, now);
            RemoteMedia::rememberItem(c, "xy", "gelbooru", {"https://gone.example/b.png", {}}, now);
        });
        const auto shown = derive(env, "i:x", Recipe::Display);
        QVERIFY2(shown.ok, qPrintable(shown.code + shown.error));
        QCOMPARE(sizeOf(shown.path), QSize(1000, 500));
    }

    void neverUpscales()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/small.png";
        env.fetcher->files[url] = encode(gradient(100, 50), "png");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Display);
        QVERIFY(r.ok);
        QCOMPARE(sizeOf(r.path), QSize(100, 50));
    }

    void displayFitsHd()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/wide.png";
        env.fetcher->files[url] = encode(gradient(3840, 1080), "png");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Display);
        QVERIFY(r.ok);
        QCOMPARE(sizeOf(r.path), QSize(1920, 540));
    }

    void exifOrientationIsApplied()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/rot.jpg";
        // Stored 400x200 with EXIF "rotate 90": displays as 200x400, fits to 160x320.
        env.fetcher->files[url] =
            encode(gradient(400, 200), "jpg", int(QImageIOHandler::TransformationRotate90));
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code + r.error));
        QCOMPARE(sizeOf(r.path), QSize(160, 320));
    }

    void backdropIsTinyAndBlurred()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/bd.png";
        QImage checker(200, 200, QImage::Format_RGB32);
        for (int y = 0; y < 200; ++y)
            for (int x = 0; x < 200; ++x)
                checker.setPixel(x, y, ((x / 10 + y / 10) % 2) ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
        env.fetcher->files[url] = encode(checker, "png");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Backdrop);
        QVERIFY(r.ok);
        QCOMPARE(sizeOf(r.path), QSize(48, 48));
        const QImage out(r.path);
        int low = 255, high = 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 48; ++x) {
                low = std::min(low, qGray(out.pixel(x, y)));
                high = std::max(high, qGray(out.pixel(x, y)));
            }
        QVERIFY2(high - low < 120, "blur should flatten the checkerboard");
    }

    void oversizedSourceIsRefused()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/huge.png";
        QImage huge(4100, 4100, QImage::Format_Grayscale8); // 16.8 MP, compresses to almost nothing
        huge.fill(7);
        env.fetcher->files[url] = encode(huge, "png");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QString("TOO_LARGE"));
    }

    void largeJpegDecodesScaled()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/large.jpg";
        QImage large(6200, 4800, QImage::Format_Grayscale8); // 29.8 MP, over the general cap
        large.fill(90);
        env.fetcher->files[url] = encode(large, "jpg");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code));
        QCOMPARE(sizeOf(r.path), QSize(320, 248));
    }

    void animatedPngIsDetected()
    {
        QByteArray png("\x89PNG\r\n\x1a\n", 8);
        auto chunk = [](const char *type, int len) {
            QByteArray c;
            c.append(char(0)).append(char(0)).append(char(0)).append(char(len));
            c.append(type, 4);
            c.append(QByteArray(len + 4, 0));
            return c;
        };
        QVERIFY(isAnimatedPng(png + chunk("IHDR", 13) + chunk("acTL", 8) + chunk("IDAT", 1)));
        QVERIFY(!isAnimatedPng(png + chunk("IHDR", 13) + chunk("IDAT", 1) + chunk("acTL", 8)));
    }

    void savedItemUsesOriginalThenPreview()
    {
        Env env(newDir());
        const QString file = "https://img.example/images/aa/bb/orig.png";
        const QString preview = "https://img.example/thumbnails/aa/bb/thumbnail_orig.jpg";
        env.fetcher->files[preview] = encode(gradient(250, 125), "jpg");
        const QString item = env.seedItem(file, preview);
        // No original yet: the thumb comes from the upstream preview.
        auto r = derive(env, MediaRef::item(item), Recipe::Thumb);
        QVERIFY(r.ok);
        QCOMPARE(sizeOf(r.path), QSize(250, 125));
        QCOMPARE(env.fetcher->fetches, 1);
        // With the original stored, the thumb is rendered locally, no network.
        env.storeOriginal(item, encode(gradient(900, 300), "png"), "png");
        emit env.backend->changed("items"); // what the job queue emits when an original lands
        r = derive(env, MediaRef::item(item), Recipe::Thumb);
        QVERIFY(r.ok);
        QCOMPARE(sizeOf(r.path), QSize(320, 107));
        QCOMPARE(env.fetcher->fetches, 1);
        // Raw access returns the stored original itself.
        const auto raw = derive(env, MediaRef::item(item), Recipe::None);
        QVERIFY(raw.ok);
        QVERIFY(raw.path.contains("/originals/"));
        QVERIFY(!raw.derived);
        QCOMPARE(derive(env, "i:missing", Recipe::Thumb).code, QString("NOT_FOUND"));
        QCOMPARE(derive(env, "garbage", Recipe::Thumb).code, QString("BAD_REQUEST"));
    }

    void cachedThumbDoesNotWaitForTheWriter()
    {
        const QString dir = newDir();
        const QString preview = "https://img.example/thumbnails/aa/bb/thumbnail_busy.jpg";
        QString item;
        {
            Env env(dir);
            env.fetcher->files[preview] = encode(gradient(250, 125), "jpg");
            item = env.seedItem("https://img.example/images/aa/bb/busy.png", preview);
            QVERIFY(derive(env, MediaRef::item(item), Recipe::Thumb).ok);
        }
        // A fresh backend has no in-memory hits, so the lookup goes to the database.
        Env env(dir);
        env.backend->db().run([](QSqlDatabase &) { QThread::msleep(3000); }); // a long write
        QElapsedTimer timer;
        timer.start();
        const auto r = derive(env, MediaRef::item(item), Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code + r.error));
        QVERIFY2(timer.elapsed() < 1500, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(env.fetcher->fetches, 0);
    }

    // G38: the thumbnail of a saved original too large to render comes from the upstream preview.
    // Once made it is on disk, and the next run shows it without the network.
    void thumbOfAnOversizedOriginalIsKeptAcrossRestarts()
    {
        const QString dir = newDir();
        const QString preview = "https://img.example/thumbnails/aa/bb/thumbnail_huge.jpg";
        QString item;
        {
            Env env(dir);
            env.fetcher->files[preview] = encode(gradient(250, 125), "jpg");
            item = env.seedItem("https://img.example/images/aa/bb/huge.png", preview);
            QImage huge(5000, 4000, QImage::Format_RGB32);
            huge.fill(Qt::red);
            env.storeOriginal(item, encode(huge, "png"), "png");
            const auto r = derive(env, MediaRef::item(item), Recipe::Thumb);
            QVERIFY2(r.ok, qPrintable(r.code + r.error));
            QCOMPARE(sizeOf(r.path), QSize(250, 125)); // the preview, not the original
            QCOMPARE(env.fetcher->fetches, 1);
        }
        Env env(dir); // restarted, and the booru no longer has the preview
        const auto r = derive(env, MediaRef::item(item), Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code + ": " + r.error));
        QCOMPARE(sizeOf(r.path), QSize(250, 125));
        QCOMPARE(env.fetcher->fetches, 0);
    }

#ifdef Q_OS_UNIX
    // G150: a thumbnail the disk had no room for is no thumbnail: the request fails, and the next
    // one makes it. (A file size limit of 0 refuses every write, as a full disk does.)
    void thumbThatCouldNotBeWrittenIsMadeAgain()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/small.png";
        env.fetcher->files[url] = encode(gradient(40, 20), "png");
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));

        rlimit before{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);
        const auto signalBefore = std::signal(SIGXFSZ, SIG_IGN); // the write then fails with EFBIG
        rlimit full = before;
        full.rlim_cur = 0;
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const auto r = derive(env, ref, Recipe::Thumb);
        const int restored = setrlimit(RLIMIT_FSIZE, &before);
        std::signal(SIGXFSZ, signalBefore);
        QCOMPARE(restored, 0);

        const auto again = derive(env, ref, Recipe::Thumb);
        QVERIFY2(again.ok, qPrintable(again.code));
        QCOMPARE(sizeOf(again.path), QSize(40, 20));
        QVERIFY(!r.ok);
    }
#endif

    // G150: an empty thumbnail an older version left behind is made again.
    void emptyStoredThumbIsMadeAgain()
    {
        const QString dir = newDir();
        const QString url = "https://img.example/images/aa/bb/small.png";
        {
            Env env(dir);
            env.fetcher->files[url] = encode(gradient(40, 20), "png");
            const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
            QVERIFY2(r.ok, qPrintable(r.code));
            QVERIFY(QFile::resize(r.path, 0));
        }
        Env env(dir);
        env.fetcher->files[url] = encode(gradient(40, 20), "png");
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
        QVERIFY2(r.ok, qPrintable(r.code));
        QCOMPARE(sizeOf(r.path), QSize(40, 20));
    }

    void remoteRawIsCachedOnDisk()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/clip.mp4";
        env.fetcher->files[url] = QByteArray(2048, 'x');
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::None);
        QVERIFY2(r.ok, qPrintable(r.code));
        QVERIFY(r.path.startsWith(env.backend->paths().cache + "/media/"));
        QCOMPARE(QFileInfo(r.path).size(), 2048);
        QCOMPARE(derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb).code, QString("UNSUPPORTED"));
        derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::None);
        QCOMPARE(env.fetcher->rangeOffsets.size(), 1);
    }

    // The size of an original is known once it is on disk, and asking never fetches anything.
    void localSizeOnlyFromDisk()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/pic.png";
        const QString remote = env.backend->remoteMedia().remember(QUrl(url));
        env.fetcher->files[url] = QByteArray(3000, 'x');
        QCOMPARE(localSize(env, remote), qint64(-1));
        QCOMPARE(env.fetcher->downloads + env.fetcher->fetches, 0);
        QVERIFY(derive(env, remote, Recipe::None).ok);
        QCOMPARE(localSize(env, remote), qint64(3000));

        // A saved item: from the cached upstream file until its original is stored.
        const QString item = env.seedItem(url, QString());
        QCOMPARE(localSize(env, MediaRef::item(item)), qint64(3000));
        const QByteArray png = encode(gradient(40, 20), "png");
        env.storeOriginal(item, png, "png");
        QCOMPARE(localSize(env, MediaRef::item(item)), qint64(png.size()));
        QCOMPARE(localSize(env, "i:missing"), qint64(-1));
        QCOMPARE(localSize(env, "garbage"), qint64(-1));
        QCOMPARE(env.fetcher->downloads, 1);
    }

    // The file of an original for a drag out of the app: only what is already on disk.
    void localFileOnlyFromDisk()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/clip.png";
        const QString remote = env.backend->remoteMedia().remember(QUrl(url));
        env.fetcher->files[url] = QByteArray(500, 'y');
        QCOMPARE(localFile(env, remote), QString());
        QCOMPARE(env.fetcher->downloads + env.fetcher->fetches, 0);
        QVERIFY(derive(env, remote, Recipe::None).ok);
        const QString cached = localFile(env, remote);
        QVERIFY(QFileInfo(cached).isFile());
        QCOMPARE(QFileInfo(cached).suffix(), QString("png"));

        const QString item = env.seedItem(url, QString());
        QCOMPARE(localFile(env, MediaRef::item(item)), cached);
        env.storeOriginal(item, encode(gradient(40, 20), "png"), "png");
        const QString stored = localFile(env, MediaRef::item(item));
        QVERIFY(QFileInfo(stored).isFile());
        QVERIFY(stored != cached);
        QCOMPARE(localFile(env, "i:missing"), QString());
        QCOMPARE(env.fetcher->downloads, 1);
    }

    // Shared files get a readable name next to each other; the original stays untouched.
    void linkSharedFileNamesTheCopy()
    {
        const QString dir = newDir();
        QVERIFY(QDir().mkpath(dir));
        const QString source = dir + "/0123abcd.jpg";
        QFile f(source);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("jpeg");
        f.close();
        const QString share = dir + "/share";
        const QString linked = linkSharedFile(source, share, "12345");
        QCOMPARE(linked, share + "/12345.jpg");
        QFile l(linked);
        QVERIFY(l.open(QIODevice::ReadOnly));
        QCOMPARE(l.readAll(), QByteArray("jpeg"));
        l.close();
        // Same name again replaces the earlier file.
        QCOMPARE(linkSharedFile(source, share, "12345"), linked);
        QCOMPARE(linkSharedFile(source, share, "../a b/..c"), share + "/_a_b_..c.jpg");
        QCOMPARE(linkSharedFile(source, share, ""), share + "/panbooru.jpg");
        QCOMPARE(linkSharedFile(dir + "/missing.jpg", share, "x"), QString());
        QVERIFY(QFileInfo(source).isFile());
    }

    // Closing a workspace cancels every tile; reopening asks for the same media while the
    // cancelled download is still winding down. The late abort must not fail the new request.
    void cancelledFlightDoesNotFailItsSuccessor()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/thumb.jpg";
        env.fetcher->files[url] = QByteArray(2048, 'x');
        env.fetcher->stall.insert(url);
        env.fetcher->cancelPollMs = 200; // a queued transfer notices its abort late
        auto *svc = env.svc<DerivativeService>();
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QObject context;

        QString firstCode;
        const quint64 first = svc->request({ref, Recipe::None, 0, {}, {}}, &context,
                                           [&](const DerivativeService::Result &r) { firstCode = r.code; });
        QTRY_COMPARE(env.fetcher->downloads, 1);
        svc->cancel(first);

        bool secondDone = false;
        DerivativeService::Result second;
        const quint64 again = svc->request({ref, Recipe::None, 0, {}, {}}, &context,
                                           [&](const DerivativeService::Result &r) {
                                               secondDone = true;
                                               second = r;
                                           });
        QTRY_COMPARE(env.fetcher->downloads, 2); // a new flight, not the aborting one
        QTRY_COMPARE(firstCode, QString("CANCELLED"));
        QTest::qWait(500); // the first flight's abort lands in the meantime
        QVERIFY2(!secondDone, qPrintable(second.code));

        env.fetcher->stall.remove(url);
        svc->cancel(again);
        QTRY_VERIFY(secondDone);
        QCOMPARE(second.code, QString("CANCELLED"));
    }

    void policyRejectionSurfaces()
    {
        Env env(newDir());
        const QString url = "https://evil.example/images/aa/bb/x.png";
        env.fetcher->rejected.insert(url);
        const auto r = derive(env, env.backend->remoteMedia().remember(QUrl(url)), Recipe::Thumb);
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QString("POLICY_REJECTED"));
        QVERIFY(!r.retryable);
    }

    // While the fetcher backs off after a 429/5xx, thumbnails fail with the wait still to go, so
    // the image provider can wait it out instead of giving up; each failure is logged.
    void rateLimitCarriesTheWait()
    {
        Env env(newDir());
        const QString url = "https://img.example/thumbnails/aa/bb/thumbnail_x.jpg";
        env.fetcher->files[url] = encode(gradient(40, 20), "jpg");
        env.fetcher->rateLimited[url] = 1;
        env.fetcher->retryAfterMs = 4000;
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("media request failed: thumb RATE_LIMITED HTTP 429, "
                                                "retry in 4000 ms"));
        const auto r = derive(env, ref, Recipe::Thumb);
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QString("RATE_LIMITED"));
        QVERIFY(r.retryable);
        QCOMPARE(r.retryAfterMs, qint64(4000));
        QCOMPARE(r.status, 429);
        QVERIFY2(derive(env, ref, Recipe::Thumb).ok, "served once the wait is over");
    }

    void zipIsValid()
    {
        Env env(newDir());
        const QByteArray a = encode(gradient(40, 40), "png");
        const QByteArray b = encode(gradient(30, 60), "png");
        const QString i1 = env.seedItem("https://img.example/images/aa/bb/same.png", {}, true, "111");
        const QString i2 = env.seedItem("https://img.example/images/cc/dd/same.png", {}, false, "222");
        const QString i3 = env.seedItem("https://img.example/images/ee/ff/none.png", {}, false, "333");
        env.storeOriginal(i1, a, "png");
        env.storeOriginal(i2, b, "png");
        const QString dest = env.dir + "/out/export.zip";
        ExportOutcome outcome;
        bool done = false;
        qint64 lastProgress = -1;
        env.svc<ExportService>()->run(
            QJsonObject{{"itemIds", QJsonArray{i1, i2, i3, "unknown-id"}}}, dest, this,
            [&](qint64 got, qint64) { lastProgress = got; },
            [&](const ExportOutcome &o) {
                outcome = o;
                done = true;
            });
        QVERIFY(waitFor([&] { return done; }));
        QVERIFY2(outcome.ok, qPrintable(outcome.code));
        QCOMPARE(outcome.included, 2);
        QCOMPARE(outcome.omitted.size(), 2);
        QVERIFY(lastProgress > 0);
        QVERIFY(!QFileInfo::exists(dest + ".part"));

        ZipReader zip;
        QVERIFY(zip.open(dest));
        QCOMPARE(zip.entries().size(), 2);
        bool ok = false;
        QCOMPARE(zip.readByName("same.png", &ok), a);
        QVERIFY(ok);
        QCOMPARE(zip.readByName("same-2.png", &ok), b);
        QVERIFY(ok);

        const QString unzip = QStandardPaths::findExecutable("unzip");
        if (!unzip.isEmpty()) {
            QProcess p;
            p.start(unzip, {"-t", dest});
            QVERIFY(p.waitForFinished(10000));
            QVERIFY2(p.exitCode() == 0, p.readAllStandardOutput());
        }
    }

    void archiveLayoutHasManifest()
    {
        Env env(newDir());
        const QByteArray a = encode(gradient(40, 40), "png");
        const QString i1 = env.seedItem("https://img.example/images/aa/bb/x.png", {}, true, "111");
        const QString i2 = env.seedItem("https://img.example/images/aa/bb/y.png", {}, false, "222");
        env.storeOriginal(i1, a, "png");
        const QString dest = env.dir + "/archive.zip";
        ExportOutcome outcome;
        bool done = false;
        env.svc<ExportService>()->run(
            QJsonObject{{"itemIds", QJsonArray{i1, i2}}, {"archive", true}}, dest, this, [](qint64, qint64) {},
            [&](const ExportOutcome &o) {
                outcome = o;
                done = true;
            });
        QVERIFY(waitFor([&] { return done; }));
        QVERIFY(outcome.ok);
        ZipReader zip;
        QVERIFY(zip.open(dest));
        bool ok = false;
        const QJsonObject manifest = QJsonDocument::fromJson(zip.readByName("manifest.json", &ok)).object();
        QVERIFY(ok);
        QCOMPARE(manifest.value("format").toString(), QString("panbooru-archive-1"));
        QCOMPARE(manifest.value("items").toArray().size(), 2);
        QCOMPARE(manifest.value("files").toArray().size(), 1);
        const QString sha = sha256(a);
        QCOMPARE(manifest.value("files").toArray().at(0).toObject().value("path").toString(), "files/" + sha);
        QCOMPARE(zip.readByName("files/" + sha, &ok), a);
        const QJsonObject item = manifest.value("items").toArray().at(0).toObject();
        QCOMPARE(item.value("originalSha256").toString(), sha);
        QVERIFY(item.value("favorite").toBool());
    }

    void exportValidatesSelection()
    {
        Env env(newDir());
        auto run = [&](const QJsonObject &body) {
            ExportOutcome o;
            bool done = false;
            env.svc<ExportService>()->run(body, env.dir + "/x.zip", this, [](qint64, qint64) {},
                                          [&](const ExportOutcome &r) {
                                              o = r;
                                              done = true;
                                          });
            waitFor([&] { return done; });
            return o;
        };
        QCOMPARE(run(QJsonObject{{"itemIds", QJsonArray()}}).code, QString("BAD_REQUEST"));
        QCOMPARE(run(QJsonObject{{"source", "gelbooru"}, {"query", "cat"}}).code, QString("NOT_IMPLEMENTED"));
        QJsonArray many;
        for (int i = 0; i < 501; ++i)
            many.append(QString::number(i));
        QCOMPARE(run(QJsonObject{{"itemIds", many}}).code, QString("PAYLOAD_TOO_LARGE"));
    }

    /// A whole-query selection in Favorites or an album exports what the filtered view shows:
    /// the search text, ratings, media and posted dates all narrow it, excluded ids stay out.
    void exportResolvesFilteredQueries()
    {
        Env env(newDir());
        auto seed = [&](const QString &name, const QStringList &tags, const QString &rating,
                        qint64 postedAt) {
            const QString id =
                env.seedItem("https://img.example/images/aa/bb/" + name, {}, true, name.left(3));
            env.storeOriginal(id, encode(gradient(20, 20), "png"), "png");
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                q.prepare("select snapshot from post_snapshots where item_id = ?");
                q.addBindValue(id);
                MUST(q.exec() && q.next());
                QJsonObject snap = QJsonDocument::fromJson(q.value(0).toByteArray()).object();
                snap["tags"] = QJsonArray::fromStringList(tags);
                snap["rating"] = rating;
                snap["postedAt"] = double(postedAt);
                q.prepare("update post_snapshots set snapshot = ? where item_id = ?");
                q.addBindValue(QString::fromUtf8(QJsonDocument(snap).toJson(QJsonDocument::Compact)));
                q.addBindValue(id);
                MUST(q.exec());
            });
            return id;
        };
        const qint64 jan = QDateTime(QDate(2024, 1, 10), QTime(12, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const qint64 mar = QDateTime(QDate(2024, 3, 10), QTime(12, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const QString catG = seed("cat1.png", {"cat", "solo"}, "general", jan);
        const QString catE = seed("cat2.png", {"cat"}, "explicit", mar);
        const QString dog = seed("dog1.png", {"dog"}, "general", mar);
        const QString album = "album-1";
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            MUST(q.exec("insert into albums (id, name, created_at, updated_at) values ('album-1', 'A', 1, 1)"));
            for (const QString &id : {catG, dog}) {
                q.prepare("insert into album_items (album_id, item_id, added_at) values ('album-1', ?, 1)");
                q.addBindValue(id);
                MUST(q.exec());
            }
        });

        auto names = [&](const QJsonObject &body) {
            ExportOutcome o;
            bool done = false;
            const QString dest = env.dir + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".zip";
            env.svc<ExportService>()->run(body, dest, this, [](qint64, qint64) {},
                                          [&](const ExportOutcome &r) {
                                              o = r;
                                              done = true;
                                          });
            waitFor([&] { return done; });
            if (!o.ok)
                return QStringList{o.code};
            ZipReader zip;
            if (!zip.open(dest))
                return QStringList{"UNREADABLE"};
            QStringList out;
            for (const auto &e : zip.entries())
                out.append(e.name);
            out.sort();
            return out;
        };
        const QJsonObject fav{{"source", "favorites"}};
        auto with = [](QJsonObject body, const QString &key, const QJsonValue &value) {
            body.insert(key, value);
            return body;
        };
        QCOMPARE(names(fav), QStringList({"cat1.png", "cat2.png", "dog1.png"}));
        QCOMPARE(names(with(fav, "query", "cat")), QStringList({"cat1.png", "cat2.png"}));
        QCOMPARE(names(with(fav, "query", "cat -solo")), QStringList({"cat2.png"}));
        QCOMPARE(names(with(fav, "rating", QJsonArray{"General"})), QStringList({"cat1.png", "dog1.png"}));
        QCOMPARE(names(with(with(fav, "query", "cat"), "excludedIds", QJsonArray{catE})),
                 QStringList({"cat1.png"}));
        QCOMPARE(names(with(with(with(fav, "postedFrom", "2024-03-01"), "postedTo", "2024-03-31"),
                            "timeZone", "UTC")),
                 QStringList({"cat2.png", "dog1.png"}));
        QCOMPARE(names(with(fav, "query", "bird")), QStringList({"BAD_REQUEST"})); // nothing matches
        QCOMPARE(names(with(fav, "rating", "nonsense")), QStringList({"BAD_REQUEST"}));
        const QJsonObject inAlbum{{"source", "album"}, {"sourceAlbumId", album}, {"query", "cat"}};
        QCOMPARE(names(inAlbum), QStringList({"cat1.png"}));
    }

    void zipRejectsUnsafeNames()
    {
        QVERIFY(!ZipWriter::safeName("../x"));
        QVERIFY(!ZipWriter::safeName("/x"));
        QVERIFY(ZipWriter::safeName("files/abc"));
    }
};

QTEST_MAIN(TstMedia)
#include "tst_media.moc"
