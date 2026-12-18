#include "booruscontroller.h"
#include "appcontext.h"

#include "backend/secretstore.h"
#include "backend/source/booruregistry.h"
#include "backend/source/boorusetup.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

using panbooru::backend::BooruRegistry;
using panbooru::backend::Result;

BoorusController::BoorusController(QObject *parent) : QObject(parent) {}

BoorusController::BoorusController(panbooru::backend::Backend *backend, QObject *parent)
    : BoorusController(parent)
{
    setBackend(backend);
}

BoorusController *BoorusController::create(QQmlEngine *engine, QJSEngine *)
{
    return new BoorusController(panbooru::app::AppContext::backendOf(engine));
}

BooruRegistry *BoorusController::registry() const
{
    return service<BooruRegistry>();
}

void BoorusController::backendChanged()
{
    for (const QMetaObject::Connection &c : std::as_const(m_connections))
        disconnect(c);
    m_connections.clear();
    if (BooruRegistry *r = registry())
        m_connections << connect(r, &BooruRegistry::changed, this, &BoorusController::refresh);
    if (panbooru::backend::Backend *backend = appBackend())
        m_connections << connect(backend, &panbooru::backend::Backend::changed, this,
                                 [this](const QString &kind) {
                                     if (kind == QLatin1String("safeMode"))
                                         refresh();
                                 });
    refresh();
}

void BoorusController::refresh()
{
    QVariantList boorus, usable;
    QHash<QString, QVariantMap> entries;
    QString defaultBooru;
    if (BooruRegistry *r = registry()) {
        panbooru::backend::SecretStore &secrets = appBackend()->secrets();
        const bool safe = appBackend()->safeMode();
        for (const BooruRegistry::Entry &e : r->entries()) {
            const QString &id = e.profile.id;
            const QString icon = e.iconPng.isEmpty()
                                     ? QString()
                                     : QStringLiteral("data:image/png;base64,") +
                                           QString::fromLatin1(e.iconPng.toBase64());
            const QVariantMap brief{{QStringLiteral("id"), id},
                                    {QStringLiteral("name"), e.profile.name},
                                    {QStringLiteral("icon"), icon}};
            entries.insert(id, brief);
            const panbooru::backend::BooruSecretKeys keys = panbooru::backend::secretKeys(id);
            const bool configured =
                secrets.readable(keys.userId) && secrets.readable(keys.apiKey) &&
                !secrets.get(keys.userId).isEmpty() && !secrets.get(keys.apiKey).isEmpty();
            QVariantMap full = brief;
            full.insert(QStringLiteral("enabled"), e.enabled);
            full.insert(QStringLiteral("isDefault"), e.isDefault);
            full.insert(QStringLiteral("needsKey"), e.profile.needsKey);
            full.insert(QStringLiteral("configured"), configured);
            full.insert(QStringLiteral("removable"),
                        id != panbooru::core::kGelbooru && !e.isDefault);
            boorus.append(full);
            if (r->usable(id, safe))
                usable.append(brief);
        }
        defaultBooru = r->defaultBooru(safe);
    }
    m_entries = entries;
    if (boorus == m_boorus && usable == m_usable && defaultBooru == m_default)
        return;
    m_boorus = boorus;
    m_usable = usable;
    m_default = defaultBooru;
    emit boorusChanged();
}

QVariantMap BoorusController::entry(const QString &id) const
{
    return m_entries.value(id);
}

panbooru::backend::Reply BoorusController::reportFailure()
{
    return panbooru::app::replyOn(this, [this](const Result &r) {
        if (!r.ok)
            emit failed(r.message);
        refresh();
    });
}

void BoorusController::add(const QString &address, const QString &userId, const QString &apiKey)
{
    auto *setup = service<panbooru::backend::BooruSetup>();
    if (!setup) {
        emit failed(tr("Boorus can't be added right now"));
        return;
    }
    if (m_busy) {
        emit failed(tr("Another booru is still being added"));
        return;
    }
    m_busy = true;
    emit busyChanged();
    const bool keyTyped = !userId.trimmed().isEmpty() || !apiKey.trimmed().isEmpty();
    setup->add(address, userId, apiKey,
               panbooru::app::replyOn(this, [this, keyTyped](const Result &r) {
                   m_busy = false;
                   emit busyChanged();
                   refresh();
                   if (r.ok)
                       emit added(r.data.toObject().value(QStringLiteral("id")).toString());
                   else if (r.code == QLatin1String("SOURCE_AUTH_REQUIRED") && !keyTyped)
                       emit keyRequired();
                   else
                       emit failed(r.message);
               }));
}

void BoorusController::validate(const QString &id, const QString &userId, const QString &apiKey)
{
    if (auto *source = service<panbooru::backend::SourceService>())
        source->validateSettingsOn(id, userId, apiKey, reportFailure());
}

void BoorusController::clearCredentials(const QString &id)
{
    if (auto *source = service<panbooru::backend::SourceService>())
        source->clearSettingsOn(id, reportFailure());
}

void BoorusController::setEnabled(const QString &id, bool on)
{
    if (BooruRegistry *r = registry())
        r->setEnabled(id, on, reportFailure());
}

void BoorusController::setDefault(const QString &id)
{
    if (BooruRegistry *r = registry())
        r->setDefault(id, reportFailure());
}

void BoorusController::remove(const QString &id)
{
    if (BooruRegistry *r = registry())
        r->remove(id, reportFailure());
}
