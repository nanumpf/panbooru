#include "net/streamproxy.h"

#include "net/apiclient.h"
#include "backend/log.h"

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>

namespace panbooru::net
{

namespace
{

constexpr int kMaxRequestHeaderBytes = 16 * 1024;
constexpr qint64 kUpstreamBuffer = 512 * 1024;  // QNetworkReply stops reading the socket above this
constexpr qint64 kSocketHighWater = 256 * 1024; // do not queue more than this for the player
constexpr qint64 kChunk = 64 * 1024;

QString randomToken()
{
    QByteArray bytes(16, 0);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()),
                                          bytes.size() / qsizetype(sizeof(quint32)));
    return QString::fromLatin1(bytes.toHex());
}

QByteArray reasonPhrase(int status)
{
    switch (status) {
    case 200:
        return "OK";
    case 206:
        return "Partial Content";
    case 304:
        return "Not Modified";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 416:
        return "Range Not Satisfiable";
    case 502:
        return "Bad Gateway";
    case 504:
        return "Gateway Timeout";
    default:
        return status >= 500 ? "Server Error" : "Status";
    }
}

} // namespace

/// One player connection: parse a request, forward it upstream, stream the answer back.
class StreamProxy::Connection : public QObject
{
public:
    Connection(StreamProxy *owner, QTcpSocket *socket)
        : QObject(nullptr), m_owner(owner), m_socket(socket)
    {
        socket->setParent(this);
        connect(socket, &QTcpSocket::readyRead, this, &Connection::onRequestBytes);
        connect(socket, &QTcpSocket::bytesWritten, this, &Connection::pump);
        connect(socket, &QTcpSocket::disconnected, this, &Connection::onSocketGone);
        connect(socket, &QTcpSocket::errorOccurred, this, [this]() { onSocketGone(); });
    }

    ~Connection() override
    {
        // The owner clears this pointer first when it is destroyed (see ~StreamProxy).
        if (m_owner)
            m_owner->m_connections.remove(this);
        if (m_reply) {
            m_reply->disconnect(this);
            m_reply->abort();
            m_reply->deleteLater();
        }
    }

private:
    void onRequestBytes()
    {
        if (m_requestDone)
            return;
        m_buffer += m_socket->readAll();
        if (m_buffer.size() > kMaxRequestHeaderBytes) {
            reply(400, "Bad Request");
            return;
        }
        const qsizetype end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        m_requestDone = true;
        handleRequest(m_buffer.left(end));
    }

    void handleRequest(const QByteArray &head)
    {
        const QList<QByteArray> lines = head.split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        if (first.size() < 3) {
            reply(400, "Bad Request");
            return;
        }
        const QByteArray method = first.at(0).toUpper();
        QByteArray target = first.at(1);
        QByteArray range;
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines.at(i).trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon <= 0)
                continue;
            if (line.left(colon).trimmed().toLower() == "range")
                range = line.mid(colon + 1).trimmed();
        }
        if (method != "GET" && method != "HEAD") {
            reply(405, "Method Not Allowed", {{"Allow", "GET, HEAD"}});
            return;
        }
        const QString prefix = QLatin1Char('/') + m_owner->m_token + QLatin1Char('/');
        const QString text = QString::fromLatin1(target);
        if (!text.startsWith(prefix)) {
            reply(404, "Not Found");
            return;
        }
        const QString path = QLatin1Char('/') + text.mid(prefix.size());
        if (!isAllowedPath(path)) {
            reply(403, "Forbidden");
            return;
        }
        m_head = method == "HEAD";

        QNetworkRequest req = m_owner->m_client->buildRequest(path, 60000);
        req.setRawHeader("Accept", "*/*");
        // Never serve player traffic from, or write it to, the thumbnail cache.
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::AlwaysNetwork);
        req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
        if (!range.isEmpty())
            req.setRawHeader("Range", range);
        qCDebug(lcApi).noquote() << "stream" << method << redact(path)
                                 << (range.isEmpty() ? QString() : QString::fromLatin1(range));
        QNetworkAccessManager *network = m_owner->m_client->network();
        m_reply = m_head ? network->head(req) : network->get(req);
        m_reply->setReadBufferSize(kUpstreamBuffer);
        connect(m_reply, &QNetworkReply::metaDataChanged, this, &Connection::sendHeadersOnce);
        connect(m_reply, &QNetworkReply::readyRead, this, &Connection::pump);
        connect(m_reply, &QNetworkReply::finished, this, &Connection::onUpstreamFinished);
    }

    void sendHeadersOnce()
    {
        if (m_headersSent || !m_reply)
            return;
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 0)
            return;
        m_headersSent = true;
        if (status == 401)
            m_owner->m_client->notifyUnauthorized();
        QByteArray out =
            "HTTP/1.1 " + QByteArray::number(status) + ' ' + reasonPhrase(status) + "\r\n";
        static const char *const kForwarded[] = {"Content-Type",  "Content-Length", "Content-Range",
                                                 "Accept-Ranges", "Last-Modified",  "ETag"};
        for (const char *name : kForwarded)
            if (m_reply->hasRawHeader(name))
                out += QByteArray(name) + ": " + m_reply->rawHeader(name) + "\r\n";
        out += "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
        m_socket->write(out);
        if (m_head)
            finishWhenFlushed();
    }

    void pump()
    {
        if (!m_reply || !m_headersSent || m_head)
            return;
        while (m_reply->bytesAvailable() > 0 && m_socket->bytesToWrite() < kSocketHighWater) {
            const QByteArray chunk = m_reply->read(kChunk);
            if (chunk.isEmpty())
                break;
            m_socket->write(chunk);
        }
        if (m_upstreamDone && m_reply->bytesAvailable() == 0)
            finishWhenFlushed();
    }

    void onUpstreamFinished()
    {
        if (!m_reply)
            return;
        if (!m_headersSent) {
            const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 0) {
                const bool timeout = m_reply->error() == QNetworkReply::TimeoutError;
                reply(timeout ? 504 : 502, timeout ? "Gateway Timeout" : "Bad Gateway");
                return;
            }
            sendHeadersOnce();
        }
        m_upstreamDone = true;
        pump();
    }

    void finishWhenFlushed()
    {
        if (m_finishing)
            return;
        m_finishing = true;
        if (m_socket->bytesToWrite() == 0)
            m_socket->disconnectFromHost();
        else
            connect(m_socket, &QTcpSocket::bytesWritten, this, [this]() {
                if (m_socket->bytesToWrite() == 0)
                    m_socket->disconnectFromHost();
            });
    }

    void reply(int status, const QByteArray &message,
               const QList<QPair<QByteArray, QByteArray>> &extra = {})
    {
        QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reasonPhrase(status) +
                         "\r\nContent-Type: text/plain\r\nContent-Length: " +
                         QByteArray::number(message.size()) + "\r\nConnection: close\r\n";
        for (const auto &header : extra)
            out += header.first + ": " + header.second + "\r\n";
        out += "\r\n" + message;
        m_headersSent = true;
        m_head = true;
        m_socket->write(out);
        finishWhenFlushed();
    }

    void onSocketGone()
    {
        // The player closed (a seek opens a new connection): stop pulling bytes from the server.
        deleteLater();
    }

public:
    void orphan() { m_owner = nullptr; }

private:
    StreamProxy *m_owner;
    QTcpSocket *m_socket;
    QPointer<QNetworkReply> m_reply;
    QByteArray m_buffer;
    bool m_requestDone = false;
    bool m_headersSent = false;
    bool m_upstreamDone = false;
    bool m_finishing = false;
    bool m_head = false;
};

StreamProxy::StreamProxy(ApiClient *client, QObject *parent)
    : QObject(parent), m_client(client), m_token(randomToken())
{
}

StreamProxy::~StreamProxy()
{
    // Connections are not QObject children: their destructor touches m_connections, which would
    // already be destroyed when ~QObject deletes children (QHash numBuckets assertion).
    const auto connections = m_connections;
    m_connections.clear();
    for (Connection *connection : connections) {
        connection->orphan();
        delete connection;
    }
}

bool StreamProxy::start()
{
    if (QThread::currentThread() != thread()) {
        // Sockets must live on the proxy's thread; AnimatedImage and friends may call from others.
        bool ok = false;
        QMetaObject::invokeMethod(
            this, [this, &ok]() { ok = start(); }, Qt::BlockingQueuedConnection);
        return ok;
    }
    if (m_server)
        return m_server->isListening();
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &StreamProxy::onNewConnection);
    return m_server->listen(QHostAddress::LocalHost, 0);
}

bool StreamProxy::isListening() const
{
    return m_server && m_server->isListening();
}

quint16 StreamProxy::port() const
{
    return m_server ? m_server->serverPort() : 0;
}

void StreamProxy::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection())
        m_connections.insert(new Connection(this, socket));
}

bool StreamProxy::isAllowedPath(const QString &pathAndQuery)
{
    const qsizetype q = pathAndQuery.indexOf(QLatin1Char('?'));
    const QString path = q < 0 ? pathAndQuery : pathAndQuery.left(q);
    for (const QString &prefix :
         {QStringLiteral("/api/media/"), QStringLiteral("/api/library/originals/")}) {
        if (!path.startsWith(prefix) || path.size() == prefix.size())
            continue;
        const QString rest = path.mid(prefix.size());
        if (rest.contains(QLatin1Char('\\')) ||
            rest.contains(QLatin1String("%2e"), Qt::CaseInsensitive) ||
            rest.contains(QLatin1String("%2f"), Qt::CaseInsensitive) ||
            rest.contains(QLatin1String("%5c"), Qt::CaseInsensitive))
            return false;
        const QStringList segments = rest.split(QLatin1Char('/'));
        for (const QString &segment : segments)
            if (segment == QLatin1String(".") || segment == QLatin1String(".."))
                return false;
        return true;
    }
    return false;
}

QUrl StreamProxy::urlFor(const QString &pathAndQuery)
{
    if (!isAllowedPath(pathAndQuery) || !start())
        return {};
    return QUrl(QStringLiteral("http://127.0.0.1:%1/%2%3").arg(port()).arg(m_token, pathAndQuery),
                QUrl::StrictMode);
}

} // namespace panbooru::net
