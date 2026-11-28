#pragma once

#include "backend/backend.h"
#include "backend/library/cover.h"
#include "backend/library/coverworker.h"

#include <functional>

namespace panbooru::backend
{

/// Albums, saved searches and their covers. Registers the legacy `/api/library/albums*`,
/// `/api/library/album-lookup`, `/api/library/saved-searches*` routes and the `/albums`,
/// `/albums/:id` and `/saved` page-data routes. Emits `Backend::changed("albums"|"saved")`.
class AlbumService : public Service
{
    Q_OBJECT
public:
    explicit AlbumService(Backend &backend);
    ~AlbumService() override;

    void registerRoutes(Router &router) override;

    /// Call after a post was added to an album: recalculates the automatic cover (no-op for manual
    /// or stopped covers).
    void refreshAutomaticCover(const QString &albumId);
    /// Call when a saved search was opened with fetched results (id + image file or bytes).
    void refreshSavedSearchCover(const QString &id, const QList<cover::Candidate> &results);

    collection::CoverWorker &covers() { return m_covers; }
    /// Tests inject a fixed clock.
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }
    qint64 now() const { return m_clock(); }

private:
    /// Wraps a page reply into `{layout, page}` using the shared layout providers.
    static Reply withLayout(Reply reply);
    /// Runs `work` on the DbThread, then replies on this thread. A successful result emits
    /// `Backend::changed` for each of `kinds`.
    void runDb(Reply reply, std::function<Result(QSqlDatabase &)> work,
               const QStringList &kinds = {}, std::function<void(const Result &)> after = {});

    collection::CoverWorker m_covers;
    std::function<qint64()> m_clock;
};

} // namespace panbooru::backend
