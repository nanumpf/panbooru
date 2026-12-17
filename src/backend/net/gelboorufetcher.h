#pragma once

#include "backend/net/destinationpolicy.h"
#include "backend/net/safefetcher.h"

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QPointer>
#include <atomic>
#include <functional>

namespace panbooru::backend
{

/// The production `SafeFetcher` (docs/NATIVE-PLAN.md section 6). Every request passes
/// `checkUrl`, a DNS lookup checked with `checkAddresses`, and then goes out over HTTPS with
/// redirects refused, a transfer timeout, a size cap, no cookies and no `Origin` header.
///
/// 429 and 5xx put the fetcher into a visible backoff state (per `FetchKind`): further calls fail
/// immediately with `RATE_LIMITED` and `retryAfterMs` until the wait has passed. It never retries
/// by itself, so it cannot loop. Requests that were already in flight together count as one
/// failure, so a burst answered with 429s does not jump straight to the longest wait.
///
/// Thread: `fetch`/`download` may be called from any thread; work happens on the thread that owns
/// the fetcher, callbacks run on `context`'s thread.
class GelbooruFetcher : public SafeFetcher
{
    Q_OBJECT
public:
    struct RateLimit {
        bool limited = false;
        qint64 retryAfterMs = 0; ///< Remaining wait.
        int consecutiveFailures = 0;
    };

    explicit GelbooruFetcher(QObject *parent = nullptr);

    void fetch(const QUrl &url, FetchKind kind, QObject *context, Done done,
               qint64 maxBytes = 32 * 1024 * 1024) override;
    void download(const QUrl &url, FetchKind kind, const QString &destFile, QObject *context,
                  Progress progress, Done done, std::function<bool()> shouldCancel = {}) override;
    std::function<void()> fetchRange(const QUrl &url, FetchKind kind, qint64 offset, qint64 length,
                                     int stallMs, QObject *context, OnChunk onChunk,
                                     Done done) override;

    DestinationOptions &options() { return m_options; }
    RateLimit rateLimit(FetchKind kind) const;

    /// Backoff after the n-th consecutive 429/5xx is `min(cap, base * 2^(n-1))`, or the
    /// server's Retry-After when that is longer.
    void setBackoff(qint64 baseMs, qint64 capMs);
    void setTransferTimeoutMs(int ms) { m_timeoutMs = ms; }
    static constexpr qint64 kMaxDownloadBytes = qint64(4) << 30;

    // ---- Test hooks. Production code never calls these. ----
    /// Requests whose URL passed `checkUrl` and whose host is `host` are sent to `target`
    /// (typically http://127.0.0.1:port) instead, skipping DNS. Policy checks still run on the
    /// original URL.
    void setTestHostOverride(const QString &host, const QUrl &target);
    /// Replaces DNS resolution (synchronous, for deterministic policy tests).
    void setTestResolver(std::function<QList<QHostAddress>(const QString &)> resolver);
    void setTestMediaConnectionBudget(qint64 bytes) { m_mediaBudget = bytes; }
    /// How many times media moved to a fresh manager.
    int testMediaGeneration() const { return m_mediaGeneration; }
    /// Media managers alive: current ones, successors opened ahead and retired ones with
    /// replies still running.
    int testMediaManagers() const { return int(m_mediaUse.size()); }
    /// Running requests for parts of videos, per media connection.
    QList<int> testRangedRequests() const { return {m_mediaUse.value(m_media[0].nam).ranged, m_mediaUse.value(m_media[1].nam).ranged}; }

    /// Bytes a media connection carries before new requests move to a fresh one. Gelbooru's
    /// image hosts serve a connection at several MB/s for its first 20 to 40 MB and at about
    /// 0.6 MB/s after that, so a long download on one connection crawls.
    static constexpr qint64 kMediaConnectionBudget = 16 * 1024 * 1024;

Q_SIGNALS:
    void rateLimitChanged(panbooru::backend::FetchKind kind);

private:
    struct Job {
        QUrl url;
        FetchKind kind = FetchKind::Api;
        QPointer<QObject> context;
        bool hasContext = false;
        Done done;
        Progress progress;
        QString destFile;
        qint64 maxBytes = 0;
        std::function<bool()> shouldCancel;
        OnChunk onChunk;        ///< ranged requests only
        qint64 rangeOffset = 0;
        qint64 rangeLength = 0;
        int timeoutMs = 0;      ///< 0: the fetcher's own
        QPointer<QNetworkReply> reply;
        std::atomic_bool aborted = false;
        qint64 sentAtMs = 0; ///< When the request passed the rate-limit check.
    };
    struct State {
        qint64 nextAllowedMs = 0;
        int failures = 0;
        qint64 lastFailureMs = 0; ///< When `failures` last grew.
    };

    void begin(std::shared_ptr<Job> job);
    /// `pinnedHost`: the real host when `target` names its checked IP address (Host header and
    /// TLS peer name); empty when `target` is used as is (test overrides).
    void send(std::shared_ptr<Job> job, const QUrl &target, const QString &pinnedHost = {});
    void finish(const std::shared_ptr<Job> &job, FetchResult result);
    void fail(const std::shared_ptr<Job> &job, const QString &code, const QString &message);
    State &state(FetchKind kind) { return m_state[kind == FetchKind::Api ? 0 : 1]; }
    const State &state(FetchKind kind) const { return m_state[kind == FetchKind::Api ? 0 : 1]; }
    /// `sentAtMs` tells a new failure from the rest of a burst: a request that was already in
    /// flight when the last failure was counted only extends the wait, it does not double it.
    void recordFailure(FetchKind kind, qint64 retryAfterMs, qint64 sentAtMs);
    void recordSuccess(FetchKind kind, qint64 sentAtMs);

    /// The manager for the next media request (a manager's connections are its own). `ranged`:
    /// a request for a part of a video. Video data fills a connection, and an answer on the same
    /// one waits behind everything already under way; so when one such request runs (the place
    /// a player is leaving), the next goes over a second connection.
    QNetworkAccessManager *mediaManager(bool ranged);
    QNetworkAccessManager *newManager();
    QNetworkAccessManager *newMediaManager();
    /// Counts towards `m_mediaBudget`: half way there the successor is opened, at the end it
    /// takes over.
    void mediaReceived(QNetworkAccessManager *nam, qint64 bytes);
    /// The next media request goes over another connection; running replies finish on this
    /// one. `broken`: it failed; then nothing is opened ahead.
    void retireMedia(QNetworkAccessManager *nam, bool broken = false);
    void mediaReplyDone(QNetworkAccessManager *nam, bool ranged);
    /// Opens `nam`'s connection to where media last came from, so that its first request does
    /// not wait for the handshake (several hundred ms): asks for one byte of the last file.
    void warm(QNetworkAccessManager *nam);

    struct MediaUse {
        int replies = 0; ///< running
        int ranged = 0;  ///< of those, parts of videos
        qint64 bytes = 0; ///< received through it
    };
    struct MediaSlot {
        QNetworkAccessManager *nam = nullptr;
        QNetworkAccessManager *next = nullptr; ///< its successor, connected ahead
    };
    MediaSlot *mediaSlot(QNetworkAccessManager *nam);
    QNetworkAccessManager m_nam;
    MediaSlot m_media[2]; ///< the second one: ranged requests only
    QHash<QNetworkAccessManager *, MediaUse> m_mediaUse; ///< current, coming and retired ones still busy
    qint64 m_mediaBudget = kMediaConnectionBudget;
    QNetworkRequest m_mediaLast; ///< the last media request, to a checked address
    int m_mediaGeneration = 0;
    DestinationOptions m_options;
    State m_state[2];
    qint64 m_backoffBaseMs = 2000;
    qint64 m_backoffCapMs = 5 * 60 * 1000;
    int m_timeoutMs = 30000;
    QString m_overrideHost;
    QUrl m_overrideTarget;
    std::function<QList<QHostAddress>(const QString &)> m_resolver;
};

} // namespace panbooru::backend
