#pragma once

#include "backend/backend.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>

namespace panbooru::backend
{

struct FetchResult;

/// One original-download job as shown in the task bar (see `JobService::list`).
struct JobInfo {
    QString id;
    QString itemId;
    QString state;       ///< queued | leased | retry | failed (queued with a retry time = retry)
    double progress = 0; ///< 0..1
    QString error;
    QString postId; ///< Gelbooru post id of the item; empty for other sources
    /// The post matches the held workspace's tag blacklist. Only looked up for the failed ones a
    /// task card shows (core::kFailedGroupPosts of each message).
    bool blacklisted = false;
};

struct TransferInfo {
    bool active = false;
    double loaded = 0;
    double total = 0;
    double bytesPerSecond = 0;
    int filesDone = 0; ///< files finished in this batch (the task bar counts files, not bytes)
};

/// Durable queue of original downloads (docs/NATIVE-PLAN.md section 7).
///
/// States in `jobs.state`: queued, leased, done, failed, dismissed. A job is claimed by flipping
/// it to `leased` (persisted, with `lease_until` for information) plus an in-memory active entry;
/// startup recovery turns every `leased` row back into `queued`, which is how a crash resumes.
/// Failures retry with exponential backoff (1 s, 2 s, ... capped at 60 s) up to `kMaxAttempts`.
/// A rate limit (the host's, or the fetcher refusing to ask during its wait) and a host that can't
/// be reached are waited out: no attempt is charged, so an outage fails no original that was never
/// asked for. The wait is the host's: its other originals stay queued without being tried, those of
/// other hosts go on, and when it is over a single one asks whether the host is back.
/// Bytes come only from `Backend::fetcher()`; they land in `tmp/`, are verified (announced size,
/// SHA-256 against `expected_hash` when set) and then promoted atomically into `originals/`
/// through `OriginalStore`. A job whose item leaves the library meanwhile is aborted and keeps
/// no file.
///
/// Signals instead of polling: every visible change emits `Backend::changed("jobs")`; a job that
/// finishes also emits `changed("items")` so grids can flip `original` to ready. The queue wakes
/// itself when the library emits `changed("favorites"|"albums"|"saved"|"items")`.
class JobService : public Service
{
    Q_OBJECT
public:
    static constexpr int kMaxAttempts = 5;
    static constexpr int kConcurrency = 3;

    explicit JobService(Backend &backend);
    ~JobService() override;
    void start() override;
    void stop() override;
    void stopGracefully(std::function<void()> done) override;

    /// Inserts a queued job for an item unless one exists (dedup key `original:<itemId>`). Runs on
    /// the DB thread (`conn` from `DbThread::run`), so the library can call it inside its own
    /// save transaction. Returns the job id.
    static QString enqueue(QSqlDatabase &conn, const QString &itemId, const QString &fileUrl,
                           const QString &expectedHash = {});

    /// Wakes the queue (after enqueue, after a fetcher was installed, after retry).
    Q_INVOKABLE void kick();
    bool paused() const { return m_paused; }

    /// The task bar snapshot: `{jobs: [{id, state, progress, error, itemId}], transfer:
    /// {loaded, total, bytesPerSecond} | null, paused, imports: [...], searchDownloads: [...],
    /// tagCheck: {checked, total} | null}`. Jobs that are done or
    /// dismissed are left out. In a safe workspace (`Backend::safeMode()` when called) jobs of
    /// items not rated General are left out too; the transfer batch still counts their bytes.
    void list(Reply reply);
    /// `{paused: true}`: the queue claims nothing new (in-flight transfers finish).
    void pauseAll(Reply reply);
    /// `{paused: false}`.
    void resumeAll(Reply reply);
    /// A failed or dismissed job is queued again with its attempts reset. `{jobs}`, NOT_FOUND.
    void retry(const QString &id, Reply reply);
    /// A failed job leaves the list. `{jobs}`, NOT_FOUND.
    void dismiss(const QString &id, Reply reply);
    /// A queued or running job is dropped (a transfer is aborted). `{jobs}`, NOT_FOUND.
    void cancel(const QString &id, Reply reply);

    /// `collection_imports` live elsewhere: whoever owns them supplies the `imports` array of
    /// `list` (call `done` with it, on any thread).
    using ImportsProvider = std::function<void(QObject *, std::function<void(QJsonArray)>)>;
    void setImportsProvider(ImportsProvider provider) { m_imports = std::move(provider); }
    /// The same for `search_downloads` (the `searchDownloads` array).
    using DownloadsProvider = ImportsProvider;
    void setDownloadsProvider(DownloadsProvider provider) { m_downloads = std::move(provider); }
    /// The safe-mode tag check (TagSafety's warm-up) as `tagCheck: {checked, total}`, or null
    /// when it isn't running. Called on this thread.
    using TagCheckProvider = std::function<QJsonValue()>;
    void setTagCheckProvider(TagCheckProvider provider) { m_tagCheck = std::move(provider); }

    /// How long `stopGracefully()` lets in-flight transfers finish before aborting them.
    void setGraceMs(int ms) { m_graceMs = ms; }
    /// Tests: base of the retry backoff (default 1000 ms; doubles per attempt, capped at 60 s). Also
    /// the wait after a claim that could not be stored.
    void setBackoffMs(qint64 ms) { m_backoffMs = ms; }
    int activeCount() const { return int(m_active.size()); }
    /// Whether a claim is in flight on the writer (tests).
    bool claiming() const { return m_claiming; }

private:
    struct Active {
        QString id;
        QString itemId;
        QString tmpPath;
        QString expectedHash;
        QString fileUrl;
        qint64 loaded = 0;
        qint64 total = -1;
        int attempts = 0;
        bool userCancelled = false; ///< Cancelled, or its item left the library.
        double progress = 0;
        std::shared_ptr<std::atomic_bool> abort = std::make_shared<std::atomic_bool>(false);
    };
    /// A host that can't be reached or limits the rate, until it answers again.
    struct HostWait {
        int misses = 0;   ///< Waits for an unreachable host so far.
        qint64 until = 0; ///< Ask nothing before (ms since epoch).
        QString probe;    ///< The one job asking it after the wait.
    };
    struct Claim;
    struct Verified;

    void pump();
    void startJob(const Claim &claim);
    void onTransferDone(const QString &id, const FetchResult &result);
    void verify(Active *job);
    void settle(const QString &id, const QString &state, const QString &error, qint64 nextAttemptAt,
                bool refundAttempt = false);
    void scheduleRetry(Active *job, const QString &error, qint64 minDelayMs = 0);
    /// Back to the queue for `delayMs` without charging the attempt.
    /// The job's host is left alone as long; without a delay, longer after each miss.
    void waitOut(Active *job, const QString &error, qint64 delayMs = -1);
    /// The base delay doubled `times` times, at most 60 s.
    qint64 backoffMs(int times) const;
    void fail(Active *job, const QString &error);
    void finishJob(Active *job);
    /// Ends a job the user cancelled: a partial file is removed. `cancel()` has dismissed the row,
    /// and a save may have queued it again since, so it is left alone.
    void endCancelled(Active *job);
    void release(const QString &id, bool completed);
    /// Aborts running jobs whose item left the library (a quick add taken back, say).
    void abortReleased();
    void emitChanged(bool throttled = false);
    void noteBytes(qint64 delta);
    TransferInfo transfer(bool queueActive) const;
    void snapshot(std::function<void(const QList<JobInfo> &, const TransferInfo &)> done);
    void replyJobs(Reply reply, bool withTransfer);
    /// Runs `sql` (bound to `id`) on the DB thread; replies `{jobs}` when it changed a row.
    void updateJob(const QString &id, const QString &sql, bool kickAfter, Reply reply);

    /// Aborts what runs, requeues it in the DB (the attempt is not charged), forgets it.
    void abortAndPersist(bool blocking, std::function<void()> done = {});
    void maybeFinishGracefulStop();

    QHash<QString, Active *> m_active;
    QThreadPool m_pool; ///< Transfer verification work.
    std::function<void()> m_stopDone; ///< Pending stopGracefully.
    QTimer m_graceTimer;
    bool m_paused = false;
    bool m_stopping = false;
    bool m_pumpAgain = false;
    bool m_claiming = false;
    /// Jobs cancelled while a claim was in flight; the claim must not start them.
    QSet<QString> m_cancelledWhileClaiming;
    int m_graceMs = 3000;
    qint64 m_backoffMs = 1000;
    QHash<QString, HostWait> m_hosts; ///< By host name.
    QTimer m_wake;
    QElapsedTimer m_lastEmit;
    ImportsProvider m_imports;
    DownloadsProvider m_downloads;
    TagCheckProvider m_tagCheck;

    // Transfer batch (the task bar's "x of y, z/s"). Finished files stay in the batch until the
    // queue drains, so the bar does not fall back when a file leaves.
    qint64 m_finishedBytes = 0;
    int m_finishedFiles = 0;
    qint64 m_received = 0;
    std::deque<std::pair<qint64, qint64>> m_samples; ///< (ms since epoch, received) over ~4 s
};

} // namespace panbooru::backend
