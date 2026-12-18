#pragma once

#include "backend/backend.h"
#include "backend/media/byteranges.h"

#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <QThread>
#include <QUrl>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// A file that may still be downloading, in any order, served by `MediaStreamServer`.
/// Thread-safe: the downloader updates it, the server thread reads it and says which bytes its
/// clients wait for.
class StreamSource
{
public:
    enum class State { Growing, Done, Failed };

    StreamSource(const QString &path, qint64 total, const QString &mime);

    qint64 total() const { return m_total; }
    QString mime() const { return m_mime; }
    QString path() const;
    State state() const;

    void addRange(qint64 first, qint64 length);
    void addRanges(const ByteRanges &ranges);
    /// Bytes on disk without a gap from `pos` on.
    qint64 available(qint64 pos) const;

    /// `who` (one connection) waits for the byte at `pos`.
    void setDemand(const void *who, qint64 pos);
    void clearDemand(const void *who);
    /// Positions waited for, the newest wait first.
    QList<qint64> demands() const;
    /// Called on the server thread whenever a wait begins or moves. Must not call back into the
    /// source. Once this returns, the previous function no longer runs.
    void onDemand(std::function<void()> callback);

    /// The download finished; the file now lives at `finalPath` (complete, `total` bytes).
    void finish(const QString &finalPath);
    /// The download failed; open responses are cut off and new requests get 404.
    void fail();

private:
    struct Demand {
        qint64 pos = 0;
        quint64 seq = 0;
    };
    mutable QMutex m_mutex;
    QString m_path;
    State m_state = State::Growing;
    ByteRanges m_ranges;
    QHash<const void *, Demand> m_demands;
    quint64 m_demandSeq = 0;
    std::function<void()> m_onDemand;
    const qint64 m_total;
    const QString m_mime;
};

class StreamWorker;

/// Serves files that are still downloading to `QMediaPlayer` over HTTP on 127.0.0.1, so a remote
/// video starts playing after its first bytes instead of after the whole download (Qt's macOS
/// backend cannot stream from a growing QIODevice: it reads it on the main thread and spins on
/// short reads). Every published file gets its own URL with a random 128-bit token; nothing else
/// is served. GET and HEAD with byte ranges; bytes not on disk yet are waited for, and the source
/// tells its download which (`RangeDownload` fetches those first). The server never touches the network itself: the bytes come from downloads made
/// through `SafeFetcher`. Runs on its own thread; `publish` may be called from any thread.
class MediaStreamServer : public Service
{
    Q_OBJECT
public:
    explicit MediaStreamServer(Backend &backend);
    ~MediaStreamServer() override;
    void start() override;
    void stop() override;

    /// `http://127.0.0.1:<port>/<token>.<ext>` for `source`, or an invalid URL when the server is
    /// not listening. `ext` names the container (AVFoundation looks at it).
    QUrl publish(std::shared_ptr<StreamSource> source, const QString &ext);

    /// Published sources kept; the oldest is dropped (its URL then answers 404).
    static constexpr int kMaxSources = 64;

private:
    QThread m_thread;
    StreamWorker *m_worker = nullptr;
    quint16 m_port = 0;
};

} // namespace panbooru::backend
