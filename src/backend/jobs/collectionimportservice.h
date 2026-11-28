#pragma once

#include "backend/backend.h"
#include "backend/jobs/collectionimportstore.h"
#include "backend/net/safefetcher.h"
#include "backend/source/gelbooruclient.h"

#include <QJsonValue>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// Collection imports: add or remove a search result (Gelbooru, saved search, a favorites list
/// or an album) or a Gelbooru favorites list into Favorites or an album (docs/NATIVE-PLAN.md
/// section 7, item 2). Port of `collection-import.ts`.
///
/// Routes (legacy paths and shapes, docs/api/imports):
///   POST /api/library/imports                       {operation?, destination, albumId?, source,
///        sourceAlbumId?, query?, rating?, media?, sort?, postedFrom?, postedTo?, timeZone?,
///        excludedIds?, seed?}                       -> {import}
///   POST /api/library/gelbooru-favorite-imports     {userId}          -> {import}
///   POST /api/library/gelbooru-favorite-imports/remove                -> {removed, cancelled}
///   POST /api/library/imports/pause-all | resume-all                  -> {imports}
///   GET  /api/library/imports/:id                                     -> {import}
///   POST /api/library/imports/:id/(pause|resume|cancel|retry|dismiss) -> {import} | {removed}
/// There is no list route; `GET /api/library/jobs` embeds `jobs::listImports(db)` as `imports`.
///
/// Execution: one page (20 posts) at a time, oldest queued import first. The page's effects and
/// its cursor are committed in ONE transaction after the upstream read, so a crash anywhere
/// leaves the page either fully applied or not at all (exactly-once additions). The 60 s lease of
/// the legacy queue is a startup recovery step plus the in-memory claim (`m_current`); the
/// persisted columns stay. Emits `Backend::changed("imports")` on every change, plus
/// "favorites"/"albums"/"items"/"jobs" when a page changed memberships.
class CollectionImportService : public Service
{
    Q_OBJECT
public:
    explicit CollectionImportService(Backend &backend);
    ~CollectionImportService() override;

    void registerRoutes(Router &router) override;
    void start() override;
    void stop() override;

    /// Gap between post detail requests of a favorites import (rate limit), default 110 ms.
    void setRequestGapMs(int ms) { m_gapMs = ms; }
    /// First wait before retrying a failed favorites request; doubles each time. Default 1000 ms.
    void setRetryDelayMs(int ms) { m_retryMs = ms; }
    bool busy() const { return m_busy; }
    /// Looks for work now (after a create/resume, or once maintenance ended).
    void kick();

    /// Emitted when a pump found nothing left to claim.
    Q_SIGNAL void idle();

private:
    using Done = std::function<void()>;
    using DocumentDone = std::function<void(bool ok, const QJsonValue &json, const QString &error)>;

    void pump();
    void finishPass();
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
    void fail(const jobs::ImportRow &row, const QString &error, Done done);
    void document(const Params &params, int attempt, int delay, DocumentDone done);
    static QString errorFor(const UpstreamResult &upstream);
    void noteChanged(const jobs::ImportRow &row, const jobs::PageEffects &effects);

    void runDb(Reply reply, std::function<Result(QSqlDatabase &)> work, bool kickAfter = false);
    void interruptIfCurrent(const QString &id);
    GelbooruClient *client() const;

    bool m_busy = false;
    bool m_stopped = false;
    bool m_interrupted = false;
    QString m_current; ///< The claimed import (the in-memory half of the lease).
    int m_gapMs = 110;
    int m_retryMs = 1000;
};

} // namespace panbooru::backend
