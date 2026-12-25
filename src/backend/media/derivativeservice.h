#pragma once

#include "backend/backend.h"
#include "backend/media/derivativerender.h"
#include "backend/media/mediaref.h"
#include "backend/media/rangedownload.h"
#include "backend/media/streamserver.h"

#include <QCache>
#include <QHash>
#include <QPointer>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// Resolves a `MediaRef` (+ recipe) to a local file (docs/NATIVE-PLAN.md section 5).
///
/// - Recipe `Thumb|Display|Backdrop`: a derivative under `derivatives/<recipe>/ab/cd/<id>.<ext>`
///   with a row in `derivatives`; generated on a decode pool from the saved original when the
///   item has one, else from the upstream preview/file fetched through `Backend::fetcher()`.
/// - Recipe `None`: the file itself: the stored original, or the remote file downloaded into
///   `<cache>/media/` (viewer, video playback, downloads).
/// - A cover ref ("c:"): the kept cover preview as it is, whatever the recipe.
/// Output is WebP (q75, backdrop q40) when the Qt WebP plugin can write, else PNG/JPEG
/// (`webpWritable()`). Animated sources use their first frame with label `static-preview`.
/// Paths in `Result` are for C++ callers only and never reach QML.
class DerivativeService : public Service
{
    Q_OBJECT
public:
    struct Request {
        QString ref;                 ///< "i:<itemId>" or "r:<base64url url>"
        Recipe recipe = Recipe::None;
        int priority = 0;            ///< higher runs first
        std::function<void(qint64, qint64)> progress; ///< raw remote downloads only
        /// Raw remote videos only: runs at most once, before `done`, with a loopback URL
        /// (`MediaStreamServer`) that serves the file while it is still downloading, as soon as
        /// the first bytes are on disk. Not called when the file is already local.
        std::function<void(const QUrl &)> stream;
    };
    struct Result {
        bool ok = false;
        QString path;
        QString mime;
        int width = 0;
        int height = 0;
        QString label;        ///< "static-preview" for animated sources
        bool derived = false; ///< path is a derivative (else the file itself)
        QString error;
        QString code;         ///< BAD_REQUEST, NOT_FOUND, UNSUPPORTED, TOO_LARGE, NETWORK, RATE_LIMITED, CANCELLED...
        bool retryable = false;
        int status = 0;          ///< upstream HTTP status of a failed fetch, else 0
        qint64 retryAfterMs = 0; ///< RATE_LIMITED: the fetcher's backoff still to wait
    };
    using Done = std::function<void(const Result &)>;
    struct Plan; ///< internal (resolution outcome); public only for the file-local helpers

    explicit DerivativeService(Backend &backend);
    ~DerivativeService() override;
    void start() override;
    void stop() override;

    /// `done` runs on `context`'s thread, exactly once (code CANCELLED after `cancel`).
    quint64 request(const Request &request, QObject *context, Done done);
    void cancel(quint64 id);

    /// Size in bytes of the original behind `ref` when it is already on disk (a saved original,
    /// or a remote file in the media cache), else -1. Never touches the network. `done` runs on
    /// `context`'s thread, exactly once.
    void localSize(const QString &ref, QObject *context, std::function<void(qint64)> done);
    /// Absolute path of the original behind `ref` when it is already on disk (as `localSize`),
    /// else "". Never touches the network. For C++ callers only; `done` runs on `context`'s
    /// thread, exactly once.
    void localFile(const QString &ref, QObject *context, std::function<void(const QString &)> done);

    /// Remote raw files are cached under `<cache>/media/`; pruned at startup to this size.
    void setMaxCacheBytes(qint64 bytes) { m_maxCacheBytes = bytes; }
    QThreadPool &pool() { return m_pool; }

private:
    struct Waiter {
        QPointer<QObject> context;
        Done done;
        Recipe recipe = Recipe::None; ///< for the failure log
        std::function<void(const QUrl &)> stream;
        std::function<void(qint64, qint64)> progress;
    };
    /// A raw remote download that can already be played while it runs.
    struct Stream {
        std::shared_ptr<StreamSource> source;
        QString ext;
        QUrl url; ///< published on first demand
    };
    /// Downloads a remote video in ranges (`RangeDownload`), offered for playback meanwhile.
    void downloadVideo(const QString &key, const QUrl &url, const QString &file);
    /// Nobody waits for the flight's video any more: stop the network but keep what is there for
    /// a while, so coming back to the video carries on.
    void parkVideo(const QString &key);
    /// Hands the flight's stream URL to each of `ids` that asked for one (once per waiter).
    void offerStream(const QString &key, const QList<quint64> &ids);
    /// Tells everyone who waits for the flight now, those who joined it later too.
    void reportProgress(const QString &key, qint64 got, qint64 total);
    void begin(quint64 id, const Request &req);
    void execute(const std::shared_ptr<Plan> &plan, const QString &key);
    void renderLocal(const std::shared_ptr<Plan> &plan, const QString &key);
    void renderBytes(const std::shared_ptr<Plan> &plan, const QString &key, const QByteArray &bytes);
    void persist(const std::shared_ptr<Plan> &plan, const QString &key, const RenderResult &rendered);
    void finishFlight(const QString &key, const Result &result);
    void deliver(const Waiter &waiter, const Result &result);
    QString cacheDir() const;
    QString cacheFileFor(const QUrl &url) const;
    void pruneCache();

    QHash<quint64, Waiter> m_waiters;
    /// Flight key ("<identity>#<n>", unique per flight) -> waiter ids. A flight whose waiters all
    /// cancelled stays here (empty) until its work ends, so a late finish reaches nobody.
    QHash<QString, QList<quint64>> m_flights;
    QHash<QString, QString> m_live;           ///< identity -> flight new requests may join
    quint64 m_flightSeq = 0;
    QHash<QString, std::shared_ptr<std::atomic_bool>> m_abort;
    QHash<QString, Stream> m_streams;         ///< flight key -> stream of its raw download
    struct Video {
        QString file; ///< final path in the cache
        RangeDownload *download = nullptr;
    };
    QHash<QString, Video> m_videos;           ///< flight key -> running video download
    QList<Video> m_parked;                    ///< paused video downloads, the oldest first
    static constexpr int kMaxParked = 6;
    QCache<QString, Result> m_hits;           ///< ref|recipe -> last good result
    QThreadPool m_pool;
    quint64 m_next = 0;
    qint64 m_maxCacheBytes = 1024LL * 1024 * 1024;
    bool m_stopping = false;
};

} // namespace panbooru::backend
