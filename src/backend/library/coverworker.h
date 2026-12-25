#pragma once

#include "backend/backend.h"
#include "backend/library/cover.h"
#include "backend/library/coverstate.h"

#include <QHash>
#include <QObject>

#include <deque>
#include <functional>
#include <memory>

namespace panbooru::backend::collection
{

/// Automatic and manual cover work that touches image files (port of the async half of
/// `collections.ts`). Database steps run on the DbThread, image decoding on the global thread pool;
/// work for one album or saved search is serialized, different ones run side by side. Lives on the
/// GUI thread.
class CoverWorker : public QObject
{
    Q_OBJECT
public:
    explicit CoverWorker(Backend &backend, QObject *parent = nullptr);

    /// Run after a post is added to an album. Manual covers and stopped automatic covers stay put.
    void refreshAlbum(const QString &albumId);

    /// Saved-search covers recalculate when an open has fetched results. The primary is the first
    /// usable result and is never replaced; supports change only while the cover is automatic and
    /// `cover_auto_stopped` is clear, and only when at least four distinct images can be sampled.
    void refreshSavedSearch(const QString &id, const QList<cover::Candidate> &results);

    /// Makes sure every slot of a manual cover has a preview file (for items that later leave the
    /// library), then releases previews nothing references.
    /// `refs` (by slot): media refs of posts that are not in the library, whose picture is asked for.
    void persistManualPreviews(CoverTable table, const QString &id, const QStringList &slotIds,
                               const QHash<QString, QString> &refs = {});

    /// One of a saved search's first results.
    struct Sample {
        QString slot; ///< post key
        QString ref;  ///< media ref of its picture
        CoverPost post;
    };
    /// Stores the pictures of up to four `samples` as the cover of a saved search that has none
    /// (`wantsSampledCover`). A picture that can't be made is left out; when one could not be
    /// fetched just now nothing is stored, and a later call may try again.
    void fillSavedSearch(const QString &id, const QList<Sample> &samples);

    bool idle() const { return m_pending == 0; }

    /// A cover changed in the database (`kind` is the Backend::changed kind).
    Q_SIGNAL void coverChanged(const QString &kind);
    /// All queued work finished.
    Q_SIGNAL void settled();

private:
    using Job = std::function<void(std::function<void()> done)>;
    struct Chain {
        bool running = false;
        std::deque<Job> queue;
    };
    struct Plan;

    void enqueue(const QString &key, Job job);
    void pump(const QString &key);
    /// Image work off the GUI thread, then `then` back on it.
    void onPool(std::function<void()> work, std::function<void()> then);
    void commit(CoverTable table, const QString &id, std::shared_ptr<Plan> plan,
                std::function<void()> done);

    Backend &m_backend;
    QHash<QString, Chain> m_chains;
    int m_pending = 0;
};

} // namespace panbooru::backend::collection
