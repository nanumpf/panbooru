#include "backend/library/itemstore.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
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

/// Holds every download until `release()`, which delivers its bytes (or the abort asked for
/// meanwhile), as a large file on a slow connection does.
class HeldFetcher : public FakeFetcher
{
public:
    QList<std::function<void()>> held;
    void download(const QUrl &url, FetchKind, const QString &destFile, QObject *context, Progress,
                  Done done, std::function<bool()> shouldCancel = {}) override
    {
        ++downloads;
        const QByteArray bytes = files.value(url.toString());
        held.append([=, this, context = QPointer<QObject>(context)] {
            if (!context)
                return;
            FetchResult r;
            if (shouldCancel && shouldCancel()) {
                r.errorCode = QStringLiteral("ABORTED");
                r.error = QStringLiteral("Cancelled");
            } else if (unreached.contains(url.toString())) {
                r.errorCode = QStringLiteral("TIMEOUT");
                r.error = QStringLiteral("Request timed out");
                r.hostUnreached = true;
            } else if (bytes.isEmpty()) {
                r.status = 404;
                r.errorCode = QStringLiteral("HTTP_404");
                r.error = QStringLiteral("HTTP 404");
            } else {
                QFile f(destFile);
                openForWrite(f);
                f.write(bytes);
                f.close();
                r.status = 200;
            }
            done(r);
        });
    }
    void release()
    {
        for (const auto &deliver : std::exchange(held, {}))
            deliver();
    }
};

class TstJobs : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }
    static QByteArray png() { return encode(gradient(64, 32), "png"); }

    static QJsonObject post(const QString &key, const QString &fileUrl, const QString &md5 = {})
    {
        return {{"remoteId", key}, {"tags", QJsonArray{"a"}}, {"width", 64},    {"height", 32},
                {"md5", md5},      {"rating", "general"},     {"fileUrl", fileUrl}};
    }
    static QString jobId(Env &env, const QString &itemId)
    {
        QString id;
        env.backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("select id from jobs where item_id = ?");
            q.addBindValue(itemId);
            MUST(q.exec() && q.next());
            id = q.value(0).toString();
        });
        return id;
    }
    static QStringList filesBelow(const QString &folder)
    {
        QStringList out;
        QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            out << it.next();
        return out;
    }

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

    // G125: without a network the host's address can't be looked up. That blocks nothing by policy:
    // the originals are retried like any broken transfer, and download once the network is back.
    void failedLookupsAreRetried()
    {
        constexpr int kPosts = 4;
        const QByteArray bytes = png();
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse out;
            out.body = bytes;
            return out;
        });
        TestBackend tb;
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        QVERIFY(fetcher);
        fetcher->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        fetcher->setBackoff(20, 20);
        int lookups = 0;
        fetcher->setTestResolver([&](const QString &) { // offline
            ++lookups;
            return QList<QHostAddress>();
        });
        tb.svc<JobService>()->setBackoffMs(100);

        QVERIFY(svc::pauseJobs(*tb.backend).ok);
        for (int i = 0; i < kPosts; ++i) {
            const QString id = QString::number(6000 + i);
            const QJsonObject post{
                {"remoteId", id}, {"tags", QJsonArray{"a"}}, {"width", 64}, {"height", 32},
                {"rating", "general"},
                {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/" + id + ".png"}};
            QVERIFY(svc::addFavorite(*tb.backend, post).ok);
        }
        const auto jobs = [&](const QString &state) {
            int n = -1;
            tb.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                MUST(q.exec("select count(*) from jobs where state = '" + state + "'") && q.next());
                n = q.value(0).toInt();
            });
            return n;
        };
        QCOMPARE(jobs("queued"), kPosts);
        QVERIFY(svc::resumeJobs(*tb.backend).ok);
        // As many lookups as posts: fewer than the attempts of any one of them.
        static_assert(kPosts < JobService::kMaxAttempts);
        QVERIFY(waitFor([&] { return lookups >= kPosts; }));
        fetcher->setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl())); // back online
        QVERIFY(waitFor([&] { return jobs("queued") + jobs("leased") == 0; }));
        QCOMPARE(jobs("failed"), 0);
        QCOMPARE(jobs("done"), kPosts);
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

    // G120: a job whose claim cannot be stored (the disk is full) is not started over and over:
    // every start is one more request for the same file.
    void claimThatCannotBeStoredDoesNotRepeatTheDownload()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/full.png";
        env.fetcher->files[url] = png();
        env.fetcher->stall.insert(url); // the download stays under way
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        env.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            MUST(q.exec("create trigger disk_full before update of state on jobs "
                        "when new.state = 'leased' "
                        "begin select raise(fail, 'database or disk is full'); end"));
        });
        env.svc<JobService>()->kick();
        // Each round lets the database thread and then this one finish what they were given.
        for (int round = 0; round < 50; ++round) {
            env.backend->db().runBlocking([](QSqlDatabase &) {});
            QCoreApplication::processEvents();
        }
        QVERIFY2(env.fetcher->downloads <= 1,
                 qPrintable(QString("%1 downloads of one file").arg(env.fetcher->downloads)));

        // Once there is room again, the queue goes on by itself.
        env.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            MUST(q.exec("drop trigger disk_full"));
        });
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 1; }));
        QCOMPARE(env.jobState(item), QString("leased"));
        QCOMPARE(env.fetcher->downloads, 1);
    }

    // G89: a saved post whose original was cancelled has no file. Adding it to an album "queues
    // original-media retention when needed" (Panbooru-UI-Decisions 18), so it downloads then.
    void savingAgainDownloadsACancelledOriginal()
    {
        Env env(newDir());
        env.svc<JobService>()->setGraceMs(0);
        const QString url = "https://img.example/images/aa/bb/again.png";
        env.fetcher->files[url] = png();
        env.fetcher->stall.insert(url);
        const QString item = svc::addFavorite(*env.backend, post("5150", url))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 1; }));
        const QString id = svc::jobs(*env.backend).data.toObject().value("jobs").toArray().at(0)
                               .toObject().value("id").toString();
        QVERIFY(svc::jobAction(*env.backend, id, "cancel").ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "dismissed"; }));
        env.fetcher->stall.clear();

        const QString album = svc::createAlbum(*env.backend, QJsonObject{{"name", "Keep"}})
                                  .data.toObject().value("id").toString();
        const Result added = svc::addAlbumItem(*env.backend, album, post("5150", url));
        QVERIFY(added.ok);
        QCOMPARE(added.data.toObject().value("itemId").toString(), item);
        QCOMPARE(added.data.toObject().value("original").toString(), QString("queued"));
        waitFor([&] { return env.jobState(item) == "done"; }, 3000);
        QCOMPARE(env.jobState(item), QString("done"));
        QCOMPARE(env.fetcher->downloads, 2);
    }

    // G89: the same file on another booru is the same item. When the first booru no longer has
    // it, saving the working copy downloads that one.
    void savingAnotherBoorusCopyReplacesAFailedOriginal()
    {
        Env env(newDir());
        const QString gone = "https://img.example/images/aa/bb/gone.png";
        const QString live = "https://safe.example/images/1/live.png";
        const QString md5(32, u'a');
        env.fetcher->files[live] = png(); // `gone` answers 404
        const QString item = svc::addFavorite(*env.backend, post("5150", gone, md5))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        QCOMPARE(env.jobError(item), QString("unavailable"));

        const Result saved =
            svc::addFavorite(*env.backend, post("safebooru.org:77", live, md5));
        QVERIFY(saved.ok);
        QCOMPARE(saved.data.toObject().value("itemId").toString(), item);
        waitFor([&] { return env.jobState(item) == "done"; }, 3000);
        QCOMPARE(env.jobState(item), QString("done"));
        QCOMPARE(svc::original(*env.backend, item).data.toObject().value("original").toString(),
                 QString("ready"));
    }

    // G89, G97: the same when the first booru can't be reached: its download waits and never fails,
    // so the working copy takes its place. The second post was not even tried: its host is held.
    void savingAnotherBoorusCopyReplacesAWaitingOriginal()
    {
        Env env(newDir());
        env.svc<JobService>()->setBackoffMs(60'000);
        const auto dead = [](int i) { return QString("https://img.example/images/aa/bb/dead%1.png").arg(i); };
        const auto live = [](int i) { return QString("https://safe.example/images/1/live%1.png").arg(i); };
        const auto md5 = [](int i) { return QString(32, QChar(u'a' + i)); };
        QStringList items;
        for (int i = 0; i < 2; ++i) {
            env.fetcher->unreached[dead(i)] = 1000;
            env.fetcher->files[live(i)] = encode(gradient(20 + i, 20), "png");
            items << svc::addFavorite(*env.backend, post(QString::number(5160 + i), dead(i), md5(i)))
                         .data.toObject().value("itemId").toString();
            QVERIFY(waitFor([&] { return env.jobError(items.first()) == "host unreachable"; }));
        }
        QTest::qWait(100);
        QCOMPARE(env.fetcher->downloads, 1);
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(env.jobState(items.at(i)), QString("queued"));
            // Saving the same copy again changes nothing.
            QVERIFY(svc::addFavorite(*env.backend, post(QString::number(5160 + i), dead(i), md5(i))).ok);
            const Result saved = svc::addFavorite(
                *env.backend, post(QString("safebooru.org:%1").arg(80 + i), live(i), md5(i)));
            QCOMPARE(saved.data.toObject().value("itemId").toString(), items.at(i));
            QVERIFY(waitFor([&] { return env.jobState(items.at(i)) == "done"; }, 3000));
        }
        QCOMPARE(env.fetcher->downloads, 3);
    }

    // G89: the working copy is saved while the first one is still being asked for (a host that
    // drops connections takes 30 s to time out). When that fails, the working copy is next.
    void savingAnotherBoorusCopyReplacesARunningOriginal_data()
    {
        QTest::addColumn<bool>("unreached");
        QTest::newRow("host unreachable") << true;
        QTest::newRow("file gone") << false;
    }
    void savingAnotherBoorusCopyReplacesARunningOriginal()
    {
        QFETCH(bool, unreached);
        Env env(newDir());
        env.svc<JobService>()->setBackoffMs(60'000);
        auto owned = std::make_unique<HeldFetcher>();
        HeldFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString dead = "https://img.example/images/aa/bb/dead.png";
        const QString live = "https://safe.example/images/1/live.png";
        const QString md5(32, u'a');
        if (unreached)
            fetcher->unreached[dead] = 1;
        fetcher->files[live] = png();
        const QString item = svc::addFavorite(*env.backend, post("5150", dead, md5))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }));
        QVERIFY(svc::addFavorite(*env.backend, post("safebooru.org:77", live, md5)).ok);
        QCOMPARE(env.jobState(item), QString("leased")); // the transfer goes on
        fetcher->release();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }, 3000));
        fetcher->release();
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }, 3000));
        QCOMPARE(fetcher->downloads, 2);
    }

    // G89: a cancelled transfer can take a while to end (a stalled connection: 30 s). Saving the
    // post again meanwhile downloads it afresh once it has.
    void savingAgainWhileTheCancelledTransferEnds()
    {
        Env env(newDir());
        auto owned = std::make_unique<HeldFetcher>();
        HeldFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/ending.png";
        fetcher->files[url] = png();
        const QString item = svc::addFavorite(*env.backend, post("5154", url))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }));
        const QString id = jobId(env, item);
        QVERIFY(svc::jobAction(*env.backend, id, "cancel").ok);
        QCOMPARE(env.jobState(item), QString("dismissed")); // at once
        QVERIFY(svc::jobAction(*env.backend, id, "cancel").ok); // a double click is no error
        QVERIFY(svc::jobs(*env.backend).data.toObject().value("jobs").toArray().isEmpty());

        const QString album = svc::createAlbum(*env.backend, QJsonObject{{"name", "Keep"}})
                                  .data.toObject().value("id").toString();
        const Result added = svc::addAlbumItem(*env.backend, album, post("5154", url));
        QCOMPARE(added.data.toObject().value("original").toString(), QString("queued"));
        QTest::qWait(100);
        QCOMPARE(fetcher->downloads, 1); // not twice at a time
        const QJsonArray listed = svc::jobs(*env.backend).data.toObject().value("jobs").toArray();
        QCOMPARE(listed.size(), 1);
        QCOMPARE(listed.at(0).toObject().value("state").toString(), QString("queued"));

        fetcher->release();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }, 3000));
        fetcher->release();
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }, 3000));
        QCOMPARE(fetcher->downloads, 2);
    }

    // G89: the same when the cancel comes during the claim, or while the file is verified (it may
    // be stored by then: it is kept and not fetched again).
    void savingAgainRightAfterTheCancel_data()
    {
        QTest::addColumn<bool>("verifying");
        QTest::newRow("claiming") << false;
        QTest::newRow("verifying") << true;
    }
    void savingAgainRightAfterTheCancel()
    {
        QFETCH(bool, verifying);
        Env env(newDir());
        auto *jobs = env.svc<JobService>();
        auto owned = std::make_unique<CancelAfterTransferFetcher>();
        CancelAfterTransferFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/race.png";
        fetcher->files[url] = png();
        const QString item = env.seedItem(url);
        QVERIFY(waitFor([&] { return !jobs->claiming(); }));
        env.enqueue(item, url);
        const QString id = jobId(env, item);
        bool cancelled = false;
        const auto cancelAndSave = [&] {
            if (std::exchange(cancelled, true))
                return;
            jobs->cancel(id, [](const Result &) {});
            env.backend->db().run(
                [item, url](QSqlDatabase &c) { library::restartOriginal(c, item, url); }, jobs,
                [jobs] { jobs->kick(); });
        };
        if (verifying)
            fetcher->afterTransfer = cancelAndSave;
        jobs->kick();
        if (!verifying) {
            QVERIFY(jobs->claiming());
            cancelAndSave();
        }
        QVERIFY(waitFor([&] { return cancelled && env.jobState(item) == "done"; }, 3000));
        QCOMPARE(svc::original(*env.backend, item).data.toObject().value("original").toString(),
                 QString("ready"));
    }

    // G89: a search shows a post whose file is saved by its library item, so the save names no URL.
    // The file downloads from the booru it was saved from now all the same.
    void savingAShownCopyDownloadsThatCopy()
    {
        Env env(newDir());
        const QString gone = "https://img.example/images/aa/bb/gone3.png";
        const QString live = "https://safe.example/images/1/live3.png";
        env.fetcher->files[live] = png();
        const QString item = svc::addFavorite(*env.backend, post("5152", gone))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        env.backend->remoteMedia().rememberPost("safebooru.org:78", QUrl(live));

        QJsonObject shown = post("safebooru.org:78", {});
        shown.remove("fileUrl");
        shown.insert("mediaRef", "i:" + item);
        const QString album = svc::createAlbum(*env.backend, QJsonObject{{"name", "Keep"}})
                                  .data.toObject().value("id").toString();
        QVERIFY(svc::addAlbumItem(*env.backend, album, shown).ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }, 3000));
    }

    // G89: a library item put into an album downloads from where it was last asked for; a stored
    // original is not fetched again.
    void savingALibraryItemRestartsItsOriginal()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/item.png";
        env.fetcher->status[url] = 404;
        const QString item = svc::addFavorite(*env.backend, post("5153", url))
                                 .data.toObject().value("itemId").toString();
        QVERIFY(waitFor([&] { return env.jobState(item) == "failed"; }));
        env.fetcher->status.clear();
        env.fetcher->files[url] = png();
        const auto addToNewAlbum = [&](const QString &name) {
            const QString album = svc::createAlbum(*env.backend, QJsonObject{{"name", name}})
                                      .data.toObject().value("id").toString();
            return svc::addAlbumItem(*env.backend, album, QJsonObject{{"itemId", item}});
        };
        QVERIFY(addToNewAlbum("One").ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }, 3000));
        QCOMPARE(env.fetcher->downloads, 2);

        env.backend->db().runBlocking([](QSqlDatabase &c) {
            QSqlQuery q(c);
            MUST(q.exec("update jobs set state = 'dismissed'"));
        });
        const Result again = addToNewAlbum("Two");
        QCOMPARE(again.data.toObject().value("original").toString(), QString("ready"));
        QCOMPARE(env.jobState(item), QString("dismissed"));
        QCOMPARE(env.fetcher->downloads, 2);
    }

    // G90: a post removed for good while its original downloads leaves no file behind: nothing
    // in the library names it, so nothing could ever delete it.
    void originalOfAPurgedPostIsNotKept()
    {
        Env env(newDir());
        auto owned = std::make_unique<HeldFetcher>();
        HeldFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/purged.png";
        fetcher->files[url] = png();
        const QString item = env.seedItem(url, {}, true);
        const QString other = env.seedItem("https://img.example/images/aa/bb/o.png", {}, true);
        env.enqueue(item, url);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }));

        // A second removal replaces the first one, which ends its undo: the item is purged.
        QVERIFY(svc::removeFavorite(*env.backend, item).ok);
        QVERIFY(svc::removeFavorite(*env.backend, other).ok);
        QCOMPARE(env.jobState(item), QString());
        fetcher->release();
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 0; }));
        const QString originals = env.backend->paths().originals();
        waitFor([&] { return filesBelow(originals).isEmpty(); }, 1000);
        QCOMPARE(filesBelow(originals), QStringList());
    }

    // G90: the file of a purged post stays when another post has the same content.
    void originalOfAPurgedPostStaysForAnotherPost()
    {
        Env env(newDir());
        auto owned = std::make_unique<HeldFetcher>();
        HeldFetcher *fetcher = owned.get();
        env.backend->setFetcher(std::move(owned));
        const QString url = "https://img.example/images/aa/bb/shared.png";
        fetcher->files[url] = png();
        const QString item = env.seedItem(url, {}, true);
        const QString other = env.seedItem("https://img.example/images/aa/bb/o2.png", {}, true);
        const QString twin = env.seedItem("https://img.example/images/aa/bb/twin.png", {}, true);
        env.enqueue(item, url);
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return fetcher->held.size() == 1; }));
        QVERIFY(svc::removeFavorite(*env.backend, item).ok);
        QVERIFY(svc::removeFavorite(*env.backend, other).ok);
        env.storeOriginal(twin, png(), "png");
        fetcher->release();
        QVERIFY(waitFor([&] { return env.svc<JobService>()->activeCount() == 0; }));
        QCOMPARE(filesBelow(env.backend->paths().originals()).size(), 1);
        QCOMPARE(svc::original(*env.backend, twin).data.toObject().value("original").toString(),
                 QString("ready"));
    }

    // G97: offline, or a host that is down: nothing was sent, so no attempt is charged, however
    // long it lasts. The waits grow, so the queue does not spin.
    void unreachableHostIsWaitedOut()
    {
        Env env(newDir());
        env.svc<JobService>()->setBackoffMs(20);
        const QString url = "https://img.example/images/aa/bb/offline.png";
        env.fetcher->files[url] = png();
        constexpr int kMisses = JobService::kMaxAttempts + 1;
        env.fetcher->unreached[url] = kMisses;
        const QString item = env.seedItem(url);
        env.enqueue(item, url);
        QElapsedTimer clock;
        clock.start();
        env.svc<JobService>()->kick();
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }));
        QCOMPARE(env.fetcher->downloads, kMisses + 1);
        QVERIFY(clock.elapsed() >= 20 * ((1 << kMisses) - 1)); // 20, 40, 80, ...
    }

    // G97: a long queue for a host that is down neither spins nor keeps other hosts' originals
    // waiting: one file asks for the host after each wait. All of it downloads once it is back.
    void unreachableHostHoldsUpNoOther()
    {
        constexpr int kDead = 400;
        Env env(newDir());
        env.svc<JobService>()->setBackoffMs(1); // the waits reach 1 s, shorter than a full round
        QVERIFY(svc::pauseJobs(*env.backend).ok);
        QString lastDead;
        for (int i = 0; i < kDead; ++i) {
            const QString url = QString("https://img.example/images/aa/bb/down%1.png").arg(i);
            env.fetcher->files[url] = png();
            env.fetcher->unreached[url] = 1'000'000;
            lastDead = env.seedItem(url);
            env.enqueue(lastDead, url);
        }
        const QString live = "https://safe.example/images/1/up.png";
        env.fetcher->files[live] = encode(gradient(20, 20), "png");
        const QString item = env.seedItem(live);
        env.enqueue(item, live);
        QVERIFY(svc::resumeJobs(*env.backend).ok);
        QVERIFY(waitFor([&] { return env.jobState(item) == "done"; }, 3000));
        QTest::qWait(1500);
        QVERIFY2(env.fetcher->downloads < 30, qPrintable(QString::number(env.fetcher->downloads)));

        env.fetcher->unreached.clear();
        QVERIFY(waitFor([&] { return env.jobState(lastDead) == "done"; }, 120'000));
        env.backend->db().runBlocking([](QSqlDatabase &c) {
            QSqlQuery q(c);
            MUST(q.exec("select count(*) from jobs where state <> 'done'") && q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }

    // G97: while the media host is backing off, the fetcher refuses downloads without sending
    // them. That is no failed download: posts the host was never asked for are fetched once it
    // answers again (search downloads: "A rate limit is waited out, not counted as an attempt").
    void outageDoesNotFailOriginalsNeverAskedFor()
    {
        constexpr int kPosts = 30;
        TestBackend tb;
        bool down = true;
        QSet<QByteArray> refusedByHost;
        const QByteArray bytes = png();
        FakeHttpServer server([&](const FakeRequest &r) {
            FakeResponse out;
            if (down) {
                refusedByHost.insert(r.target);
                out.status = 503;
            } else {
                out.body = bytes;
            }
            return out;
        });
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        QVERIFY(fetcher);
        fetcher->setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        fetcher->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        fetcher->setBackoff(200, 200);
        tb.svc<JobService>()->setBackoffMs(1);

        QVERIFY(svc::pauseJobs(*tb.backend).ok);
        const auto path = [](int i) { return QStringLiteral("/images/aa/bb/%1.png").arg(i); };
        for (int i = 0; i < kPosts; ++i)
            QVERIFY(svc::addFavorite(*tb.backend, post(QString::number(5000 + i),
                                                       "https://img3.gelbooru.com" + path(i))).ok);
        QVERIFY(svc::resumeJobs(*tb.backend).ok);

        const auto pathsIn = [&](const QString &condition) {
            QStringList out;
            tb.backend->db().runBlocking([&](QSqlDatabase &c) {
                QSqlQuery q(c);
                MUST(q.exec("select file_url from jobs where " + condition));
                while (q.next())
                    out << QUrl(q.value(0).toString()).path();
            });
            return out;
        };
        const auto idle = [&] { return pathsIn("state in ('queued', 'leased')").isEmpty(); };
        // The outage lasts six of the fetcher's waits (about a second here, 30 s and more for real).
        QVERIFY(waitFor([&] {
            return fetcher->rateLimit(FetchKind::Media).consecutiveFailures >= 6 || idle();
        }, 20'000));
        down = false;
        QVERIFY(waitFor(idle, 20'000));

        QStringList neverAsked = pathsIn("state = 'failed'");
        neverAsked.removeIf([&](const QString &p) { return refusedByHost.contains(p.toUtf8()); });
        QVERIFY(refusedByHost.size() < kPosts);
        QVERIFY2(neverAsked.isEmpty(),
                 qPrintable(QStringLiteral("%1 of %2 originals failed without a request")
                                .arg(neverAsked.size()).arg(kPosts)));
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
