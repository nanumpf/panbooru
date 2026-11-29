#include "backend.h"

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
    m_router.setMutationGate([this] { return m_maintenance; });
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
    installServices(*this);
    for (Service *s : m_services)
        s->registerRoutes(m_router);
    for (Service *s : m_services)
        s->start();
    return true;
}

void Backend::setSafeMode(bool on)
{
    if (m_safeMode.exchange(on) == on)
        return;
    for (const char *kind : {"safeMode", "albums", "items", "favorites", "saved"})
        emit changed(QString::fromLatin1(kind));
}

void Backend::shutdown()
{
    for (Service *s : m_services)
        s->stop();
    m_db.close();
}

} // namespace panbooru::backend
