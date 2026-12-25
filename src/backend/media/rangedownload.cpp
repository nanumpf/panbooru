#include "rangedownload.h"

#include "backend/log.h"

#include <algorithm>

namespace panbooru::backend
{

RangeDownload::RangeDownload(SafeFetcher *fetcher, const QUrl &url, const QString &path, QObject *parent)
    : QObject(parent), m_fetcher(fetcher), m_url(url), m_file(path)
{
    m_clock.start();
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &RangeDownload::schedule);
    m_review.setInterval(kIdleMs / 4);
    connect(&m_review, &QTimer::timeout, this, &RangeDownload::schedule);
}

RangeDownload::~RangeDownload()
{
    setSource({});
    abortAll();
    m_file.close();
    if (!m_complete)
        m_file.remove();
}

void RangeDownload::start(Callbacks callbacks)
{
    m_callbacks = std::move(callbacks);
    m_running = true;
    m_ready = false;
    m_failures = 0;
    QMetaObject::invokeMethod(this, [this] {
        if (!m_running || m_ready)
            return;
        if (m_total >= 0 && m_have.size() > 0) { // resumed
            m_ready = true;
            if (m_callbacks.ready)
                m_callbacks.ready(m_total);
        }
        schedule();
    }, Qt::QueuedConnection);
}

void RangeDownload::pause()
{
    m_running = false;
    m_callbacks = {};
    m_retry.stop();
    abortAll();
    setSource({});
}

void RangeDownload::setSource(const std::shared_ptr<StreamSource> &source)
{
    if (m_source)
        m_source->onDemand({});
    m_source = source;
    if (!m_source)
        return;
    m_source->addRanges(m_have);
    // Called on the server's thread.
    m_source->onDemand([this] { QMetaObject::invokeMethod(this, &RangeDownload::schedule, Qt::QueuedConnection); });
}

void RangeDownload::schedule()
{
    if (!m_running || m_retry.isActive())
        return;
    if (m_total < 0) {
        if (m_fetches.isEmpty())
            startFetch(0);
        return;
    }
    if (m_linear) {
        if (m_fetches.isEmpty())
            startFetch(0);
        return;
    }
    const qint64 now = m_clock.elapsed();
    QList<qint64> missing; // newest wait first
    const QList<qint64> waits = m_source ? m_source->demands() : QList<qint64>{};
    for (qint64 pos : waits) {
        if (pos >= m_total || m_have.available(pos) > 0)
            continue;
        const auto serving = std::find_if(m_fetches.begin(), m_fetches.end(), [&](const Fetch &f) {
            return pos >= f.pos && pos < f.end && pos - f.pos <= kNear;
        });
        if (serving != m_fetches.end())
            serving->lastWantedMs = now, serving->filler = false;
        else
            missing.append(pos);
    }
    // A player that skips asks for two places close together: where the picture can start (its
    // key frame) and a little further on, and reads from the first to the second before it shows
    // anything. Two requests would share the connection, and not fairly. One from the first place
    // brings everything in the order it is needed.
    const auto reached = [&](qint64 pos, qint64 from) { return pos > from && pos - from <= kPlace; };
    for (qsizetype i = missing.size() - 1; i >= 0; --i) {
        const qint64 pos = missing.at(i);
        // Wanted a moment ago counts: the wait for the first place ends with every byte it gets.
        const auto onItsWay = std::find_if(m_fetches.begin(), m_fetches.end(), [&](const Fetch &f) {
            return !f.filler && now - f.lastWantedMs <= kIdleMs && pos < f.end && reached(pos, f.pos);
        });
        if (onItsWay != m_fetches.end())
            onItsWay->lastWantedMs = now;
        if (onItsWay != m_fetches.end() || std::any_of(missing.cbegin(), missing.cend(), [&](qint64 m) { return reached(pos, m); }))
            missing.removeAt(i);
    }
    for (qint64 pos : std::as_const(missing)) {
        // The further place was asked for a moment earlier and has a request that brought nothing yet.
        for (qsizetype i = m_fetches.size() - 1; i >= 0; --i)
            if (m_fetches.at(i).pos == m_fetches.at(i).first && reached(m_fetches.at(i).first, pos))
                abortAt(i);
    }
    // Requests nobody waits for any more take bandwidth from those somebody does. One that is
    // not just ahead of a wait belongs to a place the player has left and goes soon. One that is
    // may be the other half of what plays now (sound and picture are read in turns) and gets
    // longer. Never at once: a wait is over with the first bytes, and the next one follows in a
    // moment.
    QList<qint64> places = missing;
    for (const Fetch &f : std::as_const(m_fetches))
        if (f.lastWantedMs == now)
            places.append(f.pos);
    if (!places.isEmpty()) {
        for (qsizetype i = m_fetches.size() - 1; i >= 0; --i) {
            const Fetch &f = m_fetches.at(i);
            const bool close = std::any_of(places.cbegin(), places.cend(), [&](qint64 p) { return f.pos >= p - kNear && f.pos - p <= kClose; });
            if (now - f.lastWantedMs > (close ? kIdleMs : kLeftMs))
                abortAt(i);
        }
    }
    for (qint64 pos : std::as_const(missing)) {
        if (m_fetches.size() >= kMaxFetches) {
            const auto oldest = std::min_element(m_fetches.cbegin(), m_fetches.cend(), [](const Fetch &a, const Fetch &b) {
                return a.lastWantedMs < b.lastWantedMs;
            });
            if (oldest->lastWantedMs == now)
                break;
            abortAt(oldest - m_fetches.cbegin());
        }
        startFetch(pos);
    }
    if (m_fetches.isEmpty()) {
        const qint64 gap = m_have.firstGap(m_cursor, m_total);
        if (gap >= 0) {
            startFetch(gap);
            m_fetches.last().filler = true;
            m_fetches.last().lastWantedMs = now - kIdleMs - 1; // first to make room
        }
    }
    if (m_fetches.size() > 1)
        m_review.start();
    else
        m_review.stop();
}

void RangeDownload::startFetch(qint64 pos)
{
    Fetch f;
    f.id = ++m_lastId;
    f.first = pos;
    f.pos = pos;
    f.end = pos + kSegment;
    f.lastWantedMs = m_clock.elapsed();
    if (m_total >= 0) {
        f.end = qMin(f.end, m_have.nextStart(pos, m_total));
        for (const Fetch &other : std::as_const(m_fetches))
            if (other.pos > pos)
                f.end = qMin(f.end, other.pos);
        if (m_linear) // always from the start: a server that honours this range must get to the end
            f.end = m_total;
    }
    m_fetches.append(f);
    if (!m_fetcher)
        return;
    const quint64 id = f.id;
    qCDebug(lcMedia, "video %p: request %llu for %lld..%lld (%lld running)", static_cast<void *>(this), id, pos, f.end, qlonglong(m_fetches.size()));
    m_fetches.last().abort = m_fetcher->fetchRange(
        m_url, FetchKind::Media, pos, f.end - pos, kStallMs, this,
        [this, id](const SafeFetcher::RangeChunk &chunk) { received(id, chunk); },
        [this, id](const FetchResult &result) { finished(id, result); });
}

void RangeDownload::abortAt(qsizetype index)
{
    const Fetch f = m_fetches.takeAt(index);
    qCDebug(lcMedia, "video %p: request %llu dropped at %lld", static_cast<void *>(this), f.id, f.pos);
    if (f.abort)
        f.abort();
}

void RangeDownload::abortAll()
{
    while (!m_fetches.isEmpty())
        abortAt(m_fetches.size() - 1);
    m_review.stop();
}

void RangeDownload::received(quint64 id, const SafeFetcher::RangeChunk &chunk)
{
    auto it = std::find_if(m_fetches.begin(), m_fetches.end(), [id](const Fetch &f) { return f.id == id; });
    if (!m_running || it == m_fetches.end() || chunk.bytes.isEmpty())
        return;
    if (m_total >= 0 && chunk.total != m_total) {
        // Another file under the same URL: nothing here fits it.
        m_have.clear();
        m_total = -1;
        fail(QStringLiteral("NETWORK"), QStringLiteral("The file changed upstream"));
        return;
    }
    m_total = chunk.total;
    if ((!m_file.isOpen() && !m_file.open(QIODevice::ReadWrite | QIODevice::Truncate)) ||
        !m_file.seek(chunk.offset) || m_file.write(chunk.bytes) != chunk.bytes.size() || !m_file.flush()) {
        fail(QStringLiteral("IO"), QStringLiteral("Cannot write the destination file"));
        return;
    }
    const qint64 size = chunk.bytes.size();
    if (it->pos == it->first)
        qCDebug(lcMedia, "video %p: request %llu answered", static_cast<void *>(this), id);
    if (it->pos == it->first)
        it->lastWantedMs = qMax<qint64>(it->lastWantedMs, it->filler ? 0 : m_clock.elapsed()); // it gets its chance
    it->pos = chunk.offset + size;
    if (it->pos > it->end) { // the whole file instead of the range
        m_linear = true;
        it->end = m_total;
    }
    m_cursor = it->pos;
    m_have.add(chunk.offset, size);
    m_sinceFailure += size;
    if (m_sinceFailure >= 64 * 1024)
        m_failures = 0;
    if (m_source)
        m_source->addRange(chunk.offset, size);
    if (!m_ready) {
        m_ready = true;
        if (m_callbacks.ready)
            m_callbacks.ready(m_total);
    }
    const qint64 have = m_have.size();
    if (m_callbacks.progress)
        m_callbacks.progress(have, m_total);
    if (!m_running)
        return; // paused by a callback
    if (have >= m_total) {
        FetchResult ok;
        ok.status = 200;
        m_complete = true;
        end(ok);
        return;
    }
    // Ran into bytes another request brought: the rest is someone else's.
    if (!m_linear && m_have.available(chunk.offset + size) > 0) {
        for (qsizetype i = 0; i < m_fetches.size(); ++i)
            if (m_fetches.at(i).id == id) {
                abortAt(i);
                break;
            }
    }
    schedule();
}

void RangeDownload::finished(quint64 id, const FetchResult &result)
{
    const auto it = std::find_if(m_fetches.cbegin(), m_fetches.cend(), [id](const Fetch &f) { return f.id == id; });
    if (!m_running || it == m_fetches.cend())
        return; // aborted by us
    const bool progressed = it->pos >= it->end;
    const qint64 from = it->pos;
    m_fetches.erase(it);
    if (result.ok() && progressed) {
        schedule();
        return;
    }
    if (result.errorCode == QLatin1String("NO_RANGES") && from > 0) {
        m_linear = true;
        schedule();
        return;
    }
    const bool refused = result.status >= 400 && result.status < 500 && result.status != 408 && result.status != 429;
    const bool fatal = refused || result.errorCode == QLatin1String("POLICY_REJECTED") ||
                       result.errorCode == QLatin1String("NO_RANGES") ||
                       result.errorCode == QLatin1String("TOO_LARGE") || result.retryAfterMs > kMaxWaitMs;
    ++m_failures;
    m_sinceFailure = 0;
    if (fatal || m_failures > kMaxFailures) {
        if (result.ok())
            fail(QStringLiteral("NETWORK"), QStringLiteral("Network error"));
        else
            end(result);
        return;
    }
    const qint64 wait = qMin<qint64>(qint64(m_retryMs) << (m_failures - 1), 8000);
    m_retry.start(int(qMax(wait, result.retryAfterMs)));
}

void RangeDownload::fail(const QString &code, const QString &message)
{
    FetchResult r;
    r.errorCode = code;
    r.error = message;
    end(r);
}

void RangeDownload::end(const FetchResult &result)
{
    const auto done = std::move(m_callbacks.done);
    pause();
    if (m_complete)
        m_file.close();
    if (done)
        done(result);
}

} // namespace panbooru::backend
