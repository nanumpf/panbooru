#include "savedsearchescontroller.h"
#include "appcontext.h"

#include "backend/library/albumservice.h"
#include "backend/source/sourceservice.h"
#include "backendaccess.h"
#include "core/exploresearch.h"
#include "removalscontroller.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QRandomGenerator>

#include <algorithm>
#include <utility>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;

namespace
{

/// A string field, null when absent (the service then keeps or derives the value).
QString optionalField(const QVariantMap &body, const char *key)
{
    const QVariant v = body.value(QLatin1String(key));
    return v.isValid() && !v.isNull() ? v.toString() : QString();
}
} // namespace

SavedSearchesModel::SavedSearchesModel(QObject *parent)
    : VariantMapListModel({"id", "name", "type", "bookmarkLabel", "query", "rating", "media", "sort",
                           "postedFrom", "postedTo", "booru", "multi", "leftOut", "createdAt", "updatedAt", "cover"},
                          parent)
{
}

SavedSearchesController::SavedSearchesController(QObject *parent)
    : QObject(parent), m_model(new SavedSearchesModel(this))
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, [this] {
        refresh([](const Result &) {});
        emit contentChanged();
    });
    m_previewPause.setSingleShot(true);
    connect(&m_previewPause, &QTimer::timeout, this, &SavedSearchesController::sendPreviews);
}

SavedSearchesController::SavedSearchesController(panbooru::backend::Backend *backend, QObject *parent) : SavedSearchesController(parent)
{
    setBackend(backend);
}

SavedSearchesController *SavedSearchesController::create(QQmlEngine *engine, QJSEngine *)
{
    return new SavedSearchesController(panbooru::app::AppContext::backendOf(engine));
}

void SavedSearchesController::backendChanged()
{
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            // "blacklist": covers mark blacklisted faces with the current list.
            if (kind == QLatin1String("saved") || kind == QLatin1String("blacklist"))
                m_debounce.start();
            // The booru's answers leave out what safe mode and the blacklist hide.
            if (kind == QLatin1String("safeMode") || kind == QLatin1String("blacklist"))
                m_previewCache.clear();
        });
}

void SavedSearchesController::setSearches(const QVariantList &list)
{
    if (m_loaded && m_searches == list)
        return;
    m_loaded = true;
    m_searches = list;
    m_model->setRows(list);
    emit savedSearchesChanged();
}

void SavedSearchesController::refresh(Done done)
{
    albumService()->listSavedSearches(
        {}, {}, replyOn(this, [this, done = std::move(done)](const Result &r) {
            const QJsonValue list = r.data.toObject().value(QStringLiteral("savedSearches"));
            if (r.ok && list.isArray())
                setSearches(list.toArray().toVariantList());
            done(r);
        }));
}

void SavedSearchesController::refresh(const QJSValue &callback)
{
    refresh(library::jsDone(this, callback));
}

void SavedSearchesController::createSaved(const QVariantMap &body, Done done)
{
    albumService()->createSavedSearch(QJsonObject::fromVariantMap(body),
                                      optionalField(body, "type"), optionalField(body, "name"),
                                      replyOn(this, [this, done = std::move(done)](const Result &r) {
                                          if (r.ok)
                                              loadCover(r.data.toObject().toVariantMap(),
                                                        [](const QVariantList &) {});
                                          done(r);
                                      }));
}

void SavedSearchesController::createSaved(const QVariantMap &body, const QJSValue &callback)
{
    createSaved(body, library::jsDone(this, callback));
}

QVariantMap SavedSearchesController::viewBody(const QVariantMap &view) const
{
    using namespace panbooru::core;
    return savedSearchPayload(view.value("query").toString(), viewFilters(view), viewMulti(view),
                              viewLeftOut(view));
}

void SavedSearchesController::update(const QString &id, const QVariantMap &body, Done done)
{
    albumService()->updateSavedSearch(id, optionalField(body, "name"), optionalField(body, "type"),
                                replyOn(this, std::move(done)));
}

void SavedSearchesController::update(const QString &id, const QVariantMap &body,
                                     const QJSValue &callback)
{
    update(id, body, library::jsDone(this, callback));
}

void SavedSearchesController::remove(const QString &id, Done done)
{
    albumService()->deleteSavedSearch(id, replyOn(this, std::move(done)));
}

void SavedSearchesController::remove(const QString &id, const QJSValue &callback)
{
    remove(id, library::jsDone(this, callback));
}

void SavedSearchesController::open(const QString &id, Done done)
{
    albumService()->openSavedSearch(id, replyOn(this, std::move(done)));
}

void SavedSearchesController::open(const QString &id, const QJSValue &callback)
{
    open(id, library::jsDone(this, callback));
}

void SavedSearchesController::setCover(const QString &id, const QVariantList &coverIds,
                                       const QVariantList &picks, Done done)
{
    QStringList slotIds;
    for (const QVariant &slot : coverIds)
        slotIds.append(slot.toString());
    QHash<QString, backend::AlbumService::CoverImage> images;
    for (const QVariant &v : picks) {
        const QVariantMap pick = v.toMap();
        const QString slot = pick.value("itemId").toString();
        if (slotIds.contains(slot))
            images.insert(slot, {pick.value("faceRef").toString(),
                                 {pick.value("tags").toStringList(),
                                  pick.value("rating").toString()}});
    }
    albumService()->setPicturedSavedSearchCover(id, slotIds, images,
                                                replyOn(this, std::move(done)));
}

void SavedSearchesController::setCover(const QString &id, const QVariantList &coverIds,
                                       const QVariantList &picks, const QJSValue &callback)
{
    setCover(id, coverIds, picks, library::jsDone(this, callback));
}

void SavedSearchesController::match(const QVariantMap &appliedSearch, Done done)
{
    albumService()->matchSavedSearch(QJsonObject::fromVariantMap(appliedSearch),
                               replyOn(this, std::move(done)));
}

void SavedSearchesController::match(const QVariantMap &appliedSearch, const QJSValue &callback)
{
    match(appliedSearch, library::jsDone(this, callback));
}

void SavedSearchesController::loadPage(Done done)
{
    albumService()->listSavedSearches(
        {}, {}, replyOn(this, [this, done = std::move(done)](const Result &r) {
            if (r.ok)
                setSearches(r.data.toObject()
                                .value(QStringLiteral("savedSearches"))
                                .toArray()
                                .toVariantList());
            done(r);
        }));
}

void SavedSearchesController::loadPage(const QJSValue &callback)
{
    loadPage(library::jsDone(this, callback));
}

void SavedSearchesController::loadCover(const QVariantMap &search, PreviewDone done)
{
    if (!search.value("postedFrom").toString().isEmpty() ||
        !search.value("postedTo").toString().isEmpty()) {
        QMetaObject::invokeMethod(this, [done = std::move(done)] { done({}); }, Qt::QueuedConnection);
        return;
    }
    // A kept sample may be followed by a newer one: the cover is the one that was shown.
    auto answered = std::make_shared<bool>(false);
    loadPreview(search, [this, id = search.value("id").toString(), answered,
                         done = std::move(done)](const QVariantList &picks) {
        if (std::exchange(*answered, true))
            return;
        QList<backend::collection::CoverWorker::Sample> samples;
        for (const QVariant &v : picks) {
            const QVariantMap pick = v.toMap();
            samples.append({pick.value("itemId").toString(), pick.value("faceRef").toString(),
                            {pick.value("tags").toStringList(), pick.value("rating").toString()}});
        }
        if (auto *albums = albumService(); albums && !samples.isEmpty())
            albums->fillSavedSearchCover(id, samples);
        done(picks);
    });
}

void SavedSearchesController::loadCover(const QVariantMap &search, const QJSValue &callback)
{
    loadCover(search, [this, callback](const QVariantList &picks) {
        library::callJs(this, callback, {QVariant(picks)});
    });
}

void SavedSearchesController::keepCover(const QString &id)
{
    albumService()->getSavedSearch(id, replyOn(this, [this](const Result &r) {
        if (r.ok)
            loadCover(r.data.toObject().toVariantMap(), [](const QVariantList &) {});
    }));
}

void SavedSearchesController::loadPreview(const QVariantMap &search, PreviewDone done)
{
    const panbooru::core::SearchFilters filters = panbooru::core::filtersFromMap(search);
    const QString query =
        panbooru::core::upstreamQuery(search.value("query").toString(), filters);
    QStringList lower;
    for (const QString &rating : filters.rating)
        lower.append(rating.toLower());
    const QString key = filters.booru + QLatin1Char('\n') + query + QLatin1Char('\n') +
                        lower.join(QLatin1Char(','));
    // A kept sample answers at once; the search is still asked again, and answers a second
    // time only if its first results changed.
    QVariantList shown;
    bool answered = false;
    if (const auto hit = m_previewCache.constFind(key); hit != m_previewCache.cend()) {
        if (QDateTime::currentMSecsSinceEpoch() - hit->at < kPreviewTtlMs) {
            shown = hit->picks;
            answered = true;
            QMetaObject::invokeMethod(this, [done, shown] { done(shown); },
                                      Qt::QueuedConnection);
        } else {
            m_previewCache.erase(hit);
        }
    }
    if (const auto same = m_previewJobs.constFind(key); same != m_previewJobs.cend()) {
        (*same)->waiting.append({std::move(done), shown, answered});
        return;
    }
    auto job = std::make_shared<PreviewJob>();
    job->key = key;
    job->booru = filters.booru;
    job->query = query;
    job->ratings = lower;
    job->waiting.append({std::move(done), shown, answered});
    m_previewJobs.insert(key, job);
    m_previewQueue.push_back(job);
    sendPreviews();
}

void SavedSearchesController::sendPreviews()
{
    auto *source = service<backend::SourceService>();
    while (!m_previewPause.isActive() && m_previewsOut < kMaxPreviewRequests &&
           !m_previewQueue.empty()) {
        const std::shared_ptr<PreviewJob> job = m_previewQueue.front();
        m_previewQueue.pop_front();
        if (!source) {
            finishPreview(job, {}, false);
            continue;
        }
        ++m_previewsOut;
        source->searchOn(job->booru, job->query, job->ratings, 0, std::nullopt,
                         replyOn(this, [this, job](const Result &r) {
            --m_previewsOut;
            if (!r.ok && r.code == QLatin1String("RATE_LIMITED")) {
                // Every request is refused until the wait is over: hold the queue till then
                // and ask again first.
                const qint64 wait =
                    std::clamp<qint64>(qint64(r.extra.value("retryAfterMs").toDouble()), 250,
                                       60 * 1000) +
                    QRandomGenerator::global()->bounded(250);
                if (job->waitedMs + wait <= kMaxPreviewWaitMs) {
                    job->waitedMs += wait;
                    m_previewQueue.push_front(job);
                    if (!m_previewPause.isActive() || m_previewPause.remainingTime() < wait)
                        m_previewPause.start(int(wait));
                    return;
                }
            }
            QVariantList picks;
            if (r.ok) {
                QStringList seen;
                for (const QJsonValue &v : r.data.toObject().value("posts").toArray()) {
                    const QJsonObject p = v.toObject();
                    const QString id = p.value("id").toString();
                    if (id.isEmpty() || seen.contains(id))
                        continue;
                    seen.append(id);
                    const QString ref = p.value("mediaRef").toString();
                    // The booru's small preview, as Explore's tiles show it (MediaLogic::thumbPath):
                    // a thumbnail of the original would download the whole file, and a video's
                    // has no still at all.
                    const QString preview = p.value("previewRef").toString();
                    const QString face = !preview.isEmpty() && preview != ref ? preview : ref;
                    QVariantMap pick{
                        {"itemId", id},
                        {"src", face.isEmpty() ? QVariant()
                                               : QVariant(QStringLiteral("/api/media/") + face
                                                          + QStringLiteral("?recipe=thumb"))},
                        {"available", !ref.isEmpty()},
                        {"mediaRef", ref},
                        {"faceRef", face},
                        {"tags", p.value("tags").toArray().toVariantList()}};
                    // What the download sheet's example file names are made of.
                    for (const char *key :
                         {"id", "mediaType", "md5", "rating", "score", "width", "height"})
                        if (p.contains(QLatin1String(key)))
                            pick.insert(QLatin1String(key),
                                        p.value(QLatin1String(key)).toVariant());
                    picks.append(pick);
                }
            }
            finishPreview(job, picks, r.ok);
            sendPreviews();
        }));
    }
}

void SavedSearchesController::finishPreview(const std::shared_ptr<PreviewJob> &job,
                                            const QVariantList &picks, bool keep)
{
    m_previewJobs.remove(job->key);
    if (keep)
        m_previewCache.insert(job->key, {picks, QDateTime::currentMSecsSinceEpoch()});
    for (const PreviewWaiter &w : std::as_const(job->waiting))
        if (!w.answered || (keep && picks != w.shown))
            w.done(picks);
}

void SavedSearchesController::loadPreview(const QVariantMap &search, const QJSValue &callback)
{
    loadPreview(search, [this, callback](const QVariantList &picks) {
        library::callJs(this, callback, {QVariant(picks)});
    });
}

backend::AlbumService *SavedSearchesController::albumService() const
{
    return service<backend::AlbumService>();
}
