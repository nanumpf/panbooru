#pragma once

// Minimal HTTP/1.1 server on 127.0.0.1 for Qt Test. It records every request (headers lower-cased)
// and answers through a handler, so tests can assert exactly what a client put on the wire.

#include <QHash>
#include <QList>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <functional>
#include <utility>

struct FakeRequest {
    QByteArray method;
    QByteArray target;                     ///< path and query as sent
    QHash<QByteArray, QByteArray> headers; ///< names lower-cased
    QByteArray body;
    bool has(const QByteArray &name) const { return headers.contains(name.toLower()); }
    QByteArray header(const QByteArray &name) const { return headers.value(name.toLower()); }
};

struct FakeResponse {
    int status = 200;
    QList<QPair<QByteArray, QByteArray>> headers;
    QByteArray body;
    bool hang = false; ///< never answer (timeout tests)
    bool hold = false; ///< answer when the test calls `release`
    int delayMs = 0;   ///< answer this much later (requests in flight for a while)
    bool closeWithoutAnswer = false;
    qint64 declaredLength = -1; ///< overrides Content-Length (truncation tests)

    void add(const QByteArray &name, const QByteArray &value) { headers.push_back({name, value}); }

    static FakeResponse json(int status, const QByteArray &body)
    {
        FakeResponse r;
        r.status = status;
        r.headers = {{"Content-Type", "application/json"}};
        r.body = body;
        return r;
    }
};

class FakeHttpServer : public QObject
{
public:
    using Handler = std::function<FakeResponse(const FakeRequest &)>;

    explicit FakeHttpServer(Handler handler, QObject *parent = nullptr)
        : QObject(parent), m_handler(std::move(handler))
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = m_server.nextPendingConnection())
                accept(socket);
        });
        m_ok = m_server.listen(QHostAddress::LocalHost, 0);
    }

    bool ok() const { return m_ok; }
    quint16 port() const { return m_server.serverPort(); }
    QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1").arg(port()); }
    const QList<FakeRequest> &requests() const { return m_requests; }
    void close() { m_server.close(); }
    /// Sends every answer held back so far (`FakeResponse::hold`).
    void release()
    {
        const auto held = std::exchange(m_held, {});
        for (const auto &send : held)
            send();
    }
    qsizetype held() const { return m_held.size(); }

private:
    struct Pending {
        QByteArray buffer;
    };

    void accept(QTcpSocket *socket)
    {
        socket->setParent(this);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { read(socket); });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }

    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        FakeRequest request;
        const QList<QByteArray> lines = buffer.left(end).split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        request.method = first.value(0);
        request.target = first.value(1);
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines.at(i).trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon > 0)
                request.headers.insert(line.left(colon).trimmed().toLower(),
                                       line.mid(colon + 1).trimmed());
        }
        const qsizetype length = request.header("content-length").toLongLong();
        if (buffer.size() < end + 4 + length)
            return;
        request.body = buffer.mid(end + 4, length);
        m_buffers.remove(socket);
        m_requests.append(request);

        const FakeResponse response = m_handler(request);
        if (response.hang)
            return;
        if (response.closeWithoutAnswer) {
            socket->disconnectFromHost();
            return;
        }
        QByteArray out = "HTTP/1.1 " + QByteArray::number(response.status) + " X\r\n";
        bool hasLength = false;
        for (const auto &header : response.headers) {
            out += header.first + ": " + header.second + "\r\n";
            hasLength = hasLength || header.first.toLower() == "content-length";
        }
        if (!hasLength) {
            const qint64 length =
                response.declaredLength >= 0 ? response.declaredLength : response.body.size();
            out += "Content-Length: " + QByteArray::number(length) + "\r\n";
        }
        out += "Connection: close\r\n\r\n";
        if (request.method != "HEAD")
            out += response.body;
        const auto send = [socket = QPointer<QTcpSocket>(socket), out] {
            if (!socket)
                return;
            socket->write(out);
            socket->disconnectFromHost();
        };
        if (response.hold)
            m_held.append(send);
        else if (response.delayMs > 0)
            QTimer::singleShot(response.delayMs, socket, send);
        else
            send();
    }

    Handler m_handler;
    QTcpServer m_server;
    bool m_ok = false;
    QList<FakeRequest> m_requests;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QList<std::function<void()>> m_held;
};

/// Honors a single `Range: bytes=a-b` the way the Panbooru server does (200 / 206 / 416).
inline FakeResponse serveWithRange(const FakeRequest &request, const QByteArray &content,
                                   const QByteArray &contentType = "video/mp4")
{
    FakeResponse r;
    r.headers = {{"Content-Type", contentType}, {"Accept-Ranges", "bytes"}};
    const QByteArray range = request.header("range");
    const qint64 size = content.size();
    if (!range.startsWith("bytes=")) {
        r.body = content;
        return r;
    }
    const QByteArray spec = range.mid(6);
    const qsizetype dash = spec.indexOf('-');
    qint64 start = spec.left(dash).toLongLong();
    qint64 end = dash + 1 < spec.size() ? spec.mid(dash + 1).toLongLong() : size - 1;
    if (spec.left(dash).isEmpty()) { // suffix range
        start = qMax<qint64>(0, size - spec.mid(dash + 1).toLongLong());
        end = size - 1;
    }
    end = qMin(end, size - 1);
    if (start >= size || start > end) {
        r.status = 416;
        r.add("Content-Range", "bytes */" + QByteArray::number(size));
        return r;
    }
    r.status = 206;
    r.add("Content-Range", "bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                               "/" + QByteArray::number(size));
    r.body = content.mid(start, end - start + 1);
    return r;
}
