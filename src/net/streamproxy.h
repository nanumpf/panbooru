#pragma once

#include <QObject>
#include <QSet>
#include <QUrl>

class QTcpServer;
class QTcpSocket;
class QNetworkReply;

namespace panbooru::net
{

class ApiClient;

/// Loopback HTTP proxy that lets QMediaPlayer (which does its own HTTP and knows nothing about
/// our session cookie) play media from the server.
///
/// QMediaPlayer is pointed at `http://127.0.0.1:<port>/<token>/<path>`; the proxy forwards GET
/// and HEAD (with the client's `Range`) to the server through the ApiClient's network manager,
/// which adds the session cookie and never an `Origin`, and streams the body back with
/// backpressure (never more than a few hundred KB in memory per connection).
///
/// Only `/api/media/` and `/api/library/originals/` paths are forwarded. The token is random per
/// run; requests without it get 404. The listener is bound to 127.0.0.1 only.
class StreamProxy : public QObject
{
    Q_OBJECT
public:
    explicit StreamProxy(ApiClient *client, QObject *parent = nullptr);
    ~StreamProxy() override;

    /// Starts listening (idempotent). Returns false when no loopback port could be bound.
    bool start();
    bool isListening() const;
    quint16 port() const;

    /// A URL QMediaPlayer can open for a server-relative path such as
    /// `/api/media/<ref>` or `/api/library/originals/<id>`. Empty when the proxy is not running or
    /// the path is not allowed.
    QUrl urlFor(const QString &pathAndQuery);

    /// True for `/api/media/<x>` and `/api/library/originals/<x>` without dot segments.
    static bool isAllowedPath(const QString &pathAndQuery);

    /// Connections currently being served (tests).
    int activeConnections() const { return m_connections.size(); }

private:
    class Connection;
    void onNewConnection();

    ApiClient *m_client;
    QTcpServer *m_server = nullptr;
    QString m_token;
    QSet<Connection *> m_connections;
};

} // namespace panbooru::net
