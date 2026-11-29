#pragma once

#include "backend/router.h"
#include "backend/net/safefetcher.h"
#include "backend/ratingregistry.h"
#include "backend/secretstore.h"
#include "store/dbthread.h"

#include <QDir>
#include <QObject>
#include <atomic>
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

/// A backend service. Services are constructed with the Backend and may start work (job queues)
/// in `start()` once the DB is open. Callers reach them with `Backend::service<T>()` and call
/// their typed methods; replies arrive on the GUI thread.
class Service : public QObject
{
    Q_OBJECT
public:
    explicit Service(Backend &backend);
    /// Legacy: services not yet converted to typed calls still register router paths.
    virtual void registerRoutes(Router &) {}
    virtual void start() {}
    /// Stop claiming new work; let in-flight work finish. Called at quit.
    virtual void stop() {}

protected:
    Backend &backend() const { return m_backend; }
    /// True (and `reply` answered with Result::maintenance()) while a backup or restore runs.
    /// Every library write checks this first.
    bool refuseWrite(const Reply &reply) const;

private:
    Backend &m_backend;
};

/// In-process facade that owns the DB thread, router, secret store and services. No HTTP.
/// Services are added by `Backend::addService<T>()`; `src/backend/services.cpp` is the single
/// list of services (`installServices`) — each service owner adds one line there.
class Backend : public QObject
{
    Q_OBJECT
public:
    explicit Backend(const DataPaths &paths, std::unique_ptr<SecretStore> secrets = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    /// Opens and migrates the database, constructs services, registers routes, starts services.
    bool open(QString *error = nullptr);
    /// Stops services, drains the DB thread.
    void shutdown();

    const DataPaths &paths() const { return m_paths; }
    store::DbThread &db() { return m_db; }
    Router &router() { return m_router; }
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

    /// True while a backup or restore runs: library writes are refused (router gate) and job
    /// queues must not start new work. Services watch `maintenanceChanged`.
    bool inMaintenance() const { return m_maintenance; }
    void setMaintenance(bool on)
    {
        if (m_maintenance == on)
            return;
        m_maintenance = on;
        emit maintenanceChanged(on);
    }
    Q_SIGNAL void maintenanceChanged(bool on);

    /// Safe mode of the held workspace (docs/SAFE-MODE-PLAN.md): while true, services hand out
    /// only General-rated content and albums marked "Show in safe mode". Readable from any
    /// thread. Set by the workspace service when a workspace is claimed or created; the app sets
    /// it to true at boot so that nothing unfiltered is served before a workspace is held. Tests
    /// leave it false. A change emits `changed` for every kind of library data, plus "safeMode".
    bool safeMode() const { return m_safeMode.load(); }
    void setSafeMode(bool on);
    /// Ratings of remote posts handed out by the source service (for `r:` media and covers).
    RatingRegistry &ratings() { return m_ratings; }

    /// Emitted by services when library data changed; QML refreshes without polling.
    /// `kind`: "favorites", "albums", "saved", "jobs", "imports", "workspaces", "items",
    /// "safeMode".
    Q_SIGNAL void changed(const QString &kind);

private:
    DataPaths m_paths;
    store::DbThread m_db;
    Router m_router;
    std::unique_ptr<SecretStore> m_secrets;
    std::unique_ptr<SafeFetcher> m_fetcher;
    QList<Service *> m_services;
    bool m_maintenance = false;
    std::atomic_bool m_safeMode{false};
    RatingRegistry m_ratings;
};

/// Constructs every service. Defined in services.cpp.
void installServices(Backend &backend);

} // namespace panbooru::backend
