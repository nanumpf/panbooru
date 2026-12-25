#include "gelboorufetcher.h"

#include "backend/log.h"
#include "core/postkey.h"

#include <QTimer>
#include <QUrlQuery>
#include <utility>
#include <QDateTime>
#include <QFile>
#include <QHostInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThread>
#include <memory>

namespace panbooru::backend
{

namespace
{

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

/// Retry-After as delay seconds or an HTTP date. 0 when absent or unreadable; capped at 1 hour.
qint64 parseRetryAfter(const QByteArray &value)
{
    if (value.isEmpty())
        return 0;
    bool ok = false;
    const qint64 seconds = value.trimmed().toLongLong(&ok);
    qint64 ms = 0;
    if (ok) {
        ms = seconds * 1000;
    } else {
        // An HTTP date is always in "GMT", which Qt reads only as an offset.
        QString date = QString::fromLatin1(value.trimmed());
        if (date.endsWith(QLatin1String("GMT")))
            date.replace(date.size() - 3, 3, QStringLiteral("+0000"));
        const QDateTime when = QDateTime::fromString(date, Qt::RFC2822Date);
        if (when.isValid())
            ms = when.toMSecsSinceEpoch() - nowMs();
    }
    return qBound<qint64>(0, ms, qint64(3600) * 1000);
}

void deliver(const QPointer<QObject> &context, bool hasContext, std::function<void()> fn)
{
    if (!hasContext) {
        fn();
        return;
    }
    if (!context)
        return; // the requester is gone
    if (context->thread() == QThread::currentThread()) {
        fn();
        return;
    }
    QMetaObject::invokeMethod(context.data(), std::move(fn), Qt::QueuedConnection);
}

} // namespace

std::function<void()> SafeFetcher::fetchRange(const QUrl &, FetchKind, qint64, qint64, int,
                                              QObject *context, OnChunk, Done done)
{
    deliver(context, context != nullptr, [done = std::move(done)] {
        FetchResult r;
        r.errorCode = QStringLiteral("NO_RANGES");
        r.error = QStringLiteral("Ranges are not supported");
        done(r);
    });
    return [] {};
}

std::function<void()> SafeFetcher::post(const QUrl &, FetchKind, const QByteArray &,
                                        const QByteArray &, QObject *context, Done done, qint64)
{
    deliver(context, context != nullptr, [done = std::move(done)] {
        FetchResult r;
        r.errorCode = QStringLiteral("NETWORK");
        r.error = QStringLiteral("Posting is not supported");
        done(r);
    });
    return [] {};
}

namespace
{
std::function<QList<QHostAddress>(const QString &)> &testDefaultResolver()
{
    static std::function<QList<QHostAddress>(const QString &)> resolver;
    return resolver;
}
} // namespace

GelbooruFetcher::GelbooruFetcher(QObject *parent) : SafeFetcher(), m_nam(this)
{
    m_resolver = testDefaultResolver();
    setParent(parent);
    m_nam.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    // No cookies, ever (docs/NATIVE-PLAN.md N3).
    m_nam.setCookieJar(nullptr);
}

QNetworkAccessManager *GelbooruFetcher::newManager()
{
    auto *nam = new QNetworkAccessManager(this);
    nam->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    nam->setCookieJar(nullptr);
    return nam;
}

QNetworkAccessManager *GelbooruFetcher::newMediaManager()
{
    QNetworkAccessManager *nam = newManager();
    m_mediaUse.insert(nam, {});
    return nam;
}

GelbooruFetcher::MediaSlot *GelbooruFetcher::mediaSlot(QNetworkAccessManager *nam)
{
    for (MediaSlot &slot : m_media)
        if (slot.nam == nam)
            return &slot;
    return nullptr;
}

QNetworkAccessManager *GelbooruFetcher::mediaManager(bool ranged)
{
    if (!m_media[0].nam)
        m_media[0].nam = newMediaManager();
    if (!ranged)
        return m_media[0].nam;
    if (!m_media[1].nam) { // ready before the player skips
        m_media[1].nam = newMediaManager();
        warm(m_media[1].nam);
        return m_media[0].nam;
    }
    return m_mediaUse.value(m_media[1].nam).ranged < m_mediaUse.value(m_media[0].nam).ranged ? m_media[1].nam
                                                                                              : m_media[0].nam;
}

void GelbooruFetcher::warm(QNetworkAccessManager *nam)
{
    if (!m_mediaLast.url().isValid())
        return;
    QNetworkRequest request = m_mediaLast;
    request.setRawHeader("Range", "bytes=0-0");
    QNetworkReply *reply = nam->get(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    // A server without range support sends the whole file: not for one byte.
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > 1)
            reply->abort();
    });
}

void GelbooruFetcher::mediaReceived(QNetworkAccessManager *nam, qint64 bytes)
{
    MediaSlot *slot = mediaSlot(nam);
    if (!slot)
        return;
    const qint64 carried = m_mediaUse[nam].bytes += bytes;
    if (carried >= m_mediaBudget) {
        retireMedia(nam);
    } else if (carried >= m_mediaBudget / 2 && !slot->next) {
        slot->next = newMediaManager();
        warm(slot->next);
    }
}

void GelbooruFetcher::retireMedia(QNetworkAccessManager *nam, bool broken)
{
    MediaSlot *slot = mediaSlot(nam);
    if (!slot)
        return;
    slot->nam = std::exchange(slot->next, nullptr);
    if (!slot->nam && !broken) {
        slot->nam = newMediaManager();
        warm(slot->nam);
    }
    ++m_mediaGeneration;
    if (m_mediaUse.value(nam).replies == 0) {
        m_mediaUse.remove(nam);
        nam->deleteLater();
    }
}

void GelbooruFetcher::mediaReplyDone(QNetworkAccessManager *nam, bool ranged)
{
    auto it = m_mediaUse.find(nam);
    if (it == m_mediaUse.end())
        return;
    if (ranged)
        --it->ranged;
    if (--it->replies == 0 && !mediaSlot(nam) && nam != m_media[0].next && nam != m_media[1].next) {
        m_mediaUse.erase(it);
        nam->deleteLater();
    }
}

void GelbooruFetcher::setBackoff(qint64 baseMs, qint64 capMs)
{
    m_backoffBaseMs = baseMs;
    m_backoffCapMs = capMs;
}

void GelbooruFetcher::setDestinations(const QList<DestinationOptions> &destinations)
{
    if (thread() == QThread::currentThread()) {
        m_destinations = destinations;
        return;
    }
    // Requests are routed on the fetcher's thread; queued like them, so every request asked for
    // after this call sees the new list.
    QMetaObject::invokeMethod(
        this, [this, destinations] { m_destinations = destinations; }, Qt::QueuedConnection);
}

void GelbooruFetcher::setTestHostOverride(const QString &host, const QUrl &target)
{
    m_overrides.insert(host.toLower(), target);
    qWarning() << "GelbooruFetcher: test host override active for" << host;
}

void GelbooruFetcher::setTestDefaultResolver(
    std::function<QList<QHostAddress>(const QString &)> resolver)
{
    testDefaultResolver() = std::move(resolver);
}

void GelbooruFetcher::setTestResolver(std::function<QList<QHostAddress>(const QString &)> resolver)
{
    m_resolver = std::move(resolver);
}

GelbooruFetcher::RateLimit GelbooruFetcher::rateLimit(FetchKind kind, const QString &booru) const
{
    return rateLimit(StateKey{booru, kind, false});
}

GelbooruFetcher::RateLimit GelbooruFetcher::rateLimit(const Job &job) const
{
    const RateLimit own = rateLimit(stateKey(job));
    if (!job.tagLookup)
        return own;
    const RateLimit api = rateLimit(StateKey{job.booru, job.kind, false});
    return api.retryAfterMs > own.retryAfterMs ? api : own;
}

GelbooruFetcher::RateLimit GelbooruFetcher::rateLimit(const StateKey &key) const
{
    const State s = m_state.value(key);
    RateLimit r;
    r.consecutiveFailures = s.failures;
    const qint64 remaining = s.nextAllowedMs - nowMs();
    r.limited = remaining > 0;
    r.retryAfterMs = qMax<qint64>(0, remaining);
    return r;
}

void GelbooruFetcher::recordFailure(const StateKey &key, qint64 sentAtMs, qint64 retryAfterMs)
{
    const FetchKind kind = key.kind;
    State &s = m_state[key];
    const qint64 now = nowMs();
    if (s.failures > 0 && sentAtMs <= s.lastFailureMs) {
        // Sent before the failure that started this wait: same episode, don't escalate.
        const qint64 until = now + retryAfterMs;
        if (until > s.nextAllowedMs) {
            s.nextAllowedMs = until;
            Q_EMIT rateLimitChanged(kind);
        }
        return;
    }
    s.failures = qMin(s.failures + 1, 30);
    s.lastFailureMs = now;
    qint64 backoff = m_backoffBaseMs;
    for (int i = 1; i < s.failures && backoff < m_backoffCapMs; ++i)
        backoff *= 2;
    backoff = qMin(backoff, m_backoffCapMs);
    s.nextAllowedMs = now + qMax(backoff, retryAfterMs);
    Q_EMIT rateLimitChanged(kind);
}

void GelbooruFetcher::recordSuccess(const Job &job)
{
    const auto it = m_state.find(stateKey(job));
    if (it == m_state.end())
        return;
    State &s = *it;
    if (s.failures == 0 && s.nextAllowedMs == 0)
        return;
    if (job.sentAtMs <= s.lastFailureMs)
        return; // an older request finishing late says nothing about the server now
    s.failures = 0;
    s.nextAllowedMs = 0;
    Q_EMIT rateLimitChanged(job.kind);
}

bool GelbooruFetcher::paced(const Job &job) const
{
    return job.kind == FetchKind::Api &&
           (m_paceOverridden ||
            (m_budgetTest && (apiPerMinute(job.booru) > 0 || apiPerSecond(job.booru) > 0)) ||
            !m_overrides.contains(job.url.host()));
}

int GelbooruFetcher::apiPerMinute(const QString &booru) const
{
    for (const DestinationOptions &d : m_destinations)
        if (d.booru == booru)
            return d.apiPerMinute;
    return 0;
}

int GelbooruFetcher::apiPerSecond(const QString &booru) const
{
    for (const DestinationOptions &d : m_destinations)
        if (d.booru == booru)
            return d.apiPerSecond;
    return 0;
}

GelbooruFetcher::Pace GelbooruFetcher::pace(const QString &booru) const
{
    const int perSecond = apiPerSecond(booru);
    const int allowed = perSecond > 0 ? perSecond : apiPerMinute(booru);
    if (allowed <= 0)
        return {m_apiPaceMs, m_apiBurst};
    const qint64 window = perSecond > 0 && !m_budgetTest ? kSecondWindowMs : m_budgetWindowMs;
    // `burst` at once and one every `paceMs` after that: at most burst + window / paceMs in any
    // window, which stays within the share of the budget.
    const int budget = allowed * kBudgetShare / 100;
    const int burst = qBound(1, budget / 2, kBudgetBurst);
    return {window / qMax(1, budget - burst), burst};
}

void GelbooruFetcher::sendPaced(const QString &booru)
{
    for (;;) {
        ApiQueue &queue = m_apiQueues[booru];
        auto &waiting = queue.first.empty() ? queue.tagLookups : queue.first;
        if (waiting.empty())
            return;
        // Turns are `paceMs` apart; an idle booru has saved up `burst` of them.
        const Pace turns = pace(booru);
        const qint64 now = nowMs();
        const qint64 next = qMax(queue.nextTurnMs, now);
        if (const qint64 wait = next - now - (turns.burst - 1) * turns.paceMs; wait > 0) {
            if (!std::exchange(queue.timed, true)) {
                QTimer::singleShot(wait, this, [this, booru] {
                    m_apiQueues[booru].timed = false;
                    sendPaced(booru);
                });
            }
            return;
        }
        queue.nextTurnMs = next + turns.paceMs;
        const std::shared_ptr<Job> job = waiting.front();
        waiting.pop_front();
        job->hasSlot = true;
        begin(job);
    }
}

void GelbooruFetcher::fetch(const QUrl &url, FetchKind kind, QObject *context, Done done,
                            qint64 maxBytes)
{
    auto job = std::make_shared<Job>();
    job->url = url;
    job->kind = kind;
    job->context = context;
    job->hasContext = context != nullptr;
    job->done = std::move(done);
    job->maxBytes = maxBytes;
    QMetaObject::invokeMethod(this, [this, job] { begin(job); }, Qt::QueuedConnection);
}

void GelbooruFetcher::download(const QUrl &url, FetchKind kind, const QString &destFile,
                               QObject *context, Progress progress, Done done,
                               std::function<bool()> shouldCancel)
{
    auto job = std::make_shared<Job>();
    job->url = url;
    job->kind = kind;
    job->context = context;
    job->hasContext = context != nullptr;
    job->done = std::move(done);
    job->progress = std::move(progress);
    job->destFile = destFile;
    job->maxBytes = kMaxDownloadBytes;
    job->shouldCancel = std::move(shouldCancel);
    QMetaObject::invokeMethod(this, [this, job] { begin(job); }, Qt::QueuedConnection);
}

std::function<void()> GelbooruFetcher::fetchRange(const QUrl &url, FetchKind kind, qint64 offset,
                                                  qint64 length, int stallMs, QObject *context,
                                                  OnChunk onChunk, Done done)
{
    auto job = std::make_shared<Job>();
    job->url = url;
    job->kind = kind;
    job->context = context;
    job->hasContext = context != nullptr;
    job->done = std::move(done);
    job->onChunk = std::move(onChunk);
    job->rangeOffset = offset;
    job->rangeLength = length;
    job->timeoutMs = stallMs;
    job->maxBytes = kMaxDownloadBytes;
    return beginAbortable(job);
}

std::function<void()> GelbooruFetcher::post(const QUrl &url, FetchKind kind,
                                            const QByteArray &contentType, const QByteArray &body,
                                            QObject *context, Done done, qint64 maxBytes)
{
    auto job = std::make_shared<Job>();
    job->url = url;
    job->kind = kind;
    job->context = context;
    job->hasContext = context != nullptr;
    job->done = std::move(done);
    job->isPost = true;
    job->contentType = contentType;
    job->postBody = body;
    job->maxBytes = maxBytes;
    return beginAbortable(job);
}

std::function<void()> GelbooruFetcher::beginAbortable(const std::shared_ptr<Job> &job)
{
    job->shouldCancel = [raw = job.get()] { return raw->aborted.load(); };
    QMetaObject::invokeMethod(this, [this, job] { begin(job); }, Qt::QueuedConnection);
    return [self = QPointer<GelbooruFetcher>(this), weak = std::weak_ptr<Job>(job)] {
        const auto j = weak.lock();
        if (!j || j->aborted.exchange(true) || !self)
            return;
        QMetaObject::invokeMethod(self.data(), [weak] {
            const auto live = weak.lock();
            if (live && live->reply)
                live->reply->abort();
        }, Qt::QueuedConnection);
    };
}

void GelbooruFetcher::finish(const std::shared_ptr<Job> &job, FetchResult result)
{
    if (!job->done)
        return;
    Done done = std::move(job->done);
    job->done = nullptr;
    deliver(job->context, job->hasContext, [done = std::move(done), result = std::move(result)] {
        done(result);
    });
}

void GelbooruFetcher::fail(const std::shared_ptr<Job> &job, const QString &code,
                           const QString &message)
{
    FetchResult r;
    r.errorCode = code;
    r.error = message; // never contains the URL: it may carry credentials
    finish(job, r);
}

void GelbooruFetcher::begin(std::shared_ptr<Job> job)
{
    if (job->shouldCancel && job->shouldCancel()) {
        fail(job, QStringLiteral("ABORTED"), QStringLiteral("Cancelled"));
        return;
    }
    Routed routed = route(job->url, job->kind, m_destinations);
    if (job->isPost != (job->kind == FetchKind::ImageLookup))
        routed.verdict = Verdict::reject(QStringLiteral("method"));
    if (!routed.verdict.ok) {
        qCDebug(lcApi) << "fetch rejected by policy:" << routed.verdict.reason;
        fail(job, QStringLiteral("POLICY_REJECTED"),
             QStringLiteral("Destination rejected (%1)").arg(routed.verdict.reason));
        return;
    }
    job->booru = routed.booru;
    if (job->kind == FetchKind::Api) {
        const QUrlQuery query(job->url);
        job->tagLookup = query.queryItemValue(QStringLiteral("s")) == QLatin1String("tag") ||
                         query.queryItemValue(QStringLiteral("fields")) == QLatin1String("tag_info");
    }
    const RateLimit limit = rateLimit(*job);
    if (limit.limited) {
        FetchResult r;
        r.errorCode = QStringLiteral("RATE_LIMITED");
        r.error = QStringLiteral("Rate limited, retry later");
        r.status = 429;
        r.retryAfterMs = limit.retryAfterMs;
        finish(job, r);
        return;
    }
    if (paced(*job) && !job->hasSlot) {
        ApiQueue &queue = m_apiQueues[job->booru];
        (job->tagLookup ? queue.tagLookups : queue.first).push_back(job);
        sendPaced(job->booru);
        return;
    }
    job->hasSlot = false; // asking again takes a new turn
    job->sentAtMs = nowMs();
    const QString host = job->url.host();
    if (const auto override = m_overrides.constFind(host); override != m_overrides.constEnd()) {
        QUrl target = job->url;
        target.setScheme(override->scheme());
        target.setHost(override->host());
        target.setPort(override->port());
        send(job, target);
        return;
    }
    auto resolved = [this, job](const QList<QHostAddress> &answers) {
        const Verdict dns = checkAddresses(answers);
        if (!dns.ok) {
            qCDebug(lcApi) << "fetch rejected by DNS check:" << dns.reason;
            FetchResult r;
            // No answer is a passing failure (offline); callers give up on a refused address.
            r.hostUnreached = answers.isEmpty();
            r.errorCode = r.hostUnreached ? QStringLiteral("NETWORK")
                                          : QStringLiteral("POLICY_REJECTED");
            r.error = r.hostUnreached
                          ? QStringLiteral("Host lookup failed (%1)").arg(dns.reason)
                          : QStringLiteral("Destination rejected (%1)").arg(dns.reason);
            finish(job, r);
            return;
        }
        // Connect to the address that was checked, not whatever a second lookup returns.
        send(job, pinnedUrl(job->url, answers), job->url.host());
    };
    if (m_resolver) {
        resolved(m_resolver(host));
        return;
    }
    QHostInfo::lookupHost(host, this, [resolved](const QHostInfo &info) {
        resolved(info.error() == QHostInfo::NoError ? info.addresses() : QList<QHostAddress>{});
    });
}

void GelbooruFetcher::send(std::shared_ptr<Job> job, const QUrl &target, const QString &pinnedHost)
{
    if (job->aborted) { // while its host was being looked up
        fail(job, QStringLiteral("ABORTED"), QStringLiteral("Cancelled"));
        return;
    }
    // The destination is opened on the first data, not here: QNAM queues requests beyond its
    // per-host connection limit, and a file per queued request runs the process out of
    // descriptors when a gallery asks for a few hundred thumbnails at once.
    auto file = std::make_shared<QFile>(job->destFile);
    const bool toFile = !job->destFile.isEmpty();
    auto openFile = [file] {
        return file->isOpen() || file->open(QIODevice::WriteOnly | QIODevice::Truncate);
    };
    QNetworkRequest request(target);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(job->timeoutMs > 0 ? job->timeoutMs : m_timeoutMs);
    if (!pinnedHost.isEmpty()) {
        // The URL names the checked address; HTTP and TLS still talk to the real host.
        request.setRawHeader("Host", pinnedHost.toUtf8());
        request.setPeerVerifyName(pinnedHost);
        // HTTP/2 takes `:authority` from the URL, which names the address here. Cloudflare
        // answers that with 403 for other boorus (safebooru.org); Gelbooru accepts it and keeps
        // HTTP/2. HTTP/1.1 sends the Host header above.
        if (job->booru != core::kGelbooru)
            request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    }
    request.setRawHeader("User-Agent", "Panbooru/0.1");
    request.setRawHeader("Accept", job->kind == FetchKind::Api || job->isPost ? "application/json, */*;q=0.1"
                                                                : "*/*");
    // Gelbooru's image hosts refuse requests without a gelbooru.com referrer. A fixed Referer is
    // sent for Gelbooru's media only; the URL itself is never echoed. Other boorus get none.
    if (job->kind == FetchKind::Media && job->booru == core::kGelbooru)
        request.setRawHeader("Referer", "https://gelbooru.com/");
    const bool ranged = bool(job->onChunk);
    if (ranged) {
        request.setRawHeader("Range", "bytes=" + QByteArray::number(job->rangeOffset) + '-' +
                                          QByteArray::number(job->rangeOffset + job->rangeLength - 1));
        request.setRawHeader("Accept-Encoding", "identity"); // offsets are of the file itself
    }
    // Deliberately no Origin, Cookie or Authorization header.

    const bool media = job->kind == FetchKind::Media;
    if (media)
        m_mediaLast = request;
    QNetworkAccessManager *nam = media ? mediaManager(ranged) : &m_nam;
    if (job->isPost)
        request.setHeader(QNetworkRequest::ContentTypeHeader, job->contentType);
    QNetworkReply *reply = job->isPost ? nam->post(request, job->postBody) : nam->get(request);
    job->reply = reply;
    if (media) {
        ++m_mediaUse[nam].replies;
        m_mediaUse[nam].ranged += ranged ? 1 : 0;
    }
    auto body = std::make_shared<QByteArray>();
    auto received = std::make_shared<qint64>(0);
    auto aborted = std::make_shared<QString>(); // error code when we aborted on purpose
    auto sent = std::make_shared<bool>(false);
    connect(reply, &QNetworkReply::requestSent, this, [sent] { *sent = true; });

    auto drain = [=, this] {
        if (!reply->isOpen())
            return;
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty())
            return;
        *received += chunk.size();
        if (media)
            mediaReceived(nam, chunk.size());
        if (*received > job->maxBytes) {
            if (aborted->isEmpty()) {
                *aborted = QStringLiteral("TOO_LARGE");
                reply->abort();
            }
            return;
        }
        if (ranged) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if ((status != 200 && status != 206) || !aborted->isEmpty())
                return; // an error page
            RangeChunk piece;
            piece.offset = *received - chunk.size();
            if (status == 206) {
                // Content-Range: bytes <first>-<last>/<total>
                const QByteArray value = reply->rawHeader("Content-Range").trimmed();
                const qint64 first = value.mid(6, value.indexOf('-') - 6).trimmed().toLongLong();
                piece.total = value.mid(value.indexOf('/') + 1).toLongLong();
                if (!value.startsWith("bytes ") || piece.total <= 0 || first != job->rangeOffset) {
                    *aborted = QStringLiteral("NO_RANGES");
                    reply->abort();
                    return;
                }
                piece.offset += first;
            } else {
                piece.total = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                if (job->rangeOffset != 0 || piece.total <= 0) {
                    *aborted = QStringLiteral("NO_RANGES");
                    reply->abort();
                    return;
                }
            }
            piece.bytes = chunk;
            deliver(job->context, job->hasContext, [job, piece] {
                if (!job->aborted)
                    job->onChunk(piece);
            });
            return;
        }
        if (toFile) {
            if ((!openFile() || file->write(chunk) != chunk.size()) && aborted->isEmpty()) {
                *aborted = QStringLiteral("IO");
                reply->abort();
            }
        } else {
            body->append(chunk);
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, drain);
    connect(reply, &QNetworkReply::downloadProgress, this, [=](qint64 got, qint64 total) {
        if (total > job->maxBytes && aborted->isEmpty()) {
            *aborted = QStringLiteral("TOO_LARGE");
            reply->abort();
            return;
        }
        if (job->shouldCancel && job->shouldCancel() && aborted->isEmpty()) {
            *aborted = QStringLiteral("ABORTED");
            reply->abort();
            return;
        }
        if (job->progress)
            deliver(job->context, job->hasContext, [job, got, total] { job->progress(got, total); });
    });
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        drain();
        reply->deleteLater();
        if (media)
            mediaReplyDone(nam, ranged);
        const bool opened = file->isOpen();
        if (opened)
            file->close();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto discardPartial = [&] {
            if (!job->destFile.isEmpty())
                QFile::remove(job->destFile);
        };
        FetchResult r;
        r.status = status;
        if (job->aborted && aborted->isEmpty())
            *aborted = QStringLiteral("ABORTED");
        // A connection that went silent or broke may linger in the manager's pool: a ranged
        // request is retried at once, so let it open a new one.
        if (ranged && aborted->isEmpty() && reply->error() != QNetworkReply::NoError &&
            (status == 0 || status == 200 || status == 206))
            retireMedia(nam, true);
        if (!aborted->isEmpty()) {
            discardPartial();
            r.status = 0;
            r.errorCode = *aborted;
            r.error = *aborted == QLatin1String("TOO_LARGE") ? QStringLiteral("Response too large")
                                                             : QStringLiteral("Aborted");
            finish(job, r);
            return;
        }
        if (!checkRedirect(status).ok) {
            discardPartial();
            r.errorCode = QStringLiteral("POLICY_REJECTED");
            r.error = QStringLiteral("Destination rejected (redirect)");
            finish(job, r);
            return;
        }
        // How a booru without a known budget says "too many requests", and one with a budget per
        // second (see `kApiPaceMs`).
        const int busyStatus = apiPerSecond(job->booru) > 0 ? 429 : 404;
        if (status == busyStatus && paced(*job) && job->busyRetries < kBusyRetries) {
            ++job->busyRetries;
            QTimer::singleShot(m_busyRetryMs, this, [this, job] { begin(job); });
            return;
        }
        if (status == 429 || (status >= 500 && status < 600)) {
            discardPartial();
            qint64 retryAfter = parseRetryAfter(reply->rawHeader("Retry-After"));
            StateKey key = stateKey(*job);
            if (status == 429 && job->kind == FetchKind::Api && apiPerMinute(job->booru) > 0) {
                // The minute's budget is spent, for every API request to this booru.
                retryAfter = qMax(retryAfter, m_budgetWindowMs);
                key.tagLookup = false;
            }
            recordFailure(key, job->sentAtMs, retryAfter);
            r.retryAfterMs = rateLimit(*job).retryAfterMs;
            r.errorCode = QStringLiteral("RATE_LIMITED");
            r.error = QStringLiteral("Upstream busy (HTTP %1)").arg(status);
            if (job->isPost)
                r.body = *body; // which limit was reached
            finish(job, r);
            return;
        }
        if (status == 0) {
            discardPartial();
            const bool timeout = reply->error() == QNetworkReply::OperationCanceledError ||
                                 reply->error() == QNetworkReply::TimeoutError;
            r.errorCode = timeout ? QStringLiteral("TIMEOUT") : QStringLiteral("NETWORK");
            r.error = timeout ? QStringLiteral("Request timed out")
                              : QStringLiteral("Network error");
            const QNetworkReply::NetworkError error = reply->error();
            r.hostUnreached = (timeout && !*sent) || // no connection in all that time
                              error == QNetworkReply::ConnectionRefusedError ||
                              error == QNetworkReply::HostNotFoundError ||
                              error == QNetworkReply::TemporaryNetworkFailureError ||
                              error == QNetworkReply::UnknownNetworkError; // network or host unreachable
            finish(job, r);
            return;
        }
        if (status < 200 || status >= 300) {
            discardPartial();
            r.body = *body;
            r.errorCode = QStringLiteral("HTTP_%1").arg(status);
            r.error = QStringLiteral("HTTP %1").arg(status);
            finish(job, r);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) { // truncated body etc.
            discardPartial();
            r.errorCode = QStringLiteral("NETWORK");
            r.error = QStringLiteral("Network error");
            finish(job, r);
            return;
        }
        if (toFile && !opened) { // empty body: create the (empty) file
            if (!openFile()) {
                fail(job, QStringLiteral("IO"), QStringLiteral("Cannot write the destination file"));
                return;
            }
            file->close();
        }
        recordSuccess(*job);
        if (job->destFile.isEmpty())
            r.body = *body;
        finish(job, r);
    });
}

} // namespace panbooru::backend
