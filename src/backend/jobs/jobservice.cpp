#include "jobservice.h"

#include <utility>

#include "backend/jobs/originalstore.h"
#include "backend/library/safesql.h"
#include "backend/net/safefetcher.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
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

} // namespace

struct JobService::Claim {
    bool found = false;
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
    QString relativePath;
};

JobService::JobService(Backend &backend) : Service(backend)
{
    m_wake.setSingleShot(true);
    connect(&m_wake, &QTimer::timeout, this, &JobService::pump);
    connect(&backend, &Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("favorites") || kind == QLatin1String("albums") ||
            kind == QLatin1String("saved") || kind == QLatin1String("items"))
            kick();
    });
    // Backup/restore holds a write lock: no new downloads until it is released.
    connect(&backend, &Backend::maintenanceChanged, this, [this](bool on) {
        if (!on)
            kick();
    });
}

JobService::~JobService()
{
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
    auto waitUntilIdle = [this](int ms) {
        if (m_active.isEmpty() || ms <= 0)
            return;
        QEventLoop loop;
        QTimer limit;
        limit.setSingleShot(true);
        connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
        QTimer poll;
        connect(&poll, &QTimer::timeout, &loop, [&] {
            if (m_active.isEmpty() && !m_claiming)
                loop.quit();
        });
        limit.start(ms);
        poll.start(10);
        loop.exec();
    };
    waitUntilIdle(m_graceMs); // in-flight transfers may finish
    for (Active *job : std::as_const(m_active))
        job->abort->store(true);
    waitUntilIdle(500); // the fetcher reports aborts
    // Persist: anything still active goes back to queued (the attempt is not charged).
    QStringList leftovers = m_active.keys();
    backend().db().runBlocking([leftovers](QSqlDatabase &conn) {
        for (const QString &id : leftovers) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral("update jobs set state = 'queued', lease_until = null, "
                                     "attempts = max(attempts - 1, 0) where id = ? and state = 'leased'"));
            q.addBindValue(id);
            q.exec();
        }
    });
    qDeleteAll(m_active);
    m_active.clear();
}

void JobService::kick()
{
    if (!m_stopping)
        pump();
}

void JobService::pauseAll()
{
    m_paused = true;
    emitChanged();
}

void JobService::resumeAll()
{
    m_paused = false;
    emitChanged();
    pump();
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
    backend().db().run(
        [claim](QSqlDatabase &conn) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            QSqlQuery q(conn);
            q.prepare(QStringLiteral(
                "select id, item_id, file_url, expected_hash, attempts from jobs where kind = 'original' "
                "and state = 'queued' and (next_attempt_at is null or next_attempt_at <= ?) "
                "order by rowid limit 1"));
            q.addBindValue(now);
            if (q.exec() && q.next()) {
                claim->found = true;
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
                u.exec();
                return;
            }
            QSqlQuery w(conn);
            w.prepare(QStringLiteral("select min(next_attempt_at) from jobs where kind = 'original' "
                                     "and state = 'queued' and next_attempt_at > ?"));
            w.addBindValue(now);
            if (w.exec() && w.next() && !w.value(0).isNull())
                claim->nextWakeMs = std::max<qint64>(0, w.value(0).toLongLong() - now);
        },
        this, [this, claim] {
            m_claiming = false;
            const bool again = std::exchange(m_pumpAgain, false);
            if (m_stopping) {
                if (claim->found)
                    settle(claim->id, QStringLiteral("queued"), {}, 0, true);
                return;
            }
            if (claim->found) {
                startJob(*claim);
                pump();
                return;
            }
            if (again) {
                pump();
                return;
            }
            if (claim->nextWakeMs >= 0)
                m_wake.start(int(std::min<qint64>(claim->nextWakeMs + 10, 60'000)));
            if (m_active.isEmpty()) { // the batch is over
                m_finishedBytes = 0;
                m_received = 0;
                m_samples.clear();
            }
        });
}

void JobService::startJob(const Claim &claim)
{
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
        QFile::remove(job->tmpPath);
        settle(id, QStringLiteral("dismissed"), {}, 0);
        release(id, false);
        return;
    }
    if (m_stopping && job->abort->load()) {
        QFile::remove(job->tmpPath);
        settle(id, QStringLiteral("queued"), {}, 0, true);
        release(id, false);
        return;
    }
    if (!result.ok()) {
        QFile::remove(job->tmpPath);
        if (result.errorCode == QLatin1String("POLICY_REJECTED"))
            fail(job, QStringLiteral("blocked by download policy"));
        else if (result.status == 404 || result.status == 410)
            fail(job, QStringLiteral("unavailable"));
        else if (result.errorCode == QLatin1String("RATE_LIMITED") || result.status == 429 ||
                 result.status == 503)
            scheduleRetry(job, QStringLiteral("rate limited"), result.retryAfterMs);
        else
            scheduleRetry(job, QStringLiteral("download failed"));
        return;
    }
    verify(job);
}

void JobService::verify(Active *job)
{
    auto *store = backend().service<OriginalStore>();
    const QString id = job->id;
    const QString tmp = job->tmpPath;
    const QString expected = job->expectedHash;
    const QString fileUrl = job->fileUrl;
    const qint64 announced = job->total;
    auto out = std::make_shared<Verified>();

    QThreadPool::globalInstance()->start([=, this] {
        QFile file(tmp);
        if (!file.open(QIODevice::ReadOnly)) {
            out->error = QStringLiteral("verification failed");
        } else {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            hash.addData(&file);
            out->size = file.size();
            file.close();
            out->sha256 = QString::fromLatin1(hash.result().toHex());
            if (announced > 0 && out->size != announced) {
                out->error = QStringLiteral("verification failed");
            } else if (!expected.isEmpty() && expected != out->sha256) {
                out->error = QStringLiteral("hash mismatch");
            } else if ((out->mime = OriginalStore::sniffMediaMime(tmp)).isEmpty()) {
                out->error = QStringLiteral("not a media file");
            } else {
                QString err;
                out->relativePath = store->promoteFile(
                    tmp, out->sha256, OriginalStore::extensionFor(fileUrl, out->mime), &err);
                out->ok = !out->relativePath.isEmpty();
                if (!out->ok)
                    out->error = err;
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, id, out] {
                Active *job = m_active.value(id);
                if (!job)
                    return;
                if (!out->ok) {
                    QFile::remove(job->tmpPath);
                    scheduleRetry(job, out->error);
                    return;
                }
                auto recorded = std::make_shared<bool>(false);
                auto err = std::make_shared<QString>();
                const QString itemId = job->itemId;
                backend().db().run(
                    [=](QSqlDatabase &conn) {
                        *recorded = OriginalStore::recordOriginal(conn, itemId, out->sha256,
                                                                  out->relativePath, out->mime,
                                                                  out->size, err.get());
                    },
                    this, [this, id, recorded, err, out] {
                        Active *job = m_active.value(id);
                        if (!job)
                            return;
                        if (*recorded)
                            finishJob(job);
                        else
                            fail(job, *err);
                    });
            },
            Qt::QueuedConnection);
    });
}

void JobService::settle(const QString &id, const QString &state, const QString &error,
                        qint64 nextAttemptAt, bool refundAttempt)
{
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
    });
}

void JobService::scheduleRetry(Active *job, const QString &error, qint64 minDelayMs)
{
    if (job->attempts >= kMaxAttempts) {
        fail(job, error);
        return;
    }
    const qint64 backoff = std::min<qint64>(60'000, m_backoffMs << std::min(job->attempts - 1, 10));
    const qint64 delay = std::max(backoff, minDelayMs);
    settle(job->id, QStringLiteral("queued"), error, QDateTime::currentMSecsSinceEpoch() + delay);
    release(job->id, false);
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

void JobService::release(const QString &id, bool completed)
{
    if (Active *job = m_active.take(id)) {
        if (completed)
            m_finishedBytes += job->loaded;
        delete job;
    }
    emitChanged();
    if (completed)
        emit backend().changed(QStringLiteral("items"));
    if (!m_stopping)
        pump();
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
    if (m_samples.size() >= 2) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto &first = m_samples.front();
        const auto &last = m_samples.back();
        const double seconds = std::max(double(now - first.first) / 1000.0, 0.5);
        t.bytesPerSecond = std::max(0.0, double(last.second - first.second) / seconds);
    }
    return t;
}

void JobService::list(QObject *context,
                      std::function<void(const QList<JobInfo> &, const TransferInfo &)> done)
{
    auto rows = std::make_shared<QList<JobInfo>>();
    auto hidden = std::make_shared<QSet<QString>>(); // job ids of items a safe workspace does not see
    const bool safe = backend().safeMode();
    backend().db().run(
        [rows, hidden, safe](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.exec(QStringLiteral(
                "select id, item_id, state, progress, error, next_attempt_at from jobs "
                "where kind = 'original' and state not in ('done', 'succeeded', 'dismissed', 'cancelled') "
                "order by rowid"));
            while (q.next()) {
                JobInfo j;
                j.id = q.value(0).toString();
                j.itemId = q.value(1).toString();
                j.state = q.value(2).toString();
                j.progress = q.value(3).toDouble() / 100.0;
                j.error = q.value(4).toString();
                if (j.state == QLatin1String("queued") && !q.value(5).isNull())
                    j.state = QStringLiteral("retry");
                rows->append(j);
            }
            q.finish();
            if (safe)
                for (const JobInfo &j : std::as_const(*rows))
                    if (!library::isSafeItem(conn, j.itemId))
                        hidden->insert(j.id);
        },
        context, [this, rows, hidden, done = std::move(done)] {
            bool queueActive = false;
            for (JobInfo &j : *rows) {
                if (const Active *a = m_active.value(j.id)) {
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

void JobService::retry(const QString &id, QObject *context, std::function<void(bool)> done)
{
    auto changed = std::make_shared<bool>(false);
    backend().db().run(
        [=](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral(
                "update jobs set state = 'queued', error = null, next_attempt_at = null, lease_until = null, "
                "attempts = 0 where id = ? and kind = 'original' and state in ('failed', 'dismissed')"));
            q.addBindValue(id);
            *changed = q.exec() && q.numRowsAffected() > 0;
        },
        context, [this, changed, done = std::move(done)] {
            if (*changed) {
                emitChanged();
                kick();
            }
            done(*changed);
        });
}

void JobService::dismiss(const QString &id, QObject *context, std::function<void(bool)> done)
{
    auto changed = std::make_shared<bool>(false);
    backend().db().run(
        [=](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral("update jobs set state = 'dismissed', lease_until = null where id = ? "
                                     "and kind = 'original' and state in ('failed', 'dismissed')"));
            q.addBindValue(id);
            *changed = q.exec() && q.numRowsAffected() > 0;
        },
        context, [this, changed, done = std::move(done)] {
            if (*changed)
                emitChanged();
            done(*changed);
        });
}

void JobService::cancel(const QString &id, QObject *context, std::function<void(bool)> done)
{
    if (Active *job = m_active.value(id)) { // in flight: abort, the transfer end settles the row
        job->userCancelled = true;
        job->abort->store(true);
        QMetaObject::invokeMethod(context, [done = std::move(done)] { done(true); }, Qt::QueuedConnection);
        return;
    }
    auto changed = std::make_shared<bool>(false);
    backend().db().run(
        [=](QSqlDatabase &conn) {
            QSqlQuery q(conn);
            q.prepare(QStringLiteral("update jobs set state = 'dismissed', lease_until = null, "
                                     "next_attempt_at = null where id = ? and kind = 'original' "
                                     "and state in ('queued', 'leased')"));
            q.addBindValue(id);
            *changed = q.exec() && q.numRowsAffected() > 0;
        },
        context, [this, changed, done = std::move(done)] {
            if (*changed)
                emitChanged();
            done(*changed);
        });
}

void JobService::registerRoutes(Router &router)
{
    auto listReply = [this](Reply reply, bool withTransfer) {
        list(this, [this, reply, withTransfer](const QList<JobInfo> &jobs, const TransferInfo &t) {
            QJsonArray array;
            for (const JobInfo &j : jobs)
                array.append(QJsonObject{{"id", j.id},
                                         {"state", j.state},
                                         {"progress", j.progress},
                                         {"error", j.error.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                     : QJsonValue(j.error)},
                                         {"itemId", j.itemId}});
            QJsonObject data{{"jobs", array}};
            if (!withTransfer) {
                reply(Result::success(data));
                return;
            }
            data.insert("transfer", t.active ? QJsonValue(QJsonObject{{"loaded", t.loaded},
                                                                      {"total", t.total},
                                                                      {"bytesPerSecond", t.bytesPerSecond}})
                                             : QJsonValue(QJsonValue::Null));
            data.insert("paused", m_paused);
            if (!m_imports) {
                data.insert("imports", QJsonArray());
                reply(Result::success(data));
                return;
            }
            m_imports(this, [reply, data](QJsonArray imports) mutable {
                data.insert("imports", imports);
                reply(Result::success(data));
            });
        });
    };
    router.add("GET", "/api/library/jobs", [listReply](const Request &, Reply reply) {
        listReply(std::move(reply), true);
    });
    router.add("POST", "/api/library/jobs/pause-all", [this](const Request &, Reply reply) {
        pauseAll();
        reply(Result::success(QJsonObject{{"paused", true}}));
    });
    router.add("POST", "/api/library/jobs/resume-all", [this](const Request &, Reply reply) {
        resumeAll();
        reply(Result::success(QJsonObject{{"paused", false}}));
    });
    auto action = [this, listReply](auto method) {
        return [this, listReply, method](const Request &req, Reply reply) {
            (this->*method)(req.params.value("id").toString(), this, [listReply, reply](bool changed) {
                if (!changed)
                    reply(Result::notFound(QStringLiteral("Download job was not found")));
                else
                    listReply(reply, false);
            });
        };
    };
    router.add("POST", "/api/library/jobs/:id/retry", action(&JobService::retry));
    router.add("POST", "/api/library/jobs/:id/dismiss", action(&JobService::dismiss));
    router.add("POST", "/api/library/jobs/:id/cancel", action(&JobService::cancel));
}

} // namespace panbooru::backend
