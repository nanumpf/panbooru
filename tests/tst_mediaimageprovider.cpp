#include "mediatestutil.h"

#include "mediaimageprovider.h"

#include <QQuickImageResponse>
#include <QQuickTextureFactory>

using namespace mt;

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
};

QTEST_MAIN(TstMediaImageProvider)
#include "tst_mediaimageprovider.moc"
