#pragma once

#include "backend/media/remotemedia.h"
#include "backend/net/safefetcher.h"
#include "backend/posthashes.h"
#include "backend/ratingregistry.h"
#include "backend/result.h"
#include "backend/secretstore.h"
#include "core/blacklist.h"
#include "store/dbthread.h"

#include <QDir>
#include <QMutex>
#include <QObject>
#include <atomic>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// Paths of the on-disk library (docs/NATIVE-PLAN.md section 4).
struct DataPaths {
    QString root; ///< <AppData>/Panbooru
    QString cache; ///< <Cache>/Panbooru (disposable)
    QString database() const { return root + "/library.sqlite"; }
    QString originals() const { return root + "/originals"; }
    QString derivatives() const { return root + "/derivatives"; }
    QString coverPreviews() const { return root + "/cover-previews"; }
    QString tmp() const { return root + "/tmp"; }
    void ensure() const;
};

class Backend;

/// One fine-grained library change, emitted next to the coarse `Backend::changed(kind)` (always
/// before it, from the same call) so views can patch themselves instead of reloading.
struct LibraryDelta {
    enum class Kind {
        FavoriteAdded,    ///< itemId, remoteId (the post key that was favorited)
        FavoriteRemoved,  ///< itemId, remoteId (the item's own post key)
        AlbumItemAdded,   ///< albumId, itemId
        AlbumItemRemoved, ///< albumId, itemId
        ItemUpdated,      ///< itemId: its media or metadata changed (an original arrived)
    };
    Kind kind = Kind::ItemUpdated;
    QString itemId;
    QString remoteId; ///< A post key (core::PostKey), not a bare id.
    QString albumId;
};

/// A backend service. Services are constructed with the Backend and may start work (job queues)
/// in `start()` once the DB is open. Callers reach them with `Backend::service<T>()` and call
/// their typed methods; replies arrive on the GUI thread.
class Service : public QObject
{
    Q_OBJECT
public:
    explicit Service(Backend &backend);
    virtual void start() {}
    /// Stop now: no new work; abort what runs and persist it for the next start. Called when the
    /// Backend is destroyed (the event loop may be gone). Must not spin an event loop.
    virtual void stop() {}
    /// Graceful stop while the event loop still runs: let in-flight work finish for a while,
    /// then stop. Calls `done` once, on this thread. The default stops at once.
    virtual void stopGracefully(std::function<void()> done)
    {
        stop();
        done();
    }

protected:
    Backend &backend() const { return m_backend; }
    /// True (and `reply` answered with Result::maintenance()) while a backup or restore runs.
    /// Every library write checks this first.
    bool refuseWrite(const Reply &reply) const;

private:
    Backend &m_backend;
};

/// In-process facade that owns the DB thread, secret store and services. No HTTP.
/// Services are added by `Backend::addService<T>()`; `src/backend/services.cpp` is the single
/// list of services (`installServices`) — each service owner adds one line there.
class Backend : public QObject
{
    Q_OBJECT
public:
    explicit Backend(const DataPaths &paths, std::unique_ptr<SecretStore> secrets = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    /// Opens and migrates the database, constructs services, starts services.
    bool open(QString *error = nullptr);
    /// Stops services, drains the DB thread.
    void shutdown();
    /// Graceful shutdown on a running event loop: services finish or persist their work, then
    /// `done` runs (the app quits there). `shutdown()` afterwards only drains the DB thread.
    void shutdownGracefully(std::function<void()> done);

    const DataPaths &paths() const { return m_paths; }
    store::DbThread &db() { return m_db; }
    SecretStore &secrets() { return *m_secrets; }
    /// The one network gateway. Installed by the source service; tests may replace it.
    SafeFetcher *fetcher() const { return m_fetcher.get(); }
    void setFetcher(std::unique_ptr<SafeFetcher> fetcher) { m_fetcher = std::move(fetcher); }

    /// Lookup by type for cross-service calls (e.g. library -> source). Null if not installed.
    template <class T> T *service() const
    {
        for (Service *s : m_services)
            if (auto *t = qobject_cast<T *>(s))
                return t;
        return nullptr;
    }
    template <class T> T *addService()
    {
        auto *s = new T(*this);
        m_services.append(s);
        return s;
    }

    /// True while a backup or restore runs: library writes are refused (Service::refuseWrite) and job
    /// queues must not start new work. Services watch `maintenanceChanged`. The time it took does not
    /// count for the removal that can be undone (library::extendRemovals); that is stored before any
    /// work that waited for the end.
    bool inMaintenance() const { return m_maintenance; }
    void setMaintenance(bool on);
    Q_SIGNAL void maintenanceChanged(bool on);

    /// Safe mode of the held workspace (docs/SAFE-MODE-PLAN.md): while true, services hand out
    /// only General-rated content and albums marked "Show in safe mode". Readable from any
    /// thread. Set by the workspace service when a workspace is claimed or created; the app sets
    /// it to true at boot so that nothing unfiltered is served before a workspace is held. Tests
    /// leave it false. A change emits `changed` for every kind of library data, plus "safeMode".
    bool safeMode() const { return m_safeMode.load(); }
    void setSafeMode(bool on);
    /// Tag blacklist of the held workspace (docs/features/tag-blacklist.md): the effective list
    /// (core::effectiveList of the global list, the workspace's switch and its own list).
    /// Readable from any thread. Empty until a workspace is claimed. Set only by
    /// BlacklistService (on the DB thread) when a workspace is opened or created and after every
    /// save that changes it; a change emits `changed("blacklist")`.
    core::BlacklistList blacklist() const;
    /// The workspace whose list `blacklist()` is (empty before the first claim).
    QString blacklistWorkspace() const;
    void setBlacklist(const QString &workspaceId, const core::BlacklistList &list);
    /// Ratings of remote posts handed out by the source service (for `r:` media and covers).
    RatingRegistry &ratings() { return m_ratings; }
    /// md5 of the remote posts the source service handed out, by post key.
    PostHashes &postHashes() { return m_postHashes; }
    /// URLs behind the remote media refs QML holds.
    RemoteMedia &remoteMedia() { return m_remote; }

    /// Emitted by services when library data changed; QML refreshes without polling.
    /// `kind`: "favorites", "albums", "saved", "jobs", "imports", "workspaces", "items", "tagCheck",
    /// "safeMode", "blacklist" (the held workspace's effective blacklist changed; may be emitted
    /// from the DB thread like the others).
    Q_SIGNAL void changed(const QString &kind);
    /// Emitted on the GUI thread just before the matching `changed`.
    Q_SIGNAL void delta(const panbooru::backend::LibraryDelta &change);

private:
    DataPaths m_paths;
    store::DbThread m_db;
    std::unique_ptr<SecretStore> m_secrets;
    std::unique_ptr<SafeFetcher> m_fetcher;
    QList<Service *> m_services;
    bool m_maintenance = false;
    qint64 m_maintenanceSince = 0; ///< When it began (ms since the epoch).
    bool m_servicesStopped = false;
    std::atomic_bool m_safeMode{false};
    mutable QMutex m_blacklistMutex;
    QString m_blacklistWorkspace;
    core::BlacklistList m_blacklist;
    RatingRegistry m_ratings;
    PostHashes m_postHashes;
    RemoteMedia m_remote{m_db};
};

/// Constructs every service. Defined in services.cpp.
void installServices(Backend &backend);

} // namespace panbooru::backend

Q_DECLARE_METATYPE(panbooru::backend::LibraryDelta)
