#pragma once

#include "backend/media/byteranges.h"
#include "backend/media/streamserver.h"
#include "backend/net/safefetcher.h"

#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// Downloads one file in ranges, where a player needs them first: a skip ahead, or the index at
/// the end of an MP4, is fetched at once instead of after everything before it. With nobody
/// waiting it fills the gaps until the file is complete.
///
/// - Reads the positions players wait for from its `StreamSource` (`setSource`).
/// - Retries dropped, silent and rate-limited requests by itself and keeps what it has.
/// - `pause` stops the network and keeps the bytes, so a later `start` carries on.
/// Lives on one thread (the fetcher's callbacks arrive there). The destructor removes the file
/// unless the download completed.
class RangeDownload : public QObject
{
    Q_OBJECT
public:
    struct Callbacks {
        std::function<void(qint64 total)> ready; ///< the size is known and the first bytes are there
        std::function<void(qint64 have, qint64 total)> progress;
        /// Once per `start`, unless paused first. On success the file is complete and closed.
        std::function<void(const FetchResult &)> done;
    };

    RangeDownload(SafeFetcher *fetcher, const QUrl &url, const QString &path, QObject *parent = nullptr);
    ~RangeDownload() override;

    void start(Callbacks callbacks);
    void pause();
    /// The source players read from; gets every range there is and every one that arrives.
    void setSource(const std::shared_ptr<StreamSource> &source);
    QString path() const { return m_file.fileName(); }

    static constexpr qint64 kSegment = 8 * 1024 * 1024; ///< most bytes asked for in one request
    /// A wait this close ahead of a running request is served by it.
    static constexpr qint64 kNear = 512 * 1024;
    /// A wait this close ahead of another wait is one place in the video: one request for both.
    static constexpr qint64 kPlace = 4 * 1024 * 1024;
    static constexpr int kMaxFetches = 4;
    static constexpr int kStallMs = 10000;   ///< a request silent for this long is retried
    static constexpr qint64 kClose = 8 * 1024 * 1024; ///< this far ahead of a wait: still the same place
    static constexpr int kIdleMs = 2000;     ///< a request nobody waited for this long makes room
    static constexpr int kLeftMs = 300;      ///< ...and this long when it is far from every wait
    static constexpr int kMaxFailures = 6;   ///< in a row, without data in between
    static constexpr qint64 kMaxWaitMs = 60000; ///< a longer rate limit is reported instead
    void setTestRetryMs(int ms) { m_retryMs = ms; }

private:
    struct Fetch {
        quint64 id = 0;
        qint64 first = 0;
        qint64 pos = 0; ///< next byte it brings
        qint64 end = 0;
        qint64 lastWantedMs = 0;
        bool filler = false; ///< started with nobody waiting
        std::function<void()> abort;
    };
    void schedule();
    void startFetch(qint64 pos);
    void abortAt(qsizetype index);
    void abortAll();
    void received(quint64 id, const SafeFetcher::RangeChunk &chunk);
    void finished(quint64 id, const FetchResult &result);
    void end(const FetchResult &result);
    void fail(const QString &code, const QString &message);

    QPointer<SafeFetcher> m_fetcher;
    const QUrl m_url;
    QFile m_file;
    Callbacks m_callbacks;
    std::shared_ptr<StreamSource> m_source;
    ByteRanges m_have;
    QList<Fetch> m_fetches;
    QTimer m_retry;
    QTimer m_review; ///< looks for idle requests while several run
    QElapsedTimer m_clock;
    quint64 m_lastId = 0;
    qint64 m_total = -1;
    qint64 m_cursor = 0; ///< where the last request got to; filling continues there
    qint64 m_sinceFailure = 0;
    int m_failures = 0;
    int m_retryMs = 500;
    bool m_running = false;
    bool m_ready = false;
    bool m_complete = false;
    bool m_linear = false; ///< the server ignores ranges: one request from the start
};

} // namespace panbooru::backend
