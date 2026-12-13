#include "mediatestutil.h"
#include "svccall.h"

#include <QSignalSpy>

using namespace mt;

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
};

QTEST_MAIN(TstJobs)
#include "tst_jobs.moc"
