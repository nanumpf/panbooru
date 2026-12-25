#include "searchdownloadservice.h"

#include "backend/jobs/collectionimportstore.h"
#include "backend/jobs/embeddedfile.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/library/itemstore.h"
#include "backend/library/sqlutil.h"
#include "backend/source/boorusearch.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "core/booruquery.h"
#include "core/downloadmanifest.h"
#include "core/downloadquery.h"
#include "core/embedxmp.h"
#include "core/posteddate.h"
#include "core/postkey.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QSaveFile>
#include <QStorageInfo>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <utility>

namespace panbooru::backend
{

using namespace downloads;

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

constexpr int kMaxAttempts = 3;
/// Rate limits (and 5xx) one post's tag lookup waits out. The fetcher's waits double, so this is
/// about two minutes without a Retry-After.
constexpr int kMaxTagWaits = 6;
/// Posts in flight at once. One connection runs at what a single CDN stream gives; older posts
/// are larger, so one at a time slows a long download down as it goes.
constexpr int kParallel = 3;
constexpr int kTagLookupChunk = 500;
const QString kPartSuffix = QStringLiteral(".panbooru-part");

QStringList strings(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue &v : value.toArray())
        if (v.isString())
            out << v.toString();
    return out;
}

QString hashFile(const QString &path, QCryptographicHash::Algorithm algorithm)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(algorithm);
    if (!hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

/// The original inside a file Panbooru embedded tags into, when it hashes to `md5`.
std::optional<EmbeddedOriginal> originalMatching(const QString &path, const QString &md5)
{
    auto original = embeddedOriginal(path);
    if (!original || original->md5 != md5)
        return std::nullopt;
    return original;
}

QString mimeOf(const QString &path)
{
    const QString sniffed = OriginalStore::sniffMediaMime(path);
    if (!sniffed.isEmpty())
        return sniffed;
    return QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();
}

/// Gelbooru tag categories to the download's (`metadata` -> `meta`; unknown ones are general).
QString categoryName(const QString &category)
{
    if (category == QLatin1String("metadata"))
        return QStringLiteral("meta");
    if (category == QLatin1String("artist") || category == QLatin1String("character") ||
        category == QLatin1String("copyright"))
        return category;
    return QStringLiteral("general");
}

/// Why a download fails when the library's own disk is full.
QString libraryUnwritable()
{
    return QStringLiteral("The library can't be written to");
}

/// Whether a tag request of the lookup failed; `r.ok` is also true then when other tags came back.
bool lookupFailed(const SourceService::TagsResult &r)
{
    return r.upstream.reason != UpstreamResult::Reason::None;
}

/// What a reply of another booru is checked against, as stored in the row's options.
QJsonObject checkJson(const boorusearch::BooruSearch &plan)
{
    QStringList ratings(plan.ratings.cbegin(), plan.ratings.cend());
    ratings.sort();
    return QJsonObject{{"ratings", QJsonArray::fromStringList(ratings)},
                       {"excluded", core::blacklistToJson(plan.excluded)}};
}

boorusearch::BooruSearch checkFrom(const QJsonObject &options)
{
    const QJsonObject check = options.value(QStringLiteral("check")).toObject();
    boorusearch::BooruSearch plan;
    for (const QString &r : strings(check.value(QStringLiteral("ratings"))))
        plan.ratings.insert(r);
    plan.excluded = core::blacklistFromJson(check.value(QStringLiteral("excluded")).toObject());
    return plan;
}

void removeParts(const QString &folder)
{
    const QDir dir(folder);
    for (const QString &name :
         dir.entryList({QStringLiteral("*") + kPartSuffix}, QDir::Files | QDir::Hidden))
        QFile::remove(dir.filePath(name));
}
} // namespace

struct SearchDownloadService::Run {
    DownloadRow row;
    QString booru; ///< The row's booru: every request, file record and lookup is its.
    QString booruName;
    core::BooruProfile profile; ///< Set once the booru's client was found.
    boorusearch::BooruSearch check; ///< Another booru: what each reply is checked against.
    core::ParsedTemplate tpl;
    QSet<QString> names; ///< Case-folded names this download wrote or chose.
    int counted = 0;     ///< Posts written or skipped so far (for the limit).
    QList<DownloadPost> posts;
    QHash<QString, QString> categories;
    int next = 0; ///< Index in `posts` of the next post to start.
    QList<std::shared_ptr<Slot>> inFlight; ///< Posts in flight.
    int apiAttempts = 0;
    int tagsGivenUp = 0; ///< Posts of this batch written without all their tag categories.
    std::optional<qint64> lowest;
    std::optional<qint64> total;
    bool last = false;
    bool finished = false; ///< The row ended (done, failed or removed).
    bool stopping = false; ///< Failing, pausing or cancelling: nothing new starts.
    std::shared_ptr<std::atomic_bool> abort = std::make_shared<std::atomic_bool>(false);
};

/// One post in flight.
struct SearchDownloadService::Slot {
    int index = 0;
    int attempts = 0;
    int tagAttempts = 0;      ///< Failed tag lookups (another booru), rate limits aside.
    int tagWaits = 0;         ///< Tag lookups refused by a rate limit or a 5xx.
    bool tagsGivenUp = false; ///< The post is written with the categories known by then.
    QString name; ///< The name chosen for the post (released if it fails).
};

/// What writing one post on the pool came to.
struct SearchDownloadService::Outcome {
    enum class Fail { None, Post, FolderMissing, DiskFull, Unwritable } fail = Fail::None;
    QString message;
    core::DownloadedPost post;
};

SearchDownloadService::SearchDownloadService(Backend &backend) : Service(backend)
{
    m_pool.setMaxThreadCount(1);
    m_storeTimer = new QTimer(this);
    m_storeTimer->setSingleShot(true);
    connect(m_storeTimer, &QTimer::timeout, this, &SearchDownloadService::storeEndings);
    connect(&backend, &Backend::maintenanceChanged, this, [this](bool on) {
        if (!on)
            kick();
    });
}

SearchDownloadService::~SearchDownloadService()
{
    m_stopped = true;
    m_pool.waitForDone();
}

void SearchDownloadService::start()
{
    // JobService::list embeds the download list (the task bar).
    if (auto *jobs = backend().service<JobService>())
        jobs->setDownloadsProvider([this](QObject *context, std::function<void(QJsonArray)> done) {
            list(context, std::move(done));
        });
    backend().db().runBlocking([](QSqlDatabase &db) { recoverRunning(db); });
    kick();
}

void SearchDownloadService::stop()
{
    m_stopped = true;
    if (m_run)
        m_run->abort->store(true);
    m_pool.waitForDone();
}

void SearchDownloadService::kick()
{
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
}

void SearchDownloadService::changed()
{
    emit backend().changed(QStringLiteral("downloads"));
}

bool SearchDownloadService::current(const std::shared_ptr<Run> &run) const
{
    return !m_stopped && run && m_run == run;
}

// ---- Creating ----

void SearchDownloadService::freeze(const QJsonObject &request,
                                   std::function<void(const Result &, const Frozen &)> done)
{
    const QString source = request.value(QStringLiteral("source")).toString();
    if (source != QLatin1String("gelbooru") && source != QLatin1String("saved-search")) {
        done(Result::badRequest(QStringLiteral("Only Gelbooru searches can be downloaded")), {});
        return;
    }
    // It would run on one of its boorus only.
    if (request.value(QStringLiteral("multi")).toBool()) {
        done(Result::badRequest(
                 QStringLiteral("A Multi-Booru search can't be downloaded as a whole")),
             {});
        return;
    }
    const std::optional<QString> booru =
        core::normalizedBooru(request.value(QStringLiteral("booru")).toString());
    if (!booru) {
        done(Result::badRequest(QStringLiteral("Booru is invalid")), {});
        return;
    }
    SourceService *search = backend().service<SourceService>();
    if (!search) {
        done(Result::internal(QStringLiteral("The source is not available")), {});
        return;
    }
    const bool safe = backend().safeMode();
    if (const QString reason = search->unusableReason(*booru, safe); !reason.isEmpty()) {
        done(Result::badRequest(reason), {});
        return;
    }
    const QString query = request.value(QStringLiteral("query")).toString();
    QStringList ratings;
    for (const QString &r : strings(request.value(QStringLiteral("rating"))))
        ratings << r.toLower();
    const QStringList media = strings(request.value(QStringLiteral("media")));
    // A view whose blacklist is switched off is taken as it shows.
    const core::BlacklistList blacklist = request.value(QStringLiteral("blacklistOff")).toBool()
                                              ? core::BlacklistList{}
                                              : backend().blacklist();
    std::optional<QString> frozen;
    std::optional<QString> mediaTerms = jobs::mediaTag(media);
    QJsonObject check;
    if (*booru == core::kGelbooru) {
        frozen = SourceService::frozenSearchTags(query, ratings, blacklist, safe);
    } else {
        const GelbooruClient *client = search->clientFor(*booru);
        if (!client) {
            done(Result::badRequest(search->unusableReason(*booru)), {});
            return;
        }
        // As interactive search sends it, and the reply checked as it is.
        const boorusearch::BooruSearch plan = boorusearch::booruSearch(
            query, ratings, blacklist, safe, client->profile());
        // An OR group for some choices, which the booru may not have.
        mediaTerms = core::translateQuery(*mediaTerms, client->profile());
        if (plan.kind == boorusearch::BooruSearch::Kind::Unsupported || !mediaTerms) {
            done(Result::badRequest(client->profile().name +
                                    QStringLiteral(" can't run this search")),
                 {});
            return;
        }
        if (plan.kind == boorusearch::BooruSearch::Kind::Search) {
            frozen = plan.tags;
            check = checkJson(plan);
        }
    }
    if (!frozen) {
        done(Result::badRequest(QStringLiteral("A safe workspace shows nothing of this search")),
             {});
        return;
    }
    QStringList parts{core::stripSortTerms(*frozen), *mediaTerms};
    if (!request.value(QStringLiteral("videos")).toBool(true))
        parts << QStringLiteral("-video");
    parts.removeAll(QString());
    Frozen f;
    f.tags = parts.join(u' ');
    f.booru = *booru;
    f.check = check;
    const QString postedFrom = request.value(QStringLiteral("postedFrom")).toString();
    const QString postedTo = request.value(QStringLiteral("postedTo")).toString();
    f.search = QJsonObject{
        {"source", source},
        {"query", query},
        {"rating", QJsonArray::fromStringList(strings(request.value(QStringLiteral("rating"))))},
        {"media", QJsonArray::fromStringList(media)},
        {"postedFrom", postedFrom},
        {"postedTo", postedTo}};
    if (*booru != core::kGelbooru)
        f.search.insert(QStringLiteral("booru"), *booru);
    if (postedFrom.isEmpty() && postedTo.isEmpty()) {
        done(Result::success(), f);
        return;
    }
    // The window belongs to the download's booru: its own ids.
    search->dateBoundsOn(*booru, postedFrom, postedTo,
                         core::validTimeZone(request.value(QStringLiteral("timeZone")).toString()),
                         [f, done](const Result &bounds) mutable {
                             if (!bounds.ok) {
                                 done(bounds, {});
                                 return;
                             }
                             const QJsonObject o = bounds.data.toObject();
                             if (o.contains(QStringLiteral("fromId")))
                                 f.fromId = o.value(QStringLiteral("fromId")).toInteger();
                             if (o.contains(QStringLiteral("toId")))
                                 f.toId = o.value(QStringLiteral("toId")).toInteger();
                             done(Result::success(), f);
                         });
}

void SearchDownloadService::create(const QJsonObject &request, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const QString folder = request.value(QStringLiteral("folder")).toString();
    if (folder.isEmpty() || !QDir::isAbsolutePath(folder)) {
        reply(Result::badRequest(QStringLiteral("Choose a folder")));
        return;
    }
    QString templateText = request.value(QStringLiteral("template")).toString();
    if (templateText.trimmed().isEmpty())
        templateText = QStringLiteral("{id}.{ext}");
    const core::ParsedTemplate tpl = core::parseTemplate(templateText);
    if (!tpl.ok) {
        reply(Result::badRequest(tpl.error));
        return;
    }
    QJsonArray sidecars;
    for (const QString &kind : strings(request.value(QStringLiteral("sidecars"))))
        if (core::sidecarKinds().contains(kind))
            sidecars.append(kind);
    const QJsonObject options{{"template", templateText},
                              {"sidecars", sidecars},
                              {"limit", qMax(0, request.value(QStringLiteral("limit")).toInt())},
                              {"videos", request.value(QStringLiteral("videos")).toBool(true)},
                              {"embed", request.value(QStringLiteral("embed")).toBool(true)}};
    const bool safe = backend().safeMode();
    NewDownload draft;
    draft.name = request.value(QStringLiteral("name")).toString().trimmed();
    if (draft.name.isEmpty())
        draft.name = request.value(QStringLiteral("query")).toString().trimmed();
    draft.folder = QDir::cleanPath(folder);
    draft.options = options;
    draft.excludedIds = strings(request.value(QStringLiteral("excludedIds")));
    draft.safe = safe;
    freeze(request, [this, draft, reply](const Result &error, const Frozen &frozen) mutable {
        if (!error.ok) {
            reply(error);
            return;
        }
        draft.tags = frozen.tags;
        draft.search = frozen.search;
        // Keys from the view: only the download's booru's posts can be in it.
        draft.excludedIds = core::idsOnBooru(draft.excludedIds, frozen.booru);
        if (!frozen.check.isEmpty())
            draft.options.insert(QStringLiteral("check"), frozen.check);
        draft.fromId = frozen.fromId;
        draft.toId = frozen.toId;
        auto made = std::make_shared<bool>(false);
        const QString path = draft.folder;
        m_pool.start([this, path, made, draft, reply] {
            *made = QDir().mkpath(path) && QFileInfo(path).isWritable();
            QMetaObject::invokeMethod(this, [this, made, draft, reply] {
                if (!*made) {
                    reply(Result::badRequest(QStringLiteral("Folder can't be written to")));
                    return;
                }
                auto view = std::make_shared<QJsonObject>();
                backend().db().run(
                    [draft, view](QSqlDatabase &db) {
                        const QString id = insertDownload(db, draft, nowMs());
                        if (const auto row = readDownload(db, id))
                            *view = downloadView(db, *row);
                    },
                    this,
                    [this, view, reply] {
                        if (view->isEmpty()) {
                            reply(Result::internal(
                                QStringLiteral("The download could not be stored")));
                            return;
                        }
                        reply(Result::success(QJsonObject{{"download", *view}}));
                        changed();
                        kick();
                    });
            });
        });
    });
}

void SearchDownloadService::preview(const QJsonObject &request, Reply reply)
{
    const QString folder = request.value(QStringLiteral("folder")).toString();
    freeze(request, [this, folder, reply](const Result &error, const Frozen &frozen) {
        if (!error.ok) {
            reply(error);
            return;
        }
        auto *source = backend().service<SourceService>();
        GelbooruClient *client = source ? source->clientFor(frozen.booru) : nullptr;
        if (!client) {
            reply(Result::badRequest(source ? source->unusableReason(frozen.booru)
                                            : QStringLiteral("The source is not available")));
            return;
        }
        client->request(
            {{"s", "post"},
             {"q", "index"},
             {"tags", core::batchTags(frozen.tags, frozen.fromId, frozen.toId, std::nullopt)},
             {"limit", "1"},
             {"pid", "0"}},
            this, [this, folder, reply, name = client->profile().name](UpstreamResult u) {
                if (!u.ok) {
                    reply(SourceService::failureFor(u, name));
                    return;
                }
                const qint64 total = gelbooru::totalCount(u.json).value_or(0);
                auto existing = std::make_shared<int>(0);
                m_pool.start([this, folder, existing, total, reply] {
                    QFile f(QDir(folder).filePath(QLatin1String(core::kDownloadManifestFile)));
                    if (!folder.isEmpty() && f.open(QIODevice::ReadOnly))
                        if (const auto m = core::parseDownloadManifest(f.readAll()))
                            *existing = int(m->posts.size());
                    QMetaObject::invokeMethod(this, [existing, total, reply] {
                        reply(Result::success(
                            QJsonObject{{"total", total}, {"existing", *existing}}));
                    });
                });
            });
    });
}

// ---- Controls ----

void SearchDownloadService::replyView(const QString &id, Reply reply)
{
    auto view = std::make_shared<std::optional<QJsonObject>>();
    const bool safe = backend().safeMode();
    backend().db().read(
        [id, view, safe](QSqlDatabase &db) {
            if (const auto row = readDownload(db, id); row && (!safe || row->safe))
                *view = downloadView(db, *row);
        },
        this,
        [view, reply] {
            if (!*view)
                reply(Result::notFound());
            else
                reply(Result::success(QJsonObject{{"download", **view}}));
        });
}

void SearchDownloadService::act(const QString &id, const QString &from, const QString &to,
                                Reply reply, bool kickAfter)
{
    auto moved = std::make_shared<bool>(false);
    auto unstored = std::make_shared<bool>(false);
    // A run that is being paused stops either way, and stores its state itself (stopRun).
    const bool stops = running(id);
    backend().db().run(
        [id, from, to, moved, unstored](QSqlDatabase &db) {
            *moved = setState(db, id, from, to, {}, nowMs());
            if (*moved)
                return;
            const auto row = readDownload(db, id);
            *unstored = row && from.split(u'|').contains(row->state);
        },
        this,
        [this, id, moved, unstored, stops, reply, kickAfter] {
            if (*unstored && !stops) {
                reply(Result::notStored());
                return;
            }
            if (*moved) {
                changed();
                if (kickAfter)
                    kick();
            }
            replyView(id, reply);
        });
}

void SearchDownloadService::withRow(const QString &id,
                                    std::function<void(std::optional<DownloadRow>)> then)
{
    auto row = std::make_shared<std::optional<DownloadRow>>();
    const bool safe = backend().safeMode();
    backend().db().read(
        [id, row, safe](QSqlDatabase &db) {
            if (auto found = readDownload(db, id); found && (!safe || found->safe))
                *row = std::move(found);
        },
        this, [row, then] { then(*row); });
}

bool SearchDownloadService::deferWhileClaiming(std::function<void()> action)
{
    // Between claiming a row and starting its run, nothing tells which row is being claimed.
    if (!m_busy || m_run)
        return false;
    m_afterClaim.append(std::move(action));
    return true;
}

bool SearchDownloadService::running(const QString &id) const
{
    return m_run && !m_run->finished && m_run->row.id == id;
}

void SearchDownloadService::pause(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (deferWhileClaiming([this, id, reply] { pause(id, reply); }))
            return;
        if (!row) {
            reply(Result::notFound());
            return;
        }
        if (running(id) && m_pending == Pending::None) {
            m_pending = Pending::Pause;
            endWaits();
        }
        act(id, QStringLiteral("queued|running"), QStringLiteral("paused"), reply, false);
    });
}

void SearchDownloadService::resume(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (!row) {
            reply(Result::notFound());
            return;
        }
        act(id, QStringLiteral("paused"), QStringLiteral("queued"), reply, true);
    });
}

void SearchDownloadService::cancel(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (deferWhileClaiming([this, id, reply] { cancel(id, reply); }))
            return;
        if (!row) {
            reply(Result::notFound());
            return;
        }
        if (running(id)) {
            // The run stops at its next step (the transfer in flight is aborted) and removes the
            // row.
            m_pending = Pending::Cancel;
            m_run->abort->store(true);
            m_cancelReplies.append(reply);
            endWaits();
            return;
        }
        // No claim is in flight (that would have deferred this cancel): from here on, none takes
        // this row while its manifest is written and it is removed.
        m_removing.insert(id);
        writeManifest(*row, [this, id, reply] { removeRow(id, {reply}); });
    });
}

void SearchDownloadService::retry(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (!row) {
            reply(Result::notFound());
            return;
        }
        act(id, QStringLiteral("failed"), QStringLiteral("queued"), reply, true);
    });
}

void SearchDownloadService::retrySkipped(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (!row) {
            reply(Result::notFound());
            return;
        }
        if (row->state != QLatin1String("done")) {
            reply(Result::badRequest(
                QStringLiteral("Only a finished download can retry its skipped posts")));
            return;
        }
        auto queued = std::make_shared<int>(0);
        backend().db().run(
            [id, queued](QSqlDatabase &db) { *queued = queueSkipped(db, id, nowMs()); }, this,
            [this, id, queued, reply] {
                if (*queued < 0) {
                    reply(Result::notStored());
                    return;
                }
                if (*queued > 0) {
                    changed();
                    kick();
                }
                replyView(id, reply);
            });
    });
}

void SearchDownloadService::dismiss(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    withRow(id, [this, id, reply](std::optional<DownloadRow> row) {
        if (!row) {
            reply(Result::notFound());
            return;
        }
        if (row->state != QLatin1String("done") && row->state != QLatin1String("failed")) {
            reply(Result::badRequest(
                QStringLiteral("Only a finished or failed download can be dismissed")));
            return;
        }
        auto removed = std::make_shared<bool>(false);
        backend().db().run([id, removed](QSqlDatabase &db) { *removed = deleteDownload(db, id); },
                           this, [this, removed, reply] {
                               changed();
                               reply(*removed ? Result::success(QJsonObject{{"removed", true}})
                                              : Result::notStored());
                           });
    });
}

void SearchDownloadService::list(QObject *context, std::function<void(QJsonArray)> done)
{
    auto out = std::make_shared<QJsonArray>();
    const bool safe = backend().safeMode();
    backend().db().read([out, safe](QSqlDatabase &db) { *out = listDownloads(db, safe); }, context,
                        [out, done = std::move(done)] { done(*out); });
}

void SearchDownloadService::folderOf(const QString &id, QObject *context,
                                     std::function<void(QString)> done)
{
    auto out = std::make_shared<QString>();
    backend().db().read(
        [id, out](QSqlDatabase &db) {
            if (const auto row = readDownload(db, id))
                *out = row->folder;
        },
        context, [out, done = std::move(done)] { done(*out); });
}

// ---- The walk ----

void SearchDownloadService::pump()
{
    if (m_stopped || m_busy || backend().inMaintenance())
        return;
    m_busy = true;
    auto row = std::make_shared<std::optional<DownloadRow>>();
    auto counted = std::make_shared<int>(0);
    auto names = std::make_shared<QSet<QString>>();
    auto left = std::make_shared<bool>(false);
    backend().db().run(
        [row, counted, names, left, removing = m_removing](QSqlDatabase &db) {
            *row = claimNextDownload(db, nowMs(), removing);
            if (!*row) {
                *left = hasQueued(db, removing);
                return;
            }
            const QJsonObject view = downloadView(db, **row);
            *counted = view.value(QStringLiteral("written")).toInt() +
                       view.value(QStringLiteral("skipped")).toInt();
            *names = recordedNames(db, (*row)->id);
        },
        this,
        [this, row, counted, names, left] {
            if (m_stopped) {
                m_busy = false;
                return;
            }
            const QList<std::function<void()>> deferred = std::exchange(m_afterClaim, {});
            if (!*row) {
                m_busy = false;
                for (const auto &action : deferred)
                    action();
                if (*left) // the claim could not be stored
                    startStoreTimer();
                emit idle();
                return;
            }
            auto run = std::make_shared<Run>();
            run->row = **row;
            m_endings.remove(run->row.id); // an earlier run's
            run->booru = run->row.booru();
            auto *source = backend().service<SourceService>();
            run->booruName = source ? source->booruName(run->booru) : run->booru;
            run->check = checkFrom(run->row.options);
            run->tpl = core::parseTemplate(run->row.templateText());
            run->counted = *counted;
            run->names = *names;
            m_run = run;
            m_pending = Pending::None;
            changed();
            // Pauses and cancels that arrived during the claim now know whether they hit this run.
            for (const auto &action : deferred)
                action();
            begin(run);
        });
}

void SearchDownloadService::begin(std::shared_ptr<Run> run)
{
    const QString folder = run->row.folder;
    auto present = std::make_shared<bool>(false);
    m_pool.start([this, run, folder, present] {
        *present = QDir(folder).exists();
        if (*present)
            removeParts(folder);
        QMetaObject::invokeMethod(this, [this, run, present] {
            if (!current(run))
                return;
            if (!*present) {
                failRow(run, QStringLiteral("Folder is not available"));
                return;
            }
            if (!run->tpl.ok) {
                failRow(run, QStringLiteral("The file name template is not valid"));
                return;
            }
            fetchBatch(run);
        });
    });
}

void SearchDownloadService::fetchBatch(std::shared_ptr<Run> run)
{
    if (!current(run))
        return;
    if (m_pending != Pending::None) {
        stopRun(run);
        return;
    }
    if (run->row.phase == QLatin1String("skipped")) {
        fetchRetry(run);
        return;
    }
    GelbooruClient *client = clientOf(run);
    if (!client)
        return;
    const Params params{
        {"s", "post"},
        {"q", "index"},
        {"tags", core::batchTags(run->row.tags, run->row.fromId, run->row.toId, run->row.cursor)},
        {"limit", QString::number(core::kDownloadBatch)},
        {"pid", "0"}};
    client->request(
        params, this, [this, run, params](UpstreamResult u) {
            if (!current(run))
                return;
            if (!u.ok) {
                apiFailed(run, u, [this, run] { fetchBatch(run); });
                return;
            }
            run->apiAttempts = 0;
            const QList<qint64> ids = replyPostIds(u.json);
            run->last = ids.size() < core::kDownloadBatch;
            run->lowest = ids.isEmpty()
                              ? std::nullopt
                              : std::optional<qint64>(*std::min_element(ids.cbegin(), ids.cend()));
            run->total = gelbooru::totalCount(u.json);
            // Another booru's index can lag: what the search did not ask for is left out (the
            // walk still pages by every id of the reply).
            const QList<DownloadPost> usable =
                run->booru == core::kGelbooru
                    ? downloadPosts(u.json)
                    : downloadPosts(boorusearch::requestedPosts(
                          run->check, gelbooru::normalizePosts(u.json, run->profile)));
            QList<DownloadPost> posts;
            for (const DownloadPost &p : usable)
                if (!run->row.excluded.contains(QString::number(p.id)))
                    posts.append(p);
            auto *source = backend().service<SourceService>();
            if (posts.isEmpty() || run->booru == core::kGelbooru || !source ||
                !source->hasPostTagInfo(run->booru, SourceService::TagAsker::Background)) {
                takeBatch(run, posts);
                return;
            }
            // The batch's tags in one request (the walk pages by id, so the same query names the
            // same posts): the posts' own lookups find them cached. Without it they ask per name.
            source->storePostTags(run->booru, params, this, [this, run, posts](bool) {
                if (current(run))
                    takeBatch(run, posts);
            }, SourceService::TagAsker::Background);
        });
}

void SearchDownloadService::fetchRetry(std::shared_ptr<Run> run)
{
    auto ids = std::make_shared<QList<qint64>>();
    const QString id = run->row.id;
    backend().db().read(
        [id, ids](QSqlDatabase &db) { *ids = retryPostIds(db, id, core::kDownloadBatch); }, this,
        [this, run, ids] {
            if (!current(run))
                return;
            if (ids->isEmpty()) {
                finishSkipped(run);
                return;
            }
            lookupRetry(run, *ids, {});
        });
}

void SearchDownloadService::lookupRetry(std::shared_ptr<Run> run, QList<qint64> ids,
                                        QList<DownloadPost> found)
{
    if (!current(run))
        return;
    if (m_pending != Pending::None) {
        stopRun(run);
        return;
    }
    if (ids.isEmpty()) {
        run->last = false;
        takeBatch(run, found);
        return;
    }
    GelbooruClient *client = clientOf(run);
    if (!client)
        return;
    const qint64 postId = ids.first();
    client->request(
        {{"s", "post"}, {"q", "index"}, {"id", QString::number(postId)}}, this,
        [this, run, ids, found, postId](UpstreamResult u) mutable {
            if (!current(run))
                return;
            if (!u.ok) {
                apiFailed(run, u, [this, run, ids, found] { lookupRetry(run, ids, found); });
                return;
            }
            run->apiAttempts = 0;
            ids.removeFirst();
            // On another booru the post must still be what the search asked for (its index can
            // lag); one that is not counts as gone.
            const QList<DownloadPost> posts =
                run->booru == core::kGelbooru
                    ? downloadPosts(u.json, run->profile)
                    : downloadPosts(boorusearch::requestedPosts(
                          run->check, gelbooru::normalizePosts(u.json, run->profile)));
            if (!posts.isEmpty()) {
                found.append(posts.first());
                lookupRetry(run, ids, found);
                return;
            }
            // Gone from the booru: it stays skipped.
            const QString id = run->row.id;
            const QString error = QStringLiteral("Deleted on ") + run->booruName;
            auto stored = std::make_shared<bool>(false);
            backend().db().run(
                [id, postId, error, stored](QSqlDatabase &db) {
                    *stored = recordSkipped(db, id, postId, {}, error, nowMs());
                },
                this,
                [this, run, ids, found, stored] {
                    if (!*stored) {
                        failRow(run, libraryUnwritable());
                        return;
                    }
                    changed();
                    lookupRetry(run, ids, found);
                });
        });
}

void SearchDownloadService::finishSkipped(std::shared_ptr<Run> run)
{
    writeManifest(run->row, [this, run] {
        if (!current(run))
            return;
        const QString id = run->row.id;
        auto unstored = std::make_shared<bool>(false);
        backend().db().run(
            [id, unstored](QSqlDatabase &db) {
                library::Transaction tx(db);
                endSkippedPhase(db, id, nowMs());
                if (!setState(db, id, QStringLiteral("running"), QStringLiteral("done"), {},
                              nowMs()) ||
                    !tx.commit())
                    *unstored = isRunning(db, id);
            },
            this,
            [this, run, unstored] {
                if (!current(run))
                    return;
                if (*unstored) {
                    failRow(run, libraryUnwritable());
                    return;
                }
                run->finished = true;
                endRun(run);
            });
    });
}

void SearchDownloadService::takeBatch(std::shared_ptr<Run> run, QList<DownloadPost> posts)
{
    auto fresh = std::make_shared<QList<DownloadPost>>();
    const QString id = run->row.id;
    backend().db().read(
        [id, posts, fresh](QSqlDatabase &db) {
            for (const DownloadPost &p : posts)
                if (!isRecorded(db, id, p.id))
                    fresh->append(p);
        },
        this,
        [this, run, fresh] {
            if (!current(run))
                return;
            run->posts = *fresh;
            const int limit = run->row.phase == QLatin1String("skipped") ? 0 : run->row.limit();
            if (limit > 0) {
                const int capacity = qMax(0, limit - run->counted);
                if (run->posts.size() >= capacity) {
                    run->posts = run->posts.mid(0, capacity);
                    run->last = true;
                }
            }
            run->next = 0;
            run->categories.clear();
            run->tagsGivenUp = 0;
            if (run->booru != core::kGelbooru) {
                // One request per tag there: each post asks for its own when it starts.
                fill(run);
                return;
            }
            QStringList names;
            QSet<QString> seen;
            for (const DownloadPost &p : run->posts)
                for (const QString &t : p.tags)
                    if (!seen.contains(t)) {
                        seen.insert(t);
                        names << t;
                    }
            lookupCategories(run, names);
        });
}

void SearchDownloadService::lookupCategories(std::shared_ptr<Run> run, QStringList names)
{
    auto *source = backend().service<SourceService>();
    if (names.isEmpty() || !source || m_pending != Pending::None) { // `fill` pauses and cancels
        fill(run);
        return;
    }
    const QStringList chunk = names.mid(0, kTagLookupChunk);
    const QStringList rest = names.mid(kTagLookupChunk);
    source->lookupTags(chunk, this, [this, run, names, rest](SourceService::TagsResult r) {
        if (!current(run))
            return;
        // Also when some tags came back: the others would be written as general for good.
        if (lookupFailed(r)) {
            apiFailed(run, r.upstream, [this, run, names] { lookupCategories(run, names); });
            return;
        }
        run->apiAttempts = 0;
        for (const gelbooru::Tag &t : r.tags)
            run->categories.insert(t.name, categoryName(t.category));
        lookupCategories(run, rest);
    });
}

bool SearchDownloadService::live(const std::shared_ptr<Run> &run) const
{
    return current(run) && !run->stopping;
}

void SearchDownloadService::fill(std::shared_ptr<Run> run)
{
    if (!live(run))
        return;
    if (m_pending != Pending::None) {
        // Pause lets the posts in flight finish; cancel has aborted them.
        if (run->inFlight.isEmpty()) {
            run->stopping = true;
            stopRun(run);
        }
        return;
    }
    while (run->inFlight.size() < kParallel && run->next < run->posts.size()) {
        auto slot = std::make_shared<Slot>();
        slot->index = run->next++;
        run->inFlight.append(slot);
        startPost(run, slot);
    }
    if (run->inFlight.isEmpty())
        finishBatch(run);
}

void SearchDownloadService::release(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot)
{
    run->inFlight.removeOne(slot);
    fill(run);
}

void SearchDownloadService::startPost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot)
{
    if (!live(run))
        return;
    if (m_pending != Pending::None) {
        release(run, slot);
        return;
    }
    const DownloadPost post = run->posts.at(slot->index);
    auto *source = backend().service<SourceService>();
    QStringList missing;
    if (run->booru != core::kGelbooru && !slot->tagsGivenUp)
        for (const QString &t : post.tags)
            if (!run->categories.contains(t) && !missing.contains(t))
                missing << t;
    if (missing.isEmpty() || !source) {
        preparePost(run, slot);
        return;
    }
    // Tags over the booru's lookup caps come back "unknown" at once: they stay uncategorized
    // (general) and nothing waits for them.
    source->lookupTagsOn(run->booru, missing, this,
                         [this, run, slot](SourceService::TagsResult r) {
                             if (!live(run))
                                 return;
                             for (const gelbooru::Tag &t : r.tags)
                                 if (t.category != QLatin1String("unknown"))
                                     run->categories.insert(t.name, categoryName(t.category));
                             if (lookupFailed(r)) {
                                 tagsFailed(run, slot, r.upstream);
                                 return;
                             }
                             preparePost(run, slot);
                         },
                         SourceService::TagAsker::Background);
}

void SearchDownloadService::tagsFailed(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                                       const UpstreamResult &u)
{
    if (m_pending != Pending::None) {
        release(run, slot);
        return;
    }
    using Reason = UpstreamResult::Reason;
    auto *source = backend().service<SourceService>();
    if (const QString reason = source ? source->unusableReason(run->booru) : QString();
        !reason.isEmpty()) {
        failRow(run, reason);
        return;
    }
    // The stored key was refused. A site that closes only its tag list to visitors without a key
    // (or answers a plain 401 or 403 there) still gives its files.
    GelbooruClient *client = source ? source->clientFor(run->booru) : nullptr;
    if (u.reason == Reason::Credentials ||
        (u.reason == Reason::Auth && u.authReply && client && client->hasStoredCredentials())) {
        failRow(run, run->booruName + QStringLiteral(" rejected the credentials"));
        return;
    }
    // Asked again a few times; the tags that came back are cached. After that the file matters
    // more than its categories. Once several posts of the batch ended that way, the others ask
    // once: a booru without a working tag list must not make each of them wait.
    const bool limited = u.reason == Reason::RateLimited;
    const int failures = limited ? ++slot->tagWaits : ++slot->tagAttempts;
    const bool again = limited ? failures <= kMaxTagWaits : failures < kMaxAttempts;
    if (!again || run->tagsGivenUp >= kMaxAttempts) {
        ++run->tagsGivenUp;
        slot->tagsGivenUp = true;
        preparePost(run, slot);
        return;
    }
    const qint64 wait = limited ? qMax<qint64>(u.retryAfterMs, m_retryMs)
                                : qint64(m_retryMs) * (failures <= 1 ? 1 : 2);
    waitThen(wait, [this, run, slot] { startPost(run, slot); });
}

void SearchDownloadService::preparePost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot)
{
    if (!live(run))
        return;
    if (m_pending != Pending::None) {
        release(run, slot);
        return;
    }
    const DownloadPost post = run->posts.at(slot->index);
    core::TemplatePost tp;
    tp.id = QString::number(post.id);
    tp.md5 = post.md5;
    tp.ext = post.ext;
    tp.rating = post.rating;
    tp.score = post.score;
    tp.width = post.width;
    tp.height = post.height;
    for (const QString &t : post.tags)
        tp.tags[run->categories.value(t, QStringLiteral("general"))].append(t);
    const QString base = core::renderFileName(run->tpl, tp);

    // A saved original is copied instead of fetched: the item of that very post, or of the same
    // file from another booru.
    auto library = std::make_shared<QString>();
    const QString root = backend().paths().root;
    const library::PostRef ref{core::PostKey{run->booru, QString::number(post.id)}.toString(),
                               post.md5};
    backend().db().read(
        [ref, root, library](QSqlDatabase &db) {
            const QString item = library::itemsForPosts(db, {ref}).value(ref.key);
            if (item.isEmpty())
                return;
            const OriginalInfo info = OriginalStore::readInfo(db, root, item);
            if (info.ready)
                *library = info.absolutePath;
        },
        this,
        [this, run, slot, post, base, library] {
            if (!live(run))
                return;
            pickName(run, slot, base, *library);
        });
}

void SearchDownloadService::pickName(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                                     const QString &base, const QString &libraryPath)
{
    // Pick the name on the pool: the folder is read there.
    const DownloadPost post = run->posts.at(slot->index);
    const QSet<QString> taken = run->names;
    const QString folder = run->row.folder;
    auto chosen = std::make_shared<QString>();
    auto adopted = std::make_shared<bool>(false);
    auto missing = std::make_shared<bool>(false);
    m_pool.start([this, run, slot, post, base, libraryPath, taken, folder, chosen, adopted,
                  missing] {
        const QDir dir(folder);
        if (!dir.exists()) {
            *missing = true;
        } else {
            for (int n = 1;; ++n) {
                const QString candidate = n == 1 ? base : core::numberedName(base, n);
                if (taken.contains(candidate.toCaseFolded()))
                    continue;
                const QString path = dir.filePath(candidate);
                if (QFileInfo::exists(path)) {
                    if (hashFile(path, QCryptographicHash::Md5) == post.md5 ||
                        originalMatching(path, post.md5)) {
                        *chosen = candidate;
                        *adopted = true;
                        break;
                    }
                    continue;
                }
                *chosen = candidate;
                break;
            }
        }
        QMetaObject::invokeMethod(
            this, [this, run, slot, base, libraryPath, chosen, adopted, missing] {
                if (!live(run))
                    return;
                if (*missing) {
                    failRow(run, QStringLiteral("Folder is not available"));
                    return;
                }
                // Another post in flight took this name meanwhile: pick again.
                if (run->names.contains(chosen->toCaseFolded())) {
                    pickName(run, slot, base, libraryPath);
                    return;
                }
                run->names.insert(chosen->toCaseFolded());
                slot->name = *chosen;
                transfer(run, slot, *chosen, *adopted, libraryPath);
            });
    });
}

void SearchDownloadService::transfer(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                                     const QString &name, bool adopted,
                                     const QString &libraryPath)
{
    const DownloadPost post = run->posts.at(slot->index);
    const QString folder = run->row.folder;
    const QString target = QDir(folder).filePath(name);
    const QString part = target + kPartSuffix;
    const QStringList kinds = run->row.sidecarKinds();
    const bool embed = run->row.embed();

    core::DownloadedPost record;
    record.source = run->booru;
    record.id = QString::number(post.id);
    record.md5 = post.md5;
    record.rating = post.rating;
    record.score = post.score;
    record.width = post.width;
    record.height = post.height;
    record.file = name;
    static const QStringList order{QStringLiteral("artist"), QStringLiteral("character"),
                                   QStringLiteral("copyright"), QStringLiteral("meta"),
                                   QStringLiteral("general")};
    for (const QString &category : order) {
        QStringList tags;
        for (const QString &t : post.tags)
            if (run->categories.value(t, QStringLiteral("general")) == category)
                tags << t;
        if (!tags.isEmpty())
            record.tags.append({category, tags});
    }

    // Runs on the pool once the bytes are at `part` (or, adopted, already at `target`).
    auto finalize = [this, run, slot, record, target, part, folder, kinds, adopted,
                     embed]() mutable {
        auto outcome = std::make_shared<Outcome>();
        auto classify = [&](QFileDevice::FileError error, const QString &fallback) {
            if (!QDir(folder).exists()) {
                outcome->fail = Outcome::Fail::FolderMissing;
                outcome->message = QStringLiteral("Folder is not available");
            } else if (error == QFileDevice::ResourceError ||
                       QStorageInfo(folder).bytesAvailable() < 64 * 1024) {
                outcome->fail = Outcome::Fail::DiskFull;
                outcome->message = QStringLiteral("Disk full");
            } else if (!fallback.isEmpty()) {
                outcome->fail = Outcome::Fail::Unwritable;
                outcome->message = fallback;
            }
        };
        const QString source = adopted ? target : part;
        const QString md5 = hashFile(source, QCryptographicHash::Md5);
        if (!adopted && md5 != record.md5) {
            QFile::remove(part);
            classify(QFileDevice::NoError, QString());
            if (outcome->fail == Outcome::Fail::None) {
                outcome->fail = Outcome::Fail::Post;
                outcome->message = md5.isEmpty()
                                       ? QStringLiteral("The file could not be read")
                                       : QStringLiteral("The file did not match its checksum");
            }
        } else {
            // An adopted file may carry tags an earlier run embedded: hash the original.
            const auto original = adopted && md5 != record.md5
                                      ? originalMatching(source, record.md5)
                                      : std::nullopt;
            if (original) {
                record.embedded = true;
                record.sha256 = original->sha256;
                record.size = original->size;
            } else {
                record.sha256 = hashFile(source, QCryptographicHash::Sha256);
                record.size = QFileInfo(source).size();
            }
            record.mime = mimeOf(source);
            bool ok = true;
            if (!adopted && embed) { // JPEG, PNG, GIF and MP4; other files stay as they are
                QFileDevice::FileError error = QFileDevice::NoError;
                if (embedXmpInFile(part, core::xmpPacket(record), &error)) {
                    record.embedded = true;
                } else if (error != QFileDevice::NoError) {
                    ok = false;
                    classify(error, QStringLiteral("Folder can't be written to"));
                }
            }
            if (ok && !adopted) {
                QFile file(part);
                if (!file.rename(target)) {
                    ok = false;
                    classify(file.error(), QStringLiteral("Folder can't be written to"));
                }
            }
            for (const QString &kind : kinds) {
                if (!ok)
                    break;
                const QString name = record.file + u'.' + kind;
                record.sidecars << name;
                QSaveFile side(QDir(folder).filePath(name));
                if (!side.open(QIODevice::WriteOnly) ||
                    side.write(core::sidecarFor(kind, record)) < 0 || !side.commit()) {
                    ok = false;
                    classify(side.error(), QStringLiteral("Folder can't be written to"));
                }
            }
            if (ok)
                outcome->post = record;
        }
        QMetaObject::invokeMethod(this,
                                  [this, run, slot, outcome] { settlePost(run, slot, *outcome); });
    };

    if (adopted) {
        m_pool.start(finalize);
        return;
    }
    if (!libraryPath.isEmpty()) {
        m_pool.start([this, run, slot, libraryPath, part, folder, finalize]() mutable {
            QFile::remove(part);
            QFile in(libraryPath);
            if (in.copy(part)) {
                finalize();
                return;
            }
            auto outcome = std::make_shared<Outcome>();
            if (!QDir(folder).exists()) {
                outcome->fail = Outcome::Fail::FolderMissing;
                outcome->message = QStringLiteral("Folder is not available");
            } else if (in.error() == QFileDevice::ResourceError ||
                       QStorageInfo(folder).bytesAvailable() < 64 * 1024) {
                outcome->fail = Outcome::Fail::DiskFull;
                outcome->message = QStringLiteral("Disk full");
            } else {
                outcome->fail = Outcome::Fail::Unwritable;
                outcome->message = QStringLiteral("Folder can't be written to");
            }
            QMetaObject::invokeMethod(this,
                                  [this, run, slot, outcome] { settlePost(run, slot, *outcome); });
        });
        return;
    }
    SafeFetcher *fetcher = backend().fetcher();
    if (!fetcher) {
        postFailed(run, slot, run->booruName + QStringLiteral(" is not reachable"), m_retryMs,
                   true);
        return;
    }
    auto abort = run->abort;
    fetcher->download(
        post.fileUrl, FetchKind::Media, part, this, {},
        [this, run, slot, part, folder, finalize](const FetchResult &r) mutable {
            if (!current(run))
                return;
            if (r.ok()) {
                m_pool.start(finalize);
                return;
            }
            if (r.errorCode == QLatin1String("RATE_LIMITED")) {
                postFailed(run, slot, r.error, qMax<qint64>(r.retryAfterMs, m_retryMs), false);
                return;
            }
            // A transfer that failed because of the folder (gone, full, read-only) stops the
            // download; anything else is the post's failure.
            auto folderError = std::make_shared<QString>();
            const bool io = r.errorCode == QLatin1String("IO");
            const QString error =
                r.error.isEmpty() ? QStringLiteral("HTTP %1").arg(r.status) : r.error;
            m_pool.start([this, run, slot, part, folder, folderError, io, error] {
                QFile::remove(part);
                if (!QDir(folder).exists())
                    *folderError = QStringLiteral("Folder is not available");
                else if (io && QStorageInfo(folder).bytesAvailable() < 64 * 1024)
                    *folderError = QStringLiteral("Disk full");
                else if (io && !QFileInfo(folder).isWritable())
                    *folderError = QStringLiteral("Folder can't be written to");
                QMetaObject::invokeMethod(this, [this, run, slot, folderError, error] {
                    if (!current(run))
                        return;
                    if (!folderError->isEmpty())
                        failRow(run, *folderError);
                    else
                        postFailed(run, slot, error, -1, true);
                });
            });
        },
        [abort] { return abort->load(); });
}

void SearchDownloadService::settlePost(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                                       const Outcome &outcome)
{
    if (!current(run))
        return;
    switch (outcome.fail) {
    case Outcome::Fail::None: {
        slot->name.clear();
        const QString id = run->row.id;
        const core::DownloadedPost post = outcome.post;
        auto stored = std::make_shared<bool>(false);
        backend().db().run([id, post, stored](
                               QSqlDatabase &db) { *stored = recordWritten(db, id, post, nowMs()); },
                           this,
                           [this, run, slot, stored] {
                               if (!current(run))
                                   return;
                               if (!*stored) { // the file is adopted when the row runs again
                                   failRow(run, libraryUnwritable());
                                   return;
                               }
                               ++run->counted;
                               changed();
                               release(run, slot);
                           });
        return;
    }
    case Outcome::Fail::Post:
        postFailed(run, slot, outcome.message, -1, true);
        return;
    default:
        failRow(run, outcome.message);
        return;
    }
}

void SearchDownloadService::postFailed(std::shared_ptr<Run> run, std::shared_ptr<Slot> slot,
                                       const QString &error, qint64 waitMs, bool chargeAttempt)
{
    if (!live(run))
        return;
    if (!slot->name.isEmpty()) {
        run->names.remove(slot->name.toCaseFolded());
        slot->name.clear();
    }
    if (m_pending != Pending::None) {
        release(run, slot);
        return;
    }
    // A booru removed or switched off meanwhile: the download ends now, not after every post's
    // attempts.
    auto *source = backend().service<SourceService>();
    if (const QString reason = source ? source->unusableReason(run->booru) : QString();
        !reason.isEmpty()) {
        failRow(run, reason);
        return;
    }
    if (chargeAttempt)
        ++slot->attempts;
    if (!chargeAttempt || slot->attempts < kMaxAttempts) {
        const qint64 wait =
            waitMs >= 0 ? waitMs : qint64(m_retryMs) * (slot->attempts <= 1 ? 1 : 2);
        waitThen(wait, [this, run, slot] { startPost(run, slot); });
        return;
    }
    const DownloadPost post = run->posts.at(slot->index);
    const QString id = run->row.id;
    const QJsonObject info{{"rating", post.rating}, {"md5", post.md5}};
    auto stored = std::make_shared<bool>(false);
    backend().db().run(
        [id, post, info, error, stored](QSqlDatabase &db) {
            *stored = recordSkipped(db, id, post.id, info, error, nowMs());
        },
        this,
        [this, run, slot, stored] {
            if (!current(run))
                return;
            if (!*stored) {
                failRow(run, libraryUnwritable());
                return;
            }
            ++run->counted;
            changed();
            release(run, slot);
        });
}

void SearchDownloadService::finishBatch(std::shared_ptr<Run> run)
{
    if (run->row.phase == QLatin1String("skipped")) {
        writeManifest(run->row, [this, run] { fetchBatch(run); });
        return;
    }
    // Each batch asks for posts below the last one; a search the booru does not page that way
    // would return the same batch forever.
    if (!run->last && run->row.cursor && (!run->lowest || *run->lowest >= *run->row.cursor)) {
        failRow(run, run->booruName + QStringLiteral(" did not page this search"));
        return;
    }
    // The manifest goes first: once the row reads done, its folder is complete.
    writeManifest(run->row, [this, run] {
        if (!current(run))
            return;
        const QString id = run->row.id;
        const qint64 cursor = run->lowest.value_or(run->row.cursor.value_or(0));
        // Gelbooru counts what matches the whole query, id bound included: only the first batch
        // (no bound yet) counts the search.
        const std::optional<qint64> total = run->row.cursor ? std::nullopt : run->total;
        const bool last = run->last;
        auto committed = std::make_shared<bool>(false);
        auto retrying = std::make_shared<int>(0);
        auto unstored = std::make_shared<bool>(false);
        backend().db().run(
            [id, cursor, total, last, committed, retrying, unstored](QSqlDatabase &db) {
                library::Transaction tx(db);
                // The walk is over: the posts it skipped get one more pass before the row is done.
                if (last)
                    *retrying = beginRetryPass(db, id, nowMs());
                *committed =
                    *retrying >= 0 &&
                    commitBatch(db, id, cursor, total, last && *retrying == 0, nowMs()) &&
                    tx.commit();
                *unstored = !*committed && isRunning(db, id);
            },
            this,
            [this, run, cursor, last, committed, retrying, unstored] {
                if (!current(run))
                    return;
                if (*unstored) {
                    failRow(run, libraryUnwritable());
                    return;
                }
                if (!*committed) {
                    // The row left `running` (paused or removed meanwhile): this run is over.
                    endRun(run);
                    return;
                }
                run->row.cursor = cursor;
                if (*retrying > 0) {
                    run->row.phase = QStringLiteral("skipped");
                    changed();
                    // A short breather first: what failed three times in a row may have been a
                    // passing outage.
                    waitThen(qint64(m_retryMs) * 5, [this, run] { fetchBatch(run); });
                    return;
                }
                if (last)
                    run->finished = true;
                if (run->finished)
                    endRun(run);
                else
                    fetchBatch(run);
            });
    });
}

void SearchDownloadService::writeManifest(const DownloadRow &row, std::function<void()> then)
{
    auto manifest = std::make_shared<core::DownloadManifest>();
    backend().db().read(
        [row, manifest](QSqlDatabase &db) { *manifest = manifestFor(db, row); }, this,
        [this, row, manifest, then] {
            const QString folder = row.folder;
            m_pool.start([this, folder, manifest, then] {
                const QString path =
                    QDir(folder).filePath(QLatin1String(core::kDownloadManifestFile));
                core::DownloadManifest merged = *manifest;
                QFile old(path);
                if (old.open(QIODevice::ReadOnly))
                    if (const auto previous = core::parseDownloadManifest(old.readAll()))
                        merged = core::mergeManifests(*previous, *manifest);
                old.close();
                if (QDir(folder).exists()) {
                    QSaveFile out(path);
                    if (out.open(QIODevice::WriteOnly))
                        if (out.write(core::downloadManifestJson(merged)) >= 0)
                            out.commit();
                }
                if (then)
                    QMetaObject::invokeMethod(this, then);
            });
        });
}

GelbooruClient *SearchDownloadService::clientOf(std::shared_ptr<Run> run)
{
    auto *source = backend().service<SourceService>();
    GelbooruClient *client = source ? source->clientFor(run->booru) : nullptr;
    if (!client) {
        // Switched off, removed or without its key: the download ends here, never on another
        // booru.
        const QString reason = source ? source->unusableReason(run->booru) : QString();
        failRow(run, reason.isEmpty() ? run->booruName + QStringLiteral(" is not reachable")
                                      : reason);
        return nullptr;
    }
    run->profile = client->profile();
    return client;
}

void SearchDownloadService::apiFailed(std::shared_ptr<Run> run, const UpstreamResult &u,
                                      std::function<void()> again)
{
    auto *source = backend().service<SourceService>();
    if (const QString reason = source ? source->unusableReason(run->booru) : QString();
        !reason.isEmpty()) {
        failRow(run, reason);
        return;
    }
    if (u.reason == UpstreamResult::Reason::Auth ||
        u.reason == UpstreamResult::Reason::Credentials) {
        failRow(run, run->booruName + QStringLiteral(" rejected the credentials"));
        return;
    }
    if (++run->apiAttempts > kMaxAttempts) {
        failRow(run, run->booruName + QStringLiteral(" is not reachable"));
        return;
    }
    const qint64 wait = qMax<qint64>(u.retryAfterMs, qint64(m_retryMs) << (run->apiAttempts - 1));
    waitThen(wait, std::move(again));
}

void SearchDownloadService::failRow(std::shared_ptr<Run> run, const QString &message)
{
    if (!live(run))
        return;
    // The other posts in flight stop; their parts are removed when the row runs again.
    run->stopping = true;
    run->abort->store(true);
    writeManifest(run->row, [this, run, message] {
        if (!current(run))
            return;
        const QString id = run->row.id;
        auto unstored = std::make_shared<bool>(false);
        backend().db().run(
            [id, message, unstored](QSqlDatabase &db) {
                *unstored = !setState(db, id, QStringLiteral("running|queued"),
                                      QStringLiteral("failed"), message, nowMs()) &&
                            isRunning(db, id);
            },
            this,
            [this, run, id, message, unstored] {
                if (!current(run))
                    return;
                if (*unstored)
                    storeLater(id, {QStringLiteral("failed"), message});
                run->finished = true;
                endRun(run);
            });
    });
}

void SearchDownloadService::waitThen(qint64 ms, std::function<void()> then)
{
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, timer, then = std::move(then)] {
        m_waits.removeOne(timer);
        timer->deleteLater();
        then();
    });
    m_waits.append(timer);
    timer->start(std::chrono::milliseconds(m_pending == Pending::None ? ms : 0));
}

void SearchDownloadService::endWaits()
{
    for (QTimer *timer : std::as_const(m_waits))
        timer->start(0);
}

void SearchDownloadService::stopRun(std::shared_ptr<Run> run)
{
    const bool cancel = m_pending == Pending::Cancel;
    run->stopping = true;
    // Paused or cancelled with no post in flight: the manifest lists what is finished; a
    // cancelled row goes away.
    writeManifest(run->row, [this, run, cancel] {
        if (!current(run))
            return;
        if (cancel) {
            run->finished = true;
            endRun(run);
            return;
        }
        // The pause has stored that already, unless the library refused it.
        const QString id = run->row.id;
        auto unstored = std::make_shared<bool>(false);
        backend().db().run(
            [id, unstored](QSqlDatabase &db) {
                *unstored = !setState(db, id, QStringLiteral("running"), QStringLiteral("paused"),
                                      {}, nowMs()) &&
                            isRunning(db, id);
            },
            this,
            [this, run, id, unstored] {
                if (!current(run))
                    return;
                if (*unstored)
                    storeLater(id, {QStringLiteral("paused"), {}});
                endRun(run);
            });
    });
}

void SearchDownloadService::endRun(std::shared_ptr<Run> run)
{
    if (!current(run))
        return;
    // A cancel removes the row however the run ended: stopped by it, or done or failed when it
    // came too late to stop the last batch.
    const bool cancelled = m_pending == Pending::Cancel;
    m_run.reset();
    m_pending = Pending::None;
    m_busy = false;
    qDeleteAll(std::exchange(m_waits, {})); // a failed download's other posts may still wait
    const QList<Reply> replies = std::exchange(m_cancelReplies, {});
    if (cancelled) {
        m_removing.insert(run->row.id);
        removeRow(run->row.id, replies);
    }
    changed();
    pump();
}

void SearchDownloadService::removeRow(const QString &id, const QList<Reply> &replies)
{
    auto removed = std::make_shared<bool>(false);
    backend().db().run([id, removed](QSqlDatabase &db) { *removed = deleteDownload(db, id); }, this,
                       [this, id, removed, replies] {
                           if (*removed)
                               m_removing.remove(id);
                           else // nothing runs it any more; the row goes when that can be stored
                               storeLater(id, {.state = {}, .error = {}, .removed = true});
                           changed();
                           for (const Reply &reply : replies)
                               reply(Result::success(QJsonObject{{"removed", true}}));
                       });
}

void SearchDownloadService::storeLater(const QString &id, const Ending &ending)
{
    m_endings.insert(id, ending);
    startStoreTimer();
}

void SearchDownloadService::startStoreTimer()
{
    if (!m_storeTimer->isActive())
        m_storeTimer->start(m_retryMs * 5);
}

void SearchDownloadService::storeEndings()
{
    if (m_stopped)
        return;
    // During a claim nothing tells whether it takes one of these rows.
    if (backend().inMaintenance() || (m_busy && !m_run)) {
        startStoreTimer();
        return;
    }
    if (m_endings.isEmpty()) {
        pump();
        return;
    }
    const QHash<QString, Ending> endings = m_endings;
    auto stored = std::make_shared<QStringList>();
    backend().db().run(
        [endings, stored](QSqlDatabase &db) {
            for (auto it = endings.cbegin(); it != endings.cend(); ++it) {
                const bool ok = it->removed
                                    ? deleteDownload(db, it.key())
                                    : setState(db, it.key(), QStringLiteral("running"), it->state,
                                               it->error, nowMs()) ||
                                          !isRunning(db, it.key()); // paused or removed since
                if (ok)
                    stored->append(it.key());
            }
        },
        this,
        [this, stored] {
            for (const QString &id : std::as_const(*stored)) {
                m_endings.remove(id);
                m_removing.remove(id);
            }
            if (!m_endings.isEmpty())
                startStoreTimer();
            if (!stored->isEmpty())
                changed();
            pump();
        });
}

} // namespace panbooru::backend
