#include "collectionimportservice.h"

#include "backend/library/albumservice.h"
#include "backend/library/removal.h"
#include "backend/library/search.h"
#include "backend/library/sqlutil.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "jobservice.h"
#include "core/booruquery.h"
#include "core/posteddate.h"
#include "core/postkey.h"
#include "core/safemode.h"

#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTimer>
#include <cmath>
#include <utility>

namespace panbooru::backend
{

using namespace jobs;

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

library::PostMetadata metadataFromPost(const gelbooru::Post &post,
                                       const QString &booru = core::kGelbooru)
{
    library::PostMetadata m;
    m.source = booru;
    m.remoteId = post.id;
    m.md5 = post.md5;
    for (const QJsonValue &t : post.json.value(QStringLiteral("tags")).toArray())
        if (t.isString())
            m.tags.append(t.toString());
    m.width = post.json.value(QStringLiteral("width")).toDouble();
    m.height = post.json.value(QStringLiteral("height")).toDouble();
    m.fileUrl = post.fileUrl.toString(QUrl::FullyEncoded);
    if (!post.previewUrl.isEmpty() && post.previewUrl != post.fileUrl)
        m.previewUrl = post.previewUrl.toString(QUrl::FullyEncoded);
    m.rating = post.json.value(QStringLiteral("rating")).toString();
    if (post.json.value(QStringLiteral("score")).isDouble())
        m.score = post.json.value(QStringLiteral("score")).toDouble();
    if (post.json.value(QStringLiteral("fileSize")).isDouble())
        m.fileSize = post.json.value(QStringLiteral("fileSize")).toDouble();
    if (post.json.value(QStringLiteral("postedAt")).isDouble())
        m.postedAt = post.json.value(QStringLiteral("postedAt")).toDouble();
    return m;
}

/// Posts that can be saved: an id and a file URL (the legacy `gelbooruPosts` filter).
QList<gelbooru::Post> usablePosts(const QList<gelbooru::Post> &posts)
{
    QList<gelbooru::Post> out;
    for (const gelbooru::Post &p : posts)
        if (!p.id.isEmpty() && !p.fileUrl.isEmpty())
            out.append(p);
    return out;
}

QList<gelbooru::Post> usablePosts(const QJsonValue &json)
{
    return usablePosts(gelbooru::normalizePosts(json));
}

std::optional<qint64> unixMs(double value)
{
    const double ms = std::abs(value) >= 1'000'000'000'000.0 ? value : value * 1000.0;
    if (!std::isfinite(ms))
        return std::nullopt;
    return qint64(ms);
}

std::optional<qint64> favoriteAddedMs(const QJsonValue &value)
{
    if (value.isDouble())
        return unixMs(value.toDouble());
    if (!value.isString())
        return std::nullopt;
    const QString text = value.toString().trimmed();
    if (text.isEmpty())
        return std::nullopt;
    static const QRegularExpression number(QStringLiteral("^-?\\d+(\\.\\d+)?$"));
    if (number.match(text).hasMatch())
        return unixMs(text.toDouble());
    if (const auto at = gelbooru::postedAtMs(text))
        return at;
    return std::nullopt;
}

/// `{favorite: [{favorite: "<post id>", added: ...}], "@attributes": {count}}`; nullopt when the
/// document is not a favorites listing.
std::optional<QList<ListEntry>> favoriteEntries(const QJsonValue &json)
{
    if (!json.isObject())
        return std::nullopt;
    const QJsonObject root = json.toObject();
    if (!root.contains(QStringLiteral("favorite")) && !root.contains(QStringLiteral("@attributes")))
        return std::nullopt;
    QList<QJsonObject> records;
    const QJsonValue favorite = root.value(QStringLiteral("favorite"));
    if (favorite.isArray()) {
        for (const QJsonValue &v : favorite.toArray())
            if (v.isObject())
                records.append(v.toObject());
    } else if (favorite.isObject()) {
        records.append(favorite.toObject());
    }
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    QList<ListEntry> out;
    for (const QJsonObject &r : records) {
        const QJsonValue idValue = r.value(QStringLiteral("favorite"));
        const QString id = idValue.isDouble() ? QString::number(qint64(idValue.toDouble()))
                                              : idValue.toString().trimmed();
        if (!digits.match(id).hasMatch())
            continue;
        ListEntry e;
        e.postId = id;
        e.addedAt = favoriteAddedMs(r.value(QStringLiteral("added")));
        out.append(e);
    }
    return out;
}

std::optional<qint64> reportedCount(const QJsonValue &json)
{
    return gelbooru::totalCount(json);
}
} // namespace

struct CollectionImportService::DetailContext {
    ImportRow row;
    QList<ListEntry> batch;
    int index = 0;
};

CollectionImportService::CollectionImportService(Backend &backend) : Service(backend)
{
    connect(&backend, &Backend::maintenanceChanged, this, [this](bool on) {
        if (on || m_stopped)
            return;
        if (const auto work = std::exchange(m_deferred, {}))
            work();
        kick();
    });
}

CollectionImportService::~CollectionImportService() = default;

void CollectionImportService::start()
{
    // JobService::list embeds the import list.
    if (auto *jobs = backend().service<JobService>()) {
        jobs->setImportsProvider([this](QObject *context, std::function<void(QJsonArray)> done) {
            auto out = std::make_shared<QJsonArray>();
            const bool safe = backend().safeMode();
            backend().db().read([out, safe](QSqlDatabase &db) { *out = listImports(db, safe); }, context,
                               [out, done = std::move(done)] { done(*out); });
        });
    }
    // Rows a crash left leased are ours to take again: nothing else holds them.
    backend().db().runBlocking([](QSqlDatabase &db) {
        restartChangedWalks(db);
        recoverLeased(db);
        dropSuperseded(db);
    });
    kick();
}

void CollectionImportService::stop()
{
    m_stopped = true;
    m_interrupted = true;
}

void CollectionImportService::kick()
{
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
}

void CollectionImportService::pump()
{
    if (m_stopped || m_busy || backend().inMaintenance())
        return;
    m_busy = true;
    auto row = std::make_shared<std::optional<ImportRow>>();
    auto left = std::make_shared<bool>(false);
    auto failed = std::make_shared<bool>(false);
    const auto claim = [row, left, failed](QSqlDatabase &db) {
        *row = claimNext(db, nowMs(), *failed);
        *left = !*row && hasQueued(db);
    };
    backend().db().run(claim, this, [this, row, left, failed] {
        if (m_stopped) {
            m_busy = false;
            return;
        }
        if (!*row) {
            m_busy = false;
            if (*left) // the claim could not be stored (a full disk)
                QTimer::singleShot(m_retryMs, this, &CollectionImportService::pump);
            if (*failed)
                emit backend().changed(QStringLiteral("imports"));
            emit idle();
            return;
        }
        m_current = (*row)->id;
        m_interrupted = false;
        emit backend().changed(QStringLiteral("imports"));
        runPage(**row, [this] { finishPass(); });
    });
}

void CollectionImportService::finishPass()
{
    m_current.clear();
    m_busy = false;
    emit backend().changed(QStringLiteral("imports"));
    pump();
}

void CollectionImportService::write(std::function<void(QSqlDatabase &)> work, Done done)
{
    if (backend().inMaintenance()) // a page may delete originals, which a backup is copying
        m_deferred = [this, work, done] { write(work, done); };
    else
        backend().db().run(std::move(work), this, std::move(done));
}

void CollectionImportService::interruptIfCurrent(const QString &id)
{
    if (!m_current.isEmpty() && (id.isEmpty() || id == m_current))
        m_interrupted = true;
}

QString CollectionImportService::errorFor(const UpstreamResult &u, const QString &booru) const
{
    auto *source = backend().service<SourceService>();
    if (const QString reason = source ? source->unusableReason(booru) : QString();
        !reason.isEmpty())
        return reason;
    switch (u.reason) {
    case UpstreamResult::Reason::Auth:
    case UpstreamResult::Reason::Credentials: {
        const GelbooruClient *client = source ? source->clientFor(booru) : nullptr;
        if (booru == core::kGelbooru || !client)
            return QStringLiteral("source auth required"); // core::importFailure names Gelbooru
        return client->profile().name +
               (client->hasStoredCredentials()
                    ? QStringLiteral(" rejected the request. Check the API key.")
                    : QStringLiteral(" rejected the request"));
    }
    case UpstreamResult::Reason::Invalid:
        return QStringLiteral("source response was unreadable");
    default:
        return QStringLiteral("source unavailable");
    }
}

void CollectionImportService::fail(const ImportRow &row, const QString &error, Done done)
{
    auto stored = std::make_shared<bool>(false);
    write([id = row.id, error, stored](
              QSqlDatabase &db) { *stored = markFailed(db, id, error, nowMs()); },
          [this, row, error, stored, done = std::move(done)] {
              if (!*stored) {
                  QTimer::singleShot(m_retryMs, this, [this, row, error, done] {
                      if (!m_stopped) // else it is taken again at the next start
                          fail(row, error, done);
                  });
                  return;
              }
              emit backend().changed(QStringLiteral("imports"));
              done();
          });
}

void CollectionImportService::noteChanged(const ImportRow &row, const PageEffects &effects)
{
    if (effects.added <= 0)
        return;
    const bool album = row.destinationKind == QLatin1String("album");
    emit backend().changed(album ? QStringLiteral("albums") : QStringLiteral("favorites"));
    emit backend().changed(QStringLiteral("items"));
    if (row.operation == QLatin1String("add")) {
        emit backend().changed(QStringLiteral("jobs"));
        if (album)
            if (auto *albums = backend().service<AlbumService>())
                albums->refreshAutomaticCover(row.destinationAlbumId);
    }
}

void CollectionImportService::applyPage(
    const ImportRow &row,
    std::function<void(QSqlDatabase &, PageEffects &, PageCommit &)> work, Done done)
{
    auto effects = std::make_shared<PageEffects>();
    auto unstored = std::make_shared<QString>(); // a failure that could not be stored
    write(
        [row, work = std::move(work), effects, unstored,
         root = backend().paths().root](QSqlDatabase &db) {
            library::Transaction tx(db);
            if (!canApply(db, row))
                return; // paused-then-resumed, cancelled or retried meanwhile: the page is redone
            if (albumMissing(db, row)) {
                // Deleted while the page was on its way: the page is redone after Undo and Retry.
                if (!markFailed(db, row.id, kAlbumMissing, nowMs()) || !tx.commit())
                    *unstored = kAlbumMissing;
                return;
            }
            PageCommit commit;
            work(db, *effects, commit);
            commit.added = effects->added;
            commitPage(db, row, commit, nowMs());
            if (commit.done)
                dropEntries(db);
            if (!tx.commit()) { // e.g. the disk is full: nothing changed, so no file goes either
                *effects = {};
                const QString error = QStringLiteral("library could not be written");
                if (!markFailed(db, row.id, error, nowMs()))
                    *unstored = error;
                return;
            }
            library::releaseFiles(root, effects->releasedPaths);
        },
        [this, row, effects, unstored, done = std::move(done)] {
            if (!unstored->isEmpty()) {
                fail(row, *unstored, done);
                return;
            }
            noteChanged(row, *effects);
            done();
        });
}

void CollectionImportService::runPage(const ImportRow &row, Done done)
{
    if (row.gelbooruFavorites())
        runFavoritePage(row, std::move(done));
    else if (row.remoteSource())
        runRemotePage(row, std::move(done));
    else
        runLocalPage(row, std::move(done));
}

void CollectionImportService::runRemotePage(const ImportRow &row, Done done)
{
    const auto applied = storedApplied(row);
    if (!applied) {
        fail(row, QStringLiteral("import could not be read"), std::move(done));
        return;
    }
    if (row.generalOnly() && core::safeRatings(applied->rating).isEmpty()) {
        // The rating filter leaves General out: the safe workspace showed no post.
        applyPage(
            row, [](QSqlDatabase &, PageEffects &, PageCommit &c) { c.done = true; },
            std::move(done));
        return;
    }
    auto *source = backend().service<SourceService>();
    GelbooruClient *booru = source ? source->clientFor(row.booru) : nullptr;
    if (!booru) {
        // Switched off, removed or without its key: the import ends here, never on another booru.
        const QString reason = source ? source->unusableReason(row.booru) : QString();
        fail(row, reason.isEmpty() ? QStringLiteral("source unavailable") : reason,
             std::move(done));
        return;
    }
    const core::BooruProfile profile = booru->profile();
    const bool other = row.booru != core::kGelbooru;
    boorusearch::BooruSearch plan;
    if (other) {
        plan = booruUpstream(row, *applied, profile);
        if (plan.kind != boorusearch::BooruSearch::Kind::Search) {
            fail(row, profile.name + QStringLiteral(" can't run this search"), std::move(done));
            return;
        }
    } else {
        plan.tags = upstreamTags(row, *applied);
    }
    booru->request({{"s", "post"},
                    {"q", "index"},
                    {"tags", plan.tags},
                    {"limit", QString::number(kImportPageLimit)},
                    {"pid", QString::number(row.pageCursor)}},
                   this, [this, row, done, profile, plan, other](UpstreamResult u) {
                          if (!u.ok) {
                              fail(row, errorFor(u, row.booru), done);
                              return;
                          }
                          const QSet<QString> excluded = excludedSet(row);
                          // Another booru's index can lag: what the search did not ask for is
                          // dropped, but the page still counts for the end of the walk.
                          const QList<gelbooru::Post> page =
                              gelbooru::normalizePosts(u.json, profile);
                          const QList<gelbooru::Post> posts =
                              other ? usablePosts(boorusearch::requestedPosts(plan, page))
                                    : usablePosts(page);
                          QList<library::PostMetadata> metas;
                          for (const gelbooru::Post &p : posts) {
                              if (excluded.contains(p.id))
                                  continue;
                              const library::PostMetadata meta = metadataFromPost(p, row.booru);
                              if (!row.generalOnly() || core::isSafeRating(meta.rating))
                                  metas.append(meta);
                          }
                          std::optional<qint64> total = reportedCount(u.json);
                          // A 0 after the first page only says that the list ended.
                          if (!total || (*total == 0 && row.pageCursor > 0))
                              total = row.total;
                          const qint64 seen = qint64(row.pageCursor + 1) * kImportPageLimit;
                          const qsizetype read = other ? page.size() : posts.size();
                          const bool last = read < kImportPageLimit || (total && seen >= *total);
                          applyPage(
                              row,
                              [row, metas, total, last](QSqlDatabase &db, PageEffects &fx, PageCommit &c) {
                                  for (const library::PostMetadata &m : metas)
                                      applyPost(db, row, m, {}, nowMs(), std::nullopt, &fx);
                                  c.examined = row.examinedCount;
                                  c.total = total;
                                  c.done = last;
                              },
                              done);
                      });
}

void CollectionImportService::runLocalPage(const ImportRow &row, Done done)
{
    const auto applied = storedApplied(row);
    if (!applied) {
        fail(row, QStringLiteral("import could not be read"), std::move(done));
        return;
    }
    const collection::AppliedSearch search = *applied;
    applyPage(
        row,
        [row, search](QSqlDatabase &db, PageEffects &fx, PageCommit &c) {
            if (row.phase != QLatin1String("save")) {
                // First pass: freeze the matching posts in their final order, so removing them (or
                // adding to the list being read) cannot shift the pages that follow.
                library::SearchSpec spec;
                spec.scope = row.sourceKind == QLatin1String("album") ? library::SearchSpec::Scope::Album
                                                                      : library::SearchSpec::Scope::Favorites;
                spec.albumId = row.sourceAlbumId;
                spec.query = search.query;
                for (const QString &r : search.rating)
                    spec.ratings.append(r.toLower());
                spec.media = search.media;
                spec.sort = row.sort;
                spec.seed = row.randomSeed;
                spec.safeOnly = row.generalOnly();
                const QSet<QString> excluded = excludedSet(row);
                spec.excludeIds = QStringList(excluded.cbegin(), excluded.cend());
                const library::SearchResult found = library::searchItems(db, spec);
                QList<ListEntry> entries;
                for (const library::SavedRow &r : found.rows) {
                    ListEntry e;
                    e.postId = r.id;
                    entries.append(e);
                }
                putEntries(db, row.id, 0, entries);
                c.total = qint64(entries.size());
                c.phase = QStringLiteral("save");
                c.bump = false;
                c.done = entries.isEmpty();
                return;
            }
            const QList<ListEntry> batch = unsavedEntries(db, row.id, kImportPageLimit, false);
            for (const ListEntry &e : batch) {
                library::PostMetadata meta;
                const bool add = row.operation == QLatin1String("add");
                if (!add || library::metadataFromItem(db, e.postId, &meta))
                    applyPost(db, row, meta, e.postId, nowMs(), std::nullopt, &fx);
                markEntrySaved(db, row.id, e.position);
            }
            const int total = entryCount(db, row.id);
            const int remaining = entryCount(db, row.id, QStringLiteral("and saved = 0"));
            c.examined = total - remaining;
            c.total = total;
            c.done = remaining == 0;
        },
        std::move(done));
}

void CollectionImportService::document(const Params &params, int attempt, int delay, DocumentDone done)
{
    auto *source = backend().service<SourceService>();
    if (!source) {
        done(false, {}, QStringLiteral("source unavailable"));
        return;
    }
    if (const QString reason = source->unusableReason(core::kGelbooru); !reason.isEmpty()) {
        done(false, {}, reason);
        return;
    }
    source->client().request(params, this, [this, params, attempt, delay, done](UpstreamResult u) {
        if (u.ok) {
            done(true, u.json, {});
            return;
        }
        // Switched off meanwhile: asking again gets the same answer.
        auto *source = backend().service<SourceService>();
        const bool off = source && !source->unusableReason(core::kGelbooru).isEmpty();
        const QString error = errorFor(u, core::kGelbooru);
        if (off || u.reason == UpstreamResult::Reason::Auth ||
            u.reason == UpstreamResult::Reason::Credentials || attempt >= 3 || m_interrupted) {
            done(false, {}, error);
            return;
        }
        QTimer::singleShot(delay, this, [this, params, attempt, delay, done] {
            document(params, attempt + 1, delay * 2, done);
        });
    });
}

void CollectionImportService::runFavoritePage(const ImportRow &row, Done done)
{
    static const QRegularExpression digits(QStringLiteral("^\\d{1,20}$"));
    if (!digits.match(row.query).hasMatch()) {
        fail(row, QStringLiteral("import could not be read"), std::move(done));
        return;
    }
    if (row.phase == QLatin1String("save"))
        saveFavoriteBatch(row, std::move(done));
    else if (row.phase == QLatin1String("info"))
        fetchFavoriteDetails(row, std::move(done));
    else
        listFavoritePage(row, row.query, std::move(done));
}

/// Stage 1: list every favorite's post id and date, one page of the listing per pass.
void CollectionImportService::listFavoritePage(const ImportRow &row, const QString &userId, Done done)
{
    document({{"s", "favorite"},
              {"q", "index"},
              {"id", userId},
              {"limit", QString::number(kImportPageLimit)},
              {"pid", QString::number(row.pageCursor)}},
             0, m_retryMs, [this, row, done](bool ok, const QJsonValue &json, const QString &error) {
                 if (!ok) {
                     fail(row, error, done);
                     return;
                 }
                 const auto entries = favoriteEntries(json);
                 if (!entries) {
                     fail(row, QStringLiteral("source response was unreadable"), done);
                     return;
                 }
                 const std::optional<qint64> reported = reportedCount(json).has_value()
                                                            ? reportedCount(json)
                                                            : row.total;
                 const QList<ListEntry> list = *entries;
                 applyPage(
                     row,
                     [row, list, reported](QSqlDatabase &db, PageEffects &, PageCommit &c) {
                         putEntries(db, row.id, row.pageCursor * kImportPageLimit, list);
                         c.examined = 0;
                         if (!list.isEmpty()) {
                             c.total = reported;
                             return;
                         }
                         // The listing ended: from here the total is what was actually listed.
                         c.total = entryCount(db, row.id);
                         c.phase = QStringLiteral("info");
                     },
                     done);
             });
}

/// Stage 2: fetch every listed post's details, one batch per pass. Nothing is saved yet.
void CollectionImportService::fetchFavoriteDetails(const ImportRow &row, Done done)
{
    auto context = std::make_shared<DetailContext>();
    context->row = row;
    auto batch = std::make_shared<QList<ListEntry>>();
    backend().db().run([row, batch](QSqlDatabase &db) { *batch = pendingDetails(db, row.id, kImportPageLimit); },
                       this, [this, context, batch, done] {
                           context->batch = *batch;
                           detailStep(context, done);
                       });
}

void CollectionImportService::detailStep(std::shared_ptr<DetailContext> context, Done done)
{
    if (m_interrupted || context->index >= context->batch.size()) {
        finishDetails(context, std::move(done));
        return;
    }
    const ListEntry entry = context->batch.at(context->index);
    // Stay under Gelbooru's limit of about 10 requests each second.
    QTimer::singleShot(m_gapMs, this, [this, context, entry, done] {
        if (m_interrupted) {
            finishDetails(context, done);
            return;
        }
        document({{"s", "post"}, {"q", "index"}, {"id", entry.postId}}, 0, m_retryMs,
                 [this, context, entry, done](bool ok, const QJsonValue &json, const QString &error) {
                     if (!ok) {
                         // A cancelled row stays cancelled: markFailed only touches leased ones.
                         fail(context->row, error, done);
                         return;
                     }
                     const QList<gelbooru::Post> posts = usablePosts(json);
                     // An empty string marks a favorite whose post is gone, so it is not asked for again.
                     const QString text = posts.isEmpty() ? QString()
                                                          : library::snapshotJson(metadataFromPost(posts.first()));
                     const QString id = context->row.id;
                     const int position = entry.position;
                     write(
                         [id, position, text](QSqlDatabase &db) {
                             storeEntryMetadata(db, id, position, text);
                         },
                         [this, context, done] {
                             ++context->index;
                             detailStep(context, done);
                         });
                 });
    });
}

void CollectionImportService::finishDetails(std::shared_ptr<DetailContext> context, Done done)
{
    applyPage(
        context->row,
        [row = context->row](QSqlDatabase &db, PageEffects &, PageCommit &c) {
            const int remaining = entryCount(db, row.id, QStringLiteral("and metadata is null"));
            const int total = entryCount(db, row.id);
            c.examined = total - remaining;
            c.total = total;
            if (remaining == 0)
                c.phase = QStringLiteral("save");
        },
        std::move(done));
}

/// Stage 3: save the fetched posts as favorites, which is what queues their downloads.
void CollectionImportService::saveFavoriteBatch(const ImportRow &row, Done done)
{
    applyPage(
        row,
        [row](QSqlDatabase &db, PageEffects &fx, PageCommit &c) {
            const QList<ListEntry> batch = unsavedEntries(db, row.id, kImportPageLimit, true);
            for (const ListEntry &e : batch) {
                if (const auto meta = metadataFromJson(e.metadata))
                    applyPost(db, row, *meta, {}, nowMs(), e.addedAt, &fx);
                markEntrySaved(db, row.id, e.position);
            }
            const int total = entryCount(db, row.id);
            c.examined = total;
            c.total = total;
            c.done = unsavedEntries(db, row.id, 1, true).isEmpty();
        },
        std::move(done));
}

void CollectionImportService::runDb(Reply reply, std::function<Result(QSqlDatabase &)> work, bool kickAfter)
{
    auto out = std::make_shared<Result>();
    backend().db().run([out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, this,
                       [this, out, reply = std::move(reply), kickAfter] {
                           if (out->ok) {
                               emit backend().changed(QStringLiteral("imports"));
                               if (kickAfter)
                                   kick();
                           }
                           reply(*out);
                       });
}

namespace
{
Result importNotFound()
{
    return Result::notFound(QStringLiteral("Import was not found"));
}
} // namespace

// Safe mode (docs/SAFE-MODE-PLAN.md), read when a call arrives: imports whose source or
// destination album is hidden do not exist for it, and only General posts are added or
// removed (ImportRow::generalOnly); the Gelbooru favorites import takes everything.
std::optional<Result> CollectionImportService::refusal(const QJsonObject &draft) const
{
    const QString source = draft.value(QStringLiteral("source")).toString();
    if (source != QLatin1String("gelbooru") && source != QLatin1String("saved-search"))
        return std::nullopt;
    // It would run on one of its boorus only.
    if (draft.value(QStringLiteral("multi")).toBool())
        return Result::badRequest(QStringLiteral("A Multi-Booru search can't be added as a whole"));
    const std::optional<QString> booru =
        core::normalizedBooru(draft.value(QStringLiteral("booru")).toString());
    if (!booru)
        return Result::badRequest(QStringLiteral("Booru is invalid"));
    auto *search = backend().service<SourceService>();
    if (!search)
        return Result::internal(QStringLiteral("The source is not available"));
    if (const QString reason = search->unusableReason(*booru, backend().safeMode());
        !reason.isEmpty())
        return Result::badRequest(reason);
    if (*booru == core::kGelbooru)
        return std::nullopt;
    const GelbooruClient *client = search->clientFor(*booru);
    if (!client)
        return Result::badRequest(search->unusableReason(*booru));
    // The query, rating and media filters as each page sends them; blacklist terms the booru can't
    // write are only checked in the reply, and window and sort terms are plain.
    QStringList ratings;
    for (const QJsonValue &r : draft.value(QStringLiteral("rating")).toArray())
        ratings << r.toString();
    const bool generalOnly = backend().safeMode();
    QStringList media;
    for (const QJsonValue &m : draft.value(QStringLiteral("media")).toArray())
        media << m.toString();
    if (boorusearch::booruSearch(draft.value(QStringLiteral("query")).toString(), ratings, {},
                                 generalOnly, client->profile())
                .kind == boorusearch::BooruSearch::Kind::Unsupported ||
        !core::translateQuery(mediaTag(media), client->profile()))
        return Result::badRequest(client->profile().name +
                                  QStringLiteral(" can't run this search"));
    return std::nullopt;
}

void CollectionImportService::create(const QJsonObject &draft, Reply reply)
{
    if (refuseWrite(reply))
        return;
    // Its start, also when its dates are looked up first: a removal made meanwhile is the newer one.
    const qint64 startedAt = nowMs();
    if (auto refused = refusal(draft)) {
        reply(*refused);
        return;
    }
    const bool safe = backend().safeMode();
    // Gelbooru searches leave the blacklist out upstream; the list is fixed as the import is
    // queued (docs/features/tag-blacklist.md).
    // A view whose blacklist is switched off is taken as it shows (`blacklistOff`).
    const core::BlacklistList blacklist = draft.value(QStringLiteral("blacklistOff")).toBool()
                                              ? core::BlacklistList{}
                                              : backend().blacklist();
    const auto store = [this, draft, startedAt, safe, blacklist](std::optional<qint64> fromId,
                                                                 std::optional<qint64> toId,
                                                                 Reply reply) {
        runDb(std::move(reply),
              [draft, fromId, toId, startedAt, safe, blacklist](QSqlDatabase &db) {
                  const CreateResult r =
                      createImport(db, draft, fromId, toId, startedAt, safe, blacklist);
                  if (!r.ok)
                      return Result::error(r.code, r.message);
                  return Result::success(QJsonObject{{"import", r.view}});
              },
              true);
    };
    const QString source = draft.value(QStringLiteral("source")).toString();
    if (source != QLatin1String("gelbooru") && source != QLatin1String("saved-search")) {
        store(std::nullopt, std::nullopt, std::move(reply));
        return;
    }
    // `refusal` passed: a booru id.
    const QString booru = core::normalizedBooru(draft.value(QStringLiteral("booru")).toString())
                              .value_or(core::kGelbooru);
    // The posted dates become id bounds first (a walk over the upstream ids).
    QJsonObject dates{{"query", QString()}};
    for (const char *key : {"postedFrom", "postedTo"})
        if (draft.contains(QLatin1String(key)))
            dates.insert(QLatin1String(key), draft.value(QLatin1String(key)));
    const collection::AppliedParse parsed = collection::readAppliedSearch(dates);
    if (!parsed.ok) {
        reply(Result::badRequest(parsed.message));
        return;
    }
    if (parsed.applied.postedFrom.isEmpty() && parsed.applied.postedTo.isEmpty()) {
        store(std::nullopt, std::nullopt, std::move(reply));
        return;
    }
    SourceService *gelbooru = backend().service<SourceService>();
    if (!gelbooru) {
        reply(Result::internal(QStringLiteral("The source is not available")));
        return;
    }
    // The window belongs to the import's booru: its own ids.
    gelbooru->dateBoundsOn(
        booru, parsed.applied.postedFrom, parsed.applied.postedTo,
        core::validTimeZone(draft.value(QStringLiteral("timeZone")).toString()),
        [store, reply = std::move(reply)](const Result &bounds) mutable {
            if (!bounds.ok) {
                reply(bounds);
                return;
            }
            const QJsonObject o = bounds.data.toObject();
            std::optional<qint64> from;
            std::optional<qint64> to;
            if (o.contains(QStringLiteral("fromId")))
                from = o.value(QStringLiteral("fromId")).toInteger();
            if (o.contains(QStringLiteral("toId")))
                to = o.value(QStringLiteral("toId")).toInteger();
            store(from, to, std::move(reply));
        });
}

void CollectionImportService::importGelbooruFavorites(const QString &userId, Reply reply)
{
    if (refuseWrite(reply))
        return;
    auto *source = backend().service<SourceService>();
    if (const QString reason =
            source ? source->unusableReason(core::kGelbooru, backend().safeMode()) : QString();
        !reason.isEmpty()) {
        reply(Result::badRequest(reason));
        return;
    }
    if (!source || !source->client().hasStoredCredentials()) {
        reply(Result::badRequest(QStringLiteral("Gelbooru credentials are not saved")));
        return;
    }
    runDb(std::move(reply),
          [userId](QSqlDatabase &db) {
              const CreateResult r = createGelbooruFavoriteImport(db, userId, nowMs());
              if (!r.ok)
                  return Result::error(r.code, r.message);
              return Result::success(QJsonObject{{"import", r.view}});
          },
          true);
}

void CollectionImportService::removeGelbooruFavorites(Reply reply)
{
    if (refuseWrite(reply))
        return;
    interruptIfCurrent({}); // cheap and safe: the pass re-reads state before committing
    const bool safe = backend().safeMode();
    const QString root = backend().paths().root;
    runDb(std::move(reply), [root, safe](QSqlDatabase &db) {
        const RemovedFavorites r = removeImportedFavorites(db, nowMs(), safe);
        library::releaseFiles(root, r.releasedPaths);
        return Result::success(QJsonObject{{"removed", r.removed}, {"cancelled", r.cancelled}});
    });
    // Announced once the removal committed (the DB job above ran first).
    backend().db().run([](QSqlDatabase &) {}, this, [this] {
        emit backend().changed(QStringLiteral("favorites"));
        emit backend().changed(QStringLiteral("items"));
    });
}

void CollectionImportService::pauseAll(Reply reply)
{
    if (refuseWrite(reply))
        return;
    interruptIfCurrent({});
    const bool safe = backend().safeMode();
    runDb(std::move(reply), [safe](QSqlDatabase &db) {
        pauseAllImports(db, nowMs());
        return Result::success(QJsonObject{{"imports", listImports(db, safe)}});
    });
}

void CollectionImportService::resumeAll(Reply reply)
{
    if (refuseWrite(reply))
        return;
    const bool safe = backend().safeMode();
    runDb(std::move(reply),
          [safe](QSqlDatabase &db) {
              resumeAllImports(db, nowMs());
              return Result::success(QJsonObject{{"imports", listImports(db, safe)}});
          },
          true);
}

void CollectionImportService::get(const QString &id, Reply reply)
{
    auto out = std::make_shared<Result>();
    const bool safe = backend().safeMode();
    backend().db().run(
        [id, out, safe](QSqlDatabase &db) {
            const auto view = readImportView(db, id, safe);
            *out = view ? Result::success(QJsonObject{{"import", *view}}) : importNotFound();
        },
        this, [out, reply = std::move(reply)] { reply(*out); });
}

void CollectionImportService::act(const QString &id, Action action, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const bool safe = backend().safeMode();
    if (action == Action::Pause || action == Action::Cancel)
        interruptIfCurrent(id); // cheap: the pass re-reads state before committing
    runDb(std::move(reply),
          [id, action, safe](QSqlDatabase &db) {
              if (safe && !readImportView(db, id, true))
                  return importNotFound();
              const qint64 now = nowMs();
              bool changed = false;
              switch (action) {
              case Action::Pause: changed = pauseImport(db, id, now); break;
              case Action::Resume: changed = resumeImport(db, id, now); break;
              case Action::Cancel: changed = cancelImport(db, id, now); break;
              case Action::Retry: changed = retryImport(db, id, now); break;
              case Action::Dismiss: changed = dismissImport(db, id); break;
              }
              if (!changed)
                  return importNotFound();
              if (action == Action::Dismiss)
                  return Result::success(QJsonObject{{"removed", true}});
              return Result::success(QJsonObject{{"import", readImportView(db, id).value_or(QJsonObject())}});
          },
          action == Action::Resume || action == Action::Retry);
}

void CollectionImportService::pause(const QString &id, Reply reply)
{
    act(id, Action::Pause, std::move(reply));
}
void CollectionImportService::resume(const QString &id, Reply reply)
{
    act(id, Action::Resume, std::move(reply));
}
void CollectionImportService::cancel(const QString &id, Reply reply)
{
    act(id, Action::Cancel, std::move(reply));
}
void CollectionImportService::retry(const QString &id, Reply reply)
{
    act(id, Action::Retry, std::move(reply));
}
void CollectionImportService::dismiss(const QString &id, Reply reply)
{
    act(id, Action::Dismiss, std::move(reply));
}

} // namespace panbooru::backend
