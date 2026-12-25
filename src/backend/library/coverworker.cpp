#include "backend/library/coverworker.h"

#include "backend/library/albumdeps.h"
#include "backend/library/album.h"
#include "backend/library/collectionsql.h"
#include "backend/library/saved.h"
#include "backend/media/derivativeservice.h"

#include <QFileInfo>
#include <algorithm>
#include <QMetaObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QThreadPool>

namespace panbooru::backend::collection
{

struct CoverWorker::Plan {
    bool ok = false;
    CoverColumns row;
    cover::Candidate primary;
    QList<cover::Candidate> others;
    std::optional<cover::Match> match;
    bool changed = false;
    bool aborted = false;
};

namespace
{

bool usable(const cover::Candidate &candidate)
{
    static const QRegularExpression word(QStringLiteral(R"(^[A-Za-z0-9_-]+\z)"));
    if (!word.match(candidate.id).hasMatch())
        return false;
    if (!candidate.bytes.isEmpty())
        return true;
    return !candidate.path.isEmpty() && QFileInfo::exists(candidate.path);
}

QString kindFor(CoverTable table)
{
    return table == CoverTable::Albums ? QStringLiteral("albums") : QStringLiteral("saved");
}

} // namespace

CoverWorker::CoverWorker(Backend &backend, QObject *parent) : QObject(parent), m_backend(backend) {}

void CoverWorker::enqueue(const QString &key, Job job)
{
    ++m_pending;
    m_chains[key].queue.push_back(std::move(job));
    pump(key);
}

void CoverWorker::pump(const QString &key)
{
    Chain &chain = m_chains[key];
    if (chain.running || chain.queue.empty())
        return;
    chain.running = true;
    Job job = std::move(chain.queue.front());
    chain.queue.pop_front();
    job([this, key] {
        Chain &finished = m_chains[key];
        finished.running = false;
        const bool empty = finished.queue.empty();
        if (empty)
            m_chains.remove(key);
        --m_pending;
        if (!empty)
            pump(key);
        if (m_pending == 0)
            emit settled();
    });
}

void CoverWorker::onPool(std::function<void()> work, std::function<void()> then)
{
    QPointer<CoverWorker> guard(this);
    QThreadPool::globalInstance()->start([guard, work = std::move(work), then = std::move(then)] {
        work();
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(), then, Qt::QueuedConnection);
    });
}

void CoverWorker::commit(CoverTable table, const QString &id, std::shared_ptr<Plan> plan,
                         std::function<void()> done)
{
    // 1. Sample colors and choose supports (image work).
    onPool(
        [plan] { plan->match = cover::matchCoverColors(plan->primary, plan->others); },
        [this, table, id, plan, done] {
            if (!plan->match) {
                done();
                return;
            }
            // 2. Store the choice unless the cover was locked meanwhile.
            m_backend.db().run(
                [table, id, plan](QSqlDatabase &db) {
                    std::array<QString, 3> supports;
                    for (int i = 0; i < 3; ++i)
                        if (i < plan->match->supports.size())
                            supports[i] = plan->match->supports[i].id;
                    const bool stopped = plan->match->stopped;
                    plan->changed = plan->row.slotIds[0] != plan->primary.id ||
                                    plan->row.slotIds[1] != supports[0] ||
                                    plan->row.slotIds[2] != supports[1] ||
                                    plan->row.slotIds[3] != supports[2] ||
                                    plan->row.autoStopped != stopped;
                    if (!plan->changed)
                        return;
                    QSqlQuery q = exec(db,
                                       QStringLiteral("update %1 set cover_primary = ?, "
                                                      "cover_support_1 = ?, cover_support_2 = ?, "
                                                      "cover_support_3 = ?, cover_auto_stopped = ? "
                                                      "where id = ? and cover_saved = 0 and "
                                                      "cover_auto_stopped = 0")
                                           .arg(QLatin1String(tableName(table))),
                                       {plan->primary.id, nullable(supports[0]),
                                        nullable(supports[1]), nullable(supports[2]),
                                        stopped ? 1 : 0, id});
                    plan->aborted = q.numRowsAffected() <= 0;
                },
                this,
                [this, table, plan, done] {
                    if (plan->aborted) {
                        done();
                        return;
                    }
                    if (plan->changed)
                        emit coverChanged(kindFor(table));
                    // 3. Previews for primary and supports.
                    const DataPaths paths = m_backend.paths();
                    onPool(
                        [plan, paths] {
                            QList<cover::Candidate> wanted{plan->primary};
                            for (const cover::Support &support : plan->match->supports)
                                for (const cover::Candidate &other : plan->others)
                                    if (other.id == support.id)
                                        wanted.append(other);
                            for (const cover::Candidate &candidate : wanted)
                                writeCoverPreview(paths, candidate.id, candidate);
                        },
                        [this, done] {
                            // 4. Drop previews nothing references.
                            const DataPaths paths = m_backend.paths();
                            m_backend.db().run(
                                [paths](QSqlDatabase &db) {
                                    releaseUnreferencedCoverPreviews(db, paths);
                                },
                                this, done);
                        });
                });
        });
}

void CoverWorker::refreshAlbum(const QString &albumId)
{
    enqueue(QStringLiteral("album:") + albumId, [this, albumId](std::function<void()> done) {
        auto plan = std::make_shared<Plan>();
        const DataPaths paths = m_backend.paths();
        m_backend.db().run(
            [plan, paths, albumId](QSqlDatabase &db) {
                QSqlQuery row = exec(db,
                                     "select cover_saved, cover_auto_stopped, cover_primary, "
                                     "cover_support_1, cover_support_2, cover_support_3 from "
                                     "albums where id = ?",
                                     {albumId});
                if (!row.next())
                    return;
                plan->row.saved = row.value(0).toInt() == 1;
                plan->row.autoStopped = row.value(1).toInt() == 1;
                for (int i = 0; i < 4; ++i)
                    plan->row.slotIds[i] =
                        row.value(2 + i).isNull() ? QString() : row.value(2 + i).toString();
                if (plan->row.saved || plan->row.autoStopped)
                    return;
                const QStringList ids = albumMemberIds(db, albumId);
                const QString primaryId = plan->row.slotIds[0].isNull()
                                              ? (ids.isEmpty() ? QString() : ids.first())
                                              : plan->row.slotIds[0];
                if (primaryId.isEmpty())
                    return;
                const QString primaryPath = itemImagePath(db, paths, primaryId);
                if (primaryPath.isEmpty())
                    return;
                plan->primary = {primaryId, primaryPath, {}};
                QSet<QString> seen{primaryId};
                for (const QString &id : ids) {
                    if (seen.contains(id))
                        continue;
                    const QString path = itemImagePath(db, paths, id);
                    if (path.isEmpty())
                        continue;
                    seen.insert(id);
                    plan->others.push_back({id, path, {}});
                }
                plan->ok = plan->others.size() + 1 >= 4;
            },
            this,
            [this, albumId, plan, done] {
                if (!plan->ok) {
                    done();
                    return;
                }
                commit(CoverTable::Albums, albumId, plan, done);
            });
    });
}

void CoverWorker::refreshSavedSearch(const QString &id, const QList<cover::Candidate> &results)
{
    if (results.isEmpty())
        return;
    enqueue(QStringLiteral("saved:") + id, [this, id, results](std::function<void()> done) {
        auto plan = std::make_shared<Plan>();
        const DataPaths paths = m_backend.paths();
        m_backend.db().run(
            [plan, paths, id, results](QSqlDatabase &db) {
                const auto row = savedSearchCover(db, id);
                if (!row)
                    return;
                plan->row = *row;
                if (row->saved || row->autoStopped)
                    return;
                if (row->slotIds[0].isNull()) {
                    const auto first = std::find_if(results.begin(), results.end(),
                                                    [](const cover::Candidate &c) {
                                                        return !c.id.isEmpty();
                                                    });
                    if (first == results.end() || !usable(*first))
                        return;
                }
                QList<cover::Candidate> ordered;
                QSet<QString> seen;
                for (const cover::Candidate &candidate : results) {
                    if (!usable(candidate) || seen.contains(candidate.id))
                        continue;
                    seen.insert(candidate.id);
                    ordered.append(candidate);
                }
                const QString primaryId = row->slotIds[0].isNull()
                                              ? (ordered.isEmpty() ? QString() : ordered.first().id)
                                              : row->slotIds[0];
                if (primaryId.isEmpty())
                    return;
                cover::Candidate primary;
                for (const cover::Candidate &candidate : ordered)
                    if (candidate.id == primaryId)
                        primary = candidate;
                if (primary.id.isEmpty()) {
                    const QString path = itemImagePath(db, paths, primaryId);
                    if (path.isEmpty())
                        return;
                    primary = {primaryId, path, {}};
                }
                for (const cover::Candidate &candidate : ordered)
                    if (candidate.id != primaryId)
                        plan->others.append(candidate);
                plan->primary = primary;
                plan->ok = plan->others.size() + 1 >= 4;
            },
            this,
            [this, id, plan, done] {
                if (!plan->ok) {
                    done();
                    return;
                }
                commit(CoverTable::SavedSearches, id, plan, done);
            });
    });
}

void CoverWorker::persistManualPreviews(CoverTable table, const QString &id,
                                        const QStringList &slotIds,
                                        const QHash<QString, QString> &refs)
{
    struct Round {
        QList<cover::Candidate> wanted;
        QList<QPair<QString, QString>> remote; ///< slot and media ref
        qsizetype pending = 0;
        bool stored = false; ///< a preview the page has not shown yet
    };
    const auto job = [this, table, slotIds, refs](std::function<void()> done) {
        auto round = std::make_shared<Round>();
        const DataPaths paths = m_backend.paths();
        const int edge = table == CoverTable::SavedSearches ? cover::cardPreviewEdge
                                                            : cover::previewEdge;
        const auto store = [this, table, round, paths, edge, done] {
            onPool(
                [round, paths, edge] {
                    for (const cover::Candidate &candidate : round->wanted)
                        round->stored |= writeCoverPreview(paths, candidate.id, candidate, edge);
                },
                [this, table, round, paths, done] {
                    // A cover changed meanwhile no longer names some of them.
                    m_backend.db().run(
                        [paths](QSqlDatabase &db) { releaseUnreferencedCoverPreviews(db, paths); },
                        this, [this, table, round, done] {
                            if (round->stored && !round->remote.isEmpty())
                                emit coverChanged(kindFor(table));
                            done();
                        });
                });
        };
        m_backend.db().run(
            [round, paths, slotIds, refs](QSqlDatabase &db) {
                for (const QString &slot : slotIds) {
                    if (slot.isNull() || !coverPreviewFile(paths, slot).isEmpty())
                        continue;
                    const QString path = itemImagePath(db, paths, slot);
                    if (!path.isEmpty())
                        round->wanted.push_back({slot, path, {}});
                    else if (!refs.value(slot).isEmpty() && !coverPreviewName(slot).isEmpty())
                        round->remote.push_back({slot, refs.value(slot)});
                }
            },
            this, [this, round, store] {
                auto *media = m_backend.service<DerivativeService>();
                if (!media || round->remote.isEmpty()) {
                    store();
                    return;
                }
                round->pending = round->remote.size();
                for (const auto &[slot, ref] : std::as_const(round->remote)) {
                    DerivativeService::Request request;
                    request.ref = ref;
                    request.recipe = Recipe::Thumb;
                    media->request(request, this,
                                   [round, store, slot = slot](const DerivativeService::Result &r) {
                                       if (r.ok)
                                           round->wanted.push_back({slot, r.path, {}});
                                       if (--round->pending == 0)
                                           store();
                                   });
                }
            });
    };
    enqueue(QStringLiteral("manual:") + QLatin1String(tableName(table)) + QLatin1Char(':') + id, job);
}

void CoverWorker::fillSavedSearch(const QString &id, const QList<Sample> &samples)
{
    struct Fill {
        bool wanted = false;
        bool retry = false; ///< a picture could not be fetched now
        qsizetype pending = 0;
        QHash<QString, QString> files; ///< by slot
        QList<cover::Candidate> images;
    };
    QList<Sample> faces;
    for (const Sample &sample : samples)
        if (faces.size() < 4 && !sample.ref.isEmpty() && !coverPreviewName(sample.slot).isEmpty())
            faces.append(sample);
    if (faces.isEmpty())
        return;
    // The chain of the manual cover: one saved meanwhile comes after this one and replaces it.
    const QString key = QStringLiteral("manual:") +
                        QLatin1String(tableName(CoverTable::SavedSearches)) + QLatin1Char(':') + id;
    enqueue(key, [this, id, faces](std::function<void()> done) {
        auto fill = std::make_shared<Fill>();
        const DataPaths paths = m_backend.paths();
        const auto release = [this, paths, done] {
            m_backend.db().run(
                [paths](QSqlDatabase &db) { releaseUnreferencedCoverPreviews(db, paths); }, this,
                done);
        };
        // The slots first: a preview no cover names is released.
        const auto store = [this, id, faces, fill, paths, release, done] {
            if (fill->retry || fill->files.isEmpty()) {
                done();
                return;
            }
            m_backend.db().run(
                [id, faces, fill, paths](QSqlDatabase &db) {
                    std::array<QString, 4> slotIds;
                    QHash<QString, CoverPost> posts;
                    size_t n = 0;
                    for (const Sample &face : faces) {
                        if (!fill->files.contains(face.slot))
                            continue;
                        slotIds[n++] = face.slot;
                        posts.insert(face.slot, face.post);
                        fill->images.push_back({face.slot, fill->files.value(face.slot), {}});
                    }
                    fill->wanted = writeSampledCover(db, paths, id, slotIds, posts);
                },
                this, [this, fill, paths, release, done] {
                    if (!fill->wanted) {
                        done();
                        return;
                    }
                    onPool(
                        [fill, paths] {
                            for (const cover::Candidate &image : fill->images)
                                writeCoverPreview(paths, image.id, image, cover::cardPreviewEdge);
                        },
                        release);
                });
        };
        m_backend.db().run(
            [id, fill, paths](QSqlDatabase &db) { fill->wanted = wantsSampledCover(db, paths, id); },
            this, [this, faces, fill, store, done] {
                auto *media = m_backend.service<DerivativeService>();
                if (!fill->wanted || !media) {
                    done();
                    return;
                }
                fill->pending = faces.size();
                for (const Sample &face : faces) {
                    DerivativeService::Request request;
                    request.ref = face.ref;
                    request.recipe = Recipe::Thumb;
                    media->request(request, this,
                                   [fill, store, slot = face.slot](const DerivativeService::Result &r) {
                                       if (r.ok)
                                           fill->files.insert(slot, r.path);
                                       else if (r.retryable || r.code == QLatin1String("RATE_LIMITED"))
                                           fill->retry = true;
                                       if (--fill->pending == 0)
                                           store();
                                   });
                }
            });
    });
}

} // namespace panbooru::backend::collection
