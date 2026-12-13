#pragma once

#include "backend/net/safefetcher.h"

#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>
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

struct Credentials {
    QString userId;
    QString apiKey;
    bool isComplete() const { return !userId.isEmpty() && !apiKey.isEmpty(); }
};

struct UpstreamResult {
    enum class Reason {
        None,
        Auth,        ///< 401/403
        Invalid,     ///< HTML, malformed JSON, unexpected status
        RateLimited, ///< 429/5xx or the fetcher's backoff
        Unavailable, ///< network, timeout, policy
        Credentials, ///< stored credentials partial or unreadable (keychain): nothing was sent
    };
    bool ok = false;
    QJsonValue json;
    QByteArray raw; ///< The body of a successful `requestXml`.
    Reason reason = Reason::None;
    qint64 retryAfterMs = 0;
};

using Params = QList<QPair<QString, QString>>;

/// Builds and sends Gelbooru dapi requests through `Backend::fetcher()`. The base is always
/// https://gelbooru.com; the fetcher's destination policy decides whether the call may leave.
class GelbooruClient : public QObject
{
    Q_OBJECT
public:
    explicit GelbooruClient(Backend &backend, QObject *parent = nullptr);

    /// Credentials from the secret store, read at call time. Empty when not configured.
    Credentials storedCredentials() const;

    /// GET /index.php?page=dapi&json=1&<params>[&user_id&api_key]. Credentials come from
    /// `override` when given (validation probe), otherwise from the secret store. Calls `done`
    /// on `context`'s thread. When the stored pair is only half there, or the keychain could not
    /// be read (pending, denied or cancelled prompt), nothing is sent and `done` gets
    /// Reason::Credentials: a configured account never silently falls back to anonymous.
    void request(const Params &params, QObject *context, std::function<void(UpstreamResult)> done,
                 const Credentials *override = nullptr);

    /// Same as `request` for the endpoints that only answer XML (notes): success when the body
    /// is XML, with the body in `raw`; JSON or anything else is Reason::Invalid.
    void requestXml(const Params &params, QObject *context, std::function<void(UpstreamResult)> done);

    /// The ONE place credentials are appended to a request.
    static void appendCredentials(Params &params, const Credentials &credentials);
    /// URL with its query encoded strictly (`+` and spaces survive as %2B / %20).
    static QUrl buildUrl(const Params &params);
    /// The URL with credential values removed, safe to log.
    static QString redactedUrl(const QUrl &url);

private:
    enum class Format { Json, Xml };
    void send(const Params &params, Format format, QObject *context,
              std::function<void(UpstreamResult)> done, const Credentials *override);

    Backend &m_backend;
};

} // namespace panbooru::backend
