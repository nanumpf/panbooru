#include "backend.h"

#include "backend/library/removal.h"

#include <QDateTime>

namespace panbooru::backend
{

void DataPaths::ensure() const
{
    for (const QString &d : {root, cache, originals(), derivatives(), coverPreviews(), tmp()})
        QDir().mkpath(d);
}

Service::Service(Backend &backend) : QObject(&backend), m_backend(backend) {}

bool Service::refuseWrite(const Reply &reply) const
{
    if (!m_backend.inMaintenance())
        return false;
    reply(Result::maintenance());
    return true;
}

Backend::Backend(const DataPaths &paths, std::unique_ptr<SecretStore> secrets, QObject *parent)
    : QObject(parent), m_paths(paths), m_db(this), m_secrets(std::move(secrets))
{
    if (!m_secrets)
        m_secrets = makeDefaultSecretStore(paths.root);
}

Backend::~Backend()
{
    shutdown();
}

bool Backend::open(QString *error)
{
    m_paths.ensure();
    if (!m_db.open(m_paths.database(), error))
        return false;
    m_db.run([](QSqlDatabase &db) { RemoteMedia::prune(db, QDateTime::currentMSecsSinceEpoch()); });
    installServices(*this);
    for (Service *s : m_services)
        s->start();
    return true;
}

void Backend::setMaintenance(bool on)
{
    if (m_maintenance == on)
        return;
    m_maintenance = on;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (on)
        m_maintenanceSince = now;
    else
        m_db.run([since = m_maintenanceSince, now](QSqlDatabase &db) {
            library::extendRemovals(db, since, now);
        });
    emit maintenanceChanged(on);
}

void Backend::setSafeMode(bool on)
{
    if (m_safeMode.exchange(on) == on)
        return;
    for (const char *kind : {"safeMode", "albums", "items", "favorites", "saved"})
        emit changed(QString::fromLatin1(kind));
}

core::BlacklistList Backend::blacklist() const
{
    QMutexLocker lock(&m_blacklistMutex);
    return m_blacklist;
}

QString Backend::blacklistWorkspace() const
{
    QMutexLocker lock(&m_blacklistMutex);
    return m_blacklistWorkspace;
}

void Backend::setBlacklist(const QString &workspaceId, const core::BlacklistList &list)
{
    {
        QMutexLocker lock(&m_blacklistMutex);
        if (m_blacklistWorkspace == workspaceId && m_blacklist == list)
            return;
        m_blacklistWorkspace = workspaceId;
        m_blacklist = list;
    }
    emit changed(QStringLiteral("blacklist"));
}

void Backend::shutdown()
{
    if (!m_servicesStopped) {
        m_servicesStopped = true;
        for (Service *s : m_services)
            s->stop();
    }
    m_db.close();
}

void Backend::shutdownGracefully(std::function<void()> done)
{
    if (m_servicesStopped) {
        done();
        return;
    }
    // One service after another, in installation order.
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [this, next, done = std::move(done)](int index) {
        if (index >= int(m_services.size())) {
            m_servicesStopped = true;
            done();
            return;
        }
        m_services.at(index)->stopGracefully([next, index] { (*next)(index + 1); });
    };
    (*next)(0);
}

} // namespace panbooru::backend
