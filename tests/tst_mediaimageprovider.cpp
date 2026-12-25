#include "mediatestutil.h"

#include "mediaimageprovider.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickImageResponse>
#include <QQuickTextureFactory>

using namespace mt;

namespace
{
/// Keeps the cancel flag of the last download it was asked for.
class CancelWatchingFetcher : public FakeFetcher
{
public:
    std::function<bool()> cancelled;
    void download(const QUrl &url, FetchKind kind, const QString &destFile, QObject *context,
                  Progress progress, Done done, std::function<bool()> shouldCancel = {}) override
    {
        cancelled = shouldCancel;
        FakeFetcher::download(url, kind, destFile, context, std::move(progress), std::move(done),
                              std::move(shouldCancel));
    }
};
} // namespace

/// The `image://api` provider behind every gallery tile.
class TstMediaImageProvider : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString newDir() { return m_dir.path() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces); }

    struct Outcome {
        bool finished = false;
        QString error;
        QImage image;
    };

    /// Requests `id` and collects the answer; the response is deleted when it finishes.
    static std::shared_ptr<Outcome> request(MediaImageProvider &provider, const QString &id,
                                            QQuickImageResponse **out = nullptr)
    {
        auto outcome = std::make_shared<Outcome>();
        QQuickImageResponse *response = provider.requestImageResponse(id, QSize(64, 64));
        QObject::connect(response, &QQuickImageResponse::finished, response, [response, outcome] {
            outcome->finished = true;
            outcome->error = response->errorString();
            if (outcome->error.isEmpty()) {
                std::unique_ptr<QQuickTextureFactory> factory(response->textureFactory());
                outcome->image = factory ? factory->image() : QImage();
            }
            response->deleteLater();
        });
        if (out)
            *out = response;
        return outcome;
    }

    static void addThumb(Env &env, const QString &url)
    {
        env.fetcher->files[url] = encode(gradient(40, 20), "jpg");
    }

private slots:
    void init() { MediaImageProvider::clearCache(); }

    // A burst of tiles that runs into the fetcher's backoff waits it out (several backoffs in a
    // row, each longer than the old fixed one-second retry) and then shows the thumbnail.
    void rateLimitedThumbnailWaitsItOut()
    {
        Env env(newDir());
        const QString url = "https://img.example/thumbnails/aa/bb/thumbnail_a.jpg";
        addThumb(env, url);
        env.fetcher->rateLimited[url] = 3;
        env.fetcher->retryAfterMs = 1200;
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        MediaImageProvider provider(env.backend.get());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("media request failed: thumb RATE_LIMITED"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("media request failed: thumb RATE_LIMITED"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("media request failed: thumb RATE_LIMITED"));
        const auto outcome = request(provider, "media/" + ref + "?recipe=thumb");
        QTRY_VERIFY_WITH_TIMEOUT(outcome->finished, 10000);
        QVERIFY2(outcome->error.isEmpty(), qPrintable(outcome->error));
        QVERIFY(!outcome->image.isNull());
        QCOMPARE(env.fetcher->fetches, 4);
    }

    // A tile that scrolls away while waiting is cancelled and asks for nothing more.
    void cancelledWhileWaitingStops()
    {
        Env env(newDir());
        const QString url = "https://img.example/thumbnails/aa/bb/thumbnail_b.jpg";
        addThumb(env, url);
        env.fetcher->rateLimited[url] = 1;
        env.fetcher->retryAfterMs = 800;
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        MediaImageProvider provider(env.backend.get());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("media request failed: thumb RATE_LIMITED"));
        QQuickImageResponse *response = nullptr;
        const auto outcome = request(provider, "media/" + ref + "?recipe=thumb", &response);
        QTRY_COMPARE(env.fetcher->fetches, 1);
        response->cancel();
        QTRY_VERIFY(outcome->finished);
        QCOMPARE(outcome->error, QString("cancelled"));
        QTest::qWait(1200);
        QCOMPARE(env.fetcher->fetches, 1);
    }

    // Other failures keep the old policy: one retry after a second, then the error.
    void otherFailuresRetryOnce()
    {
        Env env(newDir());
        const QString url = "https://img.example/thumbnails/aa/bb/thumbnail_missing.jpg";
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        MediaImageProvider provider(env.backend.get());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("media request failed: thumb NOT_FOUND HTTP 404"));
        const auto outcome = request(provider, "media/" + ref + "?recipe=thumb");
        QTRY_VERIFY(outcome->finished);
        QVERIFY(outcome->error.startsWith("NOT_FOUND"));
        QCOMPARE(env.fetcher->fetches, 1); // not retryable
    }

    // G36b: a cancel still queued when the backend goes (at quit, right after a tile left) must not
    // use the backend.
    void cancelQueuedAtQuitLeavesTheBackendAlone()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/quit.jpg";
        addThumb(env, url);
        env.fetcher->stall.insert(url);
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));
        MediaImageProvider provider(env.backend.get());
        QQuickImageResponse *response = nullptr;
        const auto outcome = request(provider, "media/" + ref, &response);
        QTRY_COMPARE(env.fetcher->downloads, 1);
        response->cancel();
        QVERIFY(!outcome->finished);
        env.backend.reset();
        QTRY_VERIFY(outcome->finished);
        QCOMPARE(outcome->error, QString("cancelled"));
    }

    // G100: the kept cover preview of a post that may be gone, for the album's cover. A safe
    // workspace gets none, since nothing tells its rating.
    void keptCoverPreview()
    {
        Env env(newDir());
        const QString previews = env.backend->paths().coverPreviews();
        QVERIFY(QDir().mkpath(previews));
        QVERIFY(gradient(40, 20).save(previews + "/k1.png"));
        QVERIFY(gradient(40, 20).save(env.backend->paths().root + "/secret.png"));
        MediaImageProvider provider(env.backend.get());
        const auto shown = request(provider, "library/cover-previews/k1?recipe=thumb");
        QTRY_VERIFY(shown->finished);
        QVERIFY2(shown->error.isEmpty(), qPrintable(shown->error));
        QCOMPARE(shown->image.size(), QSize(40, 20));
        for (const char *id : {"library/cover-previews/none", "library/cover-previews/..%2Fsecret"}) {
            const auto refused = request(provider, id);
            QTRY_VERIFY(refused->finished);
            QVERIFY(!refused->error.isEmpty());
        }
        env.backend->setSafeMode(true);
        MediaImageProvider::clearCache();
        const auto hidden = request(provider, "library/cover-previews/k1?recipe=thumb");
        QTRY_VERIFY(hidden->finished);
        QVERIFY(!hidden->error.isEmpty());
    }

    // G36: Qt cancels an image request from its own reader thread. DerivativeService belongs to
    // the GUI thread and has no lock: a tile that leaves the view must not change it from there,
    // only once the GUI thread gets to it.
    void cancelledTileLeavesTheServiceToTheGuiThread()
    {
        Env env(newDir());
        const QString url = "https://img.example/images/aa/bb/cancelled.png";
        auto own = std::make_unique<CancelWatchingFetcher>();
        CancelWatchingFetcher *fetcher = own.get();
        fetcher->files[url] = encode(gradient(40, 20), "png");
        fetcher->stall.insert(url);
        env.backend->setFetcher(std::move(own));
        const QString ref = env.backend->remoteMedia().remember(QUrl(url));

        QQmlEngine engine;
        engine.addImageProvider("api", new MediaImageProvider(env.backend.get()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nImage { asynchronous: true }", QUrl("inline:tile.qml"));
        QTRY_VERIFY(!component.isLoading());
        std::unique_ptr<QObject> tile(component.create());
        QVERIFY2(tile, qPrintable(component.errorString()));
        tile->setProperty("source", "image://api/media/" + ref);
        QTRY_VERIFY(fetcher->cancelled);
        QVERIFY(!fetcher->cancelled());

        tile->setProperty("source", QString()); // as a delegate that scrolls away
        // The GUI thread is busy here (no event loop): only another thread could tell the service.
        QElapsedTimer busy;
        busy.start();
        while (busy.elapsed() < 2000 && !fetcher->cancelled())
            QThread::msleep(5);
        QVERIFY2(!fetcher->cancelled(), "the download's flight was cancelled from another thread");
        QTRY_VERIFY(fetcher->cancelled()); // and it does stop once the GUI thread is free
    }
};

QTEST_MAIN(TstMediaImageProvider)
#include "tst_mediaimageprovider.moc"
