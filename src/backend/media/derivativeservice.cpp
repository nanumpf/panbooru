#include "derivativeservice.h"
#include "core/sha.h"
#include "backend/library/coverstate.h"
#include "backend/library/safesql.h"

#include "backend/jobs/originalstore.h"
#include "backend/log.h"
#include "backend/net/safefetcher.h"
#include "backend/source/booruregistry.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QPointer>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>
#include <algorithm>

namespace panbooru::backend
{

struct DerivativeService::Plan {
    Recipe recipe = Recipe::None;
    QString ref;
    bool failed = false;
    QString code;
    QString error;
    bool retryable = false;
    QString identity;
    QString localPath;
    QString mime;
    QUrl remoteUrl;
    QUrl fallbackUrl; ///< preview to use when the local original is too large to decode
    bool cachedHit = false;
    QString cachedPath;
    int width = 0;
    int height = 0;
    QString label;
    // Filled by the render step.
    QString outRelative;
    QString outFormat;
    qint64 outBytes = 0;
};

namespace
{
using Result = DerivativeService::Result;

Result failure(const QString &code, const QString &message, bool retryable = false)
{
    Result r;
    r.code = code;
    r.error = message;
    r.retryable = retryable;
    return r;
}

QString identityOf(const QUrl &url)
{
    return url.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
}

Result fromFetch(const FetchResult &f)
{
    Result r;
    if (f.errorCode == QLatin1String("POLICY_REJECTED"))
        r = failure(QStringLiteral("POLICY_REJECTED"), QStringLiteral("Blocked by download policy"));
    else if (f.status == 404 || f.status == 410)
        r = failure(QStringLiteral("NOT_FOUND"), QStringLiteral("Not available upstream"));
    else if (f.errorCode == QLatin1String("ABORTED"))
        r = failure(QStringLiteral("CANCELLED"), QStringLiteral("Cancelled"));
    else if (f.errorCode == QLatin1String("RATE_LIMITED")) {
        // The fetcher is backing off after a 429/5xx and refuses every media request until the
        // wait is over: tell the caller how long, so it can come back instead of giving up.
        r = failure(QStringLiteral("RATE_LIMITED"), QStringLiteral("Upstream busy"), true);
        r.retryAfterMs = f.retryAfterMs;
    } else
        r = failure(QStringLiteral("NETWORK"), QStringLiteral("Download failed"), true);
    r.status = f.status;
    return r;
}

void lookupDerivative(QSqlDatabase &conn, const QString &root, DerivativeService::Plan &plan);
} // namespace

namespace
{
/// The media of item `itemId`; not found when a `safe` workspace must not see it. A purged item,
/// which open views and checkpoints may still name, is served from upstream like one without an
/// original, from the first of `boorus` (those that may be contacted) known to have the file.
/// `shownSafe`: its ref was handed out with a General post, all that is known then.
OriginalInfo itemInfo(QSqlDatabase &conn, const QString &root, const QString &itemId, bool safe,
                      bool shownSafe, const QStringList &boorus)
{
    OriginalInfo info;
    if (!safe || library::isSafeItem(conn, itemId))
        info = OriginalStore::readInfo(conn, root, itemId);
    if (info.found || (safe && !shownSafe))
        return info;
    const QMap<QString, RemoteMedia::ItemUrls> purged = RemoteMedia::purged(conn, itemId);
    if (purged.isEmpty())
        return info;
    RemoteMedia::ItemUrls urls = purged.first(); // of a removed booru: may still be in the cache
    for (const QString &booru : boorus) {
        if (const auto it = purged.constFind(booru); it != purged.cend()) {
            urls = *it;
            break;
        }
    }
    info.found = !urls.fileUrl.isEmpty();
    info.itemId = itemId;
    info.fileUrl = urls.fileUrl;
    info.previewUrl = urls.previewUrl;
    return info;
}

/// The boorus whose files may be fetched, switched-off ones included.
QStringList addedBoorus(Backend &backend)
{
    QStringList ids;
    if (const auto *registry = backend.service<BooruRegistry>())
        for (const BooruRegistry::Entry &e : registry->entries())
            ids << e.profile.id;
    return ids;
}

void fillPlan(DerivativeService::Plan &plan, const OriginalInfo &info, Recipe recipe)
{
    plan.recipe = recipe;
    if (!info.found) {
        plan.failed = true;
        plan.code = QStringLiteral("NOT_FOUND");
        plan.error = QStringLiteral("Item was not found");
        return;
    }
    const bool video = OriginalStore::isVideoPath(info.fileUrl) || info.mime.startsWith(QLatin1String("video/"));
    const bool animated = OriginalStore::isAnimatedPath(info.fileUrl);
    const QUrl file(info.fileUrl);
    const QUrl preview(info.previewUrl);
    const bool hasFile = !info.fileUrl.isEmpty() && file.isValid();
    const bool hasPreview = !info.previewUrl.isEmpty() && preview.isValid();
    const QString fileIdentity = hasFile ? identityOf(file) : QStringLiteral("item:") + info.itemId;
    auto useLocal = [&] {
        plan.localPath = info.absolutePath;
        plan.identity = fileIdentity;
        plan.mime = info.mime;
        if (hasPreview)
            plan.fallbackUrl = preview;
    };
    auto usePreview = [&] {
        plan.remoteUrl = preview;
        plan.identity = identityOf(preview);
    };
    auto useFile = [&] {
        plan.remoteUrl = file;
        plan.identity = fileIdentity;
    };
    auto unsupported = [&](const QString &why) {
        plan.failed = true;
        plan.code = QStringLiteral("UNSUPPORTED");
        plan.error = why;
    };
    if (recipe == Recipe::None) {
        if (info.ready)
            useLocal();
        else if (hasFile)
            useFile();
        else
            unsupported(QStringLiteral("No file for this item"));
        return;
    }
    if (video) { // posters come from the upstream thumbnail only
        if (hasPreview)
            usePreview();
        else
            unsupported(QStringLiteral("No poster for this video"));
        return;
    }
    if (recipe == Recipe::Backdrop && hasPreview) {
        usePreview();
    } else if (info.ready) {
        useLocal();
    } else if (recipe == Recipe::Thumb && hasPreview) {
        usePreview();
    } else if (animated && hasPreview) { // never fetch a whole animation for a still
        usePreview();
    } else if (hasFile) {
        useFile();
    } else if (hasPreview) {
        usePreview();
    } else {
        unsupported(QStringLiteral("No source for this item"));
    }
}

void lookupDerivative(QSqlDatabase &conn, const QString &root, DerivativeService::Plan &plan)
{
    if (plan.failed || plan.recipe == Recipe::None || plan.identity.isEmpty())
        return;
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("select width, height, relative_path, label from derivatives "
                             "where source_identity = ? and recipe = ?"));
    q.addBindValue(plan.identity);
    q.addBindValue(recipeName(plan.recipe));
    if (!q.exec() || !q.next())
        return;
    const QString relative = q.value(2).toString();
    if (relative.isEmpty() || relative.contains(QLatin1String("..")))
        return;
    const QString path = root + QLatin1Char('/') + relative;
    // An empty file (older versions could leave one when the disk was full) is made again.
    if (QFileInfo(path).size() <= 0)
        return;
    plan.cachedHit = true;
    plan.cachedPath = path;
    plan.width = q.value(0).toInt();
    plan.height = q.value(1).toInt();
    plan.label = q.value(3).toString();
}

QString mimeForFormat(const QString &format)
{
    if (format == QLatin1String("webp"))
        return QStringLiteral("image/webp");
    if (format == QLatin1String("png"))
        return QStringLiteral("image/png");
    return QStringLiteral("image/jpeg");
}
} // namespace

DerivativeService::DerivativeService(Backend &backend) : Service(backend), m_hits(4096)
{
    m_pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount() - 1, 2, 4));
    // A new original (or any item change) can make a better source available: drop remembered hits.
    connect(&backend, &Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("items"))
            m_hits.clear();
    });
}

DerivativeService::~DerivativeService() = default;

void DerivativeService::start()
{
    QDir().mkpath(cacheDir());
    pruneCache();
}

void DerivativeService::stop()
{
    m_stopping = true;
    for (auto &flag : m_abort)
        flag->store(true);
    for (const Stream &stream : std::as_const(m_streams))
        stream.source->fail();
    for (const Video &video : std::as_const(m_videos))
        delete video.download;
    m_videos.clear();
    for (const Video &video : std::as_const(m_parked))
        delete video.download;
    m_parked.clear();
    m_pool.waitForDone(3000);
}

QString DerivativeService::cacheDir() const
{
    return backend().paths().cache + QStringLiteral("/media");
}

QString DerivativeService::cacheFileFor(const QUrl &url) const
{
    const QString hash = QString::fromLatin1(
        core::sha1(identityOf(url).toUtf8()).toHex());
    const QString ext = QFileInfo(url.path()).suffix().toLower();
    return cacheDir() + QLatin1Char('/') + hash + (ext.isEmpty() ? QString() : QLatin1Char('.') + ext);
}

void DerivativeService::localSize(const QString &ref, QObject *context,
                                  std::function<void(qint64)> done)
{
    localFile(ref, context, [done](const QString &path) {
        const QFileInfo info(path);
        done(!path.isEmpty() && info.isFile() ? info.size() : -1);
    });
}

void DerivativeService::localFile(const QString &refString, QObject *context,
                                  std::function<void(const QString &)> done)
{
    QPointer<QObject> ctx(context);
    auto reply = [ctx, done](const QString &path) {
        if (!ctx)
            return;
        QMetaObject::invokeMethod(ctx.data(), [done, path] { done(path); }, Qt::QueuedConnection);
    };
    auto existing = [](const QString &path) {
        return !path.isEmpty() && QFileInfo(path).isFile() ? path : QString();
    };
    const MediaRef ref = MediaRef::parse(refString);
    const bool safe = backend().safeMode();
    if (ref.kind == MediaRef::Kind::Remote) {
        const QUrl url = backend().remoteMedia().url(refString);
        if (!url.isValid() || (safe && !backend().ratings().isSafeRef(refString))) {
            reply(QString());
            return;
        }
        reply(existing(cacheFileFor(url)));
        return;
    }
    if (ref.kind != MediaRef::Kind::Item) {
        reply(QString());
        return;
    }
    const QString root = backend().paths().root;
    const bool shownSafe = safe && backend().ratings().isSafeRef(refString);
    const QStringList boorus = addedBoorus(backend());
    auto path = std::make_shared<QString>();
    auto fileUrl = std::make_shared<QString>();
    backend().db().read(
        [=](QSqlDatabase &conn) {
            const OriginalInfo info = itemInfo(conn, root, ref.itemId, safe, shownSafe, boorus);
            if (!info.found)
                return;
            if (info.ready)
                *path = info.absolutePath;
            else
                *fileUrl = info.fileUrl;
        },
        this, [this, path, fileUrl, reply, existing] {
            // An item whose original is not saved yet may still have been viewed from upstream.
            if (path->isEmpty() && !fileUrl->isEmpty() && QUrl(*fileUrl).isValid())
                *path = cacheFileFor(QUrl(*fileUrl));
            reply(existing(*path));
        });
}

void DerivativeService::pruneCache()
{
    const QString dir = cacheDir();
    const qint64 limit = m_maxCacheBytes;
    m_pool.start([dir, limit] {
        QFileInfoList files = QDir(dir).entryInfoList(QDir::Files);
        qint64 total = 0;
        // Unfinished downloads of a run that crashed. Another running build may share the folder
        // (worktrees), so only old ones.
        const QDateTime old = QDateTime::currentDateTime().addDays(-1);
        files.removeIf([&old](const QFileInfo &f) {
            return f.suffix() == QLatin1String("part") && (f.lastModified() > old || QFile::remove(f.absoluteFilePath()));
        });
        for (const QFileInfo &f : files)
            total += f.size();
        if (total <= limit)
            return;
        std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) {
            return a.lastModified() < b.lastModified();
        });
        for (const QFileInfo &f : files) {
            if (total <= limit * 8 / 10)
                break;
            total -= f.size();
            QFile::remove(f.absoluteFilePath());
        }
    });
}

void DerivativeService::deliver(const Waiter &waiter, const Result &result)
{
    if (!result.ok && result.code != QLatin1String("CANCELLED")) {
        // Never the ref or URL (the redacting logger would hide a ref anyway).
        QString line = QStringLiteral("media request failed: %1 %2")
                           .arg(waiter.recipe == Recipe::None
                                    ? QStringLiteral("original")
                                    : recipeName(waiter.recipe).section(QLatin1Char('-'), 0, 0),
                                result.code);
        if (result.status > 0)
            line += QStringLiteral(" HTTP %1").arg(result.status);
        if (result.code == QLatin1String("RATE_LIMITED"))
            line += QStringLiteral(", retry in %1 ms").arg(result.retryAfterMs);
        qCWarning(lcMedia).noquote() << line;
    }
    if (!waiter.context)
        return;
    QMetaObject::invokeMethod(waiter.context.data(), [done = waiter.done, result] { done(result); },
                              Qt::QueuedConnection);
}

quint64 DerivativeService::request(const Request &req, QObject *context, Done done)
{
    const quint64 id = ++m_next;
    m_waiters.insert(id, {QPointer<QObject>(context), std::move(done), req.recipe, req.stream,
                          req.progress});
    const QString hitKey = req.ref + QLatin1Char('|') + recipeName(req.recipe);
    if (const Result *hit = m_hits.object(hitKey)) {
        if (QFileInfo::exists(hit->path)) {
            const Result copy = *hit;
            QMetaObject::invokeMethod(
                this,
                [this, id, copy] {
                    if (m_waiters.contains(id))
                        deliver(m_waiters.take(id), copy);
                },
                Qt::QueuedConnection);
            return id;
        }
        m_hits.remove(hitKey);
    }
    QMetaObject::invokeMethod(this, [this, id, req] { begin(id, req); }, Qt::QueuedConnection);
    return id;
}

void DerivativeService::cancel(quint64 id)
{
    if (!m_waiters.contains(id))
        return;
    deliver(m_waiters.take(id), failure(QStringLiteral("CANCELLED"), QStringLiteral("Cancelled")));
    for (auto it = m_flights.begin(); it != m_flights.end(); ++it) {
        if (it->removeAll(id) > 0) {
            if (it->isEmpty()) {
                if (auto flag = m_abort.value(it.key()))
                    flag->store(true); // nobody waits: stop a raw download
                // A request for the same media from now on starts a new flight instead of
                // joining one that is being aborted.
                const QString identity = it.key().section(QLatin1Char('#'), 0, -2);
                if (m_live.value(identity) == it.key())
                    m_live.remove(identity);
                if (const QString key = it.key(); m_videos.contains(key)) {
                    parkVideo(key);
                    finishFlight(key, failure(QStringLiteral("CANCELLED"), QStringLiteral("Cancelled")));
                }
            }
            break;
        }
    }
}

void DerivativeService::begin(quint64 id, const Request &req)
{
    if (!m_waiters.contains(id))
        return;
    const MediaRef ref = MediaRef::parse(req.ref);
    if (ref.kind == MediaRef::Kind::Invalid) {
        deliver(m_waiters.take(id), failure(QStringLiteral("BAD_REQUEST"), QStringLiteral("Invalid media reference")));
        return;
    }
    // Safe mode backstop (docs/SAFE-MODE-PLAN.md): a safe workspace gets no media of a post that
    // isn't General, whatever ref it still holds. Remote refs are judged by the rating the source
    // service saw when it handed them out; an unknown ref is refused.
    const bool safe = backend().safeMode();
    if (safe && ref.kind == MediaRef::Kind::Remote && !backend().ratings().isSafeRef(req.ref)) {
        deliver(m_waiters.take(id), failure(QStringLiteral("NOT_FOUND"), QStringLiteral("Media was not found")));
        return;
    }
    if (ref.kind == MediaRef::Kind::Cover) {
        // No rating is left to judge a kept cover preview by: a safe workspace gets none.
        const DataPaths paths = backend().paths();
        auto path = std::make_shared<QString>();
        backend().db().read(
            [=](QSqlDatabase &) {
                if (!safe)
                    *path = collection::coverPreviewFile(paths, ref.itemId);
            },
            this, [this, id, path] {
                if (!m_waiters.contains(id))
                    return;
                Result r = failure(QStringLiteral("NOT_FOUND"), QStringLiteral("Media was not found"));
                if (!path->isEmpty()) {
                    r = Result();
                    r.ok = true;
                    r.path = *path;
                }
                deliver(m_waiters.take(id), r);
            });
        return;
    }
    const QUrl remoteUrl =
        ref.kind == MediaRef::Kind::Remote ? backend().remoteMedia().url(req.ref) : QUrl();
    if (ref.kind == MediaRef::Kind::Remote && !remoteUrl.isValid()) {
        deliver(m_waiters.take(id), failure(QStringLiteral("NOT_FOUND"), QStringLiteral("Media was not found")));
        return;
    }
    auto plan = std::make_shared<Plan>();
    plan->ref = req.ref;
    plan->recipe = req.recipe;
    const QString root = backend().paths().root;
    const bool shownSafe = safe && backend().ratings().isSafeRef(req.ref);
    const QStringList boorus = addedBoorus(backend());
    const Recipe recipe = req.recipe;
    // Reader connection: a thumbnail lookup must not wait behind imports and downloads. Missing a
    // derivative written a moment ago only costs a re-render; its insert is an upsert.
    backend().db().read(
        [=](QSqlDatabase &conn) {
            if (ref.kind == MediaRef::Kind::Item) {
                fillPlan(*plan, itemInfo(conn, root, ref.itemId, safe, shownSafe, boorus), recipe);
            } else {
                plan->recipe = recipe;
                if (recipe != Recipe::None && OriginalStore::isVideoPath(remoteUrl.path())) {
                    plan->failed = true;
                    plan->code = QStringLiteral("UNSUPPORTED");
                    plan->error = QStringLiteral("No still image for a video file");
                } else {
                    plan->remoteUrl = remoteUrl;
                    plan->identity = identityOf(remoteUrl);
                }
            }
            lookupDerivative(conn, root, *plan);
        },
        this, [this, id, plan] {
            if (!m_waiters.contains(id))
                return;
            if (plan->failed) {
                deliver(m_waiters.take(id), failure(plan->code, plan->error));
                return;
            }
            const QString identity = recipeName(plan->recipe) + QLatin1Char('|') + plan->identity +
                                     (plan->recipe == Recipe::None ? QStringLiteral("|raw") : QString());
            const QString live = m_live.value(identity);
            if (!live.isEmpty() && m_flights.contains(live)) {
                m_flights[live].append(id);
                offerStream(live, {id});
                return;
            }
            const QString key = identity + QLatin1Char('#') + QString::number(++m_flightSeq);
            m_live[identity] = key;
            m_flights[key].append(id);
            m_abort[key] = std::make_shared<std::atomic_bool>(false);
            execute(plan, key);
        });
}

void DerivativeService::finishFlight(const QString &key, const Result &result)
{
    const QList<quint64> ids = m_flights.take(key);
    m_abort.remove(key);
    if (const Stream stream = m_streams.take(key); stream.source) {
        if (result.ok)
            stream.source->finish(result.path);
        else
            stream.source->fail();
    }
    const QString identity = key.section(QLatin1Char('#'), 0, -2);
    if (m_live.value(identity) == key)
        m_live.remove(identity);
    for (quint64 id : ids) {
        if (!m_waiters.contains(id))
            continue;
        const Waiter w = m_waiters.take(id);
        deliver(w, result);
    }
}

void DerivativeService::downloadVideo(const QString &key, const QUrl &url, const QString &file)
{
    static const QHash<QString, QString> mimes = {
        {QStringLiteral("mp4"), QStringLiteral("video/mp4")},
        {QStringLiteral("m4v"), QStringLiteral("video/mp4")},
        {QStringLiteral("webm"), QStringLiteral("video/webm")},
        {QStringLiteral("mov"), QStringLiteral("video/quicktime")},
    };
    RangeDownload *download = nullptr;
    for (qsizetype i = 0; i < m_parked.size() && !download; ++i)
        if (m_parked.at(i).file == file)
            download = m_parked.takeAt(i).download;
    if (!download) {
        // Unique per flight and process: several dev builds share the cache folder.
        const QString part = file + QLatin1Char('.') + QString::number(QCoreApplication::applicationPid()) +
                             QLatin1Char('-') + key.section(QLatin1Char('#'), -1) + QStringLiteral(".part");
        download = new RangeDownload(backend().fetcher(), url, part, this);
    }
    m_videos.insert(key, {file, download});
    const QString ext = QFileInfo(file).suffix();
    RangeDownload::Callbacks on;
    on.ready = [this, key, ext, download](qint64 total) {
        Stream stream;
        stream.source = std::make_shared<StreamSource>(
            download->path(), total, mimes.value(ext.toLower(), QStringLiteral("application/octet-stream")));
        stream.ext = ext;
        download->setSource(stream.source);
        m_streams.insert(key, stream);
        offerStream(key, m_flights.value(key));
    };
    on.progress = [this, key](qint64 got, qint64 total) { reportProgress(key, got, total); };
    on.done = [this, key, file, download](const FetchResult &f) {
        if (!f.ok()) {
            parkVideo(key); // a retry carries on
            finishFlight(key, fromFetch(f));
            return;
        }
        m_videos.remove(key);
        download->deleteLater();
        QFile::remove(file);
        if (!QFile::rename(download->path(), file)) {
            QFile::remove(download->path());
            finishFlight(key, failure(QStringLiteral("IO"), QStringLiteral("Cannot cache the file")));
            return;
        }
        Result r;
        r.ok = true;
        r.path = file;
        r.mime = OriginalStore::sniffMediaMime(file);
        finishFlight(key, r);
    };
    download->start(std::move(on));
}

void DerivativeService::parkVideo(const QString &key)
{
    const Video video = m_videos.take(key);
    if (!video.download)
        return;
    video.download->pause();
    m_parked.append(video);
    while (m_parked.size() > kMaxParked)
        m_parked.takeFirst().download->deleteLater();
}

void DerivativeService::offerStream(const QString &key, const QList<quint64> &ids)
{
    auto it = m_streams.find(key);
    if (it == m_streams.end())
        return;
    for (quint64 id : ids) {
        auto w = m_waiters.find(id);
        if (w == m_waiters.end() || !w->stream || !w->context)
            continue;
        if (!it->url.isValid()) {
            auto *server = backend().service<MediaStreamServer>();
            it->url = server ? server->publish(it->source, it->ext) : QUrl();
            if (!it->url.isValid())
                return;
        }
        const auto cb = std::exchange(w->stream, {});
        QMetaObject::invokeMethod(w->context.data(), [cb, url = it->url] { cb(url); },
                                  Qt::QueuedConnection);
    }
}

void DerivativeService::reportProgress(const QString &key, qint64 got, qint64 total)
{
    const QList<quint64> ids = m_flights.value(key);
    for (quint64 id : ids) {
        const auto w = m_waiters.constFind(id);
        if (w == m_waiters.cend() || !w->progress || !w->context)
            continue;
        const auto progress = w->progress; // it may cancel its request
        progress(got, total);
    }
}

void DerivativeService::execute(const std::shared_ptr<Plan> &plan, const QString &key)
{
    if (m_stopping) {
        finishFlight(key, failure(QStringLiteral("CANCELLED"), QStringLiteral("Shutting down")));
        return;
    }
    if (plan->cachedHit) {
        Result r;
        r.ok = true;
        r.path = plan->cachedPath;
        r.width = plan->width;
        r.height = plan->height;
        r.label = plan->label;
        r.derived = true;
        r.mime = mimeForFormat(QFileInfo(r.path).suffix());
        m_hits.insert(plan->ref + QLatin1Char('|') + recipeName(plan->recipe), new Result(r));
        finishFlight(key, r);
        return;
    }
    if (plan->recipe == Recipe::None && !plan->localPath.isEmpty()) {
        Result r;
        r.ok = true;
        r.path = plan->localPath;
        r.mime = plan->mime;
        m_hits.insert(plan->ref + QLatin1Char('|') + recipeName(plan->recipe), new Result(r));
        finishFlight(key, r);
        return;
    }
    if (!plan->localPath.isEmpty()) {
        renderLocal(plan, key);
        return;
    }
    SafeFetcher *fetcher = backend().fetcher();
    if (!fetcher) {
        finishFlight(key, failure(QStringLiteral("NETWORK"), QStringLiteral("Network is not available"), true));
        return;
    }
    if (plan->recipe == Recipe::None) {
        QDir().mkpath(cacheDir());
        const QString file = cacheFileFor(plan->remoteUrl);
        if (QFileInfo::exists(file)) {
            QFile(file).setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
            Result r;
            r.ok = true;
            r.path = file;
            r.mime = OriginalStore::sniffMediaMime(file);
            finishFlight(key, r);
            return;
        }
        if (OriginalStore::isVideoPath(plan->remoteUrl.path())) {
            downloadVideo(key, plan->remoteUrl, file);
            return;
        }
        // Per flight: an aborted flight for the same file may still be finishing.
        const QString part = file + QLatin1Char('.') + key.section(QLatin1Char('#'), -1) +
                             QStringLiteral(".part");
        auto abort = m_abort.value(key);
        fetcher->download(
            plan->remoteUrl, FetchKind::Media, part, this,
            [this, key](qint64 got, qint64 total) { reportProgress(key, got, total); },
            [this, key, file, part](const FetchResult &f) {
                if (!f.ok()) {
                    QFile::remove(part);
                    finishFlight(key, fromFetch(f));
                    return;
                }
                QFile::remove(file);
                if (!QFile::rename(part, file)) {
                    QFile::remove(part);
                    finishFlight(key, failure(QStringLiteral("IO"), QStringLiteral("Cannot cache the file")));
                    return;
                }
                Result r;
                r.ok = true;
                r.path = file;
                r.mime = OriginalStore::sniffMediaMime(file);
                finishFlight(key, r);
            },
            [abort] { return abort && abort->load(); });
        return;
    }
    fetcher->fetch(
        plan->remoteUrl, FetchKind::Media, this,
        [this, plan, key](const FetchResult &f) {
            if (!f.ok()) {
                finishFlight(key, fromFetch(f));
                return;
            }
            renderBytes(plan, key, f.body);
        },
        kMaxSourceBytes);
}

namespace
{
/// Pool step: render, then write the derivative file. Returns the encoded result (bytes cleared).
RenderResult renderAndWrite(const std::shared_ptr<DerivativeService::Plan> &plan, const QString &root,
                            const QString &tmpDir, const std::function<RenderResult()> &produce)
{
    RenderResult r = produce();
    if (!r.ok)
        return r;
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString hex = QString(id).remove(QLatin1Char('-'));
    const QString relative = QStringLiteral("derivatives/%1/%2/%3/%4.%5")
                                 .arg(recipeName(plan->recipe), hex.left(2), hex.mid(2, 2), id, r.format);
    const QString finalPath = root + QLatin1Char('/') + relative;
    QDir().mkpath(tmpDir);
    QDir().mkpath(QFileInfo(finalPath).absolutePath());
    const QString tmp = tmpDir + QStringLiteral("/derivative-") + id;
    QFile out(tmp);
    bool written = out.open(QIODevice::WriteOnly) && out.write(r.bytes) == r.bytes.size();
    out.close(); // writes what is still buffered: only now is a full disk noticed
    written = written && out.error() == QFileDevice::NoError;
    if (!written || !QFile::rename(tmp, finalPath)) {
        QFile::remove(tmp);
        RenderResult bad;
        bad.errorCode = QStringLiteral("IO");
        bad.error = QStringLiteral("Cannot store the derivative");
        return bad;
    }
    plan->outRelative = relative;
    plan->outFormat = r.format;
    plan->outBytes = r.bytes.size();
    r.bytes.clear();
    return r;
}
} // namespace

void DerivativeService::renderLocal(const std::shared_ptr<Plan> &plan, const QString &key)
{
    const QString root = backend().paths().root;
    const QString tmp = backend().paths().tmp();
    const int priority = 0;
    auto out = std::make_shared<RenderResult>();
    m_pool.start(
        [=, this] {
            *out = renderAndWrite(plan, root, tmp, [&] {
                QFile file(plan->localPath);
                if (!file.open(QIODevice::ReadOnly)) {
                    RenderResult bad;
                    bad.errorCode = QStringLiteral("NOT_FOUND");
                    bad.error = QStringLiteral("Original is missing");
                    return bad;
                }
                return renderDerivative(&file, file.size(), plan->recipe);
            });
            QMetaObject::invokeMethod(
                this,
                [=, this] {
                    if (!out->ok && plan->fallbackUrl.isValid() &&
                        (out->errorCode == QLatin1String("TOO_LARGE") ||
                         out->errorCode == QLatin1String("DECODE_FAILED"))) {
                        // Too big (or undecodable) to derive locally: use the upstream thumbnail.
                        plan->localPath.clear();
                        plan->remoteUrl = plan->fallbackUrl;
                        plan->fallbackUrl.clear();
                        plan->identity = identityOf(plan->remoteUrl);
                        // An earlier run may have made that one already.
                        backend().db().read(
                            [plan, root](QSqlDatabase &conn) { lookupDerivative(conn, root, *plan); },
                            this, [this, plan, key] { execute(plan, key); });
                        return;
                    }
                    persist(plan, key, *out);
                },
                Qt::QueuedConnection);
        },
        priority);
}

void DerivativeService::renderBytes(const std::shared_ptr<Plan> &plan, const QString &key,
                                    const QByteArray &bytes)
{
    const QString root = backend().paths().root;
    const QString tmp = backend().paths().tmp();
    auto out = std::make_shared<RenderResult>();
    m_pool.start([=, this] {
        *out = renderAndWrite(plan, root, tmp, [&] {
            QBuffer buffer;
            buffer.setData(bytes);
            buffer.open(QIODevice::ReadOnly);
            return renderDerivative(&buffer, bytes.size(), plan->recipe);
        });
        QMetaObject::invokeMethod(this, [=, this] { persist(plan, key, *out); }, Qt::QueuedConnection);
    });
}

void DerivativeService::persist(const std::shared_ptr<Plan> &plan, const QString &key,
                                const RenderResult &rendered)
{
    if (!rendered.ok) {
        const bool transient = rendered.errorCode == QLatin1String("IO");
        finishFlight(key, failure(rendered.errorCode.isEmpty() ? QStringLiteral("DECODE_FAILED") : rendered.errorCode,
                                  rendered.error, transient));
        return;
    }
    Result r;
    r.ok = true;
    r.derived = true;
    r.path = backend().paths().root + QLatin1Char('/') + plan->outRelative;
    r.width = rendered.width;
    r.height = rendered.height;
    r.label = rendered.label;
    r.mime = mimeForFormat(rendered.format);
    m_hits.insert(plan->ref + QLatin1Char('|') + recipeName(plan->recipe), new Result(r));
    const QString root = backend().paths().root;
    // Record the row (replacing a stale one); deliver once it is durable.
    backend().db().run(
        [=](QSqlDatabase &conn) {
            QSqlQuery old(conn);
            old.prepare(QStringLiteral("select relative_path from derivatives where source_identity = ? and recipe = ?"));
            old.addBindValue(plan->identity);
            old.addBindValue(recipeName(plan->recipe));
            QString stale;
            if (old.exec() && old.next())
                stale = old.value(0).toString();
            QSqlQuery q(conn);
            q.prepare(QStringLiteral(
                "insert into derivatives (id, source_identity, recipe, width, height, format, relative_path, "
                "byte_size, label) values (?, ?, ?, ?, ?, ?, ?, ?, ?) "
                "on conflict (source_identity, recipe) do update set width = excluded.width, "
                "height = excluded.height, format = excluded.format, relative_path = excluded.relative_path, "
                "byte_size = excluded.byte_size, label = excluded.label"));
            q.addBindValue(QUuid::createUuid().toString(QUuid::WithoutBraces));
            q.addBindValue(plan->identity);
            q.addBindValue(recipeName(plan->recipe));
            q.addBindValue(rendered.width);
            q.addBindValue(rendered.height);
            q.addBindValue(rendered.format);
            q.addBindValue(plan->outRelative);
            q.addBindValue(plan->outBytes);
            q.addBindValue(rendered.label.isEmpty() ? QVariant() : QVariant(rendered.label));
            q.exec();
            if (!stale.isEmpty() && stale != plan->outRelative && !stale.contains(QLatin1String("..")))
                QFile::remove(root + QLatin1Char('/') + stale);
        },
        this, [this, key, r] { finishFlight(key, r); });
}

} // namespace panbooru::backend
