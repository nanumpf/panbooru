#pragma once

#include "backend/net/destinationpolicy.h"
#include "backend/net/safefetcher.h"

#include <QHash>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QPointer>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <utility>

namespace panbooru::backend
{

/// The production `SafeFetcher` (docs/NATIVE-PLAN.md section 6). Every request passes
/// `checkUrl`, a DNS lookup checked with `checkAddresses`, and then goes out over HTTPS with
/// redirects refused, a transfer timeout, a size cap, no cookies and no `Origin` header.
///
/// Each URL is routed to the booru whose destinations accept it (`route`); until
/// `setDestinations` is called that is Gelbooru only. DNS checks, pinning, HTTPS and the redirect
/// refusal apply to every booru alike.
///
/// 429 and 5xx put the fetcher into a visible backoff state (per booru and `FetchKind`; icons have
/// their own): further calls fail immediately with `RATE_LIMITED` and `retryAfterMs` until the
/// wait has passed. Tag lookups (`s=tag`, `fields=tag_info`) wait apart from a booru's other API requests: a refused
/// lookup never holds up a search, while a refused search holds up lookups too. It never retries by itself, so it cannot loop. Requests that were already in
/// flight together count as one failure, so a burst answered with 429s does not jump straight to
/// the longest wait.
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

    std::function<void()> post(const QUrl &url, FetchKind kind, const QByteArray &contentType,
                               const QByteArray &body, QObject *context, Done done,
                               qint64 maxBytes) override;

    /// Takes effect at once on the fetcher's thread, else for every request made after the call.
    void setDestinations(const QList<DestinationOptions> &destinations) override;
    /// For `FetchKind::Api`, the wait of everything but tag lookups.
    RateLimit rateLimit(FetchKind kind, const QString &booru = QStringLiteral("gelbooru")) const;

    /// Backoff after the n-th consecutive 429/5xx is `min(cap, base * 2^(n-1))`, or the
    /// server's Retry-After when that is longer.
    void setBackoff(qint64 baseMs, qint64 capMs);
    void setTransferTimeoutMs(int ms) { m_timeoutMs = ms; }
    static constexpr qint64 kMaxDownloadBytes = qint64(4) << 30;

    // ---- Test hooks. Production code never calls these. ----
    /// Requests whose URL passed `checkUrl` and whose host is `host` are sent to `target`
    /// (typically http://127.0.0.1:port) instead, skipping DNS. Policy checks still run on the
    /// original URL. Each call adds or replaces the override for one host.
    void setTestHostOverride(const QString &host, const QUrl &target);
    /// Replaces DNS resolution (synchronous, for deterministic policy tests).
    void setTestResolver(std::function<QList<QHostAddress>(const QString &)> resolver);
    /// The same for every fetcher made from now on.
    static void setTestDefaultResolver(std::function<QList<QHostAddress>(const QString &)> resolver);
    void setTestMediaConnectionBudget(qint64 bytes) { m_mediaBudget = bytes; }
    /// Paces API requests to overridden hosts too (they are sent at once otherwise), with these
    /// values: see `kApiPaceMs`.
    void setTestApiPacing(qint64 paceMs, int burst, qint64 busyRetryMs)
    {
        m_paceOverridden = true;
        m_apiPaceMs = paceMs;
        m_apiBurst = burst;
        m_busyRetryMs = busyRetryMs;
    }
    /// A booru with `apiPerMinute` gets that many per `ms` instead of per minute (and waits `ms`
    /// after a 429), one with `apiPerSecond` that many per `ms` instead of per second; their
    /// requests to overridden hosts are paced too.
    void setTestBudgetWindowMs(qint64 ms)
    {
        m_budgetTest = true;
        m_budgetWindowMs = ms;
    }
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

    /// API requests to a booru without a known budget are spaced: `kApiBurst` may go at once, then
    /// one every `kApiPaceMs`, tag lookups (`s=tag`) after everything else that waits. xbooru.com answers more than about 17 at once, or 5 a second
    /// after that, with a plain 404 (measured 18 December 2026); its sister sites are assumed
    /// to do the same. Such a 404 is asked again up to `kBusyRetries` times, `kBusyRetryMs`
    /// apart, before it is reported.
    ///
    /// A booru with a known budget (`DestinationOptions::apiPerMinute`) is paced to
    /// `kBudgetShare` percent of it instead: `kBudgetBurst` at once, then evenly spread, so that
    /// no minute ever holds more. Its 429 means the minute's budget is spent: every API request
    /// to it, tag lookups and searches alike, waits a whole minute (or the Retry-After when
    /// longer), since asking sooner only gets more 429s.
    ///
    /// A budget per second (`apiPerSecond`, Gelbooru) is paced the same way within the second. Its
    /// 429 is over a second later, so the request is asked again up to `kBusyRetries` times,
    /// `kBusyRetryMs` apart, before it is reported: another copy of the app may share the budget,
    /// and a network stall can bunch requests that were sent apart.
    static constexpr qint64 kApiPaceMs = 250;
    static constexpr int kApiBurst = 8;
    static constexpr int kBudgetShare = 90;
    static constexpr int kBudgetBurst = 4;
    static constexpr qint64 kBudgetWindowMs = 60 * 1000;
    static constexpr qint64 kSecondWindowMs = 1000;
    static constexpr int kBusyRetries = 2;
    static constexpr qint64 kBusyRetryMs = 1000;

Q_SIGNALS:
    /// Any booru's state for `kind` changed.
    void rateLimitChanged(panbooru::backend::FetchKind kind);

private:
    struct Job {
        QUrl url;
        FetchKind kind = FetchKind::Api;
        QString booru; ///< set once the URL was routed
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
        bool isPost = false;
        QByteArray contentType; ///< of `postBody`
        QByteArray postBody;
        QPointer<QNetworkReply> reply;
        std::atomic_bool aborted = false;
        qint64 sentAtMs = 0; ///< When the request passed the rate-limit check.
        /// Set once the URL was routed: an API request with `s=tag`, or one that asks only for
        /// posts' tags (`fields=tag_info`).
        bool tagLookup = false;
        bool hasSlot = false; ///< got its turn (`sendPaced`)
        int busyRetries = 0;  ///< times a 404 or 429 was asked again
    };
    struct State {
        qint64 nextAllowedMs = 0;
        int failures = 0;
        qint64 lastFailureMs = 0; ///< When `failures` last grew.
    };

    void begin(std::shared_ptr<Job> job);
    /// Begins `job` on the fetcher's thread; the returned function aborts it from any thread.
    std::function<void()> beginAbortable(const std::shared_ptr<Job> &job);
    /// `pinnedHost`: the real host when `target` names its checked IP address (Host header and
    /// TLS peer name); empty when `target` is used as is (test overrides).
    void send(std::shared_ptr<Job> job, const QUrl &target, const QString &pinnedHost = {});
    void finish(const std::shared_ptr<Job> &job, FetchResult result);
    void fail(const std::shared_ptr<Job> &job, const QString &code, const QString &message);
    struct StateKey {
        QString booru;
        FetchKind kind = FetchKind::Api;
        bool tagLookup = false;
        friend bool operator==(const StateKey &, const StateKey &) = default;
        friend size_t qHash(const StateKey &k, size_t seed = 0)
        {
            return qHashMulti(seed, k.booru, int(k.kind), k.tagLookup);
        }
    };
    static StateKey stateKey(const Job &job) { return {job.booru, job.kind, job.tagLookup}; }
    RateLimit rateLimit(const StateKey &key) const;
    /// What `job` has to wait for: its own state, and for a tag lookup the API's as well.
    RateLimit rateLimit(const Job &job) const;
    /// `sentAtMs` tells a new failure from the rest of a burst: a request that was already in
    /// flight when the last failure was counted only extends the wait, it does not double it.
    void recordFailure(const StateKey &key, qint64 sentAtMs, qint64 retryAfterMs);
    /// `DestinationOptions::apiPerMinute` of `booru`; 0 when it has none.
    int apiPerMinute(const QString &booru) const;
    int apiPerSecond(const QString &booru) const; ///< likewise
    struct Pace {
        qint64 paceMs = kApiPaceMs;
        int burst = kApiBurst;
    };
    /// How `booru`'s API requests are spaced (`sendPaced`).
    Pace pace(const QString &booru) const;
    void recordSuccess(const Job &job);
    /// True for an API request (once routed); those to overridden hosts only when a test asks.
    bool paced(const Job &job) const;
    /// Begins `booru`'s waiting API requests whose turn has come, tag lookups last, and comes
    /// back for the rest.
    void sendPaced(const QString &booru);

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
    QList<DestinationOptions> m_destinations{DestinationOptions()};
    QHash<StateKey, State> m_state;
    qint64 m_backoffBaseMs = 2000;
    qint64 m_backoffCapMs = 5 * 60 * 1000;
    int m_timeoutMs = 30000;
    QHash<QString, QUrl> m_overrides; ///< test host overrides: host to target
    struct ApiQueue {
        std::deque<std::shared_ptr<Job>> first;
        std::deque<std::shared_ptr<Job>> tagLookups; ///< only when `first` is empty
        qint64 nextTurnMs = 0; ///< when the turn after the last taken is
        bool timed = false;    ///< a timer will call `sendPaced`
    };
    QHash<QString, ApiQueue> m_apiQueues; ///< per booru
    qint64 m_apiPaceMs = kApiPaceMs;
    int m_apiBurst = kApiBurst;
    qint64 m_busyRetryMs = kBusyRetryMs;
    bool m_paceOverridden = false;
    qint64 m_budgetWindowMs = kBudgetWindowMs;
    bool m_budgetTest = false;
    std::function<QList<QHostAddress>(const QString &)> m_resolver;
};

} // namespace panbooru::backend
