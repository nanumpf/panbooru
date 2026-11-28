#pragma once

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>

#include "backend/backend.h"
#include "net/apiclient.h"

namespace panbooru::net
{
class Download;
class Downloader;
class StreamProxy;
} // namespace panbooru::net

/// QML face of the ApiClient, available as the `Api` singleton in the Panbooru module.
///
///   Api.call("POST", "/api/library/albums", { name: "x" }, function (r) {
///       if (r.ok) use(r.data); else show(r.message, r.code, r.status, r.retryable)
///   })
///
/// Paths are server-relative. Images go through `Api.image(path)`, which yields an
/// `image://api/...` URL served by MediaImageProvider with the session cookie.
class ApiBridge : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Api)
    QML_SINGLETON
    Q_PROPERTY(QString serverUrl READ serverUrl WRITE setServerUrl NOTIFY serverUrlChanged)
public:
    explicit ApiBridge(panbooru::net::ApiClient *client, panbooru::backend::Backend *backend,
                       QObject *parent = nullptr);

    static ApiBridge *create(QQmlEngine *, QJSEngine *);
    static void setInstance(ApiBridge *bridge);

    panbooru::net::ApiClient *client() const { return m_client; }
    panbooru::backend::Backend *backend() const { return m_backend; }

    QString serverUrl() const;
    void setServerUrl(const QString &url);

    /// JSON call; `callback(result)` gets {ok, status, data, code, message, retryable, requestId}.
    /// Returns an id for `cancel`. `body` may be undefined/null for no body.
    Q_INVOKABLE double call(const QString &method, const QString &path, const QJSValue &body,
                            const QJSValue &callback);
    /// Like `call`, but a 401 does not log the user out (login, setup, session probe).
    Q_INVOKABLE double callQuiet(const QString &method, const QString &path, const QJSValue &body,
                                 const QJSValue &callback);
    /// SvelteKit page data for routes without a JSON endpoint, e.g.
    /// `Api.pageData("/favorites", "q=cat&sort=newest", cb)`; `r.data` is {layout, page}.
    Q_INVOKABLE double pageData(const QString &route, const QString &query,
                                const QJSValue &callback);
    Q_INVOKABLE void cancel(double id);

    /// `image://api/<path without /api/>` for media and original derivatives, e.g.
    /// `Api.image("/api/media/" + ref + "?recipe=thumb")`.
    Q_INVOKABLE QString image(const QString &path) const;

    /// Percent-encodes one path segment or query value (encodeURIComponent).
    Q_INVOKABLE QString encode(const QString &value) const;

    /// Drops the stored session cookie.
    Q_INVOKABLE void clearSession();

    /// A URL QMediaPlayer can play for `/api/media/<ref>` or `/api/library/originals/<id>`:
    /// a loopback proxy URL that adds the session cookie and forwards `Range`. Empty (invalid)
    /// for any other path.
    ///   player.source = Api.streamUrl("/api/library/originals/" + itemId)
    Q_INVOKABLE QUrl streamUrl(const QString &path);

    /// Streams `GET path` (e.g. `/api/media/<ref>?download=1`,
    /// `/api/library/originals/<id>?download=1`) into the Downloads folder. Returns the download id
    /// (0 when the path is not allowed). `callback({ok, path, message, code, status})` runs once
    /// when it ends; progress lives in the `Downloads` model. Cancel with `Downloads.cancel(id)`.
    Q_INVOKABLE double download(const QString &path, const QString &suggestedName,
                                const QJSValue &callback = QJSValue());
    /// POST /api/library/exports with `body` ({itemIds: [...]} or a query descriptor); the
    /// server answers with the ZIP, which is streamed to Downloads. Same callback as `download`
    /// plus `omitted` (items the server left out).
    Q_INVOKABLE double exportItems(const QJSValue &body,
                                   const QString &suggestedName = QStringLiteral("panbooru.zip"),
                                   const QJSValue &callback = QJSValue());

    panbooru::net::Downloader *downloader();
    panbooru::net::StreamProxy *streamProxy();

signals:
    void serverUrlChanged();
    /// A call got 401: the session is gone. The shell routes to Login.
    void unauthorized();

private:
    std::function<void(const panbooru::backend::Result &)> deliverTo(const QJSValue &callback);
    double send(const QString &method, const QString &path, const QJSValue &body,
                const QJSValue &callback, bool quiet);
    double finishWith(panbooru::net::Download *download, const QJSValue &callback);
    panbooru::net::ApiClient *m_client;
    panbooru::backend::Backend *m_backend;
    quint64 m_nextCall = 1;
    panbooru::net::Downloader *m_downloader = nullptr;
    panbooru::net::StreamProxy *m_proxy = nullptr;
};
