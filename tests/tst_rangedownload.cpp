// RangeDownload: a video's bytes arrive where the player needs them, and survive a bad network.

#include "backend/media/rangedownload.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
#include "mediatestutil.h"

using namespace panbooru::backend;

namespace
{
const QString kUrl = QStringLiteral("https://img.example/images/aa/bb/clip.mp4");

QByteArray pattern(qsizetype n)
{
    QByteArray out(n, Qt::Uninitialized);
    for (qsizetype i = 0; i < n; ++i)
        out[i] = char(i * 7 + i / 251);
    return out;
}

struct Run {
    bool ended = false;
    FetchResult result;
    qint64 total = -1;
    qint64 have = 0;
    RangeDownload::Callbacks callbacks()
    {
        return {[this](qint64 t) { total = t; }, [this](qint64 h, qint64) { have = h; },
                [this](const FetchResult &r) { result = r; ended = true; }};
    }
};
} // namespace

class TestRangeDownload : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_files = 0;
    QString newPath() { return m_dir.path() + "/" + QString::number(++m_files) + ".part"; }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

private:
    /// The fetcher opens its second media connection ahead with a request for one byte.
    static bool isWarmUp(const FakeRequest &request) { return request.header("range") == "bytes=0-0"; }
    static QList<FakeRequest> withoutWarmUps(QList<FakeRequest> requests)
    {
        requests.removeIf(isWarmUp);
        return requests;
    }

private slots:
    void byteRanges()
    {
        ByteRanges r;
        QCOMPARE(r.firstGap(0, 100), 0);
        r.add(50, 10);
        r.add(10, 10);
        QCOMPARE(r.available(10), 10);
        QCOMPARE(r.available(15), 5);
        QCOMPARE(r.available(20), 0);
        QCOMPARE(r.nextStart(20, 100), 50);
        QCOMPARE(r.nextStart(60, 100), 100);
        r.add(20, 30); // joins both
        QCOMPARE(r.available(10), 50);
        QCOMPARE(r.size(), 50);
        r.add(0, 100);
        QCOMPARE(r.size(), 100);
        QCOMPARE(r.firstGap(30, 100), -1);
        ByteRanges tail;
        tail.add(90, 10);
        QCOMPARE(tail.firstGap(95, 100), 0); // goes round
    }

    void downloadsAWholeFileInSegments()
    {
        mt::FakeFetcher fetcher;
        const QByteArray all = pattern(RangeDownload::kSegment + 12345);
        fetcher.files[kUrl] = all;
        fetcher.rangeBytes = 1024 * 1024;
        Run run;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.start(run.callbacks());
        QTRY_VERIFY(run.ended);
        QVERIFY(run.result.ok());
        QCOMPARE(run.total, all.size());
        QCOMPARE(fetcher.rangeOffsets, (QList<qint64>{0, RangeDownload::kSegment}));
        QVERIFY(read(d.path()) == all);
    }

    // The point of it all: a skip far ahead is fetched at once, not after everything before it.
    void aWaitIsFetchedFirst()
    {
        mt::FakeFetcher fetcher;
        const QByteArray all = pattern(40 * 1024 * 1024);
        fetcher.files[kUrl] = all;
        fetcher.rangeBytes = 16 * 1024; // slow: the whole file would take 2560 ticks
        Run run;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.start(run.callbacks());
        QTRY_VERIFY(run.total > 0);
        auto source = std::make_shared<StreamSource>(d.path(), run.total, "video/mp4");
        d.setSource(source);
        int client = 0;
        const qint64 skip = 30 * 1024 * 1024;
        source->setDemand(&client, skip);
        QTRY_VERIFY_WITH_TIMEOUT(source->available(skip) > 256 * 1024, 2000);
        QVERIFY(run.have < 8 * 1024 * 1024);
        QVERIFY(fetcher.rangeOffsets.contains(skip));
        // The reader follows the bytes: no new request per step.
        const qsizetype requests = fetcher.rangeOffsets.size();
        source->setDemand(&client, skip + source->available(skip));
        QTest::qWait(50);
        QCOMPARE(fetcher.rangeOffsets.size(), requests);

        fetcher.rangeBytes = 4 * 1024 * 1024;
        source->clearDemand(&client);
        QTRY_VERIFY_WITH_TIMEOUT(run.ended, 10000);
        QVERIFY(run.result.ok());
        QVERIFY(read(d.path()) == all);
    }

    // A skip makes the player ask for two places close together, in either order.
    void twoWaitsAtOnePlaceGetOneRequest()
    {
        const qint64 mb = 1024 * 1024;
        for (const bool furtherFirst : {true, false}) {
            mt::FakeFetcher fetcher;
            fetcher.files[kUrl] = pattern(40 * mb);
            fetcher.rangeBytes = 64 * 1024;
            Run run;
            RangeDownload d(&fetcher, QUrl(kUrl), newPath());
            d.start(run.callbacks());
            QTRY_VERIFY(run.total > 0);
            auto source = std::make_shared<StreamSource>(d.path(), run.total, "video/mp4");
            d.setSource(source);
            int keyFrame = 0, further = 0;
            if (furtherFirst) {
                source->setDemand(&further, 31 * mb + 500000);
                QTRY_VERIFY(fetcher.rangeOffsets.contains(31 * mb + 500000)); // asked for, nothing here yet
            }
            source->setDemand(&keyFrame, 30 * mb);
            if (!furtherFirst)
                source->setDemand(&further, 31 * mb + 500000);
            // The reader of the first place follows its bytes; the other one keeps waiting.
            qint64 at = 30 * mb;
            QTRY_VERIFY_WITH_TIMEOUT((source->setDemand(&keyFrame, at += source->available(at)), source->available(31 * mb + 500000) > 0), 5000);
            QCOMPARE(fetcher.rangeOffsets.count(30 * mb), 1);
            QVERIFY(fetcher.rangeOffsets.count(31 * mb + 500000) <= (furtherFirst ? 1 : 0));
            QCOMPARE(fetcher.rangeOffsets.size(), furtherFirst ? 3 : 2);
            QCOMPARE(source->available(30 * mb), at - 30 * mb + source->available(at));
        }
    }

    void manyWaitsStayWithinTheLimitAndTheNewestWins()
    {
        mt::FakeFetcher fetcher;
        fetcher.files[kUrl] = pattern(64 * 1024 * 1024);
        fetcher.rangeBytes = 1024;
        Run run;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.start(run.callbacks());
        QTRY_VERIFY(run.total > 0);
        auto source = std::make_shared<StreamSource>(d.path(), run.total, "video/mp4");
        d.setSource(source);
        int clients[10] = {};
        for (int i = 0; i < 10; ++i)
            source->setDemand(&clients[i], (i + 1) * qint64(5 * 1024 * 1024));
        QTRY_VERIFY(source->available(50 * 1024 * 1024) > 0);
        // The newest waits got the first slots.
        const qint64 mb = 1024 * 1024;
        QCOMPARE(fetcher.rangeOffsets.mid(1, 3), (QList<qint64>{50 * mb, 45 * mb, 40 * mb}));
    }

    void brokenRequestsAreRetriedWithoutLosingBytes()
    {
        mt::FakeFetcher fetcher;
        const QByteArray all = pattern(3 * 1024 * 1024);
        fetcher.files[kUrl] = all;
        fetcher.failRanges = 12; // more than kMaxFailures, but every one brings something
        Run run;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.setTestRetryMs(1);
        d.start(run.callbacks());
        QTRY_VERIFY(run.ended);
        QVERIFY(run.result.ok());
        QCOMPARE(fetcher.rangeOffsets.value(1), qint64(fetcher.rangeBytes)); // carried on
        QVERIFY(read(d.path()) == all);
    }

    void aMissingFileFailsAtOnce()
    {
        mt::FakeFetcher fetcher;
        Run run;
        const QString path = newPath();
        {
            RangeDownload d(&fetcher, QUrl(kUrl), path);
            d.start(run.callbacks());
            QTRY_VERIFY(run.ended);
        }
        QCOMPARE(run.result.status, 404);
        QCOMPARE(fetcher.rangeOffsets.size(), 1);
        QVERIFY(!QFile::exists(path));
    }

    void aServerWithoutRangesStillWorks()
    {
        mt::FakeFetcher fetcher;
        const QByteArray all = pattern(RangeDownload::kSegment * 2);
        fetcher.files[kUrl] = all;
        fetcher.ignoreRanges = true;
        Run run;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.setTestRetryMs(1);
        d.start(run.callbacks());
        QTRY_VERIFY(run.total > 0);
        auto source = std::make_shared<StreamSource>(d.path(), run.total, "video/mp4");
        d.setSource(source);
        int client = 0;
        source->setDemand(&client, all.size() - 100);
        fetcher.rangeBytes = 1024 * 1024;
        QTRY_VERIFY(run.ended);
        QVERIFY(run.result.ok());
        QVERIFY(read(d.path()) == all);
    }

    void pauseStopsTheNetworkAndStartCarriesOn()
    {
        mt::FakeFetcher fetcher;
        const QByteArray all = pattern(2 * 1024 * 1024);
        fetcher.files[kUrl] = all;
        Run first;
        RangeDownload d(&fetcher, QUrl(kUrl), newPath());
        d.start(first.callbacks());
        QTRY_VERIFY(first.have > 0);
        d.pause();
        const qint64 had = first.have;
        QTest::qWait(50);
        QCOMPARE(first.have, had);
        QVERIFY(!first.ended);
        Run second;
        d.start(second.callbacks());
        QTRY_VERIFY(second.ended);
        QCOMPARE(fetcher.rangeOffsets, (QList<qint64>{0, had}));
        QVERIFY(read(d.path()) == all);
    }

    // Through the real fetcher: Range on the wire, a silent server, a dropped connection.
    void overHttp()
    {
        const QByteArray all = pattern(300 * 1024);
        int n = 0;
        FakeHttpServer server([&](const FakeRequest &request) {
            FakeResponse r = serveWithRange(request, all);
            if (isWarmUp(request))
                return r;
            ++n;
            if (n == 1) { // announces more than it sends
                r.declaredLength = r.body.size();
                r.body.truncate(100 * 1024);
            } else if (n == 2) {
                r = {};
                r.closeWithoutAnswer = true;
            }
            return r;
        });
        GelbooruFetcher fetcher;
        fetcher.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        Run run;
        RangeDownload d(&fetcher, QUrl("https://img3.gelbooru.com/images/0a/1b/x.mp4"), newPath());
        d.setTestRetryMs(1);
        d.start(run.callbacks());
        QTRY_VERIFY_WITH_TIMEOUT(run.ended, 10000);
        QVERIFY2(run.result.ok(), qPrintable(run.result.errorCode));
        QVERIFY(read(d.path()) == all);
        const QList<FakeRequest> requests = withoutWarmUps(server.requests());
        QCOMPARE(requests.first().header("range"), "bytes=0-" + QByteArray::number(RangeDownload::kSegment - 1));
        QCOMPARE(requests.last().header("range"), QByteArray("bytes=102400-307199"));
    }

    // G43: one range answered with the whole file (a CDN edge that missed its cache) by a server
    // that honours ranges otherwise: the video still arrives.
    void oneAnswerWithoutARangeDoesNotEndTheDownload()
    {
        const QByteArray all = pattern(RangeDownload::kSegment + 1024 * 1024);
        const QByteArray second = "bytes=" + QByteArray::number(RangeDownload::kSegment) + "-";
        bool missed = false;
        FakeHttpServer server([&](const FakeRequest &request) {
            if (!missed && request.header("range").startsWith(second)) {
                missed = true;
                FakeResponse whole;
                whole.headers = {{"Content-Type", "video/mp4"}};
                whole.body = all;
                return whole;
            }
            return serveWithRange(request, all);
        });
        GelbooruFetcher fetcher;
        fetcher.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        Run run;
        RangeDownload d(&fetcher, QUrl("https://img3.gelbooru.com/images/0a/1b/x.mp4"), newPath());
        d.setTestRetryMs(1);
        d.start(run.callbacks());
        QTRY_VERIFY_WITH_TIMEOUT(missed, 10000);
        QElapsedTimer waited;
        waited.start();
        const auto fromStart = [&] {
            qsizetype n = 0;
            for (const FakeRequest &r : withoutWarmUps(server.requests()))
                n += r.header("range").startsWith("bytes=0-") ? 1 : 0;
            return n;
        };
        // Starting over once or twice is fine; again and again is not.
        while (!run.ended && fromStart() < 6 && waited.elapsed() < 20000)
            QTest::qWait(5);
        QVERIFY2(run.ended, qPrintable(QStringLiteral("asked for the start %1 times, has %2 of %3 bytes")
                                           .arg(fromStart()).arg(run.have).arg(all.size())));
        QVERIFY2(run.result.ok(), qPrintable(run.result.errorCode));
        QVERIFY(read(d.path()) == all);
    }

    void silentAndAbortedRequestsEnd()
    {
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        GelbooruFetcher fetcher;
        fetcher.setTestHostOverride("img3.gelbooru.com", QUrl(server.baseUrl()));
        const QUrl url("https://img3.gelbooru.com/images/0a/1b/x.mp4");
        QObject context;
        QString silent, aborted;
        fetcher.fetchRange(url, FetchKind::Media, 0, 10, 200, &context, [](const auto &) {},
                           [&](const FetchResult &r) { silent = r.errorCode; });
        const auto abort = fetcher.fetchRange(url, FetchKind::Media, 0, 10, 60000, &context, [](const auto &) {},
                                              [&](const FetchResult &r) { aborted = r.errorCode; });
        QTRY_COMPARE(withoutWarmUps(server.requests()).size(), 2);
        abort();
        QTRY_COMPARE(aborted, QString("ABORTED"));
        QTRY_COMPARE(silent, QString("TIMEOUT"));
    }
};

QTEST_GUILESS_MAIN(TestRangeDownload)
#include "tst_rangedownload.moc"
