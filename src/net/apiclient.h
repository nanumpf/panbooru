#pragma once

#include <QHash>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace panbooru::net
{

class PersistentCookieJar;

/// Outcome of one JSON API call. The server answers `{"data": ..., "requestId"}` on success and
/// `{"code", "message", "retryable", "requestId"}` on failure (see docs/API.md).
struct ApiResult {
    int status = 0;  ///< HTTP status; 0 when no response arrived.
    bool ok = false; ///< 2xx with a data envelope.
    QJsonValue data; ///< `data` from the envelope on success.
    QString code;    ///< Server error code, or NETWORK / TIMEOUT / ABORTED / BAD_RESPONSE.
    QString message;
    bool retryable = false;
    QString requestId;
};

/// The single owner of HTTP access to the Panbooru server.
///
/// - One QNetworkAccessManager with a persistent cookie jar (session cookie `panbooru_session`).
/// - Never sets an `Origin` header (the server rejects mismatching origins; none is accepted).
/// - Paths are server-relative (`/api/...`); there are no direct third-party URLs.
/// - On 401 it clears the session and emits `unauthorized()` so the shell can route to Login.
class ApiClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QUrl serverUrl READ serverUrl WRITE setServerUrl NOTIFY serverUrlChanged)
public:
    using Callback = std::function<void(const ApiResult &)>;

    struct Options {
        int timeoutMs = 30000;
        /// Do not emit `unauthorized()` for a 401 (login attempts, session probe).
        bool quietUnauthorized = false;
    };

    /// `cookieFile` empty keeps cookies in memory only.
    explicit ApiClient(const QString &cookieFile = {}, QObject *parent = nullptr);
    ~ApiClient() override;

    QUrl serverUrl() const { return m_serverUrl; }
    void setServerUrl(const QUrl &url);

    /// Full URL for a server-relative path such as `/api/media/<ref>?recipe=thumb`.
    QUrl resolve(const QString &pathAndQuery) const;

    /// A request prepared with the session cookie path, no Origin, and the transfer timeout.
    QNetworkRequest buildRequest(const QString &pathAndQuery, int timeoutMs = 30000) const;

    /// JSON call. `body` is sent as JSON when it is not undefined. Returns an id for `cancel`.
    /// `context` bounds the callback's lifetime (no callback after it is destroyed).
    quint64 request(const QByteArray &method, const QString &pathAndQuery, const QJsonValue &body,
                    QObject *context, Callback callback, Options options);
    quint64 request(const QByteArray &method, const QString &pathAndQuery, const QJsonValue &body,
                    QObject *context, Callback callback)
    {
        return request(method, pathAndQuery, body, context, std::move(callback), Options{});
    }

    /// Reads SvelteKit page data: `GET <route>/__data.json?<query>` (devalue-decoded).
    /// Used where the server has no JSON endpoint (favorites and album contents, setup state).
    /// On success `data` is `{ "layout": {...}, "page": {...} }` (either may be null).
    /// A redirect to /login maps to code UNAUTHORIZED; a SvelteKit error to its status.
    /// See docs/API.md ("Page-data channel").
    quint64 pageData(const QString &route, const QString &query, QObject *context,
                     Callback callback);

    void cancel(quint64 id);
    void cancelAll();

    /// Clears the session cookie and emits `unauthorized()`. For helpers (downloads, streaming)
    /// that talk to the server through `network()` and see a 401 themselves.
    void notifyUnauthorized();

    QNetworkAccessManager *network() const { return m_network; }
    PersistentCookieJar *cookieJar() const { return m_jar; }

    /// Parses a finished reply into an ApiResult (exposed for tests and the download helper).
    static ApiResult parsePageData(int status, const QByteArray &body, int networkError,
                                   const QString &networkMessage);
    static ApiResult parse(int status, const QByteArray &body, int networkError,
                           const QString &networkMessage);

signals:
    void serverUrlChanged();
    /// The server answered 401 to an authenticated call. The session has been cleared.
    void unauthorized();

private:
    quint64 send(const QByteArray &method, const QString &pathAndQuery, const QJsonValue &body,
                 QObject *context, Callback callback, Options options, bool isPageData);
    QNetworkAccessManager *m_network;
    PersistentCookieJar *m_jar;
    QUrl m_serverUrl;
    quint64 m_nextId = 1;
    QHash<quint64, QPointer<QNetworkReply>> m_inflight;
};

} // namespace panbooru::net
