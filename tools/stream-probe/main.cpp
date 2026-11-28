// Plays a video through StreamProxy with QMediaPlayer, seeks, and prints what happened.
#include "net/apiclient.h"
#include "net/cookiejar.h"
#include "backend/log.h"
#include "net/streamproxy.h"

#include <QAudioOutput>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QMediaPlayer>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoSink>
#include <cstdio>

using namespace panbooru::net;

namespace {

ApiResult call(ApiClient &client, const QByteArray &method, const QString &path, const QJsonValue &body = QJsonValue::Undefined)
{
    ApiResult out;
    bool done = false;
    ApiClient::Options options;
    options.quietUnauthorized = true;
    client.request(method, path, body, nullptr, [&](const ApiResult &r) { out = r; done = true; }, options);
    QElapsedTimer t;
    t.start();
    while (!done && t.elapsed() < 30000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return out;
}

bool waitFor(const std::function<bool()> &cond, int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return cond();
}

} // namespace

int main(int argc, char *argv[])
{
    qputenv("QT_LOGGING_RULES", "panbooru.api.debug=true");
    installRedactingMessageHandler();
    QGuiApplication app(argc, argv);
    const QString server = qEnvironmentVariable("PANBOORU_TEST_SERVER", "http://127.0.0.1:3917");
    const QString password = qEnvironmentVariable("PANBOORU_TEST_PASSWORD");
    if (password.isEmpty()) {
        std::fprintf(stderr, "set PANBOORU_TEST_PASSWORD\n");
        return 2;
    }
    ApiClient client;
    client.setServerUrl(server);
    if (!call(client, "POST", "/api/auth/login", QJsonObject{{"password", password}}).ok) {
        std::fprintf(stderr, "login failed\n");
        return 2;
    }
    QString path = qEnvironmentVariable("PROBE_PATH");
    if (path.isEmpty()) {
        const ApiResult search = call(client, "POST", "/api/source/gelbooru/search",
                                      QJsonObject{{"query", "video rating:general"}, {"page", 0}});
        for (const QJsonValue &v : search.data.toObject().value("posts").toArray())
            if (v.toObject().value("kind").toString() == "video") {
                path = "/api/media/" + v.toObject().value("mediaRef").toString();
                break;
            }
    }
    if (path.isEmpty()) {
        std::fprintf(stderr, "no video found\n");
        return 2;
    }

    StreamProxy proxy(&client);
    const QUrl url = proxy.urlFor(path);
    std::fprintf(stderr, "proxy url: http://127.0.0.1:%d/<token>/...\n", int(url.port()));

    QMediaPlayer player;
    QAudioOutput audio;
    audio.setMuted(true);
    player.setAudioOutput(&audio);
    QVideoSink sink;
    player.setVideoSink(&sink);
    int frames = 0;
    QObject::connect(&sink, &QVideoSink::videoFrameChanged, [&](const QVideoFrame &f) { frames += f.isValid() ? 1 : 0; });
    QObject::connect(&player, &QMediaPlayer::errorOccurred, [](QMediaPlayer::Error e, const QString &s) {
        std::fprintf(stderr, "player error %d: %s\n", int(e), qPrintable(redact(s)));
    });
    QObject::connect(&player, &QMediaPlayer::mediaStatusChanged, [](QMediaPlayer::MediaStatus st) {
        std::fprintf(stderr, "mediaStatus %d\n", int(st));
    });
    QObject::connect(&player, &QMediaPlayer::playbackStateChanged, [](QMediaPlayer::PlaybackState st) {
        std::fprintf(stderr, "playbackState %d\n", int(st));
    });
    const QString local = qEnvironmentVariable("PROBE_LOCAL_FILE");
    player.setSource(local.isEmpty() ? url : QUrl::fromLocalFile(local));

    int failures = 0;
    auto check = [&](bool ok, const char *what) {
        std::fprintf(stderr, "%s %s\n", ok ? "PASS" : "FAIL", what);
        failures += ok ? 0 : 1;
    };

    check(waitFor([&] { return player.mediaStatus() == QMediaPlayer::LoadedMedia || player.mediaStatus() == QMediaPlayer::BufferedMedia; }, 20000),
          "media loaded");
    const qint64 duration = player.duration();
    std::fprintf(stderr, "duration %lld ms\n", (long long)duration);
    check(duration > 0, "duration known");
    player.play();
    check(waitFor([&] { return frames >= 5; }, 15000), "frames decode from start");
    const qint64 p0 = player.position();
    check(waitFor([&] { return player.position() > p0 + 200 || player.mediaStatus() == QMediaPlayer::EndOfMedia; }, 10000), "position advances");

    for (double fraction : {0.6, 0.2, 0.9}) {
        const qint64 target = qint64(duration * fraction);
        frames = 0;
        player.setPosition(target);
        check(waitFor([&] { return qAbs(player.position() - target) < 1500 || player.mediaStatus() == QMediaPlayer::EndOfMedia; }, 10000),
              qPrintable(QStringLiteral("seek to %1%").arg(int(fraction * 100))));
        check(waitFor([&] { return frames >= 3 || player.mediaStatus() == QMediaPlayer::EndOfMedia; }, 10000), "frames after seek");
    }
    player.stop();
    QTimer::singleShot(300, &app, &QCoreApplication::quit);
    app.exec();
    std::fprintf(stderr, "%s (%d failures)\n", failures ? "PROBE FAILED" : "PROBE OK", failures);
    return failures ? 1 : 0;
}
