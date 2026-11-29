#include "collectionimportservice.h"

#include "backend/library/albumservice.h"
#include "backend/library/removal.h"
#include "backend/library/search.h"
#include "backend/library/sqlutil.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "jobservice.h"
#include "core/posteddate.h"

#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTimer>
#include <cmath>

namespace panbooru::backend
{

using namespace jobs;

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

library::PostMetadata metadataFromPost(const gelbooru::Post &post)
{
    library::PostMetadata m;
    m.source = QStringLiteral("gelbooru");
    m.remoteId = post.id;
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
QList<gelbooru::Post> usablePosts(const QJsonValue &json)
{
    QList<gelbooru::Post> out;
    for (const gelbooru::Post &p : gelbooru::normalizePosts(json))
        if (!p.id.isEmpty() && !p.fileUrl.isEmpty())
            out.append(p);
    return out;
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
        if (!on)
            kick();
    });
}

CollectionImportService::~CollectionImportService() = default;

GelbooruClient *CollectionImportService::client() const
{
    auto *source = backend().service<SourceService>();
    return source ? &source->client() : nullptr;
}

void CollectionImportService::start()
{
    // GET /api/library/jobs embeds the import list.
    if (auto *jobs = backend().service<JobService>()) {
        jobs->setImportsProvider([this](QObject *context, std::function<void(QJsonArray)> done) {
            auto out = std::make_shared<QJsonArray>();
            const bool safe = backend().safeMode();
            backend().db().run([out, safe](QSqlDatabase &db) { *out = listImports(db, safe); }, context,
                               [out, done = std::move(done)] { done(*out); });
        });
    }
    // Rows a crash left leased are ours to take again: nothing else holds them.
    backend().db().runBlocking([](QSqlDatabase &db) {
        recoverLeased(db);
        dropEntries(db);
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
    backend().db().run([row](QSqlDatabase &db) { *row = claimNext(db, nowMs()); }, this, [this, row] {
        if (m_stopped) {
            m_busy = false;
            return;
        }
        if (!*row) {
            m_busy = false;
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

void CollectionImportService::interruptIfCurrent(const QString &id)
{
    if (!m_current.isEmpty() && (id.isEmpty() || id == m_current))
        m_interrupted = true;
}

QString CollectionImportService::errorFor(const UpstreamResult &u)
{
    switch (u.reason) {
    case UpstreamResult::Reason::Auth:
    case UpstreamResult::Reason::Credentials:
        return QStringLiteral("source auth required");
    case UpstreamResult::Reason::Invalid:
        return QStringLiteral("source response was unreadable");
    default:
        return QStringLiteral("source unavailable");
    }
}

void CollectionImportService::fail(const ImportRow &row, const QString &error, Done done)
{
    const QString id = row.id;
    backend().db().run([id, error](QSqlDatabase &db) { markFailed(db, id, error, nowMs()); }, this,
                       [this, done = std::move(done)] {
                           emit backend().changed(QStringLiteral("imports"));
                           done();
                       });
}

void CollectionImportService::noteChanged(const ImportRow &row, const PageEffects &effects)
{
    library::releaseFiles(backend().paths().root, effects.releasedPaths);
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
    backend().db().run(
        [row, work = std::move(work), effects](QSqlDatabase &db) {
            library::Transaction tx(db);
            if (!canApply(db, row))
                return; // paused-then-resumed, cancelled or retried meanwhile: the page is redone
            PageCommit commit;
            work(db, *effects, commit);
            commit.added = effects->added;
            commitPage(db, row, commit, nowMs());
            if (commit.done)
                dropEntries(db);
            tx.commit();
        },
        this, [this, row, effects, done = std::move(done)] {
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
    GelbooruClient *gelbooru = client();
    if (!applied || !gelbooru) {
        fail(row, applied ? QStringLiteral("source unavailable") : QStringLiteral("import could not be read"),
             std::move(done));
        return;
    }
    const QString tags = upstreamTags(row, *applied);
    gelbooru->request({{"s", "post"},
                       {"q", "index"},
                       {"tags", tags},
                       {"limit", QString::number(kImportPageLimit)},
                       {"pid", QString::number(row.pageCursor)}},
                      this, [this, row, done](UpstreamResult u) {
                          if (!u.ok) {
                              fail(row, errorFor(u), done);
                              return;
                          }
                          const QSet<QString> excluded = excludedSet(row);
                          const QList<gelbooru::Post> posts = usablePosts(u.json);
                          QList<library::PostMetadata> metas;
                          for (const gelbooru::Post &p : posts)
                              if (!excluded.contains(p.id))
                                  metas.append(metadataFromPost(p));
                          std::optional<qint64> total = reportedCount(u.json);
                          if (!total)
                              total = row.total;
                          const qint64 seen = qint64(row.pageCursor + 1) * kImportPageLimit;
                          const bool last = posts.size() < kImportPageLimit || (total && seen >= *total);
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
    GelbooruClient *gelbooru = client();
    if (!gelbooru) {
        done(false, {}, QStringLiteral("source unavailable"));
        return;
    }
    gelbooru->request(params, this, [this, params, attempt, delay, done](UpstreamResult u) {
        if (u.ok) {
            done(true, u.json, {});
            return;
        }
        const QString error = errorFor(u);
        if (u.reason == UpstreamResult::Reason::Auth ||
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
                     backend().db().run([id, position, text](QSqlDatabase &db) {
                         storeEntryMetadata(db, id, position, text);
                     });
                     ++context->index;
                     detailStep(context, done);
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

void CollectionImportService::registerRoutes(Router &router)
{
    const QString imports = QStringLiteral("/api/library/imports");
    const auto notFound = [] { return Result::notFound(QStringLiteral("Import was not found")); };

    // Safe mode (docs/SAFE-MODE-PLAN.md), read when a request arrives: imports whose source or
    // destination album is hidden do not exist for it. What an import adds is never filtered.
    router.add("POST", imports, [this](const Request &request, Reply reply) {
        const QJsonObject draft = request.body.isObject() ? request.body.toObject() : QJsonObject();
        const bool safe = backend().safeMode();
        const auto create = [this, draft, safe](std::optional<qint64> fromId, std::optional<qint64> toId,
                                                Reply reply) {
            runDb(std::move(reply),
                  [draft, fromId, toId, safe](QSqlDatabase &db) {
                      const CreateResult r = createImport(db, draft, fromId, toId, nowMs(), safe);
                      if (!r.ok)
                          return Result::failure(r.status, r.status == 404 ? QStringLiteral("NOT_FOUND")
                                                                           : QStringLiteral("BAD_REQUEST"),
                                                 r.message);
                      return Result::success(QJsonObject{{"import", r.view}});
                  },
                  true);
        };
        const QString source = draft.value(QStringLiteral("source")).toString();
        if (source != QLatin1String("gelbooru") && source != QLatin1String("saved-search")) {
            create(std::nullopt, std::nullopt, std::move(reply));
            return;
        }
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
            create(std::nullopt, std::nullopt, std::move(reply));
            return;
        }
        SourceService *gelbooru = backend().service<SourceService>();
        if (!gelbooru) {
            reply(Result::internal(QStringLiteral("The source is not available")));
            return;
        }
        gelbooru->dateBounds(
            parsed.applied.postedFrom, parsed.applied.postedTo,
            core::validTimeZone(draft.value(QStringLiteral("timeZone")).toString()),
            [create, reply = std::move(reply)](const Result &bounds) mutable {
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
                create(from, to, std::move(reply));
            });
    });

    router.add("POST", QStringLiteral("/api/library/gelbooru-favorite-imports"),
               [this](const Request &request, Reply reply) {
                   GelbooruClient *gelbooru = client();
                   if (!gelbooru || !gelbooru->storedCredentials().isComplete()) {
                       reply(Result::badRequest(QStringLiteral("Gelbooru credentials are not saved")));
                       return;
                   }
                   const QJsonValue userId = request.body.isObject()
                                                 ? request.body.toObject().value(QStringLiteral("userId"))
                                                 : QJsonValue();
                   runDb(std::move(reply),
                         [userId](QSqlDatabase &db) {
                             const CreateResult r = createGelbooruFavoriteImport(db, userId, nowMs());
                             if (!r.ok)
                                 return Result::failure(r.status,
                                                        r.status == 409 ? QStringLiteral("CONFLICT")
                                                                        : QStringLiteral("BAD_REQUEST"),
                                                        r.message);
                             return Result::success(QJsonObject{{"import", r.view}});
                         },
                         true);
               });

    router.add("POST", QStringLiteral("/api/library/gelbooru-favorite-imports/remove"),
               [this](const Request &, Reply reply) {
                   interruptIfCurrent({}); // cheap and safe: the pass re-reads state before committing
                   auto paths = std::make_shared<QStringList>();
                   const bool safe = backend().safeMode();
                   runDb(std::move(reply), [paths, safe](QSqlDatabase &db) {
                       const RemovedFavorites r = removeImportedFavorites(db, nowMs(), safe);
                       *paths = r.releasedPaths;
                       return Result::success(QJsonObject{{"removed", r.removed}, {"cancelled", r.cancelled}});
                   });
                   // Files go once the removal committed (the DB job above ran first).
                   backend().db().run([](QSqlDatabase &) {}, this, [this, paths] {
                       library::releaseFiles(backend().paths().root, *paths);
                       emit backend().changed(QStringLiteral("favorites"));
                       emit backend().changed(QStringLiteral("items"));
                   });
               });

    router.add("POST", imports + QStringLiteral("/pause-all"), [this](const Request &, Reply reply) {
        interruptIfCurrent({});
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [safe](QSqlDatabase &db) {
            pauseAllImports(db, nowMs());
            return Result::success(QJsonObject{{"imports", listImports(db, safe)}});
        });
    });
    router.add("POST", imports + QStringLiteral("/resume-all"), [this](const Request &, Reply reply) {
        const bool safe = backend().safeMode();
        runDb(std::move(reply),
              [safe](QSqlDatabase &db) {
                  resumeAllImports(db, nowMs());
                  return Result::success(QJsonObject{{"imports", listImports(db, safe)}});
              },
              true);
    });
    router.add("GET", imports + QStringLiteral("/:id"), [this, notFound](const Request &request, Reply reply) {
        const QString id = request.params.value(QStringLiteral("id")).toString();
        auto out = std::make_shared<Result>();
        const bool safe = backend().safeMode();
        backend().db().run(
            [id, out, notFound, safe](QSqlDatabase &db) {
                const auto view = readImportView(db, id, safe);
                *out = view ? Result::success(QJsonObject{{"import", *view}}) : notFound();
            },
            this, [out, reply] { reply(*out); });
    });

    for (const QString &action : {QStringLiteral("pause"), QStringLiteral("resume"), QStringLiteral("cancel"),
                                  QStringLiteral("retry"), QStringLiteral("dismiss")}) {
        router.add("POST", imports + QStringLiteral("/:id/") + action,
                   [this, action, notFound](const Request &request, Reply reply) {
                       const QString id = request.params.value(QStringLiteral("id")).toString();
                       const bool safe = backend().safeMode();
                       if (action == QLatin1String("pause") || action == QLatin1String("cancel"))
                           interruptIfCurrent(id); // cheap: the pass re-reads state before committing
                       runDb(std::move(reply),
                             [id, action, notFound, safe](QSqlDatabase &db) {
                                 if (safe && !readImportView(db, id, true))
                                     return notFound();
                                 const qint64 now = nowMs();
                                 const bool changed =
                                     action == QLatin1String("pause")    ? pauseImport(db, id, now)
                                     : action == QLatin1String("resume") ? resumeImport(db, id, now)
                                     : action == QLatin1String("cancel") ? cancelImport(db, id, now)
                                     : action == QLatin1String("retry")  ? retryImport(db, id, now)
                                                                         : dismissImport(db, id);
                                 if (!changed)
                                     return notFound();
                                 if (action == QLatin1String("dismiss"))
                                     return Result::success(QJsonObject{{"removed", true}});
                                 return Result::success(
                                     QJsonObject{{"import", readImportView(db, id).value_or(QJsonObject())}});
                             },
                             action == QLatin1String("resume") || action == QLatin1String("retry"));
                   });
    }
}

} // namespace panbooru::backend
