#pragma once

#include "backend/backend.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/media/mediaref.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <QtTest>

/// Opens `f` for writing or aborts the test run (fixture setup has no QVERIFY context).
inline void openForWrite(QFile &f)
{
    if (!f.open(QIODevice::WriteOnly))
        qFatal("cannot open %s for writing", qPrintable(f.fileName()));
}

#define MUST(x) do { if (!(x)) qFatal("MUST failed: %s", #x); } while (0)

namespace mt
{
using namespace panbooru::backend;

/// Scripted SafeFetcher: serves bytes by URL, can stall, reject or fail.
class FakeFetcher : public SafeFetcher
{
public:
    QHash<QString, QByteArray> files;
    bool stallAll = false;   ///< every download stalls (an "offline" backend)
    QSet<QString> stall;     ///< write half, then wait for cancellation
    QSet<QString> rejected;  ///< POLICY_REJECTED
    QHash<QString, int> status; ///< forced HTTP status
    QHash<QString, int> unreached; ///< this many downloads don't reach the host (offline)
    /// fetch() answers RATE_LIMITED (as the real fetcher does while backing off) this many more
    /// times for a URL, telling the caller to wait `retryAfterMs`.
    QHash<QString, int> rateLimited;
    qint64 retryAfterMs = 0;
    int cancelPollMs = 10;   ///< how often a stalled download looks at its cancel flag
    int fetches = 0;
    int downloads = 0;
    // fetchRange: `rangeBytes` every `rangeTickMs`; offsets asked for, in order.
    int rangeBytes = 64 * 1024;
    int rangeTickMs = 1;
    QList<qint64> rangeOffsets;
    int failRanges = 0;       ///< this many requests break (NETWORK) after their first piece
    bool ignoreRanges = false; ///< answers with the whole file, or NO_RANGES past the start

    void fetch(const QUrl &url, FetchKind, QObject *context, Done done, qint64) override
    {
        ++fetches;
        FetchResult r;
        const QString key = url.toString();
        if (rejected.contains(key)) {
            r.error = QStringLiteral("rejected");
            r.errorCode = QStringLiteral("POLICY_REJECTED");
        } else if (rateLimited.value(key) > 0) {
            --rateLimited[key];
            r.status = 429;
            r.error = QStringLiteral("Rate limited, retry later");
            r.errorCode = QStringLiteral("RATE_LIMITED");
            r.retryAfterMs = retryAfterMs;
        } else if (!files.contains(key)) {
            r.status = 404;
            r.error = QStringLiteral("HTTP 404");
            r.errorCode = QStringLiteral("HTTP_404");
        } else {
            r.status = 200;
            r.body = files.value(key);
        }
        QTimer::singleShot(0, context, [done, r] { done(r); });
    }

    std::function<void()> fetchRange(const QUrl &url, FetchKind, qint64 offset, qint64 length, int,
                                     QObject *context, OnChunk onChunk, Done done) override
    {
        rangeOffsets.append(offset);
        const QString key = url.toString();
        auto finish = [context, done](const QString &code, int httpStatus) {
            FetchResult r;
            r.status = httpStatus;
            r.errorCode = code;
            r.error = code;
            QTimer::singleShot(0, context, [done, r] { done(r); });
        };
        if (rejected.contains(key) || status.contains(key) || !files.contains(key)) {
            const int code = status.value(key, 404);
            rejected.contains(key) ? finish(QStringLiteral("POLICY_REJECTED"), 0)
                                   : finish(QStringLiteral("HTTP_%1").arg(code), code);
            return [] {};
        }
        if (ignoreRanges && offset > 0) {
            finish(QStringLiteral("NO_RANGES"), 0);
            return [] {};
        }
        const QByteArray all = files.value(key);
        qint64 end = ignoreRanges ? all.size() : qMin(offset + length, qint64(all.size()));
        const bool stalls = stallAll || stall.contains(key);
        if (stalls)
            end = qMin(end, qint64(all.size() / 2));
        const bool breaks = failRanges > 0 && failRanges-- > 0;
        auto pos = std::make_shared<qint64>(offset);
        QPointer<QTimer> timer = new QTimer(context);
        QObject::connect(timer, &QTimer::timeout, timer, [=, this] {
            const QByteArray bytes = all.mid(*pos, qMin<qint64>(rangeBytes, end - *pos));
            const qint64 at = *pos;
            *pos += bytes.size();
            const bool last = *pos >= end || breaks;
            if (last) {
                timer->stop();
                if (!stalls) {
                    timer->deleteLater();
                    finish(breaks ? QStringLiteral("NETWORK") : QString(), breaks ? 0 : 206);
                }
            }
            if (!bytes.isEmpty())
                onChunk({at, all.size(), bytes});
        });
        timer->start(rangeTickMs);
        return [timer] {
            if (timer)
                timer->deleteLater(), timer->stop();
        };
    }

    void download(const QUrl &url, FetchKind, const QString &destFile, QObject *context,
                  Progress progress, Done done, std::function<bool()> shouldCancel = {}) override
    {
        ++downloads;
        const QString key = url.toString();
        FetchResult r;
        if (rejected.contains(key)) {
            r.error = QStringLiteral("rejected");
            r.errorCode = QStringLiteral("POLICY_REJECTED");
            QTimer::singleShot(0, context, [done, r] { done(r); });
            return;
        }
        if (unreached.value(key) > 0) {
            --unreached[key];
            r.error = QStringLiteral("Destination rejected (dns)");
            r.errorCode = QStringLiteral("POLICY_REJECTED");
            r.hostUnreached = true;
            QTimer::singleShot(0, context, [done, r] { done(r); });
            return;
        }
        if (status.contains(key) || !files.contains(key)) {
            r.status = status.value(key, 404);
            r.error = QStringLiteral("HTTP %1").arg(r.status);
            r.errorCode = QStringLiteral("HTTP_%1").arg(r.status);
            QTimer::singleShot(0, context, [done, r] { done(r); });
            return;
        }
        const QByteArray bytes = files.value(key);
        if (stallAll || stall.contains(key)) {
            QFile f(destFile);
            openForWrite(f);
            f.write(bytes.left(bytes.size() / 2));
            f.close();
            progress(bytes.size() / 2, bytes.size());
            auto *timer = new QTimer(context);
            QObject::connect(timer, &QTimer::timeout, timer, [=] {
                if (shouldCancel && shouldCancel()) {
                    timer->deleteLater();
                    FetchResult a;
                    a.error = QStringLiteral("aborted");
                    a.errorCode = QStringLiteral("ABORTED");
                    done(a);
                }
            });
            timer->start(cancelPollMs);
            return;
        }
        QFile f(destFile);
        openForWrite(f);
        f.write(bytes);
        f.close();
        r.status = 200;
        QTimer::singleShot(0, context, [=] {
            progress(bytes.size(), bytes.size());
            done(r);
        });
    }
};

inline QByteArray encode(const QImage &image, const char *format, int orientation = 0)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter w(&buffer, format);
    if (orientation)
        w.setTransformation(QImageIOHandler::Transformations(orientation));
    w.write(image);
    return bytes;
}

inline QImage gradient(int w, int h)
{
    QImage image(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            image.setPixel(x, y, qRgb(x * 255 / w, y * 255 / h, 128));
    return image;
}

inline QString sha256(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

/// A backend over a (reusable) temp dir. Constructing again on the same dir "restarts the app".
struct Env {
    QString dir;
    std::unique_ptr<Backend> backend;
    FakeFetcher *fetcher = nullptr;

    explicit Env(const QString &directory, bool serveFetcher = true) : dir(directory)
    {
        DataPaths p{dir + "/data", dir + "/cache"};
        backend = std::make_unique<Backend>(p);
        { // before open(): the source service only installs one if none is set
            auto f = std::make_unique<FakeFetcher>();
            f->stallAll = !serveFetcher; // stays idle and never touches the network
            if (serveFetcher)
                fetcher = f.get();
            backend->setFetcher(std::move(f));
        }
        QString err;
        if (!backend->open(&err))
            qFatal("open failed: %s", qPrintable(err));
    }
    template <class T> T *svc() { return backend->service<T>(); }

    /// Inserts a saved item (and snapshot) with the given upstream URLs; returns its id.
    QString seedItem(const QString &fileUrl, const QString &previewUrl = {}, bool favorite = false,
                     const QString &remoteId = {})
    {
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString rid = remoteId.isEmpty() ? id.left(8) : remoteId;
        QJsonObject snap{{"source", "gelbooru"}, {"remoteId", rid},
                         {"tags", QJsonArray{"a", "b"}}, {"width", 400}, {"height", 200},
                         {"fileUrl", fileUrl}, {"rating", "general"}};
        if (!previewUrl.isEmpty())
            snap.insert("previewUrl", previewUrl);
        backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                      "source, remote_id, retention_state) values (?, ?, 1, ?, ?, 'gelbooru', ?, 'kept')");
            q.addBindValue(id);
            q.addBindValue(id);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            q.addBindValue(id + "-s");
            q.addBindValue(rid);
            MUST(q.exec());
            q.prepare("insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
                      "values (?, ?, ?, 'gelbooru', ?, ?)");
            q.addBindValue(id + "-s");
            q.addBindValue(id);
            q.addBindValue(QString::fromUtf8(QJsonDocument(snap).toJson(QJsonDocument::Compact)));
            q.addBindValue(rid);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            MUST(q.exec());
            if (favorite) {
                q.prepare("insert into favorites (item_id, favorited_at) values (?, ?)");
                q.addBindValue(id);
                q.addBindValue(QDateTime::currentMSecsSinceEpoch());
                MUST(q.exec());
            }
        });
        return id;
    }

    void enqueue(const QString &itemId, const QString &url, const QString &expectedHash = {})
    {
        backend->db().runBlocking(
            [&](QSqlDatabase &c) { JobService::enqueue(c, itemId, url, expectedHash); });
    }

    /// Stores bytes as the item's ready original, bypassing the queue.
    void storeOriginal(const QString &itemId, const QByteArray &bytes, const QString &ext)
    {
        const QString sha = sha256(bytes);
        QString tmp = backend->paths().tmp() + "/seed-" + sha;
        QDir().mkpath(backend->paths().tmp());
        QFile f(tmp);
        openForWrite(f);
        f.write(bytes);
        f.close();
        const QString rel = svc<OriginalStore>()->promoteFile(tmp, sha, ext);
        MUST(!rel.isEmpty());
        backend->db().runBlocking([&](QSqlDatabase &c) {
            MUST(OriginalStore::recordOriginal(c, itemId, sha, rel, "image/png", bytes.size()));
        });
    }

    QString jobState(const QString &itemId)
    {
        QString state;
        backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("select state from jobs where item_id = ?");
            q.addBindValue(itemId);
            if (q.exec() && q.next())
                state = q.value(0).toString();
        });
        return state;
    }
    QString jobError(const QString &itemId)
    {
        QString err;
        backend->db().runBlocking([&](QSqlDatabase &c) {
            QSqlQuery q(c);
            q.prepare("select error from jobs where item_id = ?");
            q.addBindValue(itemId);
            if (q.exec() && q.next())
                err = q.value(0).toString();
        });
        return err;
    }
};

template <class F> bool waitFor(F cond, int ms = 8000)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms)
        QTest::qWait(10);
    return cond();
}
} // namespace mt
