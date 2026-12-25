#pragma once

#include "backend/net/safefetcher.h"
#include "core/booruprofile.h"

#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>
#include <chrono>
#include <functional>

namespace panbooru::backend
{

class Backend;
class SecretStore;

/// Keys under which the Gelbooru settings live in the `SecretStore`.
namespace gelbooru_keys
{
inline const QString userId = QStringLiteral("gelbooru.userId");
inline const QString apiKey = QStringLiteral("gelbooru.apiKey");
inline const QString validated = QStringLiteral("gelbooru.validated"); ///< "1" or "0"
} // namespace gelbooru_keys

/// Keys under which one booru's settings live in the `SecretStore`: Gelbooru's are
/// `gelbooru_keys`, another booru's `booru.<id>.userId`, `booru.<id>.apiKey` and
/// `booru.<id>.validated` ("1" or "0").
struct BooruSecretKeys {
    QString userId, apiKey, validated;
};
BooruSecretKeys secretKeys(const QString &booru);

struct Credentials {
    QString userId;
    QString apiKey;
    bool isComplete() const { return !userId.isEmpty() && !apiKey.isEmpty(); }
};

struct UpstreamResult {
    enum class Reason {
        None,
        Auth,        ///< 401/403, or an error reply about authentication (often with 200)
        Invalid,     ///< HTML, malformed JSON or XML, unexpected status
        RateLimited, ///< 429/5xx or the fetcher's backoff
        Unavailable, ///< network, timeout, policy
        Credentials, ///< stored credentials partial or unreadable (keychain): nothing was sent
    };
    bool ok = false;
    /// XML replies arrive converted to Gelbooru's JSON shape (`dapiXmlToJson`); for `requestXml`
    /// only when the body is dapi posts or tags.
    QJsonValue json;
    QByteArray raw; ///< The body of a successful `requestXml`.
    Reason reason = Reason::None;
    /// Reason::Auth because the body itself is an authentication error (a dapi `<error>` or a
    /// bare JSON string about authentication), whatever the status; false for a 401/403 with
    /// any other body.
    bool authReply = false;
    qint64 retryAfterMs = 0;
};

using Params = QList<QPair<QString, QString>>;

/// Builds and sends one Gelbooru-engine booru's dapi requests through `Backend::fetcher()`, to
/// https://<profile apiHost>/index.php; the fetcher's destination policy decides whether the call
/// may leave. Only that booru's own credentials (`secretKeys(profile.id)`) are ever attached.
class GelbooruClient : public QObject
{
    Q_OBJECT
public:
    /// Gelbooru's client.
    explicit GelbooruClient(Backend &backend, QObject *parent = nullptr);
    /// Asks the secret store to read the booru's keys ahead (`SecretStore::preload`).
    GelbooruClient(Backend &backend, core::BooruProfile profile, QObject *parent = nullptr);

    const core::BooruProfile &profile() const { return m_profile; }

    /// This booru's credentials from the secret store, read at call time. Empty when not
    /// configured.
    Credentials storedCredentials() const;
    /// Whether both are stored. False while they are still being read; never waits for them, so
    /// the GUI thread can ask at any time.
    bool hasStoredCredentials() const;

    /// GET /index.php?page=dapi[&json=1]&<params>[&user_id&api_key] (`json=1` only for a JSON
    /// booru; an XML booru's reply is converted to the JSON shape). Credentials come from
    /// `override` when given (validation probe), otherwise from the secret store; a booru without
    /// stored credentials is asked without any. An error reply about authentication is
    /// Reason::Auth even with HTTP 200. Calls `done` on `context`'s thread. When the stored pair
    /// is only half there, or the keychain could not be read (pending, denied or cancelled
    /// prompt), nothing is sent and `done` gets Reason::Credentials: a configured account never
    /// silently falls back to anonymous. While the keys are still being read
    /// (`SecretStore::pending`, e.g. right after the client was built) the request waits for them
    /// without blocking, at most `keyWaitCap` (then Reason::Credentials); if the client is
    /// destroyed meanwhile, `done` gets Reason::Unavailable.
    void request(const Params &params, QObject *context, std::function<void(UpstreamResult)> done,
                 const Credentials *override = nullptr);

    /// Same as `request` for the endpoints that only answer XML (notes): success when the body
    /// is XML, with the body in `raw`; JSON or anything else is Reason::Invalid. `override` as for
    /// `request` (the probe of a booru being added); `maxBytes` > 0 caps the reply below the
    /// fetcher's default.
    void requestXml(const Params &params, QObject *context,
                    std::function<void(UpstreamResult)> done,
                    const Credentials *override = nullptr, qint64 maxBytes = 0);

    /// Same as `request`, for background work (the safe-mode tag warm-up): it doesn't count as a
    /// user request in `lastForegroundRequestMs`.
    void requestInBackground(const Params &params, QObject *context,
                             std::function<void(UpstreamResult)> done);
    /// The post query `params` (`s=post`) asked with `json=1&fields=tag_info`, also on an XML
    /// booru (`BooruProfile::postTagInfo`): success with the reply's JSON array of posts, each
    /// with its `tag_info`; an empty body (no post) is an empty array. Credentials as for
    /// `request`.
    void requestTagInfo(const Params &params, QObject *context,
                        std::function<void(UpstreamResult)> done);
    /// GET https://<apiHost>/autocomplete.php?q=<text>, never with credentials. Success when the
    /// reply is JSON (`[{label, value}]`). For the boorus other than Gelbooru: on Gelbooru's
    /// client nothing is sent and `done` gets Reason::Invalid.
    void requestAutocomplete(const QString &text, QObject *context,
                             std::function<void(UpstreamResult)> done);

    /// How long a request waits for keys still being read; 30 s unless a test sets it.
    std::chrono::milliseconds keyWaitCap() const { return m_keyWaitCap; }
    void setKeyWaitCap(std::chrono::milliseconds cap) { m_keyWaitCap = cap; }

    /// When a request other than a background one was last sent (ms since epoch, 0 = never).
    qint64 lastForegroundRequestMs() const { return m_lastForegroundMs; }

    /// The ONE place credentials are appended to a request.
    static void appendCredentials(Params &params, const Credentials &credentials);
    /// The dapi URL on this booru's API host, its query encoded strictly (`+` and spaces survive
    /// as %2B / %20).
    QUrl buildUrl(const Params &params) const;
    /// The URL with credential values removed, safe to log.
    static QString redactedUrl(const QUrl &url);

private:
    enum class Format { Json, Xml, TagInfo };
    void send(const Params &params, Format format, QObject *context,
              std::function<void(UpstreamResult)> done, const Credentials *override,
              qint64 maxBytes = 0);
    void fetch(const QUrl &url, Format format, QObject *context,
               std::function<void(UpstreamResult)> done, qint64 maxBytes = 0);

    Backend &m_backend;
    core::BooruProfile m_profile;
    qint64 m_lastForegroundMs = 0;
    std::chrono::milliseconds m_keyWaitCap{30000};
};

} // namespace panbooru::backend
