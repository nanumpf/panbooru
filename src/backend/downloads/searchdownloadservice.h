#pragma once

#include "backend/backend.h"
#include "backend/downloads/downloadposts.h"
#include "backend/downloads/searchdownloadstore.h"
#include "backend/source/gelbooruclient.h"
#include "core/filenametemplate.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QTimer;

namespace panbooru::backend
{

/// Search downloads (docs/features/search-downloads.md): every post of a search or saved search
/// on one booru into a plain folder outside the library, as a durable task.
///
/// The query is frozen when the download is created (safe-mode rewrite, the held workspace's
/// blacklist, media terms; `sort:` dropped) and walked newest first by id in batches of 100
/// (`core::batchTags`), one row at a time, one file at a time. Posts already saved with a ready
/// original (that post's item, or one of the same file from another booru:
/// library::itemsForPosts) are copied from the original store; others are fetched through
/// `Backend::fetcher()` and checked against their md5. Every written file is recorded at once,
/// each batch's cursor when the batch is done, so a crash resumes without writing a file twice.
/// A finished file that was not recorded yet is adopted by its md5. `.panbooru.json` is
/// rewritten after every batch.
///
/// The booru is fixed at creation (`search.booru`, absent for Gelbooru and for rows from before
/// boorus): every batch, tag lookup, file record, sidecar and manifest entry is its. On another
/// booru the query goes through core::translateQuery as interactive search sends it, each reply
/// is checked against its ratings and blacklist (`options.check`), and tag categories are asked
/// per post (SourceService::lookupTagsOn; tags over its caps, and those whose lookup keeps
/// failing, stay uncategorized). When the booru can't be asked any more (switched off, removed,
/// key missing or rejected) the download fails with a message naming it; `retry` continues where
/// it stopped. So does one whose files or progress the library can't store (a full disk). A row's end
/// that can't be stored either is stored as soon as that works again: no row stays `running` without
/// a run.
///
/// Replies carry `{download}` (the row's view, see `downloads::downloadView`) unless noted.
/// Every visible change emits `Backend::changed("downloads")`.
class SearchDownloadService : public Service
{
    Q_OBJECT
public:
    explicit SearchDownloadService(Backend &backend);
    ~SearchDownloadService() override;

    void start() override;
    void stop() override;

    /// `{source: "gelbooru"|"saved-search", booru?, query, rating[], media[], postedFrom?,
    /// postedTo?, timeZone?, excludedIds[], name, folder, template, sidecars[], limit, videos}`.
    /// BAD_REQUEST for a relative or empty folder ("Choose a folder"), a template that does not
    /// parse, a folder that cannot be created, a booru that is not usable in the held workspace
    /// (SourceService::unusableReason) or can't run the query ("<name> can't run this search"),
    /// or a safe workspace that would show nothing of the search. `excludedIds` are post keys:
    /// only those of the booru are kept, as its bare ids.
    void create(const QJsonObject &request, Reply reply);
    /// `{total, existing}`: the booru's count for the frozen query, and the posts the folder's
    /// manifest already lists (0 when there is none). BAD_REQUEST as `create`.
    void preview(const QJsonObject &request, Reply reply);
    void pause(const QString &id, Reply reply);
    void resume(const QString &id, Reply reply);
    /// `{removed: true}`. Finished files stay; the manifest lists them.
    void cancel(const QString &id, Reply reply);
    void retry(const QString &id, Reply reply);
    void retrySkipped(const QString &id, Reply reply);
    /// `{removed: true}` for a done or failed row (files stay).
    void dismiss(const QString &id, Reply reply);

    /// Every row's view (in a safe workspace only rows queued in one), newest first.
    void list(QObject *context, std::function<void(QJsonArray)> done);
    /// The absolute folder of a download (app side only, to reveal it); empty when unknown.
    void folderOf(const QString &id, QObject *context, std::function<void(QString)> done);

    /// Tests: wait before a post's second attempt (the third waits twice as long). Default 1000.
    void setRetryDelayMs(int ms) { m_retryMs = ms; }
    bool busy() const { return m_busy; }
    void kick();
    Q_SIGNAL void idle();

private:
    struct Frozen {
        QString tags;
        QString booru;
        QJsonObject check; ///< Another booru: `options.check`.
        std::optional<qint64> fromId;
        std::optional<qint64> toId;
        QJsonObject search;
    };
    struct Run;
    struct Slot;
    struct Outcome;
    enum class Pending { None, Pause, Cancel };

    void freeze(const QJsonObject &request,
                std::function<void(const Result &, const Frozen &)> done);
    void pump();
    void begin(std::shared_ptr<Run> run);
    void fetchBatch(std::shared_ptr<Run> run);
    void fetchRetry(std::shared_ptr<Run> run);
    void lookupRetry(std::shared_ptr<Run> run, QList<qint64> ids,
                     QList<downloads::DownloadPost> found);
    void finishSkipped(std::shared_ptr<Run> run);
    void takeBatch(std::shared_ptr<Run> run, QList<downloads::DownloadPost> posts);
    void lookupCategories(std::shared_ptr<Run> run, QStringList names);
    /// Starts posts until `kParallel` are in flight; finishes the batch when none are left.
    void fill(std::shared_ptr<Run> run);
    /// A post settled (written, skipped or dropped by a pause): its slot frees up.
    void release(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot);
    /// Another booru: asks for the post's tag categories not known yet, then `preparePost`.
    void startPost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot);
    /// Another booru's tag lookup failed: asks again a few times, then `preparePost` with the
    /// categories known; the row fails when the booru can't be asked or refused its key.
    void tagsFailed(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                    const UpstreamResult &upstream);
    /// Names the post and looks for a saved original to copy.
    void preparePost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot);
    void pickName(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot, const QString &base,
                  const QString &libraryPath);
    void transfer(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot, const QString &name,
                  bool adopted, const QString &libraryPath);
    void settlePost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                    const Outcome &outcome);
    void postFailed(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot, const QString &error,
                    qint64 waitMs, bool chargeAttempt);
    void finishBatch(std::shared_ptr<Run> run);
    void failRow(std::shared_ptr<Run> run, const QString &message);
    /// The run's booru's client (and `run->profile`); null, with the row failed naming the
    /// reason, when the booru can't be asked.
    GelbooruClient *clientOf(std::shared_ptr<Run> run);
    /// A failed API request: the row fails when the booru can't be asked any more, rejected the
    /// credentials or failed too often; otherwise `again` runs after a backoff.
    void apiFailed(std::shared_ptr<Run> run, const UpstreamResult &upstream,
                   std::function<void()> again);
    /// Runs `then` after `ms`, or at once when the run is being paused or cancelled: `then` checks
    /// that. `endWaits` cuts the waits short.
    void waitThen(qint64 ms, std::function<void()> then);
    void endWaits();
    void stopRun(std::shared_ptr<Run> run);
    void endRun(std::shared_ptr<Run> run);
    /// How a run's row ended (`removed`: it was cancelled).
    struct Ending {
        QString state;
        QString error;
        bool removed = false;
    };
    /// The library refused to store it (a full disk): `storeEndings` tries again after a while.
    void storeLater(const QString &id, const Ending &ending);
    void startStoreTimer();
    /// Stores the endings that could not be, then goes on with the queued rows.
    void storeEndings();
    /// Deletes the cancelled row and answers `replies`.
    void removeRow(const QString &id, const QList<Reply> &replies);
    void withRow(const QString &id,
                 std::function<void(std::optional<downloads::DownloadRow>)> then);
    bool running(const QString &id) const;
    /// True (and `action` kept for later) while a row is being claimed.
    bool deferWhileClaiming(std::function<void()> action);
    void writeManifest(const downloads::DownloadRow &row, std::function<void()> then);
    bool current(const std::shared_ptr<Run> &run) const;
    /// Current and not stopping.
    bool live(const std::shared_ptr<Run> &run) const;
    void act(const QString &id, const QString &from, const QString &to, Reply reply,
             bool kickAfter);
    void replyView(const QString &id, Reply reply);
    void changed();

    QThreadPool m_pool;
    std::shared_ptr<Run> m_run;
    Pending m_pending = Pending::None;
    QList<std::function<void()>> m_afterClaim; ///< Controls that arrived while a row was claimed.
    QList<QTimer *> m_waits; ///< The run's running waits (rate limits, retries).
    QList<Reply> m_cancelReplies; ///< Cancels of the running row, answered when it stopped.
    QSet<QString> m_removing; ///< Rows a cancel is removing, which no claim may take.
    QHash<QString, Ending> m_endings; ///< Rows that ended, but could not be stored so.
    QTimer *m_storeTimer = nullptr;   ///< Until the library is tried again.
    bool m_busy = false;
    bool m_stopped = false;
    int m_retryMs = 1000;
};

} // namespace panbooru::backend
