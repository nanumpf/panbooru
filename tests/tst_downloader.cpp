#include "mediatestutil.h"

#include "backend/jobs/zipwriter.h"
#include "backend/downloader.h"
#include "backend/media/derivativeservice.h"

#include <QThreadPool>

using namespace panbooru::backend;
using namespace mt;

class TstDownloader : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }
    static bool waitFinished(Download *d) { return waitFor([&] { return !d->isActive(); }); }

private slots:
    void fileNameParsing_data()
    {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<QString>("expected");
        QTest::newRow("quoted") << QByteArray(R"(attachment; filename="1b87204e.mp4")") << "1b87204e.mp4";
        QTest::newRow("bare") << QByteArray("attachment; filename=photo.png") << "photo.png";
        QTest::newRow("extended") << QByteArray("attachment; filename*=UTF-8''na%C3%AFve%20file.jpg")
                                  << "naïve file.jpg";
        QTest::newRow("path traversal") << QByteArray(R"(attachment; filename="../../etc/passwd")")
                                        << "passwd";
        QTest::newRow("none") << QByteArray("attachment") << "";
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
        QCOMPARE(Downloader::uniquePath(dir.path(), "a.png"), dir.path() + "/a.png");
        QFile file(dir.path() + "/a.png");
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(Downloader::uniquePath(dir.path(), "a.png"), dir.path() + "/a (1).png");
    }

    void copiesStoredOriginalWithProgress()
    {
        Env env(newDir());
        const QByteArray bytes = encode(gradient(300, 200), "png");
        const QString item = env.seedItem("https://img.example/images/aa/bb/pic.png");
        env.storeOriginal(item, bytes, "png");
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        Download *d = downloader.get("/api/library/originals/" + item + "?download=1", "my-post");
        QVERIFY(d);
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(d->name(), QString("my-post.png")); // the extension comes from the stored file
        QFile f(d->path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), bytes);
        QCOMPARE(d->received(), qint64(bytes.size()));
        QVERIFY(QDir(out.path()).entryList({"*.part"}).isEmpty());
        // Same name again does not overwrite.
        Download *again = downloader.get("/api/library/originals/" + item, "my-post");
        QVERIFY(waitFinished(again));
        QCOMPARE(again->name(), QString("my-post (1).png"));
    }

    void unsavedPostIsFetchedThenCopied()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/remote.png";
        const QByteArray bytes = encode(gradient(50, 50), "png");
        env.fetcher->files[url] = bytes;
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        Download *d = downloader.get("/api/media/" + env.backend->remoteMedia().remember(QUrl(url)) + "?download=1", "remote");
        QVERIFY(d);
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(d->name(), QString("remote.png"));
    }

    void rejectsOtherPathsAndReportsFailures()
    {
        Env env(newDir());
        Downloader downloader(env.backend.get());
        QVERIFY(!downloader.get("/api/workspaces", "x"));
        QVERIFY(!downloader.get("/api/media/../x", "x"));
        QTemporaryDir out;
        downloader.setDirectory(out.path());
        Download *d = downloader.get("/api/library/originals/nope", "x");
        QVERIFY(d);
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Failed);
        QCOMPARE(d->errorCode(), QString("NOT_FOUND"));
    }

    void exportWritesZipThroughDownloads()
    {
        Env env(newDir());
        const QByteArray bytes = encode(gradient(30, 30), "png");
        const QString i1 = env.seedItem("https://img.example/images/aa/bb/one.png");
        const QString i2 = env.seedItem("https://img.example/images/aa/bb/two.png");
        env.storeOriginal(i1, bytes, "png");
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        Download *d = downloader.exportItems(QJsonObject{{"itemIds", QJsonArray{i1, i2}}});
        QVERIFY(d);
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(d->omitted(), 1);
        QCOMPARE(d->included(), 1);
        QCOMPARE(d->name(), QString("panbooru.zip"));
        panbooru::backend::ZipReader zip;
        QVERIFY(zip.open(d->path()));
        QCOMPARE(zip.entries().size(), 1);
        Download *bad = downloader.exportItems(QJsonObject{{"itemIds", QJsonArray()}});
        QVERIFY(waitFinished(bad));
        QCOMPARE(bad->state(), Download::State::Failed);
        QCOMPARE(bad->errorCode(), QString("BAD_REQUEST"));
    }

    // Bug hunt F2: the export worker on the global pool posts to the Download as a raw
    // QObject*. Deleting the Downloader (as at quit) neither aborts nor waits for it: it keeps
    // zipping to the end and invokes methods on the freed Download (heap-use-after-free under
    // the asan preset).
    void deletingDownloaderStopsRunningExport()
    {
        Env env(newDir());
        QJsonArray ids;
        for (int i = 0; i < 6; ++i) {
            const QByteArray bytes(128 * 1024 * 1024, char('a' + i));
            const QString item =
                env.seedItem(QStringLiteral("https://img.example/images/aa/bb/big%1.png").arg(i));
            env.storeOriginal(item, bytes, "png");
            ids.append(item);
        }
        QTemporaryDir out;
        auto *downloader = new Downloader(env.backend.get());
        downloader->setDirectory(out.path());
        Download *d = downloader->exportItems(QJsonObject{{"itemIds", ids}});
        QVERIFY(d);
        // The worker has started writing the zip.
        QVERIFY(waitFor([&] { return QFileInfo::exists(out.path() + "/panbooru.zip.part") || !d->isActive(); }, 20000));
        QVERIFY2(d->isActive(), "export finished before the test could quit under it");
        delete downloader; // as ~ApiBridge does at quit
        // The worker runs on ExportService's own pool: wait for it to give up (it removes the
        // .part file), well before a full export could finish, while Env still holds the service.
        QVERIFY2(waitFor([&] { return !QFileInfo::exists(out.path() + "/panbooru.zip.part"); }, 5000),
                 "export kept running after its Download was deleted");
        QVERIFY2(!QFileInfo::exists(out.path() + "/panbooru.zip"),
                 "export kept writing to the end after its Download was deleted");
    }

    void cancelStopsTheDownload()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/slow.png";
        env.fetcher->files[url] = encode(gradient(50, 50), "png");
        env.fetcher->stall.insert(url);
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        Download *d = downloader.get("/api/media/" + env.backend->remoteMedia().remember(QUrl(url)), "slow");
        QVERIFY(d);
        QTest::qWait(100);
        QVERIFY(d->isActive());
        d->cancel();
        QCOMPARE(d->state(), Download::State::Cancelled);
        QTest::qWait(50);
        QVERIFY(QDir(out.path()).entryList(QDir::Files).isEmpty());
        downloader.clearFinished();
        QCOMPARE(downloader.downloads().size(), 0);
    }
    // Bug hunt F9: main.cpp's rule is that nothing from one mode shows in the other, finished
    // downloads included (their names name posts). A download still running at the safe-mode
    // switch stays listed by name in the new mode (and later announces itself there).
    void runningDownloadDoesNotSurviveSafeModeSwitch()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/hidden-post.png";
        env.fetcher->files[url] = encode(gradient(50, 50), "png");
        env.fetcher->stall.insert(url);
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        // The handler main.cpp installs on Backend::changed (copied: it lives in main()).
        QObject::connect(env.backend.get(), &Backend::changed, &downloader, [&](const QString &kind) {
            if (kind == QLatin1String("safeMode"))
                downloader.forgetAll();
        });
        Download *d = downloader.get("/api/media/" + env.backend->remoteMedia().remember(QUrl(url)),
                                     "hidden-post");
        QVERIFY(d);
        QTest::qWait(100);
        QVERIFY(d->isActive());
        env.backend->setSafeMode(true); // the user opens a safe workspace
        QTest::qWait(50);
        const bool listed = downloader.downloads().contains(d);
        const QString shown = listed ? d->name() : QString();
        d->cancel();
        QVERIFY2(!listed, qPrintable("still listed in safe mode as: " + shown));
    }

    // G39: a video that is already streaming in the viewer is downloaded once; the download the
    // user starts meanwhile still shows how far it is.
    void downloadOfAStreamingVideoShowsProgress()
    {
        using panbooru::backend::DerivativeService;
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/streaming.mp4";
        env.fetcher->files[url] = QByteArray(4 * 1024 * 1024, 'v');
        env.fetcher->rangeBytes = 64 * 1024;
        env.fetcher->rangeTickMs = 5;
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());

        // As ApiBridge::openStream asks when the viewer opens the video.
        bool streamed = false;
        DerivativeService::Request req;
        req.ref = ref;
        req.stream = [](const QUrl &) {};
        QObject viewer;
        env.svc<DerivativeService>()->request(
            req, &viewer, [&](const DerivativeService::Result &) { streamed = true; });
        QTRY_COMPARE(env.fetcher->rangeOffsets.size(), 1);

        Download *d = downloader.get("/api/media/" + ref, "streaming");
        QVERIFY(d);
        // Only while the network part runs: the copy into the folder afterwards has its own.
        QList<double> shown;
        connect(d, &Download::changed, &viewer, [&] {
            if (!streamed && d->isActive() && d->progress() >= 0)
                shown << d->progress();
        });
        QVERIFY(waitFinished(d));
        QCOMPARE(d->state(), Download::State::Finished);
        QCOMPARE(env.fetcher->rangeOffsets.size(), 1); // it joined
        QVERIFY2(!shown.isEmpty(), "no progress was reported while the video was downloading");
    }

    // G42: a second export started while the first still runs gets a file of its own.
    void exportsAtTheSameTimeKeepTheirOwnZip()
    {
        Env env(newDir());
        const QByteArray one = encode(gradient(30, 30), "png");
        const QByteArray two = encode(gradient(60, 20), "png");
        const QString i1 = env.seedItem("https://img.example/images/aa/bb/one.png");
        const QString i2 = env.seedItem("https://img.example/images/aa/bb/two.png");
        env.storeOriginal(i1, one, "png");
        env.storeOriginal(i2, two, "png");
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        Download *a = downloader.exportItems(QJsonObject{{"itemIds", QJsonArray{i1}}}, "panbooru.zip");
        Download *b = downloader.exportItems(QJsonObject{{"itemIds", QJsonArray{i2}}}, "panbooru.zip");
        QVERIFY(a && b);
        QVERIFY(waitFinished(a));
        QVERIFY(waitFinished(b));
        QCOMPARE(a->state(), Download::State::Finished);
        QCOMPARE(b->state(), Download::State::Finished);
        const auto names = [](const QString &path) {
            QStringList out;
            panbooru::backend::ZipReader zip;
            if (zip.open(path))
                for (const auto &e : zip.entries())
                    out << e.name;
            return out;
        };
        QCOMPARE(names(a->path()), QStringList{"one.png"});
        QCOMPARE(names(b->path()), QStringList{"two.png"});
    }

    // G42: the same for single files that were given the same name.
    void downloadsAtTheSameTimeKeepTheirOwnFile()
    {
        Env env(newDir());
        QTemporaryDir out;
        Downloader downloader(env.backend.get());
        downloader.setDirectory(out.path());
        QList<QByteArray> bodies;
        QList<Download *> running;
        for (int i = 0; i < 6; ++i) {
            bodies << QByteArray(8 * 1024 * 1024, char('a' + i));
            const QString item =
                env.seedItem(QStringLiteral("https://img.example/images/aa/bb/%1.png").arg(i));
            env.storeOriginal(item, bodies.last(), "png");
            running << downloader.get("/api/library/originals/" + item, "same.png");
        }
        for (int i = 0; i < running.size(); ++i) {
            QVERIFY(waitFinished(running.at(i)));
            QCOMPARE(running.at(i)->state(), Download::State::Finished);
        }
        for (int i = 0; i < running.size(); ++i) {
            QFile file(running.at(i)->path());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY2(file.readAll() == bodies.at(i), qPrintable(file.fileName()));
        }
    }
};

QTEST_MAIN(TstDownloader)
#include "tst_downloader.moc"
