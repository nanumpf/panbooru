#include "streamserver.h"

#include "backend/log.h"

#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <algorithm>
#include <optional>

namespace panbooru::backend
{

StreamSource::StreamSource(const QString &path, qint64 total, const QString &mime)
    : m_path(path), m_total(total), m_mime(mime)
{
}

QString StreamSource::path() const
{
    QMutexLocker lock(&m_mutex);
    return m_path;
}

StreamSource::State StreamSource::state() const
{
    QMutexLocker lock(&m_mutex);
    return m_state;
}

void StreamSource::addRange(qint64 first, qint64 length)
{
    QMutexLocker lock(&m_mutex);
    m_ranges.add(first, length);
}

void StreamSource::addRanges(const ByteRanges &ranges)
{
    QMutexLocker lock(&m_mutex);
    for (qint64 pos = 0; pos < m_total;) {
        const qint64 n = ranges.available(pos);
        m_ranges.add(pos, n);
        pos = n > 0 ? pos + n : ranges.nextStart(pos, m_total);
    }
}

qint64 StreamSource::available(qint64 pos) const
{
    QMutexLocker lock(&m_mutex);
    return m_state == State::Done ? qMax<qint64>(0, m_total - pos) : m_ranges.available(pos);
}

void StreamSource::setDemand(const void *who, qint64 pos)
{
    QMutexLocker lock(&m_mutex);
    Demand &d = m_demands[who];
    if (d.seq != 0 && d.pos == pos)
        return;
    d = {pos, ++m_demandSeq};
    if (m_onDemand)
        m_onDemand();
}

void StreamSource::clearDemand(const void *who)
{
    QMutexLocker lock(&m_mutex);
    m_demands.remove(who);
}

QList<qint64> StreamSource::demands() const
{
    QMutexLocker lock(&m_mutex);
    QList<Demand> all = m_demands.values();
    std::sort(all.begin(), all.end(), [](const Demand &a, const Demand &b) { return a.seq > b.seq; });
    QList<qint64> out;
    for (const Demand &d : std::as_const(all))
        out.append(d.pos);
    return out;
}

void StreamSource::onDemand(std::function<void()> callback)
{
    QMutexLocker lock(&m_mutex);
    m_onDemand = std::move(callback);
}

void StreamSource::finish(const QString &finalPath)
{
    QMutexLocker lock(&m_mutex);
    m_path = finalPath;
    m_state = State::Done;
}

void StreamSource::fail()
{
    QMutexLocker lock(&m_mutex);
    m_state = State::Failed;
}

namespace
{
constexpr qint64 kChunk = 256 * 1024;          ///< read from disk per step
constexpr qint64 kHighWater = 1024 * 1024;     ///< socket buffer before waiting for bytesWritten
constexpr int kMaxHeaderBytes = 16 * 1024;
constexpr int kMaxBufferedBytes = 4 * kMaxHeaderBytes; ///< requests queued behind a response
constexpr int kMaxConnections = 64;  ///< a player opens several per file and seek
constexpr int kWaitPollMs = 20;                ///< recheck for bytes a response waits for

struct ByteRange {
    qint64 first = 0;
    qint64 last = 0;
};

/// `Range: bytes=a-b | a- | -n` against a file of `total` bytes. nullopt: serve the whole file
/// (no header, or a form we do not handle, like several ranges). `unsatisfiable` for a range
/// that starts at or past the end.
std::optional<ByteRange> parseRange(const QByteArray &value, qint64 total, bool *unsatisfiable)
{
    *unsatisfiable = false;
    const QByteArray v = value.trimmed();
    if (!v.startsWith("bytes=") || v.contains(','))
        return std::nullopt;
    const QByteArray spec = v.mid(6).trimmed();
    const qsizetype dash = spec.indexOf('-');
    if (dash < 0)
        return std::nullopt;
    const QByteArray a = spec.left(dash).trimmed();
    const QByteArray b = spec.mid(dash + 1).trimmed();
    bool okA = true;
    bool okB = true;
    if (a.isEmpty()) {
        const qint64 n = b.toLongLong(&okB);
        if (!okB)
            return std::nullopt;
        if (n <= 0 || total == 0) {
            *unsatisfiable = true;
            return std::nullopt;
        }
        return ByteRange{qMax<qint64>(0, total - n), total - 1};
    }
    const qint64 first = a.toLongLong(&okA);
    qint64 last = b.isEmpty() ? qMax(first, total - 1) : b.toLongLong(&okB);
    if (!okA || !okB || first < 0 || last < first)
        return std::nullopt;
    if (first >= total) {
        *unsatisfiable = true;
        return std::nullopt;
    }
    last = qMin(last, total - 1);
    return ByteRange{first, last};
}
} // namespace

/// Lives on the server thread: the listening socket, its connections and the published sources.
class StreamWorker : public QObject
{
public:
    struct Conn {
        QTcpSocket *socket = nullptr;
        QByteArray in;
        std::shared_ptr<StreamSource> source; ///< the response being sent
        qint64 pos = 0;
        qint64 end = -1;  ///< last byte to send
        bool closeAfter = false;
        bool waiting = false; ///< the byte at `pos` is not on disk yet
    };

    QMutex mutex; ///< guards `sources` and `order` (publish runs on other threads)
    QHash<QString, std::shared_ptr<StreamSource>> sources;
    QList<QString> order;

    quint16 listen()
    {
        m_server = new QTcpServer(this);
        m_server->setMaxPendingConnections(kMaxConnections);
        if (!m_server->listen(QHostAddress::LocalHost, 0))
            return 0;
        connect(m_server, &QTcpServer::newConnection, this, [this] { accept(); });
        m_poll = new QTimer(this);
        m_poll->setInterval(kWaitPollMs);
        connect(m_poll, &QTimer::timeout, this, [this] { pollWaiting(); });
        return m_server->serverPort();
    }

    void shutdown()
    {
        if (m_server)
            m_server->close();
        // drop() unhooks the socket before aborting it: abort() on a connected socket emits
        // `disconnected` synchronously, which would otherwise drop the connection a second time.
        const QList<Conn *> conns = m_conns.values();
        for (Conn *c : conns)
            drop(c);
    }

private:
    void accept()
    {
        while (QTcpSocket *s = m_server->nextPendingConnection()) {
            if (m_conns.size() >= kMaxConnections) {
                s->abort();
                s->deleteLater();
                continue;
            }
            auto *c = new Conn;
            c->socket = s;
            m_conns.insert(s, c);
            connect(s, &QTcpSocket::readyRead, this, [this, c] {
                c->in += c->socket->readAll();
                if (c->in.size() > kMaxBufferedBytes) {
                    drop(c);
                    return;
                }
                if (!c->source)
                    nextRequest(c);
            });
            connect(s, &QTcpSocket::bytesWritten, this, [this, c] { pump(c); });
            connect(s, &QTcpSocket::disconnected, this, [this, c] { drop(c); });
        }
    }

    void drop(Conn *c)
    {
        if (!m_conns.remove(c->socket))
            return;
        if (c->source)
            c->source->clearDemand(c);
        c->socket->disconnect(this);
        c->socket->abort();
        c->socket->deleteLater();
        delete c;
    }

    std::shared_ptr<StreamSource> lookup(const QByteArray &target)
    {
        QByteArray name = target;
        if (const qsizetype q = name.indexOf('?'); q >= 0)
            name.truncate(q);
        if (!name.startsWith('/'))
            return {};
        name = name.mid(1);
        const QString token = QString::fromLatin1(name.left(name.indexOf('.') < 0 ? name.size()
                                                                                 : name.indexOf('.')));
        QMutexLocker lock(&mutex);
        return sources.value(token);
    }

    void respondEmpty(Conn *c, const QByteArray &status, const QByteArray &extra = {})
    {
        c->socket->write("HTTP/1.1 " + status + "\r\nContent-Length: 0\r\n" + extra +
                         (c->closeAfter ? "Connection: close\r\n" : "") + "\r\n");
    }

    /// Parses the next buffered request, if a whole one has arrived, and starts its response.
    void nextRequest(Conn *c)
    {
        while (!c->source) {
            const qsizetype endOfHead = c->in.indexOf("\r\n\r\n");
            if (endOfHead < 0) {
                if (c->in.size() > kMaxHeaderBytes)
                    drop(c);
                return;
            }
            const QByteArray head = c->in.left(endOfHead);
            c->in.remove(0, endOfHead + 4);
            const QList<QByteArray> lines = head.split('\n');
            const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
            if (requestLine.size() != 3) {
                c->closeAfter = true;
                respondEmpty(c, "400 Bad Request");
                c->socket->disconnectFromHost();
                return;
            }
            const QByteArray method = requestLine.at(0);
            const QByteArray target = requestLine.at(1);
            c->closeAfter = requestLine.at(2) == "HTTP/1.0";
            QByteArray range;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines.at(i).trimmed();
                const qsizetype colon = line.indexOf(':');
                if (colon <= 0)
                    continue;
                const QByteArray name = line.left(colon).trimmed().toLower();
                const QByteArray value = line.mid(colon + 1).trimmed();
                if (name == "range")
                    range = value;
                else if (name == "connection" && value.toLower() == "close")
                    c->closeAfter = true;
            }
            if (method != "GET" && method != "HEAD") {
                c->closeAfter = true;
                respondEmpty(c, "405 Method Not Allowed", "Allow: GET, HEAD\r\n");
                c->socket->disconnectFromHost();
                return;
            }
            const std::shared_ptr<StreamSource> src = lookup(target);
            if (!src || src->state() == StreamSource::State::Failed) {
                respondEmpty(c, "404 Not Found");
                if (c->closeAfter) {
                    c->socket->disconnectFromHost();
                    return;
                }
                continue;
            }
            const qint64 total = src->total();
            bool unsatisfiable = false;
            const std::optional<ByteRange> r =
                range.isEmpty() ? std::nullopt : parseRange(range, total, &unsatisfiable);
            if (unsatisfiable) {
                respondEmpty(c, "416 Range Not Satisfiable",
                             "Content-Range: bytes */" + QByteArray::number(total) + "\r\n");
                if (c->closeAfter) {
                    c->socket->disconnectFromHost();
                    return;
                }
                continue;
            }
            const qint64 first = r ? r->first : 0;
            const qint64 last = r ? r->last : total - 1;
            QByteArray out = r ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
            out += "Content-Type: " + src->mime().toLatin1() + "\r\n";
            out += "Accept-Ranges: bytes\r\nCache-Control: no-store\r\n";
            out += "Content-Length: " + QByteArray::number(last - first + 1) + "\r\n";
            if (r)
                out += "Content-Range: bytes " + QByteArray::number(first) + '-' +
                       QByteArray::number(last) + '/' + QByteArray::number(total) + "\r\n";
            if (c->closeAfter)
                out += "Connection: close\r\n";
            out += "\r\n";
            c->socket->write(out);
            if (method == "HEAD" || last < first) {
                if (c->closeAfter) {
                    c->socket->disconnectFromHost();
                    return;
                }
                continue;
            }
            qCDebug(lcMedia, "player asks for %lld..%lld of %lld", first, last, total);
            c->source = src;
            c->pos = first;
            c->end = last;
            pump(c);
            return;
        }
    }

    /// Sends what is on disk of the current response, up to the socket's high-water mark.
    void pump(Conn *c)
    {
        if (!m_conns.contains(c->socket) || !c->source)
            return;
        c->waiting = false;
        while (c->pos <= c->end && c->socket->bytesToWrite() < kHighWater) {
            const StreamSource::State state = c->source->state();
            if (state == StreamSource::State::Failed) {
                drop(c);
                return;
            }
            QByteArray chunk;
            if (const qint64 there = c->source->available(c->pos); there > 0) {
                QFile f(c->source->path());
                if (f.open(QIODevice::ReadOnly) && f.seek(c->pos))
                    chunk = f.read(qMin(qMin(kChunk, there), c->end + 1 - c->pos));
            }
            if (chunk.isEmpty()) {
                if (state == StreamSource::State::Done && c->source->state() == StreamSource::State::Done) {
                    drop(c); // finished but shorter than announced (or pruned): cut off
                    return;
                }
                c->waiting = true;
                c->source->setDemand(c, c->pos);
                if (!m_poll->isActive())
                    m_poll->start();
                return;
            }
            c->source->clearDemand(c);
            c->socket->write(chunk);
            c->pos += chunk.size();
        }
        if (c->pos > c->end) {
            c->source.reset();
            if (c->closeAfter) {
                c->socket->disconnectFromHost();
                return;
            }
            nextRequest(c);
        }
    }

    void pollWaiting()
    {
        bool any = false;
        // By socket, not by Conn: pump() may drop (delete) the Conn. The sockets are only
        // deleteLater'd, so their pointers stay valid keys for this pass.
        const QList<QTcpSocket *> sockets = m_conns.keys();
        for (QTcpSocket *s : sockets) {
            Conn *c = m_conns.value(s);
            if (!c || !c->waiting)
                continue;
            pump(c);
            c = m_conns.value(s);
            any = any || (c && c->waiting);
        }
        if (!any)
            m_poll->stop();
    }

    QTcpServer *m_server = nullptr;
    QTimer *m_poll = nullptr;
    QHash<QTcpSocket *, Conn *> m_conns;
};

MediaStreamServer::MediaStreamServer(Backend &backend) : Service(backend) {}

MediaStreamServer::~MediaStreamServer()
{
    stop();
}

void MediaStreamServer::start()
{
    if (m_worker)
        return;
    m_thread.setObjectName(QStringLiteral("panbooru-stream"));
    m_worker = new StreamWorker;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, [this] { return m_worker->listen(); },
                              Qt::BlockingQueuedConnection, qReturnArg(m_port));
}

void MediaStreamServer::stop()
{
    if (!m_worker)
        return;
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->shutdown(); },
                              Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    m_worker = nullptr;
    m_port = 0;
}

QUrl MediaStreamServer::publish(std::shared_ptr<StreamSource> source, const QString &ext)
{
    if (!m_worker || m_port == 0 || !source)
        return {};
    quint32 words[4];
    QRandomGenerator::system()->fillRange(words);
    const QString token =
        QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof words).toHex());
    {
        QMutexLocker lock(&m_worker->mutex);
        m_worker->sources.insert(token, std::move(source));
        m_worker->order.append(token);
        while (m_worker->order.size() > kMaxSources)
            m_worker->sources.remove(m_worker->order.takeFirst());
    }
    QUrl url;
    url.setScheme(QStringLiteral("http"));
    url.setHost(QStringLiteral("127.0.0.1"));
    url.setPort(m_port);
    url.setPath(QLatin1Char('/') + token + (ext.isEmpty() ? QString() : QLatin1Char('.') + ext));
    return url;
}

} // namespace panbooru::backend
