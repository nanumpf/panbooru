// Video playback with the platform's real player: VideoPlayback on its own, and VideoSurface over
// the whole chain (ApiBridge, DerivativeService, RangeDownload, MediaStreamServer). On macOS this
// needs the cocoa platform (tests/CMakeLists.txt): offscreen never runs the main dispatch queue,
// through which AVFoundation reports. No window is shown.

#include "apibridge.h"
#include "appcontext.h"
#include "backend/media/derivativeservice.h"
#include "mediatestutil.h"
#include "videoplayback.h"

#include <QMediaFormat>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QVideoFrame>
#include <QVideoSink>
#include <QtEndian>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using panbooru::app::VideoPlayback;
using namespace panbooru::backend;

namespace
{
/// 12 s, 160x90, H.264 and AAC, the index (moov) behind the media data.
const QString kClip = QStringLiteral(VECTORS_DIR "/../fixtures/video/clip.mp4");

QByteArray clipBytes()
{
    QFile f(kClip);
    MUST(f.open(QIODevice::ReadOnly));
    return f.readAll();
}

/// The clip with `padding` bytes between the media data and the index: a big video whose index
/// a straight download reaches last.
QByteArray paddedClip(quint32 padding)
{
    QByteArray all = clipBytes();
    qsizetype at = 0;
    while (at + 8 <= all.size() && all.mid(at + 4, 4) != "moov")
        at += qFromBigEndian<quint32>(all.constData() + at);
    MUST(at + 8 < all.size());
    QByteArray box(padding, '\0');
    qToBigEndian<quint32>(padding, box.data());
    box.replace(4, 4, "free");
    all.insert(at, box);
    return all;
}

class Output : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVideoSink *videoSink READ videoSink CONSTANT)
public:
    QVideoSink *videoSink() { return &m_sink; }

private:
    QVideoSink m_sink;
};
} // namespace

class TestVideoPlayback : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

private slots:
    void initTestCase()
    {
        QMediaPlayer probe;
        if (!probe.isAvailable() || QMediaFormat().supportedVideoCodecs(QMediaFormat::Decode).isEmpty())
            QSKIP("No video playback on this machine");
    }

    void playsSeeksAndPauses()
    {
        VideoPlayback p;
        p.setMuted(true);
        p.load(QUrl::fromLocalFile(kClip), 0, true);
        QVERIFY(p.playing());
        QTRY_VERIFY(p.ready());
        QTRY_VERIFY(p.duration() > 11000);
        QTRY_VERIFY(p.position() > 200);
        p.seek(8000);
        QCOMPARE(p.position(), 8000);
        QTRY_VERIFY(p.position() > 8200);
        QVERIFY(p.position() < 11000);
        p.pause();
        const qint64 at = p.position();
        QTest::qWait(300);
        QVERIFY(qAbs(p.position() - at) < 50);
        p.seek(99999999);
        QCOMPARE(p.position(), p.duration());
        p.unload();
        QVERIFY(!p.ready());
        QCOMPARE(p.position(), 0);
        QCOMPARE(p.duration(), 0);
    }

    void startsPausedWhereItWasLeft()
    {
        Output output;
        VideoPlayback p;
        p.setMuted(true);
        p.setVideoOutput(&output);
        p.load(QUrl::fromLocalFile(kClip), 5000, false);
        QTRY_VERIFY(p.ready());
        QTRY_VERIFY(p.hasFrame()); // the picture it stands on, not a black one
        QTest::qWait(300);
        QVERIFY(qAbs(p.position() - 5000) < 50);
        p.play();
        QTRY_VERIFY(p.position() > 5200);
    }

    // Until a skip has landed, the player would carry on with the picture and sound of the place
    // left: it is held until the picture of the new place is there.
    void nothingOfThePlaceLeftPlaysWhileASkipLoads()
    {
        Output output;
        VideoPlayback p;
        p.setMuted(true);
        p.setVideoOutput(&output);
        qint64 frameAt = -1;
        connect(output.videoSink(), &QVideoSink::videoFrameChanged, this, [&](const QVideoFrame &frame) {
            if (frame.isValid())
                frameAt = frame.startTime() / 1000;
        });
        p.load(QUrl::fromLocalFile(kClip), 0, true);
        QTRY_VERIFY(p.position() > 300);
        p.seek(8000);
        QVERIFY(p.playing()); // as far as the user is concerned
        QCOMPARE(p.testPlayer()->playbackState(), QMediaPlayer::PausedState);
        QTRY_COMPARE(p.testPlayer()->playbackState(), QMediaPlayer::PlayingState);
        QVERIFY2(qAbs(frameAt - 8000) < 2000, qPrintable(QString::number(frameAt)));
        QTRY_VERIFY(p.position() > 8200);

        // Pausing in the meantime is not undone when the picture arrives.
        p.seek(2000);
        p.pause();
        QTRY_VERIFY(qAbs(frameAt - 2000) < 2000);
        QTest::qWait(300);
        QCOMPARE(p.testPlayer()->playbackState(), QMediaPlayer::PausedState);
        QVERIFY(qAbs(p.position() - 2000) < 50);
    }

    // G37: a skip repeated to the same place before its picture is there (J twice near the start,
    // a scrub that goes back a pixel) still plays on from there.
    void aRepeatedSkipToOnePlacePlaysOn()
    {
        Output output;
        VideoPlayback p;
        p.setMuted(true);
        p.setVideoOutput(&output);
        p.load(QUrl::fromLocalFile(kClip), 0, true);
        QTRY_VERIFY(p.position() > 300);
        p.seek(0); // once is fine
        QTRY_VERIFY(p.position() > 300);
        for (int i = 0; i < 10; ++i) { // the picture has to come within kSeekIntervalMs
            p.seek(0);
            p.seek(0);
            QVERIFY(p.playing());
            QVERIFY2(QTest::qWaitFor([&] { return p.position() > 300; }, 5000),
                     qPrintable(QStringLiteral("repeat %1: at %2 ms after 5 s, player %3, stalled %4")
                                    .arg(i).arg(p.position())
                                    .arg(p.testPlayer()->playbackState() == QMediaPlayer::PausedState
                                             ? "paused" : "playing")
                                    .arg(p.stalled())));
        }
    }

    // The player sends no picture for a skip to where it already stands, so nothing may wait for one.
    void aSkipToWhereItStandsPlaysOn_data()
    {
        QTest::addColumn<qint64>("at");
        QTest::addColumn<bool>("fromPause"); // else the second of two skips
        for (const qint64 at : {0, 5000}) {
            QTest::addRow("second skip to %lld", at) << at << false;
            QTest::addRow("started at %lld", at) << at << true;
        }
    }
    void aSkipToWhereItStandsPlaysOn()
    {
        QFETCH(qint64, at);
        QFETCH(bool, fromPause);
        Output output;
        VideoPlayback p;
        p.setMuted(true);
        p.setVideoOutput(&output);
        for (const int wait : {0, 60, 120, 180, 240, 300}) {
            p.load(QUrl::fromLocalFile(kClip), fromPause ? at : 0, !fromPause);
            if (fromPause) {
                QTRY_VERIFY(p.ready() && p.hasFrame());
                p.play();
            } else {
                QTRY_VERIFY(p.position() > 300);
                p.seek(at);
            }
            QTest::qWait(wait);
            p.seek(at);
            QVERIFY2(QTest::qWaitFor([&] { return p.position() > at + 300; }, 5000),
                     qPrintable(QStringLiteral("after %1 ms: at %2 ms, stalled %3")
                                    .arg(wait).arg(p.position()).arg(p.stalled())));
        }
    }

    void scrubbingEndsWhereItStopped()
    {
        VideoPlayback p;
        p.setMuted(true);
        p.load(QUrl::fromLocalFile(kClip), 0, true);
        QTRY_VERIFY(p.ready());
        for (int i = 0; i < 100; ++i) {
            p.seek(100 * i);
            QCOMPARE(p.position(), 100 * i);
            QTest::qWait(5);
            // The player lagging behind does not pull it back. On a slow machine the seek may have
            // landed by now: it plays on from there, or from the key frame before (one per second in
            // this clip), where the macOS player lands.
            QVERIFY2(p.position() >= 1000 * (i / 10) - 10, // rounded
                     qPrintable(QStringLiteral("%1 after %2").arg(p.position()).arg(100 * i)));
        }
        QTRY_VERIFY(p.position() > 10000);
    }

    // Qt's macOS backend aborts the app when a player is reused or deleted at the wrong moment of
    // loading (crash reports of 13 and 16 Dec 2026). Leaves at every moment of it.
    void leavingWhileItLoads()
    {
        Output output;
        VideoPlayback p;
        p.setMuted(true);
        p.setVideoOutput(&output);
        for (int wait = 0; wait < 160; wait += 4) {
            p.load(QUrl::fromLocalFile(kClip), 0, true);
            QTest::qWait(wait);
        }
        QTRY_VERIFY(p.position() > 300);
        QTRY_VERIFY(p.hasFrame());
        {
            VideoPlayback gone;
            gone.load(QUrl::fromLocalFile(kClip), 0, true);
            QTest::qWait(20);
        }
        QTest::qWait(VideoPlayback::kRetireMs + 500); // the retired ones are deleted
        QVERIFY(p.playing());
    }

    void recoversAndGivesUp()
    {
        const QString path = m_dir.path() + "/late.mp4";
        VideoPlayback p;
        p.setMuted(true);
        p.setTestTimings(VideoPlayback::kRestartMs, 200);
        p.load(QUrl::fromLocalFile(path), 3000, true); // not there yet
        QTest::qWait(50);
        QVERIFY(QFile::copy(kClip, path));
        QTRY_VERIFY(p.position() > 3200);
        QVERIFY(!p.failed());

        p.load(QUrl::fromLocalFile(m_dir.path() + "/never.mp4"), 0, true);
        QTRY_VERIFY(p.failed());
        QVERIFY(!p.playing());
        p.load(QUrl::fromLocalFile(kClip), 0, true);
        QVERIFY(!p.failed());
        QTRY_VERIFY(p.position() > 0);
    }

    // The viewer's surface over a slow network: a 40 MB video whose index comes last starts
    // without waiting for the rest, leaving it stops the download, and coming back works.
    void surfacePlaysABigRemoteVideo()
    {
        mt::Env env(m_dir.path() + "/surface");
        const QString url = "https://img.example/images/aa/bb/big.mp4";
        const QString other = "https://img.example/images/aa/bb/other.mp4";
        env.fetcher->files[url] = paddedClip(40 * 1024 * 1024);
        env.fetcher->files[other] = clipBytes();
        env.fetcher->rangeBytes = 32 * 1024;
        env.fetcher->rangeTickMs = 10; // 3 MB/s
        const QString base = "/api/media/" + env.backend->remoteMedia().remember(QUrl(url));
        const QString otherBase = "/api/media/" + env.backend->remoteMedia().remember(QUrl(other));

        ApiBridge bridge(env.backend.get());
        panbooru::app::AppContext context(env.backend.get(), &bridge);
        QQmlEngine engine;
        panbooru::app::AppContext::attach(&engine, &context);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import Panbooru
VideoSurface { width: 320; height: 180; post: ({ id: "a" }); mediaBase: ""; volume: 0 })",
                          QUrl("inline:surface.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *player = root->property("player").value<VideoPlayback *>();
        QVERIFY(player);
        player->setMuted(true);

        root->setProperty("mediaBase", base);
        QVERIFY(root->property("waiting").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(player->position() > 300, 4000);
        QVERIFY(!root->property("waiting").toBool());
        QTRY_VERIFY(player->hasFrame());
        QVERIFY(!root->property("resolved").toBool()); // still downloading

        root->setProperty("mediaBase", otherBase);
        QTRY_VERIFY(player->position() > 300);
        const qsizetype requests = env.fetcher->rangeOffsets.size();
        QTRY_VERIFY(root->property("resolved").toBool());
        QTest::qWait(3500); // the big one would have asked for its next part by now
        QCOMPARE(env.fetcher->rangeOffsets.size(), requests);

        env.fetcher->rangeBytes = 1024 * 1024;
        root->setProperty("mediaBase", base);
        QTRY_VERIFY(player->position() > 300);
        QVERIFY(!env.fetcher->rangeOffsets.mid(requests).contains(0)); // carried on
        QTRY_VERIFY(root->property("resolved").toBool());
        QVERIFY(!root->property("failed").toBool());

        // Not there upstream: the failure shows, and a retry helps once it is back.
        const QString lost = "https://img.example/images/aa/bb/lost.mp4";
        root->setProperty("mediaBase", "/api/media/" + env.backend->remoteMedia().remember(QUrl(lost)));
        QTRY_VERIFY(root->property("failed").toBool());
        env.fetcher->files[lost] = clipBytes();
        QMetaObject::invokeMethod(root.get(), "retry");
        QTRY_VERIFY(player->position() > 300);
        QVERIFY(!root->property("failed").toBool());
    }
};

QTEST_MAIN(TestVideoPlayback)
#include "tst_videoplayback.moc"
