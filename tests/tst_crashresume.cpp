// Process death in the middle of both durable queues: a collection import with a page request in
// flight and original downloads half written. The test re-runs its own binary as a child process
// (PANBOORU_CRASH_CHILD=<dir>); the child opens a Backend on <dir>, lets both queues get going and
// then ends with _exit(), so no service is stopped, no destructor runs and nothing is flushed
// beyond what SQLite already committed. The parent reopens the same data directory and checks
// that every page is applied once and every download job finishes exactly once.

#include "backend/jobs/collectionimportservice.h"
#include "backend/jobs/jobservice.h"
#include "backend/net/safefetcher.h"
#include "backendtestutil.h"
#include "jobsfakes.h"
#include "svccall.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QtTest>
#include <unistd.h>

using namespace panbooru::backend;
using namespace jobstest;

namespace
{
constexpr int kPosts = 45; // pages 0 and 1 (20 each) and page 2 (5)

/// Answers Gelbooru searches from `postsPage` and downloads with a small PNG unique to the URL.
/// In the child, page 2 and every download hang (a download writes half its bytes first).
class QueueFetcher : public SafeFetcher
{
public:
    bool crashing = false;
    QList<int> pids;
    QHash<QString, int> downloads;

    static QByteArray pngFor(const QString &url)
    {
        const uint seed = qHash(url);
        QImage image(4, 4, QImage::Format_RGB32);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                image.setPixel(x, y, qRgb(int(seed >> (x * 4)) & 0xff, int(seed >> (y * 4)) & 0xff, x * y));
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return bytes;
    }

    void fetch(const QUrl &url, FetchKind, QObject *context, Done done, qint64) override
    {
        const QUrlQuery query(url);
        if (query.queryItemValue("s") != QLatin1String("post"))
            return;
        const int pid = query.queryItemValue("pid").toInt();
        pids.append(pid);
        if (crashing && pid >= 2)
            return; // the process dies while this request is in flight
        QTimer::singleShot(0, context, [done = std::move(done), pid] {
            FetchResult r;
            r.status = 200;
            r.body = postsPage(pid, kPosts);
            done(r);
        });
    }

    void download(const QUrl &url, FetchKind, const QString &destFile, QObject *context, Progress progress,
                  Done done, std::function<bool()>) override
    {
        const QString key = url.toString();
        ++downloads[key];
        const QByteArray bytes = pngFor(key);
        QFile f(destFile);
        if (!f.open(QIODevice::WriteOnly))
            qFatal("cannot write %s", qPrintable(destFile));
        if (crashing) {
            f.write(bytes.left(bytes.size() / 2));
            f.close();
            progress(bytes.size() / 2, bytes.size());
            return; // never finishes
        }
        f.write(bytes);
        f.close();
        QTimer::singleShot(0, context, [=] {
            progress(bytes.size(), bytes.size());
            FetchResult r;
            r.status = 200;
            done(r);
        });
    }
};

QueueFetcher *install(Backend &b, bool crashing)
{
    auto fake = std::make_unique<QueueFetcher>();
    fake->crashing = crashing;
    QueueFetcher *raw = fake.get();
    b.setFetcher(std::move(fake));
    return raw;
}

DataPaths pathsIn(const QString &dir)
{
    return {dir + "/data", dir + "/cache"};
}

template <class F> bool spinUntil(F cond, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

/// Child: start an import and the downloads it enqueues, then die without stopping anything.
int runChild(const QString &dir)
{
    auto *backend = new Backend(pathsIn(dir)); // never deleted: process death
    QString err;
    if (!backend->open(&err))
        qFatal("open failed: %s", qPrintable(err));
    QueueFetcher *fake = install(*backend, true);
    const Result created = svc::createImport(*backend, QJsonObject{{"destination", "favorite"},
                                                                   {"source", "gelbooru"},
                                                                   {"query", "cat"}});
    if (!created.ok)
        qFatal("create failed: %s", qPrintable(created.message));
    const bool reached = spinUntil(
        [&] {
            return fake->pids == QList<int>{0, 1, 2} &&
                   scalar(*backend, "select page_cursor from collection_imports").toInt() == 2 &&
                   scalar(*backend, "select count(*) from jobs where state = 'leased'").toInt() ==
                       JobService::kConcurrency &&
                   backend->service<JobService>()->activeCount() == JobService::kConcurrency &&
                   !QDir(backend->paths().tmp()).entryList({"original-*.part"}, QDir::Files).isEmpty();
        },
        10000);
    fflush(stdout);
    fflush(stderr);
    _exit(reached ? 0 : 3);
}
} // namespace

class TstCrashResume : public QObject
{
    Q_OBJECT

private slots:
    void bothQueuesFinishExactlyOnceAfterProcessDeath()
    {
        QTemporaryDir dir;
        QProcess child;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PANBOORU_CRASH_CHILD", dir.path());
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start(QCoreApplication::applicationFilePath(), {});
        QVERIFY(child.waitForFinished(30000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0); // 3: the child never reached the crash point

        Backend backend(pathsIn(dir.path()));
        QString err;
        QVERIFY2(backend.open(&err), qPrintable(err));
        QueueFetcher *fake = install(backend, false);
        // Startup recovery takes back both leases (the queues may claim again at once, so the
        // outcome below is what shows it).

        QTRY_COMPARE_WITH_TIMEOUT(scalar(backend, "select state from collection_imports").toString(),
                                  QString("succeeded"), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(scalar(backend, "select count(*) from jobs where state = 'done'").toInt(),
                                  kPosts, 15000);

        // The import: pages 0 and 1 were committed before the crash and are not read again.
        QCOMPARE(fake->pids, QList<int>{2});
        QCOMPARE(scalar(backend, "select added_count from collection_imports").toInt(), kPosts);
        QCOMPARE(scalar(backend, "select count(*) from favorites").toInt(), kPosts);
        QCOMPARE(scalar(backend, "select count(*) from saved_items").toInt(), kPosts);
        QCOMPARE(scalar(backend, "select count(*) from jobs").toInt(), kPosts);

        // The downloads: each job ran once to completion here, including the ones the crash
        // interrupted, and each left exactly one stored original.
        QCOMPARE(fake->downloads.size(), kPosts);
        for (auto it = fake->downloads.cbegin(); it != fake->downloads.cend(); ++it)
            QVERIFY2(it.value() == 1, qPrintable(it.key() + " downloaded " + QString::number(it.value()) + "x"));
        QCOMPARE(scalar(backend, "select count(*) from media_objects").toInt(), kPosts);
        QCOMPARE(scalar(backend, "select count(*) from saved_items where media_id is null").toInt(), 0);
        QCOMPARE(scalar(backend, "select sum(attempts) from jobs").toInt() <= 2 * kPosts, true);
        QVERIFY(QDir(backend.paths().tmp()).entryList({"original-*"}, QDir::Files).isEmpty());

        const Result list = svc::jobs(backend);
        QVERIFY(list.ok);
        QCOMPARE(list.data.toObject().value("jobs").toArray().size(), 0);
        QCOMPARE(list.data.toObject().value("imports").toArray().size(), 0);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("PANBOORU_CRASH_CHILD"))
        return runChild(qEnvironmentVariable("PANBOORU_CRASH_CHILD"));
    TstCrashResume test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_crashresume.moc"
