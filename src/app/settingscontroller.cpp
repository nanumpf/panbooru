#include "settingscontroller.h"

#include "backendaccess.h"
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

void SettingsController::refresh()
{
    if (!app::appBackend())
        return;
    app::dispatch(this, QStringLiteral("GET"), QStringLiteral("/api/settings/gelbooru"), QJsonValue::Undefined,
                  [this](const backend::Result &r) {
                      if (r.ok)
                          applyStatus(r.data);
                  });
}

void SettingsController::post(const QString &path, const QString &userId, const QString &apiKey, bool validate)
{
    if (!app::appBackend())
        return;
    if (validate) {
        if (m_validating)
            return;
        m_validating = true;
        emit validatingChanged();
    }
    const QJsonObject body{{QStringLiteral("userId"), userId.trimmed()}, {QStringLiteral("apiKey"), apiKey}};
    app::dispatch(this, QStringLiteral("POST"), path, body, [this, validate](const backend::Result &r) {
        if (validate) {
            m_validating = false;
            emit validatingChanged();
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
}

void SettingsController::validate(const QString &userId, const QString &apiKey)
{
    post(QStringLiteral("/api/settings/gelbooru/validate"), userId, apiKey, true);
}

void SettingsController::save(const QString &userId, const QString &apiKey)
{
    post(QStringLiteral("/api/settings/gelbooru"), userId, apiKey, false);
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
    if (!app::appBackend())
        return;
    app::dispatch(this, QStringLiteral("DELETE"), QStringLiteral("/api/settings/gelbooru"),
                  QJsonValue::Undefined, [this](const backend::Result &r) {
                      if (!r.ok)
                          return;
                      applyStatus(r.data);
                      emit cleared();
                  });
}

void SettingsController::importFavorites(const QString &userId)
{
    if (!app::appBackend() || m_importing)
        return;
    m_importing = true;
    emit importingChanged();
    app::dispatch(this, QStringLiteral("POST"), QStringLiteral("/api/library/gelbooru-favorite-imports"),
                  QJsonObject{{QStringLiteral("userId"), userId}}, [this](const backend::Result &r) {
                      m_importing = false;
                      emit importingChanged();
                      if (r.ok)
                          emit importStarted();
                      else
                          emit importFailed(r.message);
                  });
}

void SettingsController::loadRemovalId()
{
    if (!app::appBackend())
        return;
    app::dispatch(this, QStringLiteral("PAGEDATA"), QStringLiteral("/settings"), QJsonValue::Undefined,
                  [this](const backend::Result &r) {
                      const QJsonObject layout = r.data.toObject().value(QStringLiteral("layout")).toObject();
                      emit removalIdLoaded(r.ok && layout.contains(QStringLiteral("removalId")),
                                           layout.value(QStringLiteral("removalId")).toString());
                  });
}
