#include "settingscontroller.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "backend/jobs/collectionimportservice.h"
#include "backend/library/itemservice.h"
#include "core/gelboorucredentials.h"

#include <QJsonObject>

using namespace panbooru;

void SettingsController::applyStatus(const QJsonValue &data)
{
    const QJsonObject o = data.toObject();
    const bool configured = o.value(QStringLiteral("configured")).toBool();
    const bool validated = o.value(QStringLiteral("validated")).toBool();
    const bool unavailable = o.value(QStringLiteral("unavailable")).toBool();
    if (configured == m_configured && validated == m_validated && unavailable == m_unavailable)
        return;
    m_configured = configured;
    m_validated = validated;
    m_unavailable = unavailable;
    emit stateChanged(); // the stored user id in `data` is deliberately dropped
}

void SettingsController::setBooru(const QString &booru)
{
    if (booru == m_booru)
        return;
    m_booru = booru;
    emit booruChanged();
    refresh();
}

void SettingsController::refresh()
{
    if (!appBackend())
        return;
    source()->settingsOn(m_booru, app::replyOn(this, [this, booru = m_booru](const backend::Result &r) {
        if (r.ok && booru == m_booru)
            applyStatus(r.data);
    }));
}

void SettingsController::setSaving(bool saving)
{
    if (m_saving == saving)
        return;
    m_saving = saving;
    emit savingChanged();
}

void SettingsController::store(const QString &userId, const QString &apiKey, bool validate)
{
    if (!appBackend() || m_validating || m_saving)
        return;
    if (validate) {
        m_validating = true;
        emit validatingChanged();
    } else {
        setSaving(true);
    }
    // Replies once the keychain write finished (it runs off the GUI thread).
    auto done = app::replyOn(this, [this, validate](const backend::Result &r) {
        if (validate) {
            m_validating = false;
            emit validatingChanged();
        } else {
            setSaving(false);
        }
        if (!r.ok) {
            if (validate)
                emit validationFailed(r.message);
            else
                emit saveFailed(r.message);
            return;
        }
        applyStatus(r.data);
        if (validate)
            emit credentialsValidated();
        else
            emit saved();
    });
    if (validate)
        source()->validateSettingsOn(m_booru, userId.trimmed(), apiKey, std::move(done));
    else
        source()->saveSettings(userId.trimmed(), apiKey, std::move(done));
}

void SettingsController::validate(const QString &userId, const QString &apiKey)
{
    store(userId, apiKey, true);
}

void SettingsController::save(const QString &userId, const QString &apiKey)
{
    store(userId, apiKey, false);
}

bool SettingsController::looksLikeCredentials(const QString &text) const
{
    return core::looksLikeGelbooruCredentials(text);
}

QVariantMap SettingsController::parseCredentials(const QString &text) const
{
    const auto parsed = core::parseGelbooruCredentials(text);
    if (!parsed)
        return {{QStringLiteral("ok"), false}};
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("userId"), parsed->userId},
            {QStringLiteral("apiKey"), parsed->apiKey}};
}

void SettingsController::clear()
{
    if (!appBackend() || m_validating || m_saving)
        return;
    setSaving(true);
    source()->clearSettingsOn(m_booru, app::replyOn(this, [this](const backend::Result &r) {
        setSaving(false);
        if (!r.ok) {
            emit clearFailed(r.message);
            return;
        }
        applyStatus(r.data);
        emit cleared();
    }));
}

void SettingsController::importFavorites(const QString &userId)
{
    auto *imports = service<backend::CollectionImportService>();
    if (!imports || m_importing)
        return;
    m_importing = true;
    emit importingChanged();
    imports->importGelbooruFavorites(userId, app::replyOn(this, [this](const backend::Result &r) {
        m_importing = false;
        emit importingChanged();
        if (r.ok)
            emit importStarted();
        else
            emit importFailed(r.message);
    }));
}

void SettingsController::loadRemovalId()
{
    if (!appBackend())
        return;
    auto *items = service<backend::library::ItemService>();
    if (!items)
        return;
    items->currentRemoval(app::replyOn(this, [this](const backend::Result &r) {
        emit removalIdLoaded(r.ok, r.data.toObject().value(QStringLiteral("removalId")).toString());
    }));
}

void SettingsController::componentComplete()
{
    if (!appBackend())
        setBackend(panbooru::app::AppContext::backendOf(this));
}

void SettingsController::backendChanged()
{
}
