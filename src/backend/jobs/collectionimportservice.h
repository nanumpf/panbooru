#pragma once

#include "backend/backend.h"
#include "backend/jobs/collectionimportstore.h"
#include "backend/net/safefetcher.h"
#include "backend/source/gelbooruclient.h"

#include <QJsonObject>
#include <QJsonValue>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// Collection imports: add or remove a search result (Gelbooru, saved search, a favorites list
/// or an album) or a Gelbooru favorites list into Favorites or an album (docs/NATIVE-PLAN.md
/// section 7, item 2). Port of `collection-import.ts`.
///
/// Replies carry `{import}` (the import's view) unless noted. NOT_FOUND for an unknown id, also
/// for one a safe workspace does not see. The import list itself is part of `JobService::list`.
///
/// Execution: one page (20 posts) at a time, oldest queued import first. The page's effects and
/// its cursor are committed in ONE transaction after the upstream read, so a crash anywhere
/// leaves the page either fully applied or not at all (exactly-once additions). A page that arrives
/// while a backup or restore runs is applied after it: writes are blocked then. The 60 s lease of
/// the legacy queue is a startup recovery step plus the in-memory claim (`m_current`); the
/// persisted columns stay. Emits `Backend::changed("imports")` on every change, plus
/// "favorites"/"albums"/"items"/"jobs" when a page changed memberships.
class CollectionImportService : public Service
{
    Q_OBJECT
public:
    explicit CollectionImportService(Backend &backend);
    ~CollectionImportService() override;

    void start() override;
    void stop() override;

    /// Gap between post detail requests of a favorites import (rate limit), default 110 ms.
    void setRequestGapMs(int ms) { m_gapMs = ms; }
    /// First wait before retrying a failed favorites request; doubles each time. Also the
    /// wait after a claim or a failure that could not be stored. Default 1000 ms.
    void setRetryDelayMs(int ms) { m_retryMs = ms; }
    bool busy() const { return m_busy; }
    /// Looks for work now (after a create/resume, or once maintenance ended).
    void kick();

    /// Creates an import from a request document: `{operation?, destination, albumId?, source,
    /// booru?, sourceAlbumId?, query?, rating?, media?, sort?, postedFrom?, postedTo?, timeZone?,
    /// excludedIds?, seed?}` (see Selection.importRequest). BAD_REQUEST, NOT_FOUND (album).
    /// A Gelbooru or saved-search import stores the held workspace's current tag blacklist
    /// (`Backend::blacklist()`) and sends it with every page, also after a restart.
    ///
    /// Such a remote import runs on `booru` (absent or empty: Gelbooru), fixed now: every page,
    /// posted-date bound and saved item is that booru's, and `excludedIds` (post keys) keep only
    /// its posts. On another booru each page is the search as interactive search sends it
    /// (core::translateQuery) and its reply is checked the same way (ratings, blacklist). When
    /// the booru can't be asked any more mid-run (switched off, removed, key missing) the import
    /// fails with a message naming it (SourceService::unusableReason); `retry` resumes it.
    void create(const QJsonObject &request, Reply reply);
    /// The BAD_REQUEST `create` answers for `request` before it looks at the library, or nullopt:
    /// a remote source whose booru is not a booru id, not usable in the held workspace or can't
    /// run the query. Lets a caller check a request before it creates what the import needs (an
    /// album).
    std::optional<Result> refusal(const QJsonObject &request) const;
    /// Imports the Gelbooru favorites list of `userId` into Favorites. BAD_REQUEST while Gelbooru
    /// is switched off, without saved credentials or for a non-numeric id, CONFLICT when one is
    /// already running. Switching Gelbooru off mid-run fails it like any other remote import.
    void importGelbooruFavorites(const QString &userId, Reply reply);
    /// Removes every favorite a Gelbooru favorites import added and cancels running ones:
    /// `{removed, cancelled}`.
    void removeGelbooruFavorites(Reply reply);
    /// `{imports}` (the open imports after the change).
    void pauseAll(Reply reply);
    void resumeAll(Reply reply);
    void get(const QString &id, Reply reply);
    void pause(const QString &id, Reply reply);
    void resume(const QString &id, Reply reply);
    void cancel(const QString &id, Reply reply);
    void retry(const QString &id, Reply reply);
    /// `{removed: true}`.
    void dismiss(const QString &id, Reply reply);

    /// Emitted when a pump found nothing left to claim.
    Q_SIGNAL void idle();

private:
    using Done = std::function<void()>;
    using DocumentDone = std::function<void(bool ok, const QJsonValue &json, const QString &error)>;

    void pump();
    void finishPass();
    /// Runs `work` on the DB thread, then `done` here; once it has ended if a backup or restore
    /// runs. For what the current pass writes.
    void write(std::function<void(QSqlDatabase &)> work, Done done);
    void runPage(const jobs::ImportRow &row, Done done);
    void runRemotePage(const jobs::ImportRow &row, Done done);
    void runLocalPage(const jobs::ImportRow &row, Done done);
    void runFavoritePage(const jobs::ImportRow &row, Done done);
    void listFavoritePage(const jobs::ImportRow &row, const QString &userId, Done done);
    void fetchFavoriteDetails(const jobs::ImportRow &row, Done done);
    void saveFavoriteBatch(const jobs::ImportRow &row, Done done);
    struct DetailContext;
    void detailStep(std::shared_ptr<DetailContext> context, Done done);
    void finishDetails(std::shared_ptr<DetailContext> context, Done done);

    /// Applies `work` and commits the page in one transaction when the row can still take it.
    void applyPage(const jobs::ImportRow &row,
                   std::function<void(QSqlDatabase &, jobs::PageEffects &, jobs::PageCommit &)> work,
                   Done done);
    /// Marks the import failed. While the library can't store that (a full disk) the pass goes on
    /// and tries again after `m_retryMs`, unless the import is paused, cancelled or removed.
    void fail(const jobs::ImportRow &row, const QString &error, Done done);
    void document(const Params &params, int attempt, int delay, DocumentDone done);
    /// What to store for a request to `booru` that failed: why it can't be asked, or a code.
    QString errorFor(const UpstreamResult &upstream, const QString &booru) const;
    void noteChanged(const jobs::ImportRow &row, const jobs::PageEffects &effects);

    enum class Action { Pause, Resume, Cancel, Retry, Dismiss };
    void act(const QString &id, Action action, Reply reply);
    void runDb(Reply reply, std::function<Result(QSqlDatabase &)> work, bool kickAfter = false);
    void interruptIfCurrent(const QString &id);

    bool m_busy = false;
    bool m_stopped = false;
    bool m_interrupted = false;
    QString m_current; ///< The claimed import (the in-memory half of the lease).
    std::function<void()> m_deferred; ///< The `write` that waits; there is one pass at a time.
    int m_gapMs = 110;
    int m_retryMs = 1000;
};

} // namespace panbooru::backend
