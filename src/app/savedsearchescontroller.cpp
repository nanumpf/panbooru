#include "savedsearchescontroller.h"
#include "appcontext.h"

#include "backend/library/albumservice.h"
#include "backend/source/sourceservice.h"
#include "backendaccess.h"
#include "core/exploresearch.h"
#include "removalscontroller.h"

#include <QJsonArray>
#include <QJsonObject>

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
                                      replyOn(this, std::move(done)));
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
            images.insert(slot, {pick.value("mediaRef").toString(),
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

void SavedSearchesController::loadPreview(const QVariantMap &search,
                                          std::function<void(const QVariantList &)> done)
{
    const panbooru::core::SearchFilters filters = panbooru::core::filtersFromMap(search);
    const QString query =
        panbooru::core::upstreamQuery(search.value("query").toString(), filters);
    QStringList lower;
    for (const QString &rating : filters.rating)
        lower.append(rating.toLower());
    auto *source = service<backend::SourceService>();
    if (!source)
        return;
    source->searchOn(filters.booru, query, lower, 0, std::nullopt,
                     replyOn(this, [done = std::move(done)](const Result &r) {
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
                         QVariantMap pick{
                             {"itemId", id},
                             {"src", ref.isEmpty() ? QVariant()
                                                   : QVariant(QStringLiteral("/api/media/") + ref
                                                              + QStringLiteral("?recipe=thumb"))},
                             {"available", !ref.isEmpty()},
                             {"mediaRef", ref},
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
                 done(picks);
             }));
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
