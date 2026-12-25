#include "jobservice.h"

#include <utility>

#include "backend/jobs/originalstore.h"
#include "backend/library/itemjson.h"
#include "backend/library/safesql.h"
#include "backend/net/safefetcher.h"
#include "core/postkey.h"
#include "core/tasks.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <algorithm>

namespace panbooru::backend
{

namespace
{
constexpr qint64 kLeaseMs = 30'000;
constexpr qint64 kRateWindowMs = 4'000;
constexpr qint64 kHashChunk = 1 << 20;

/// What the stored URL of every file on `host` starts with.
QString hostPrefix(const QString &host)
{
    return QStringLiteral("https://") + host.toLower() + QLatin1Char('/');
}

} // namespace

struct JobService::Claim {
    bool found = false;  ///< A job was leased.
    bool failed = false; ///< The lease could not be stored (a full disk).
    QString id;
    QString itemId;
    QString fileUrl;
    QString expectedHash;
    int attempts = 0;
    qint64 nextWakeMs = -1; ///< ms until the soonest delayed job becomes eligible, -1 none
};

struct JobService::Verified {
    bool ok = false;
    bool retryable = true;
    QString error;
    QString sha256;
    QString mime;
    qint64 size = 0;
};

JobService::JobService(Backend &backend) : Service(backend)
{
    m_wake.setSingleShot(true);
    connect(&m_wake, &QTimer::timeout, this, &JobService::pump);
    connect(&backend, &Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("favorites") || kind == QLatin1String("albums") ||
            kind == QLatin1String("saved") || kind == QLatin1String("items")) {
            abortReleased();
            kick();
        }
    });
    // Backup/restore holds a write lock: no new downloads until it is released.
    connect(&backend, &Backend::maintenanceChanged, this, [this](bool on) {
        if (!on)
            kick();
    });
}

JobService::~JobService()
{
    // stop() waits for verification only briefly. A task still running past it touches nothing
    // but its own captures and this object.
    m_pool.waitForDone();
    qDeleteAll(m_active);
}

QString JobService::enqueue(QSqlDatabase &conn, const QString &itemId, const QString &fileUrl,
                            const QString &expectedHash)
{
    const QString dedup = QStringLiteral("original:") + itemId;
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("select id from jobs where dedup_key = ?"));
    q.addBindValue(dedup);
    if (q.exec() && q.next())
        return q.value(0).toString();
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery ins(conn);
    ins.prepare(QStringLiteral(
        "insert into jobs (id, kind, item_id, dedup_key, state, attempts, next_attempt_at, lease_until, "
        "progress, error, file_url, expected_hash) values (?, 'original', ?, ?, 'queued', 0, null, null, "
        "0, null, ?, ?)"));
    ins.addBindValue(id);
    ins.addBindValue(itemId);
    ins.addBindValue(dedup);
    ins.addBindValue(fileUrl);
    ins.addBindValue(expectedHash.isEmpty() ? QVariant() : QVariant(expectedHash.toLower()));
    return ins.exec() ? id : QString();
}

void JobService::start()
{
    // Startup recovery: nothing is leased in a fresh process, so every leased row is a crash
    // leftover. Partial temp files from the last run are useless (no ranged resume yet).
    backend().db().runBlocking([](QSqlDatabase &conn) {
        QSqlQuery q(conn);
        q.exec(QStringLiteral("update jobs set state = 'queued', lease_until = null "
                              "where kind = 'original' and state = 'leased'"));
        // Legacy states carried over by the importer.
        q.exec(QStringLiteral("update jobs set state = 'queued' where kind = 'original' and state = 'retry'"));
        q.exec(QStringLiteral("update jobs set state = 'done' where kind = 'original' and state = 'succeeded'"));
        q.exec(QStringLiteral("update jobs set state = 'dismissed' where kind = 'original' and state = 'cancelled'"));
    });
    const QDir tmp(backend().paths().tmp());
    for (const QString &name : tmp.entryList({QStringLiteral("original-*")}, QDir::Files))
        QFile::remove(tmp.filePath(name));
    pump();
}

void JobService::stop()
{
    m_stopping = true;
    m_wake.stop();
    m_graceTimer.stop();
    abortAndPersist(true);
}

void JobService::stopGracefully(std::function<void()> done)
{
    m_stopping = true;
    m_wake.stop();
    m_stopDone = std::move(done);
    if (m_active.isEmpty() && !m_claiming) {
        abortAndPersist(false, std::exchange(m_stopDone, {}));
        return;
    }
    // In-flight transfers may finish; after the grace period the rest are aborted.
    m_graceTimer.setSingleShot(true);
    m_graceTimer.callOnTimeout(this, [this] { maybeFinishGracefulStop(); }, Qt::SingleShotConnection);
    m_graceTimer.start(m_graceMs);
}

void JobService::maybeFinishGracefulStop()
{
    if (!m_stopDone)
        return;
    if (!m_active.isEmpty() && m_graceTimer.isActive())
        return; // still within the grace period
    m_graceTimer.stop();
    abortAndPersist(false, std::exchange(m_stopDone, {}));
}

void JobService::abortAndPersist(bool blocking, std::function<void()> done)
{
    for (Active *job : std::as_const(m_active))
        job->abort->store(true);
    // Workers check the abort flag; give the running ones a moment to wind down, so nothing they
    // post arrives after the jobs are gone.
    m_pool.waitForDone(1000);
    const QStringList leftovers = m_active.keys();
    qDeleteAll(m_active);
    m_active.clear();
    auto persist = [leftovers](QSqlDatabase &conn) {
        for (const QString &id : leftovers) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral("update jobs set state = 'queued', lease_until = null, "
                                     "attempts = max(attempts - 1, 0) where id = ? and state = 'leased'"));
            q.addBindValue(id);
            q.exec();
        }
    };
    if (blocking) {
        backend().db().runBlocking(persist);
        if (done)
            done();
    } else {
        backend().db().run(persist, this, done ? std::move(done) : std::function<void()>([] {}));
    }
}

void JobService::kick()
{
    if (!m_stopping)
        pump();
}

void JobService::abortReleased()
{
    if (m_stopping || m_active.isEmpty())
        return;
    QHash<QString, QString> items; // job id -> item id
    for (const Active *job : std::as_const(m_active))
        items.insert(job->id, job->itemId);
    auto gone = std::make_shared<QStringList>();
    backend().db().run(
        [items, gone](QSqlDatabase &conn) {
            for (auto it = items.cbegin(); it != items.cend(); ++it) {
                QSqlQuery q(conn);
                q.prepare(QStringLiteral("select 1 from saved_items where id = ?"));
                q.addBindValue(it.value());
                if (q.exec() && !q.next())
                    gone->append(it.key());
            }
        },
        this, [this, gone] {
            for (const QString &id : std::as_const(*gone)) {
                if (Active *job = m_active.value(id)) {
                    job->userCancelled = true;
                    job->abort->store(true);
                }
            }
        });
}

void JobService::emitChanged(bool throttled)
{
    if (throttled && m_lastEmit.isValid() && m_lastEmit.elapsed() < 200)
        return;
    m_lastEmit.restart();
    emit backend().changed(QStringLiteral("jobs"));
}

void JobService::pump()
{
    if (m_claiming) {
        m_pumpAgain = true; // a claim is in flight; it may have missed a job enqueued meanwhile
        return;
    }
    if (m_stopping || m_paused || backend().inMaintenance() || m_active.size() >= kConcurrency)
        return;
    if (!backend().fetcher()) {
        m_wake.start(500); // the source service installs the fetcher; look again shortly
        return;
    }
    m_claiming = true;
    auto claim = std::make_shared<Claim>();
    // Files of a host that is waited for stay queued, so the others get their turn.
    QStringList held;
    qint64 holdEnds = -1;
    const qint64 asOf = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_hosts.cbegin(); it != m_hosts.cend(); ++it) {
        const bool waiting = it->until > asOf;
        if (!waiting && it->probe.isEmpty())
            continue;
        held.append(hostPrefix(it.key()));
        if (waiting) // else its probe's end pumps
            holdEnds = holdEnds < 0 ? it->until : std::min(holdEnds, it->until);
    }
    // A cancelled job can be queued again while its old transfer still winds down.
    const QStringList running = m_active.keys();
    backend().db().run(
        [claim, held, running, retryMs = m_backoffMs](QSqlDatabase &conn) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            QString sql = QStringLiteral(
                "select id, item_id, file_url, expected_hash, attempts from jobs where kind = 'original' "
                "and state = 'queued' and (next_attempt_at is null or next_attempt_at <= ?)");
            for (qsizetype i = 0; i < running.size(); ++i)
                sql += QStringLiteral(" and id <> ?");
            for (qsizetype i = 0; i < held.size(); ++i)
                sql += QStringLiteral(" and lower(substr(file_url, 1, length(?))) <> ?");
            QSqlQuery q(conn);
            q.prepare(sql + QStringLiteral(" order by rowid limit 1"));
            q.addBindValue(now);
            for (const QString &id : running)
                q.addBindValue(id);
            for (const QString &prefix : held) {
                q.addBindValue(prefix);
                q.addBindValue(prefix);
            }
            if (q.exec() && q.next()) {
                claim->id = q.value(0).toString();
                claim->itemId = q.value(1).toString();
                claim->fileUrl = q.value(2).toString();
                claim->expectedHash = q.value(3).toString();
                claim->attempts = q.value(4).toInt() + 1;
                QSqlQuery u(conn);
                u.prepare(QStringLiteral("update jobs set state = 'leased', lease_until = ?, "
                                         "attempts = attempts + 1, error = null where id = ?"));
                u.addBindValue(now + kLeaseMs);
                u.addBindValue(claim->id);
                claim->found = u.exec();
                if (!claim->found) {
                    claim->failed = true;
                    claim->nextWakeMs = retryMs;
                }
                return;
            }
            QSqlQuery w(conn);
            w.prepare(QStringLiteral("select min(next_attempt_at) from jobs where kind = 'original' "
                                     "and state = 'queued' and next_attempt_at > ?"));
            w.addBindValue(now);
            if (w.exec() && w.next() && !w.value(0).isNull())
                claim->nextWakeMs = std::max<qint64>(0, w.value(0).toLongLong() - now);
        },
        this, [this, claim, holdEnds] {
            m_claiming = false;
            const bool again = std::exchange(m_pumpAgain, false);
            // A cancel posted after the claim dismisses the leased row on the DB thread; the
            // claimed job must not start (or be requeued) behind its back. The row is left alone:
            // a save may have queued it again since.
            const bool cancelled = claim->found && m_cancelledWhileClaiming.contains(claim->id);
            m_cancelledWhileClaiming.clear();
            if (m_stopping) {
                if (claim->found && !cancelled)
                    settle(claim->id, QStringLiteral("queued"), {}, 0, true);
                if (m_active.isEmpty())
                    maybeFinishGracefulStop();
                return;
            }
            if (cancelled) {
                pump();
                return;
            }
            if (claim->found) {
                startJob(*claim);
                pump();
                return;
            }
            if (again && !claim->failed) {
                pump();
                return;
            }
            qint64 wake = claim->nextWakeMs;
            if (holdEnds >= 0) {
                const qint64 left =
                    std::max<qint64>(0, holdEnds - QDateTime::currentMSecsSinceEpoch());
                wake = wake < 0 ? left : std::min(wake, left);
            }
            if (wake >= 0)
                m_wake.start(int(std::min<qint64>(wake + 10, 60'000)));
            if (m_active.isEmpty()) { // the batch is over
                m_finishedBytes = 0;
                m_finishedFiles = 0;
                m_received = 0;
                m_samples.clear();
            }
        });
}

void JobService::startJob(const Claim &claim)
{
    if (m_active.contains(claim.id))
        return; // its transfer is under way
    auto *job = new Active;
    job->id = claim.id;
    job->itemId = claim.itemId;
    job->fileUrl = claim.fileUrl;
    job->expectedHash = claim.expectedHash.toLower();
    job->attempts = claim.attempts;
    QDir().mkpath(backend().paths().tmp());
    job->tmpPath = backend().paths().tmp() + QStringLiteral("/original-") + claim.id +
                   QStringLiteral(".part");
    QFile::remove(job->tmpPath);
    m_active.insert(job->id, job);
    if (const auto host = m_hosts.find(QUrl(job->fileUrl).host()); host != m_hosts.end())
        host->probe = job->id; // the wait is over: one file asks whether the host is back
    emitChanged();

    const QString id = job->id;
    auto abort = job->abort;
    backend().fetcher()->download(
        QUrl(claim.fileUrl), FetchKind::Media, job->tmpPath, this,
        [this, id](qint64 received, qint64 total) {
            Active *a = m_active.value(id);
            if (!a)
                return;
            noteBytes(received - a->loaded);
            a->loaded = received;
            a->total = total;
            a->progress = total > 0 ? std::min(1.0, double(received) / double(total)) : 0;
            emitChanged(true);
        },
        [this, id](const FetchResult &result) { onTransferDone(id, result); },
        [abort] { return abort->load(); });
}

void JobService::onTransferDone(const QString &id, const FetchResult &result)
{
    Active *job = m_active.value(id);
    if (!job)
        return;
    if (job->userCancelled) {
        endCancelled(job);
        return;
    }
    if (m_stopping && job->abort->load()) {
        QFile::remove(job->tmpPath);
        settle(id, QStringLiteral("queued"), {}, 0, true);
        release(id, false);
        return;
    }
    if (!result.hostUnreached && result.status != 429)
        m_hosts.remove(QUrl(job->fileUrl).host());
    if (!result.ok()) {
        QFile::remove(job->tmpPath);
        if (result.hostUnreached)
            waitOut(job, QStringLiteral("host unreachable"));
        else if (result.errorCode == QLatin1String("POLICY_REJECTED"))
            fail(job, QStringLiteral("blocked by download policy"));
        else if (result.status == 404 || result.status == 410)
            fail(job, QStringLiteral("unavailable"));
        else if (result.status == 429) // also the fetcher's own refusal, which sent nothing
            waitOut(job, QStringLiteral("rate limited"),
                    std::max(m_backoffMs, result.retryAfterMs));
        else if (result.errorCode == QLatin1String("RATE_LIMITED") || result.status == 503)
            scheduleRetry(job, QStringLiteral("rate limited"), result.retryAfterMs);
        else
            scheduleRetry(job, QStringLiteral("download failed"));
        return;
    }
    verify(job);
}

void JobService::verify(Active *job)
{
    // The task must not reach any service: at shutdown it can outlive stop()'s wait, and the
    // other services (OriginalStore among them) are deleted before this one.
    const auto abort = job->abort;
    const QString id = job->id;
    const QString tmp = job->tmpPath;
    const QString expected = job->expectedHash;
    const qint64 announced = job->total;
    auto out = std::make_shared<Verified>();

    m_pool.start([=, this] {
        QFile file(tmp);
        if (!file.open(QIODevice::ReadOnly)) {
            out->error = QStringLiteral("verification failed");
        } else {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            QByteArray chunk;
            while (!abort->load() && !(chunk = file.read(kHashChunk)).isEmpty())
                hash.addData(chunk);
            out->size = file.size();
            file.close();
            out->sha256 = QString::fromLatin1(hash.result().toHex());
            if (abort->load()) {
                out->error = QStringLiteral("cancelled"); // stopping or cancelled: keep nothing
            } else if (announced > 0 && out->size != announced) {
                out->error = QStringLiteral("verification failed");
            } else if (!expected.isEmpty() && expected != out->sha256) {
                out->error = QStringLiteral("hash mismatch");
            } else if ((out->mime = OriginalStore::sniffMediaMime(tmp)).isEmpty()) {
                out->error = QStringLiteral("not a media file");
            } else {
                out->ok = true;
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, id, out] {
                Active *job = m_active.value(id);
                if (!job)
                    return;
                if (job->userCancelled) {
                    endCancelled(job);
                    return;
                }
                if (!out->ok) {
                    QFile::remove(job->tmpPath);
                    scheduleRetry(job, out->error);
                    return;
                }
                // Promoted and recorded in one step on the DB thread, where a released item's
                // file is deleted too: an item released during the download leaves no file.
                struct Stored {
                    bool promoted = true;
                    bool recorded = false;
                    QString error;
                };
                auto stored = std::make_shared<Stored>();
                const QString itemId = job->itemId;
                const QString root = backend().paths().root;
                const QString extension = OriginalStore::extensionFor(job->fileUrl, out->mime);
                backend().db().run(
                    [=, tmp = job->tmpPath](QSqlDatabase &conn) {
                        QSqlQuery q(conn);
                        q.prepare(QStringLiteral("select 1 from saved_items where id = ?"));
                        q.addBindValue(itemId);
                        if (!q.exec() || !q.next()) {
                            stored->error = QStringLiteral("saved item was not found");
                            return;
                        }
                        q.finish();
                        const QString relative = OriginalStore::promoteFile(
                            root, tmp, out->sha256, extension, &stored->error);
                        stored->promoted = !relative.isEmpty();
                        if (!stored->promoted)
                            return;
                        stored->recorded = OriginalStore::recordOriginal(
                            conn, itemId, out->sha256, relative, out->mime, out->size,
                            &stored->error);
                        if (!stored->recorded) {
                            OriginalStore::dropUnrecorded(conn, root, out->sha256, relative);
                            return;
                        }
                        // Cancelled and then saved again: the file is here, nothing is left to do.
                        q.prepare(QStringLiteral("update jobs set state = 'done', progress = 100 "
                                                 "where id = ? and state = 'queued'"));
                        q.addBindValue(id);
                        q.exec();
                    },
                    this, [this, id, stored] {
                        Active *job = m_active.value(id);
                        if (!job)
                            return;
                        // Recorded before the cancel arrived: the original is kept, the job
                        // still ends dismissed.
                        if (job->userCancelled) {
                            QFile::remove(job->tmpPath);
                            release(id, stored->recorded);
                        } else if (stored->recorded) {
                            finishJob(job);
                        } else if (!stored->promoted) {
                            QFile::remove(job->tmpPath);
                            scheduleRetry(job, stored->error);
                        } else {
                            fail(job, stored->error);
                        }
                    });
            },
            Qt::QueuedConnection);
    });
}

void JobService::settle(const QString &id, const QString &state, const QString &error,
                        qint64 nextAttemptAt, bool refundAttempt)
{
    const Active *job = m_active.value(id);
    const QString askedUrl = job ? job->fileUrl : QString();
    backend().db().run([=](QSqlDatabase &conn) {
        QSqlQuery q(conn);
        q.prepare(QStringLiteral(
            "update jobs set state = ?, error = ?, next_attempt_at = ?, lease_until = null, "
            "progress = case when ? = 'done' then 100 else progress end, "
            "attempts = case when ? then max(attempts - 1, 0) else attempts end where id = ?"));
        q.addBindValue(state);
        q.addBindValue(error.isEmpty() ? QVariant() : QVariant(error));
        q.addBindValue(nextAttemptAt > 0 ? QVariant(nextAttemptAt) : QVariant());
        q.addBindValue(state);
        q.addBindValue(refundAttempt ? 1 : 0);
        q.addBindValue(id);
        q.exec();
        if (askedUrl.isEmpty())
            return;
        // Another copy of the file was saved meanwhile (library::restartOriginal): the failure of
        // the first one says nothing about it.
        q.prepare(QStringLiteral(
            "update jobs set state = 'queued', attempts = 0, next_attempt_at = null, error = null "
            "where id = ? and state in ('queued', 'failed') and file_url <> ?"));
        q.addBindValue(id);
        q.addBindValue(askedUrl);
        q.exec();
    });
}

void JobService::scheduleRetry(Active *job, const QString &error, qint64 minDelayMs)
{
    if (job->attempts >= kMaxAttempts) {
        fail(job, error);
        return;
    }
    const qint64 delay = std::max(backoffMs(job->attempts - 1), minDelayMs);
    settle(job->id, QStringLiteral("queued"), error, QDateTime::currentMSecsSinceEpoch() + delay);
    release(job->id, false);
}

void JobService::waitOut(Active *job, const QString &error, qint64 delayMs)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    HostWait &host = m_hosts[QUrl(job->fileUrl).host()];
    if (delayMs >= 0)
        host.until = std::max(host.until, now + delayMs);
    else if (host.until <= now) // else another file that was under way found out first
        host.until = now + backoffMs(host.misses++);
    settle(job->id, QStringLiteral("queued"), error, host.until, true);
    release(job->id, false);
}

qint64 JobService::backoffMs(int times) const
{
    return std::min<qint64>(60'000, m_backoffMs << std::min(times, 10));
}

void JobService::fail(Active *job, const QString &error)
{
    QFile::remove(job->tmpPath);
    settle(job->id, QStringLiteral("failed"), error, 0);
    release(job->id, false);
}

void JobService::finishJob(Active *job)
{
    settle(job->id, QStringLiteral("done"), {}, 0);
    release(job->id, true);
}

void JobService::endCancelled(Active *job)
{
    QFile::remove(job->tmpPath);
    release(job->id, false);
}

void JobService::release(const QString &id, bool completed)
{
    QString itemId;
    if (Active *job = m_active.take(id)) {
        if (completed) {
            m_finishedBytes += job->loaded;
            ++m_finishedFiles;
        }
        itemId = job->itemId;
        if (const auto host = m_hosts.find(QUrl(job->fileUrl).host());
            host != m_hosts.end() && host->probe == id)
            host->probe.clear();
        delete job;
    }
    emitChanged();
    if (completed) {
        if (!itemId.isEmpty())
            emit backend().delta({LibraryDelta::Kind::ItemUpdated, itemId, {}, {}});
        emit backend().changed(QStringLiteral("items"));
    }
    if (!m_stopping)
        pump();
    else if (m_active.isEmpty())
        maybeFinishGracefulStop();
}

void JobService::noteBytes(qint64 delta)
{
    if (delta <= 0)
        return;
    m_received += delta;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_samples.emplace_back(now, m_received);
    while (m_samples.size() > 2 && m_samples.front().first < now - kRateWindowMs)
        m_samples.pop_front();
}

TransferInfo JobService::transfer(bool queueActive) const
{
    TransferInfo t;
    if (!queueActive)
        return t;
    double loaded = double(m_finishedBytes);
    double total = double(m_finishedBytes);
    for (const Active *a : m_active) {
        loaded += double(a->loaded);
        total += double(a->total > 0 ? a->total : a->loaded);
    }
    if (total <= 0)
        return t;
    t.active = true;
    t.loaded = loaded;
    t.total = total;
    t.filesDone = m_finishedFiles;
    if (m_samples.size() >= 2) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto &first = m_samples.front();
        const auto &last = m_samples.back();
        const double seconds = std::max(double(now - first.first) / 1000.0, 0.5);
        t.bytesPerSecond = std::max(0.0, double(last.second - first.second) / seconds);
    }
    return t;
}

void JobService::snapshot(std::function<void(const QList<JobInfo> &, const TransferInfo &)> done)
{
    auto rows = std::make_shared<QList<JobInfo>>();
    auto hidden = std::make_shared<QSet<QString>>(); // job ids of items a safe workspace does not see
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    backend().db().run(
        [rows, hidden, safe, blacklist](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.exec(QStringLiteral(
                "select jobs.id, jobs.item_id, jobs.state, jobs.progress, jobs.error, jobs.next_attempt_at, "
                "saved_items.source, saved_items.remote_id "
                "from jobs left join saved_items on saved_items.id = jobs.item_id "
                "where jobs.kind = 'original' "
                "and jobs.state not in ('done', 'succeeded', 'dismissed', 'cancelled') "
                "order by jobs.rowid"));
            while (q.next()) {
                JobInfo j;
                j.id = q.value(0).toString();
                j.itemId = q.value(1).toString();
                j.state = q.value(2).toString();
                j.progress = q.value(3).toDouble() / 100.0;
                j.error = q.value(4).toString();
                // The post's key (`5150` on Gelbooru, `safebooru.org:5150` elsewhere); none for
                // a source that is no booru (a foreign archive's).
                const core::PostKey post{q.value(6).toString(), q.value(7).toString()};
                if (!post.booru.isEmpty() && !post.id.isEmpty()
                    && !core::postPageUrl(post).isEmpty())
                    j.postId = post.toString();
                if (j.state == QLatin1String("queued") && !q.value(5).isNull())
                    j.state = QStringLiteral("retry");
                rows->append(j);
            }
            q.finish();
            if (safe)
                for (const JobInfo &j : std::as_const(*rows))
                    if (!library::isSafeItem(conn, j.itemId))
                        hidden->insert(j.id);
            // Only the posts the cards of failed downloads show: there can be thousands of others,
            // and running downloads ask several times a second.
            QSet<QString> shown;
            QHash<QString, int> perCard;
            for (const JobInfo &j : std::as_const(*rows))
                if (j.state == QLatin1String("failed") && !hidden->contains(j.id) &&
                    perCard[core::downloadFailure(j.error)]++ < core::kFailedGroupPosts)
                    shown.insert(j.itemId);
            const QSet<QString> blacklisted = library::blacklistedItems(conn, shown, blacklist);
            for (JobInfo &j : *rows)
                j.blacklisted = blacklisted.contains(j.itemId);
        },
        this, [this, rows, hidden, done = std::move(done)] {
            bool queueActive = false;
            for (JobInfo &j : *rows) {
                if (const Active *a = m_active.value(j.id); a && !a->userCancelled) {
                    j.state = QStringLiteral("leased");
                    j.progress = a->progress;
                }
                if (j.state != QLatin1String("failed"))
                    queueActive = true;
            }
            // The transfer totals stay whole (bytes only, nothing names a post); the rows do not.
            if (!hidden->isEmpty())
                rows->removeIf([&](const JobInfo &j) { return hidden->contains(j.id); });
            done(*rows, transfer(queueActive));
        });
}

void JobService::replyJobs(Reply reply, bool withTransfer)
{
    snapshot([this, reply = std::move(reply), withTransfer](const QList<JobInfo> &jobs,
                                                            const TransferInfo &t) {
        QJsonArray array;
        for (const JobInfo &j : jobs)
            array.append(QJsonObject{{"id", j.id},
                                     {"state", j.state},
                                     {"progress", j.progress},
                                     {"error", j.error.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                 : QJsonValue(j.error)},
                                     {"itemId", j.itemId},
                                     {"postId", j.postId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                   : QJsonValue(j.postId)},
                                     {"blacklisted", j.blacklisted}});
        QJsonObject data{{"jobs", array}};
        if (!withTransfer) {
            reply(Result::success(data));
            return;
        }
        data.insert("transfer", t.active ? QJsonValue(QJsonObject{{"loaded", t.loaded},
                                                                  {"total", t.total},
                                                                  {"bytesPerSecond", t.bytesPerSecond},
                                                                  {"filesDone", t.filesDone}})
                                         : QJsonValue(QJsonValue::Null));
        data.insert("paused", m_paused);
        data.insert("tagCheck", m_tagCheck ? m_tagCheck() : QJsonValue(QJsonValue::Null));
        // Imports, then search downloads, each from its owner (empty when none is installed).
        auto withDownloads = [this, reply](QJsonObject data) mutable {
            if (!m_downloads) {
                data.insert("searchDownloads", QJsonArray());
                reply(Result::success(data));
                return;
            }
            m_downloads(this, [reply, data](QJsonArray downloads) mutable {
                data.insert("searchDownloads", downloads);
                reply(Result::success(data));
            });
        };
        if (!m_imports) {
            data.insert("imports", QJsonArray());
            withDownloads(data);
            return;
        }
        m_imports(this, [withDownloads, data](QJsonArray imports) mutable {
            data.insert("imports", imports);
            withDownloads(data);
        });
    });
}

void JobService::list(Reply reply)
{
    replyJobs(std::move(reply), true);
}

void JobService::pauseAll(Reply reply)
{
    if (refuseWrite(reply))
        return;
    m_paused = true;
    emitChanged();
    reply(Result::success(QJsonObject{{"paused", true}}));
}

void JobService::resumeAll(Reply reply)
{
    if (refuseWrite(reply))
        return;
    m_paused = false;
    emitChanged();
    pump();
    reply(Result::success(QJsonObject{{"paused", false}}));
}

void JobService::updateJob(const QString &id, const QString &sql, bool kickAfter, Reply reply)
{
    auto changed = std::make_shared<bool>(false);
    backend().db().run(
        [=](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.prepare(sql);
            q.addBindValue(id);
            *changed = q.exec() && q.numRowsAffected() > 0;
        },
        this, [this, changed, kickAfter, reply = std::move(reply)] {
            if (!*changed) {
                reply(Result::notFound(QStringLiteral("Download job was not found")));
                return;
            }
            emitChanged();
            if (kickAfter)
                kick();
            replyJobs(reply, false);
        });
}

void JobService::retry(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    updateJob(id,
              QStringLiteral("update jobs set state = 'queued', error = null, next_attempt_at = null, "
                             "lease_until = null, attempts = 0 where id = ? and kind = 'original' "
                             "and state in ('failed', 'dismissed')"),
              true, std::move(reply));
}

void JobService::dismiss(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    updateJob(id,
              QStringLiteral("update jobs set state = 'dismissed', lease_until = null where id = ? "
                             "and kind = 'original' and state in ('failed', 'dismissed')"),
              false, std::move(reply));
}

void JobService::cancel(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    if (Active *job = m_active.value(id)) {
        // In flight: abort. The transfer can take a while to end, so the row is dismissed now: a
        // save meanwhile finds it and queues it again.
        job->userCancelled = true;
        job->abort->store(true);
        updateJob(id,
                  QStringLiteral("update jobs set state = 'dismissed', lease_until = null, "
                                 "next_attempt_at = null where id = ? and kind = 'original' "
                                 "and state in ('queued', 'leased', 'dismissed')"),
                  false, std::move(reply));
        return;
    }
    if (m_claiming) // the claim may be leasing this very job
        m_cancelledWhileClaiming.insert(id);
    updateJob(id,
              QStringLiteral("update jobs set state = 'dismissed', lease_until = null, "
                             "next_attempt_at = null where id = ? and kind = 'original' "
                             "and state in ('queued', 'leased')"),
              false, std::move(reply));
}

} // namespace panbooru::backend
