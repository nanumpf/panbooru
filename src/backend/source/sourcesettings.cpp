#include "sourceservice.h"

#include "backend/secretstore.h"
#include "backend/source/booruregistry.h"
#include "core/postkey.h"

#include <QJsonObject>

// SourceService: the boorus' credential settings.

namespace panbooru::backend
{

namespace
{
constexpr int kMaxCredentialUserId = 64;
constexpr int kMaxCredentialApiKey = 256;

bool credentialsReadable(SecretStore &s, const BooruSecretKeys &keys)
{
    return s.readable(keys.userId) && s.readable(keys.apiKey);
}

bool credentialsValid(const QString &userId, const QString &apiKey)
{
    return !userId.isEmpty() && !apiKey.isEmpty() && userId.size() <= kMaxCredentialUserId &&
           apiKey.size() <= kMaxCredentialApiKey;
}

/// Writes both values or neither: a failed second write restores the first, so the source never
/// pairs a new user id with an old key (or the reverse).
bool replaceCredentials(SecretStore &s, const BooruSecretKeys &keys, const Credentials &next)
{
    const Credentials previous{s.get(keys.userId), s.get(keys.apiKey)};
    if (!s.set(keys.userId, next.userId))
        return false;
    if (s.set(keys.apiKey, next.apiKey))
        return true;
    if (previous.userId.isEmpty())
        s.remove(keys.userId);
    else
        s.set(keys.userId, previous.userId);
    return false;
}

/// Reads keys again whose read was denied or found the keychain locked (it may prompt). The
/// registry emits `changed` once they are in.
void retryKeys(Backend &backend)
{
    backend.secrets().retryUnreadable();
    if (auto *registry = backend.service<BooruRegistry>())
        registry->watchPendingKeys();
}

Credentials storedIn(SecretStore &s, const BooruSecretKeys &keys)
{
    return {s.get(keys.userId), s.get(keys.apiKey)};
}
} // namespace

QJsonObject SourceService::settingsJson(const QString &booru) const
{
    const BooruSecretKeys keys = secretKeys(booru);
    if (!credentialsReadable(backend().secrets(), keys))
        return QJsonObject{{"configured", false}, {"validated", false}, {"unavailable", true}};
    const Credentials c = storedIn(backend().secrets(), keys);
    if (!c.isComplete())
        return QJsonObject{{"configured", false}, {"validated", false}};
    const bool validated = backend().secrets().get(keys.validated) == QLatin1String("1");
    return QJsonObject{{"configured", true}, {"validated", validated}, {"userId", c.userId}};
}

void SourceService::settings(Reply reply)
{
    settingsOn(core::kGelbooru, std::move(reply));
}

void SourceService::settingsOn(const QString &booru, Reply reply)
{
    retryKeys(backend());
    reply(Result::success(settingsJson(booru)));
}

void SourceService::saveSettings(const QString &rawUserId, const QString &rawApiKey, Reply reply)
{
    const QString userId = rawUserId.trimmed();
    const QString apiKey = rawApiKey.trimmed();
    if (!credentialsValid(userId, apiKey)) {
        reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
        return;
    }
    // Unvalidated store (tests, tools). The app UI only uses validateSettings.
    const BooruSecretKeys keys = secretKeys(core::kGelbooru);
    backend().secrets().apply(
        [keys, next = Credentials{userId, apiKey}](SecretStore &s) {
            return replaceCredentials(s, keys, next) && s.set(keys.validated, QStringLiteral("0"));
        },
        this, [this, reply](bool ok) {
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be stored"));
            else
                reply(Result::success(settingsJson(core::kGelbooru)));
        });
}

void SourceService::clearSettings(Reply reply)
{
    clearSettingsOn(core::kGelbooru, std::move(reply));
}

void SourceService::clearSettingsOn(const QString &booru, Reply reply)
{
    auto *registry = backend().service<BooruRegistry>();
    if (booru != core::kGelbooru && (!registry || !registry->profile(booru))) {
        reply(Result::notFound(QStringLiteral("No such booru")));
        return;
    }
    const BooruSecretKeys keys = secretKeys(booru);
    backend().secrets().apply(
        [keys](SecretStore &s) {
            const bool user = s.remove(keys.userId);
            const bool key = s.remove(keys.apiKey);
            const bool validated = s.remove(keys.validated);
            return user && key && validated;
        },
        this, [this, booru, reply](bool ok) {
            if (auto *registry = backend().service<BooruRegistry>())
                registry->credentialsChanged();
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be removed"));
            else
                reply(Result::success(settingsJson(booru)));
        });
}

void SourceService::validateSettings(const QString &userId, const QString &apiKey, Reply reply)
{
    validateSettingsOn(core::kGelbooru, userId, apiKey, std::move(reply));
}

void SourceService::validateSettingsOn(const QString &booru, const QString &rawUserId,
                                       const QString &rawApiKey, Reply reply)
{
    std::optional<core::BooruProfile> profile;
    bool enabled = true;
    if (booru == core::kGelbooru)
        profile = m_client.profile();
    if (auto *registry = backend().service<BooruRegistry>()) {
        for (const BooruRegistry::Entry &e : registry->entries()) {
            if (e.profile.id == booru) {
                profile = e.profile;
                enabled = e.enabled;
            }
        }
    }
    if (!profile) {
        reply(Result::notFound(QStringLiteral("No such booru")));
        return;
    }
    if (!enabled) { // only its media may be asked for
        reply(Result::error(QStringLiteral("BOORU_UNAVAILABLE"),
                            profile->name + QStringLiteral(" is switched off")));
        return;
    }
    const BooruSecretKeys keys = secretKeys(booru);
    QString userId = rawUserId.trimmed();
    QString apiKey = rawApiKey.trimmed();
    const bool explicitCredentials = !userId.isEmpty() || !apiKey.isEmpty();
    if (explicitCredentials) {
        if (!credentialsValid(userId, apiKey)) {
            reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
            return;
        }
    } else {
        if (!credentialsReadable(backend().secrets(), keys)) {
            retryKeys(backend());
            reply(Result::error("SECRET_UNAVAILABLE",
                                  "The saved credentials could not be read from the keychain"));
            return;
        }
        const Credentials stored = storedIn(backend().secrets(), keys);
        if (!stored.isComplete()) {
            reply(Result::badRequest(QStringLiteral("No credentials are saved")));
            return;
        }
        userId = stored.userId;
        apiKey = stored.apiKey;
    }
    const Credentials probe{userId, apiKey};
    // Gelbooru's own client; another booru's is made for this one request (its stored key may be
    // missing, so `clientFor` may have none). The request carries only `probe`.
    std::unique_ptr<GelbooruClient> own;
    GelbooruClient *client = &m_client;
    if (booru != core::kGelbooru) {
        // The client is gone when the page arrives, so it can't ask for the ratings again; the
        // key check doesn't need them.
        profile->jsonRatings = false;
        own = std::make_unique<GelbooruClient>(backend(), *profile);
        client = own.get();
    }
    const QString name = profile->name;
    client->request(
        {{"s", "post"}, {"q", "index"}, {"limit", "1"}}, this,
        [this, reply, probe, keys, booru, name, explicitCredentials](UpstreamResult u) {
            // Removed while the check was out: its keys are deleted and must stay so.
            auto *registry = backend().service<BooruRegistry>();
            if (booru != core::kGelbooru && (!registry || !registry->profile(booru))) {
                reply(Result::notFound(QStringLiteral("No such booru")));
                return;
            }
            // A 200 with a JSON `success: false` body is how the API says "bad key".
            bool rejected = u.reason == UpstreamResult::Reason::Auth ||
                            u.reason == UpstreamResult::Reason::Invalid;
            if (u.ok && u.json.isObject()) {
                const QJsonObject o = u.json.toObject();
                rejected = o.value("success").isBool() && !o.value("success").toBool();
            }
            // The keychain writes run off this (the GUI) thread; the reply follows once they
            // finished.
            SecretStore &secrets = backend().secrets();
            if (u.ok && !rejected) {
                secrets.apply(
                    [probe, keys, explicitCredentials](SecretStore &s) {
                        if (explicitCredentials && !replaceCredentials(s, keys, probe))
                            return false;
                        s.set(keys.validated, QStringLiteral("1"));
                        return true;
                    },
                    this, [this, reply, booru](bool stored) {
                        if (auto *registry = backend().service<BooruRegistry>())
                            registry->credentialsChanged();
                        if (!stored)
                            reply(Result::error("SECRET_UNAVAILABLE",
                                                "Credentials could not be stored. The "
                                                "saved ones are still in use"));
                        else
                            reply(Result::success(settingsJson(booru)));
                    });
                return;
            }
            const Result failure =
                rejected ? Result::error("SOURCE_AUTH_REQUIRED",
                                         name + QStringLiteral(" rejected the credentials"))
                         : failureFor(u, name);
            if (explicitCredentials) {
                reply(failure);
                return;
            }
            secrets.apply(
                [keys](SecretStore &s) {
                    s.set(keys.validated, QStringLiteral("0"));
                    return true;
                },
                this, [reply, failure](bool) { reply(failure); });
        },
        &probe);
}

} // namespace panbooru::backend
