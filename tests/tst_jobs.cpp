#include "mediatestutil.h"
#include "svccall.h"

#include "backend/library/albumdeps.h"
#include "backend/library/removal.h"

#include <QDirIterator>
#include <QSignalSpy>

#include <atomic>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

using namespace mt;

namespace
{
/// Bug hunt F1: "downloads" an original as a named pipe, so verify() blocks reading it until the
/// test feeds it. That stands in for hashing a large file on a slow disk.
class FifoFetcher : public SafeFetcher
{
public:
    QString path;
    void fetch(const QUrl &, FetchKind, QObject *context, Done done, qint64) override
    {
        FetchResult r;
        r.status = 404;
        QTimer::singleShot(0, context, [done, r] { done(r); });
    }
    void download(const QUrl &, FetchKind, const QString &destFile, QObject *context, Progress,
                  Done done, std::function<bool()>) override
    {
        QFile::remove(destFile);
        ::mkfifo(QFile::encodeName(destFile).constData(), 0600);
        path = destFile;
        FetchResult r;
        r.status = 200;
        QTimer::singleShot(0, context, [done, r] { done(r); });
    }
};

/// Opens the pipe for writing (blocks until a reader opens it) and writes `bytes`. Before the
/// reader sees EOF, a regular file with the same bytes replaces the pipe, so the content sniffing
/// that follows reads a normal file. A reader that stops early (it was aborted) makes the write
/// fail with EPIPE; SIGPIPE is blocked on this thread so that does not end the test process.
void feed(const QString &path, const QByteArray &bytes)
{
    sigset_t pipe;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe, nullptr);
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY);
    if (fd < 0)
        return;
#ifdef F_SETNOSIGPIPE
    ::fcntl(fd, F_SETNOSIGPIPE, 1); // macOS: the signal would still reach the process
#endif
    qsizetype off = 0;
    while (off < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.constData() + off, size_t(bytes.size() - off));
        if (n <= 0)
            break;
        off += n;
    }
    const QString plain = path + ".plain";
    QFile f(plain);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(bytes);
        f.close();
        ::rename(QFile::encodeName(plain).constData(), QFile::encodeName(path).constData());
    }
    ::close(fd);
}
} // namespace

/// Runs `afterTransfer` right after the job service has handled a finished transfer, i.e. while
/// the verification (hash, sniff, promote) is on the pool: the user presses cancel then.
class CancelAfterTransferFetcher : public FakeFetcher
{
public:
    std::function<void()> afterTransfer;
    void download(const QUrl &url, FetchKind kind, const QString &destFile, QObject *context,
                  Progress progress, Done done, std::function<bool()> shouldCancel = {}) override
    {
        auto hook = afterTransfer;
        FakeFetcher::download(url, kind, destFile, context, progress,
                              [done, hook](const FetchResult &r) {
                                  done(r);
                                  if (hook)
                                      hook();
                              },
                              shouldCancel);
    }
};

class TstJobs : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }
    static QByteArray png() { return encode(gradient(64, 32), "png"); }

private slots:
    void downloadsVerifiesAndPromotes()
    {
        Env env(newDir());
        const QByteArray bytes = png();
        const QString url = "https://img.example/images/aa/bb/one.png";
        env.fetcher->files[url] = bytes;
        const QString item = env.seedItem(url);
        QSignalSpy changed(env.backend.get(), &Backend::changed);
        env.enqueue(item, url, sha256(bytes));
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }));
        const QString sha = sha256(bytes);
        const QString expected = env.backend->paths().root + "/" +
                                 OriginalStore::relativePathFor(sha, "png");
        QVERIFY(QFileInfo::exists(expected));
        QVERIFY(expected.contains("/originals/" + sha.left(2) + "/" + sha.mid(2, 2) + "/"));
        QVERIFY(QDir(env.backend->paths().tmp()).entryList({"original-*"}, QDir::Files).isEmpty());
        const Result r = svc::original(*env.backend, item);
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("original").toString(), QString("ready"));
        QVERIFY(waitFor([&] {
            for (const auto &args : changed)
                if (args.value(0).toString() == "jobs")
                    return true;
            return false;
        }));
        // Finished jobs leave the list.
        const Result list = svc::jobs(*env.backend);
        QVERIFY(list.ok);
        QCOMPARE(list.data.toObject().value("jobs").toArray().size(), 0);
        QVERIFY(list.data.toObject().value("transfer").isNull());
    }

    void hashMismatchRetriesThenFails()
    {
        Env env(newDir());
        env.svc<JobService>()->setBackoffMs(5);
        const QString url = "https://img.example/images/aa/bb/two.png";
        env.fetcher->files[url] = png();
        const QString item = env.seedItem(url);
        env.enqueue(item, url, QString(64, 'a'));
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        QCOMPARE(env.jobError(item), QString("hash mismatch"));
        QCOMPARE(env.fetcher->downloads, int(JobService::kMaxAttempts));
        QVERIFY(!QDir(env.backend->paths().root + "/originals").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size());
        // Failed jobs show up, can be dismissed, and retried after being dismissed.
        const Result list = svc::jobs(*env.backend);
        QCOMPARE(list.data.toObject().value("jobs").toArray().size(), 1);
        const QString id = list.data.toObject().value("jobs").toArray().at(0).toObject().value("id").toString();
        QVERIFY(svc::jobAction(*env.backend, id, "dismiss").ok);
        QCOMPARE(svc::jobs(*env.backend).data.toObject().value("jobs").toArray().size(), 0);
        env.fetcher->files[url] = png();
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.exec("update jobs set expected_hash = null");
        });
        QVERIFY(svc::jobAction(*env.backend, id, "retry").ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }));
    }

    void policyRejectedUrlFailsImmediately()
    {
        Env env(newDir());
        const QString url = "https://evil.example/images/aa/bb/x.png";
        env.fetcher->rejected.insert(url);
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        QCOMPARE(env.fetcher->downloads, 1);
        QVERIFY(env.jobError(item).contains("policy"));
    }

    void unavailableFileFailsWithoutRetry()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/gone.png";
        const QString item = env.seedItem(url, {}, false, "5150");
        env.enqueue(item, url); // fetcher answers 404
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        QCOMPARE(env.jobError(item), QString("unavailable"));
        QCOMPARE(env.fetcher->downloads, 1);
        // The task popover names the failed original's Gelbooru post.
        const QJsonObject job =
            svc::jobs(*env.backend).data.toObject().value("jobs").toArray().at(0).toObject();
        QCOMPARE(job.value("itemId").toString(), item);
        QCOMPARE(job.value("postId").toString(), QString("5150"));
    }

    // The task popover's post of an item from another booru is its post key.
    void failedOriginalOfAnotherBooruNamesItsKey()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/gone2.png";
        const QString item = env.seedItem(url, {}, false, "5151");
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("update saved_items set source = 'safebooru.org' where id = ?");
            q.addBindValue(item);
            QVERIFY(q.exec());
        });
        env.enqueue(item, url);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        const QJsonObject job =
            svc::jobs(*env.backend).data.toObject().value("jobs").toArray().at(0).toObject();
        QCOMPARE(job.value("postId").toString(), QString("safebooru.org:5151"));
    }

    void resumesAfterRestartAndCrash()
    {
        const QString dir = newDir();
        const QByteArray bytes = png();
        const QString url = "https://img.example/images/aa/bb/slow.png";
        QString item;
        {
            Env env(dir);
            env.fetcher->files[url] = bytes;
            env.fetcher->stall.insert(url);
            item = env.seedItem(url);
            env.enqueue(item, url, sha256(bytes));
            env.svc<JobService>()->setGraceMs(0);
            env.svc<JobService>()->kick();
            QVERIFY(waitFor([&] { return env.jobState(item) == "leased"; }));
            QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 1; }));
            // Backend destroyed mid-transfer: stop() aborts the transfer and persists the job.
        }
        {
            Env env(dir, false); // graceful quit left the job queued, not leased
            const QString resumed = env.jobState(item); // an offline backend may already have re-leased it
            QVERIFY(resumed == "queued" || resumed == "leased");
            // Simulate a hard kill instead: leased row, stale temp file, nothing in memory.
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                q.exec("update jobs set state = 'leased', lease_until = 1, attempts = 2");
            });
            QFile stale(env.backend->paths().tmp() + "/original-stale.part");
            QVERIFY(stale.open(QIODevice::WriteOnly));
            stale.write("partial");
            stale.close();
        }
        {
            Env env(dir); // recovery on start()
            QVERIFY(!QFileInfo::exists(env.backend->paths().tmp() + "/original-stale.part"));
            env.fetcher->files[url] = bytes;
            env.svc<JobService>()->kick();
            QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }));
            // Exactly once: one stored original, one media row.
            int media = 0;
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                q.exec("select count(*) from media_objects");
                q.next();
                media = q.value(0).toInt();
            });
            QCOMPARE(media, 1);
            QVERIFY(QFileInfo::exists(env.backend->paths().root + "/" +
                                      OriginalStore::relativePathFor(sha256(bytes), "png")));
        }
    }

    // The task bar counts files: a finished file stays in the batch's filesDone while others run.
    void transferCountsFinishedFiles()
    {
        Env env(newDir());
        env.svc<JobService>()->setGraceMs(0);
        const QString fast = "https://img.example/images/aa/bb/f.png";
        const QString slow = "https://img.example/images/aa/bb/s.png";
        env.fetcher->files[fast] = png();
        env.fetcher->files[slow] = encode(gradient(20, 20), "png");
        env.fetcher->stall.insert(slow);
        const QString fastItem = env.seedItem(fast);
        const QString slowItem = env.seedItem(slow);
        env.enqueue(slowItem, slow);
        env.enqueue(fastItem, fast);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(fastItem) == "done"; }));
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 1; }));
        const QJsonObject transfer =
            svc::jobs(*env.backend).data.toObject().value("transfer").toObject();
        QCOMPARE(transfer.value("filesDone").toInt(), 1);
        env.fetcher->stall.clear();
    }

    void cancelPauseAndResume()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/c.png";
        env.fetcher->files[url] = png();
        env.fetcher->stall.insert(url);
        env.svc<JobService>()->setGraceMs(0);
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 1; }));
        const Result list = svc::jobs(*env.backend);
        const QJsonObject job = list.data.toObject().value("jobs").toArray().at(0).toObject();
        QCOMPARE(job.value("state").toString(), QString("leased"));
        QVERIFY(list.data.toObject().value("transfer").isObject());
        QVERIFY(svc::jobAction(*env.backend, job.value("id").toString(), "cancel").ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "dismissed"; }));
        QCOMPARE(svc::jobAction(*env.backend, "nope", "cancel").code, QString("NOT_FOUND"));
        // Pause stops claiming; resume continues.
        env.fetcher->stall.clear();
        const QString url2 = "https://img.example/images/aa/bb/d.png";
        env.fetcher->files[url2] = encode(gradient(20, 20), "png");
        const QString item2 = env.seedItem(url2);
        QVERIFY(svc::pauseJobs(*env.backend).ok);
        env.enqueue(item2, url2);
        env.svc<JobService>()->kick();
        QTest::qWait(150);
        QCOMPARE(env.jobState(item2), QString("queued"));
        QVERIFY(svc::resumeJobs(*env.backend).ok);
        QVERIFY(waitFor([&] { return env.jobState(item2) == "done"; }));
    }

    // Bug hunt F11: a cancel that arrives while the claim is in flight (posted, not answered)
    // replies OK and dismisses the leased row, but the claim callback starts the transfer anyway.
    void cancelWhileClaimInFlightIsHonoured()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/claimrace.png";
        env.fetcher->files[url] = png();
        const QString item = env.seedItem(url);
        auto *jobs = env.svc<JobService>();
        // Let the startup claim settle, so kick() posts a fresh one.
        QVERIFY(waitFor([&] { return !jobs->claiming(); }));
        env.enqueue(item, url);
        QString id;
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("select id from jobs where item_id = ?");
            q.addBindValue(item);
            MUST(q.exec() && q.next());
            id = q.value(0).toString();
        });
        const int before = env.fetcher->downloads;
        jobs->kick(); // posts the claim
        QVERIFY2(jobs->claiming(), "the cancel would not race a claim");
        bool replied = false, ok = false;
        jobs->cancel(id, [&](const Result &r) {
            replied = true;
            ok = r.ok;
        });
        QVERIFY(waitFor([&] { return replied; }));
        QVERIFY(ok); // the cancel reports success...
        QTest::qWait(300);
        QVERIFY(waitFor([&] { return jobs->activeCount() == 0; }));
        // ...so nothing must be fetched and the row must stay dismissed.
        QCOMPARE(env.jobState(item), QString("dismissed"));
        QCOMPARE(env.fetcher->downloads, before);
    }

    void gracefulStopRequeuesAfterGrace()
    {
        Env env(newDir());
        const QByteArray bytes = png();
        const QString url = "https://img.example/images/aa/bb/graceful.png";
        env.fetcher->files[url] = bytes;
        env.fetcher->stall.insert(url);
        const QString item = env.seedItem(url);
        env.enqueue(item, url, sha256(bytes));
        auto *jobs = env.svc<JobService>();
        jobs->setGraceMs(200);
        jobs->kick();
        QVERIFY(waitFor([&] { return jobs->activeCount() == 1; }));
        bool done = false;
        QElapsedTimer t;
        t.start();
        env.backend->shutdownGracefully([&] { done = true; });
        QVERIFY(!done);
        QVERIFY(waitFor([&] { return done; }));
        QVERIFY(t.elapsed() >= 150);
        QCOMPARE(jobs->activeCount(), 0);
        QCOMPARE(env.jobState(item), QString("queued"));
    }

    // Bug hunt F1: the backend goes away while verify() is still reading the transfer. The pool
    // is waited for 1 s only; then OriginalStore is deleted and the task calls promoteFile on it.
    void destroyedWhileVerifying()
    {
        auto env = std::make_unique<Env>(newDir());
        auto fetcher = std::make_unique<FifoFetcher>();
        FifoFetcher *fifo = fetcher.get();
        env->backend->setFetcher(std::move(fetcher));
        const QString url = "https://img.example/images/aa/bb/slow.png";
        const QString item = env->seedItem(url);
        env->enqueue(item, url);
        env->svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return !fifo->path.isEmpty(); }));
        QTest::qWait(200); // verify() is now blocked opening the pipe
        const QString pipe = fifo->path;
        const QByteArray bytes = png();
        // The "slow disk": the file's bytes arrive 1.5 s from now, past the 1 s pool wait.
        std::thread writer([pipe, bytes] {
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            feed(pipe, bytes);
        });
        env.reset(); // stop(): waitForDone(1000) times out; services are deleted
        writer.join();
        QVERIFY(true);
    }

    // Bug hunt F12: a cancel while the downloaded bytes are being verified must end the job
    // dismissed; today the verify result wins (retry: downloaded again, or done).
    void cancelDuringVerifyIsHonoured_data()
    {
        QTest::addColumn<bool>("media");
        QTest::newRow("verify fails") << false;
        QTest::newRow("verify succeeds") << true;
    }
    void cancelDuringVerifyIsHonoured()
    {
        QFETCH(bool, media);
        Env env(newDir());
        auto *jobs = env.svc<JobService>();
        jobs->setBackoffMs(5);
        auto owned = std::make_unique<CancelAfterTransferFetcher>();
        CancelAfterTransferFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/verify.png";
        fetcher->files[url] = media ? png() : QByteArray("<html>not media</html>");
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        QString id;
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("select id from jobs where item_id = ?");
            q.addBindValue(item);
            if (q.exec() && q.next())
                id = q.value(0).toString();
        });
        QVERIFY(!id.isEmpty());
        bool cancelled = false;
        fetcher->afterTransfer = [&] {
            if (std::exchange(cancelled, true))
                return;
            jobs->cancel(id, [](const Result &) {});
        };
        jobs->kick();
        QVERIFY(waitFor([&] { return cancelled; }));
        QTest::qWait(300); // verify, the retry backoff (5 ms) and a second attempt
        QCOMPARE(fetcher->downloads, 1);
        QCOMPARE(env.jobState(item), QString("dismissed"));
    }

    // G99: a quick add taken back while its original is on the way (Ctrl/Cmd+Z right after S).
    // The post is released at once; its download must not leave a file behind.
    void takenBackAddLeavesNoFile_data()
    {
        QTest::addColumn<QString>("when");
        QTest::newRow("downloading") << "downloading";
        QTest::newRow("verifying") << "verifying";
        // The release is not announced yet: only the recording step can notice it.
        QTest::newRow("verifying, unannounced") << "unannounced";
    }
    void takenBackAddLeavesNoFile()
    {
        QFETCH(QString, when);
        Env env(newDir());
        auto *jobs = env.svc<JobService>();
        auto owned = std::make_unique<CancelAfterTransferFetcher>();
        CancelAfterTransferFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/back.png";
        fetcher->files[url] = png();
        if (when == "downloading")
            fetcher->stall.insert(url);
        const QString item = env.seedItem(url);
        const auto run = [&](const QString &sql) {
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                MUST(q.exec(sql));
            });
        };
        run("insert into albums (id, name, created_at, updated_at) values ('a', 'A', 1, 1)");
        run("insert into album_items (album_id, item_id, added_at) values ('a', '" + item + "', 1)");
        env.enqueue(item, url);

        bool taken = false;
        const auto takeBack = [&] {
            if (when == "unannounced") {
                env.backend->db().runBlocking([&](QSqlDatabase &c) {
                    taken = collection::takeBackAlbumMembership(c, env.backend->paths(), "a", item, 2);
                });
                return;
            }
            env.svc<AlbumService>()->takeBackAlbumItem("a", item,
                                                       [&](const Result &r) { taken = r.ok; });
        };
        if (when != "downloading")
            fetcher->afterTransfer = takeBack;
        jobs->kick();
        if (when == "downloading") {
            QVERIFY(waitFor([&] { return jobs->activeCount() == 1; }));
            takeBack();
        }
        QVERIFY(waitFor([&] { return taken; }));
        QVERIFY(waitFor([&] { return jobs->activeCount() == 0; })); // aborted, not left to finish
        QCOMPARE(fetcher->downloads, 1);
        const auto files = [](const QString &folder) {
            QStringList out;
            QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                out << it.next();
            return out;
        };
        QCOMPARE(files(env.backend->paths().originals()), QStringList());
        QCOMPARE(files(env.backend->paths().tmp()), QStringList());
        int rows = -1;
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            MUST(q.exec("select (select count(*) from media_objects) + (select count(*) from jobs) "
                        "+ (select count(*) from saved_items)") && q.next());
            rows = q.value(0).toInt();
        });
        QCOMPARE(rows, 0);
    }

    // The same file reached by another post stays when the first post is taken back.
    void takenBackAddKeepsASharedFile()
    {
        Env env(newDir());
        const QByteArray bytes = png();
        const QString kept = env.seedItem("https://img.example/images/aa/bb/kept.png");
        env.storeOriginal(kept, bytes, "png");
        auto *jobs = env.svc<JobService>();
        auto owned = std::make_unique<CancelAfterTransferFetcher>();
        CancelAfterTransferFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/same.png";
        fetcher->files[url] = bytes;
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        bool released = false;
        fetcher->afterTransfer = [&] {
            env.backend->db().runBlocking([&](QSqlDatabase &c) {
                library::releaseFiles(env.backend->paths().root, library::unretainedPaths(c, {item}));
            });
            released = true;
        };
        jobs->kick();
        QVERIFY(waitFor([&] { return released && jobs->activeCount() == 0; }));
        QVERIFY(QFileInfo::exists(env.backend->paths().root + "/" +
                                  OriginalStore::relativePathFor(sha256(bytes), "png")));
        QCOMPARE(svc::original(*env.backend, kept).data.toObject().value("original").toString(),
                 QString("ready"));
    }
};

QTEST_MAIN(TstJobs)
#include "tst_jobs.moc"
