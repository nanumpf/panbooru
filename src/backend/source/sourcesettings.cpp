#include "sourceservice.h"

#include "backend/secretstore.h"

#include <QJsonObject>

// SourceService: Gelbooru's credential settings.

namespace panbooru::backend
{

namespace
{
constexpr int kMaxCredentialUserId = 64;
constexpr int kMaxCredentialApiKey = 256;
} // namespace

namespace
{
bool credentialsReadable(SecretStore &s)
{
    return s.readable(gelbooru_keys::userId) && s.readable(gelbooru_keys::apiKey);
}
} // namespace

QJsonObject SourceService::settingsJson() const
{
    if (!credentialsReadable(backend().secrets()))
        return QJsonObject{{"configured", false}, {"validated", false}, {"unavailable", true}};
    const Credentials c = m_client.storedCredentials();
    if (!c.isComplete())
        return QJsonObject{{"configured", false}, {"validated", false}};
    const bool validated = backend().secrets().get(gelbooru_keys::validated) == QLatin1String("1");
    return QJsonObject{{"configured", true}, {"validated", validated}, {"userId", c.userId}};
}

void SourceService::settings(Reply reply)
{
    // Opening Settings retries a keychain read that was denied or cancelled (it may prompt).
    backend().secrets().retryUnreadable();
    reply(Result::success(settingsJson()));
}

namespace
{
bool credentialsValid(const QString &userId, const QString &apiKey)
{
    return !userId.isEmpty() && !apiKey.isEmpty() && userId.size() <= kMaxCredentialUserId &&
           apiKey.size() <= kMaxCredentialApiKey;
}
} // namespace

namespace
{
/// Writes both values or neither: a failed second write restores the first, so the source never
/// pairs a new user id with an old key (or the reverse).
bool replaceCredentials(SecretStore &s, const Credentials &next)
{
    const Credentials previous{s.get(gelbooru_keys::userId), s.get(gelbooru_keys::apiKey)};
    if (!s.set(gelbooru_keys::userId, next.userId))
        return false;
    if (s.set(gelbooru_keys::apiKey, next.apiKey))
        return true;
    if (previous.userId.isEmpty())
        s.remove(gelbooru_keys::userId);
    else
        s.set(gelbooru_keys::userId, previous.userId);
    return false;
}
} // namespace

void SourceService::saveSettings(const QString &rawUserId, const QString &rawApiKey, Reply reply)
{
    const QString userId = rawUserId.trimmed();
    const QString apiKey = rawApiKey.trimmed();
    if (!credentialsValid(userId, apiKey)) {
        reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
        return;
    }
    // Unvalidated store (tests, tools). The app UI only uses validateSettings.
    backend().secrets().apply(
        [next = Credentials{userId, apiKey}](SecretStore &s) {
            return replaceCredentials(s, next) && s.set(gelbooru_keys::validated, QStringLiteral("0"));
        },
        this, [this, reply](bool ok) {
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be stored"));
            else
                reply(Result::success(settingsJson()));
        });
}

void SourceService::clearSettings(Reply reply)
{
    backend().secrets().apply(
        [](SecretStore &s) {
            const bool user = s.remove(gelbooru_keys::userId);
            const bool key = s.remove(gelbooru_keys::apiKey);
            const bool validated = s.remove(gelbooru_keys::validated);
            return user && key && validated;
        },
        this, [this, reply](bool ok) {
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be removed"));
            else
                reply(Result::success(settingsJson()));
        });
}

void SourceService::validateSettings(const QString &rawUserId, const QString &rawApiKey, Reply reply)
{
    QString userId = rawUserId.trimmed();
    QString apiKey = rawApiKey.trimmed();
    const bool explicitCredentials = !userId.isEmpty() || !apiKey.isEmpty();
    if (explicitCredentials) {
        if (!credentialsValid(userId, apiKey)) {
            reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
            return;
        }
    } else {
        if (!credentialsReadable(backend().secrets())) {
            backend().secrets().retryUnreadable();
            reply(Result::error("SECRET_UNAVAILABLE",
                                  "The saved credentials could not be read from the keychain"));
            return;
        }
        const Credentials stored = m_client.storedCredentials();
        if (!stored.isComplete()) {
            reply(Result::badRequest(QStringLiteral("No credentials are saved")));
            return;
        }
        userId = stored.userId;
        apiKey = stored.apiKey;
    }
    const Credentials probe{userId, apiKey};
    m_client.request({{"s", "post"}, {"q", "index"}, {"limit", "1"}}, this,
                     [this, reply, probe, explicitCredentials](UpstreamResult u) {
                         // A 200 with a JSON `success: false` body is how the API says "bad key".
                         bool rejected = u.reason == UpstreamResult::Reason::Auth ||
                                         u.reason == UpstreamResult::Reason::Invalid;
                         if (u.ok && u.json.isObject()) {
                             const QJsonObject o = u.json.toObject();
                             rejected = o.value("success").isBool() && !o.value("success").toBool();
                         }
                         // The keychain writes run off this (the GUI) thread; the reply
                         // follows once they finished.
                         SecretStore &secrets = backend().secrets();
                         if (u.ok && !rejected) {
                             secrets.apply(
                                 [probe, explicitCredentials](SecretStore &s) {
                                     if (explicitCredentials && !replaceCredentials(s, probe))
                                         return false;
                                     s.set(gelbooru_keys::validated, QStringLiteral("1"));
                                     return true;
                                 },
                                 this, [this, reply](bool stored) {
                                     if (!stored)
                                         reply(Result::error("SECRET_UNAVAILABLE",
                                                             "Credentials could not be stored. The "
                                                             "saved ones are still in use"));
                                     else
                                         reply(Result::success(settingsJson()));
                                 });
                             return;
                         }
                         const Result failure =
                             rejected ? Result::error("SOURCE_AUTH_REQUIRED",
                                                      "Gelbooru rejected the credentials")
                                      : failureFor(u);
                         if (explicitCredentials) {
                             reply(failure);
                             return;
                         }
                         secrets.apply(
                             [](SecretStore &s) {
                                 s.set(gelbooru_keys::validated, QStringLiteral("0"));
                                 return true;
                             },
                             this, [reply, failure](bool) { reply(failure); });
                     },
                     &probe);
}

} // namespace panbooru::backend
