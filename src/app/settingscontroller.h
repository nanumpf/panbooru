#pragma once

#include <QQmlParserStatus>

#include "backend/source/sourceservice.h"
#include "backendaccess.h"

#include <QJsonValue>
#include <QObject>
#include <QQmlEngine>
#include <QVariantMap>

/// A booru's credential settings (`booru`, Gelbooru unless set) and the Gelbooru favorites
/// import. Credentials only flow
/// QML -> backend: the stored user id and API key are never exposed here (only whether they are
/// configured / validated), and nothing is logged.
///
///   SettingsController { id: settings; onCredentialsValidated: ...; onValidationFailed: m => ... }
///   settings.refresh(); settings.validate(userId, apiKey); settings.clear()
///   settings.parseCredentials("&api_key=..&user_id=..") -> {ok, userId, apiKey}
///
/// Stored credentials are only ever replaced by `validate` after Gelbooru accepted them; a failed
/// or partial entry leaves the working ones untouched.
class SettingsController : public QObject, public panbooru::app::BackendClient, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    /// The booru whose credentials these are (a core::PostKey booru id; "gelbooru" by default).
    /// Changing it reads that booru's status.
    Q_PROPERTY(QString booru READ booru WRITE setBooru NOTIFY booruChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY stateChanged)
    Q_PROPERTY(bool validated READ validated NOTIFY stateChanged)
    /// The OS key store cannot be used.
    Q_PROPERTY(bool unavailable READ unavailable NOTIFY stateChanged)
    /// Checking credentials with Gelbooru, then storing them (until the keychain write finished).
    Q_PROPERTY(bool validating READ validating NOTIFY validatingChanged)
    /// Storing or clearing credentials without a check (the keychain write runs in the background).
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(bool importing READ importing NOTIFY importingChanged)
public:
    explicit SettingsController(QObject *parent = nullptr) : QObject(parent) {}
    explicit SettingsController(panbooru::backend::Backend *backend, QObject *parent = nullptr)
        : SettingsController(parent)
    {
        setBackend(backend);
    }
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    QString booru() const { return m_booru; }
    void setBooru(const QString &booru);
    bool configured() const { return m_configured; }
    bool validated() const { return m_validated; }
    bool unavailable() const { return m_unavailable; }
    bool validating() const { return m_validating; }
    bool saving() const { return m_saving; }
    bool importing() const { return m_importing; }

    /// Reads the stored status (no secrets).
    Q_INVOKABLE void refresh();
    /// Checks the credentials with the booru and stores them when they work.
    Q_INVOKABLE void validate(const QString &userId, const QString &apiKey);
    /// Stores Gelbooru credentials without checking them (whatever `booru` is). Deliberately not
    /// callable from QML: the UI replaces credentials only through `validate`.
    void save(const QString &userId, const QString &apiKey);
    /// True when `text` is (part of) Gelbooru's `&api_key=..&user_id=..` string.
    Q_INVOKABLE bool looksLikeCredentials(const QString &text) const;
    /// Splits Gelbooru's credential string into {ok, userId, apiKey}; ok=false when incomplete.
    /// Only echoes what the user just entered; stored values are never returned.
    Q_INVOKABLE QVariantMap parseCredentials(const QString &text) const;
    /// Removes the stored credentials (`cleared`, or `clearFailed` when the keychain refused).
    Q_INVOKABLE void clear();
    /// Starts the background import of the favorites of Gelbooru account `userId`.
    Q_INVOKABLE void importFavorites(const QString &userId);
    /// Looks up the removal the global Undo can still restore (emits `removalIdLoaded`; the id is "" when none).
    Q_INVOKABLE void loadRemovalId();

signals:
    void booruChanged();
    void stateChanged();
    void validatingChanged();
    void savingChanged();
    void importingChanged();
    void credentialsValidated();
    void validationFailed(const QString &message);
    void saved();
    void saveFailed(const QString &message);
    void cleared();
    void clearFailed(const QString &message);
    void importStarted();
    void importFailed(const QString &message);
    void removalIdLoaded(bool ok, const QString &removalId);

protected:
    void backendChanged() override;

private:
    void applyStatus(const QJsonValue &data);
    void store(const QString &userId, const QString &apiKey, bool validate);
    void setSaving(bool saving);
    panbooru::backend::SourceService *source() const
    {
        return service<panbooru::backend::SourceService>();
    }

    QString m_booru = QStringLiteral("gelbooru");
    bool m_configured = false;
    bool m_validated = false;
    bool m_unavailable = false;
    bool m_validating = false;
    bool m_saving = false;
    bool m_importing = false;
};
