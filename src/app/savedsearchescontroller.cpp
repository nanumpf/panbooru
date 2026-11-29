#include "savedsearchescontroller.h"

#include "backend/source/sourceservice.h"
#include "backendaccess.h"
#include "removalscontroller.h"

#include <QJsonArray>
#include <QJsonObject>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;

namespace
{
const QString kSaved = QStringLiteral("/api/library/saved-searches");

QString savedPath(const QString &id)
{
    return kSaved + QLatin1Char('/') + encodeSegment(id);
}
} // namespace

SavedSearchesModel::SavedSearchesModel(QObject *parent)
    : VariantMapListModel({"id", "name", "type", "bookmarkLabel", "query", "rating", "media", "sort",
                           "postedFrom", "postedTo", "createdAt", "updatedAt", "cover"},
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
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            if (kind == QLatin1String("saved"))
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
    dispatch(this, QStringLiteral("GET"), kSaved, QJsonValue::Undefined,
             [this, done = std::move(done)](const Result &r) {
                 const QJsonValue list = r.data.toObject().value(QStringLiteral("savedSearches"));
                 if (r.ok && list.isArray())
                     setSearches(list.toArray().toVariantList());
                 done(r);
             });
}

void SavedSearchesController::refresh(const QJSValue &callback)
{
    refresh(library::jsDone(this, callback));
}

void SavedSearchesController::create(const QVariantMap &body, Done done)
{
    dispatch(this, QStringLiteral("POST"), kSaved, QJsonObject::fromVariantMap(body),
             std::move(done));
}

void SavedSearchesController::create(const QVariantMap &body, const QJSValue &callback)
{
    create(body, library::jsDone(this, callback));
}

void SavedSearchesController::update(const QString &id, const QVariantMap &body, Done done)
{
    dispatch(this, QStringLiteral("POST"), savedPath(id), QJsonObject::fromVariantMap(body),
             std::move(done));
}

void SavedSearchesController::update(const QString &id, const QVariantMap &body,
                                     const QJSValue &callback)
{
    update(id, body, library::jsDone(this, callback));
}

void SavedSearchesController::remove(const QString &id, Done done)
{
    dispatch(this, QStringLiteral("DELETE"), savedPath(id), QJsonValue::Undefined, std::move(done));
}

void SavedSearchesController::remove(const QString &id, const QJSValue &callback)
{
    remove(id, library::jsDone(this, callback));
}

void SavedSearchesController::open(const QString &id, Done done)
{
    dispatch(this, QStringLiteral("POST"), savedPath(id) + QStringLiteral("/open"),
             QJsonValue::Undefined, std::move(done));
}

void SavedSearchesController::open(const QString &id, const QJSValue &callback)
{
    open(id, library::jsDone(this, callback));
}

void SavedSearchesController::setCover(const QString &id, const QVariantList &coverIds, Done done)
{
    QJsonArray array;
    for (const QVariant &slot : coverIds) {
        const QString s = slot.toString();
        array.append(s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s));
    }
    dispatch(this, QStringLiteral("PUT"), savedPath(id) + QStringLiteral("/cover"),
             QJsonObject{{"slots", array}}, std::move(done));
}

void SavedSearchesController::setCover(const QString &id, const QVariantList &coverIds,
                                       const QJSValue &callback)
{
    setCover(id, coverIds, library::jsDone(this, callback));
}

void SavedSearchesController::match(const QVariantMap &appliedSearch, Done done)
{
    dispatch(this, QStringLiteral("POST"), kSaved + QStringLiteral("/match"),
             QJsonObject::fromVariantMap(appliedSearch), std::move(done));
}

void SavedSearchesController::match(const QVariantMap &appliedSearch, const QJSValue &callback)
{
    match(appliedSearch, library::jsDone(this, callback));
}

void SavedSearchesController::loadPage(Done done)
{
    dispatch(this, QStringLiteral("PAGEDATA"), QStringLiteral("/saved"), QJsonValue::Undefined,
             [this, done = std::move(done)](const Result &r) {
                 if (!r.ok) {
                     done(r);
                     return;
                 }
                 const QJsonObject root = r.data.toObject();
                 const QJsonObject page = root.value(QStringLiteral("page")).toObject();
                 setSearches(page.value(QStringLiteral("savedSearches")).toArray().toVariantList());
                 RemovalsController::instance()->noteLayout(
                     root.value(QStringLiteral("layout")).toObject().toVariantMap());
                 Result out = r;
                 out.data = page;
                 done(out);
             });
}

void SavedSearchesController::loadPage(const QJSValue &callback)
{
    loadPage(library::jsDone(this, callback));
}

void SavedSearchesController::loadPreview(const QString &query, const QStringList &ratings,
                                          std::function<void(const QVariantList &)> done)
{
    QStringList lower;
    for (const QString &rating : ratings)
        lower.append(rating.toLower());
    auto *source = service<backend::SourceService>();
    if (!source)
        return;
    source->search(query, lower, 0, replyOn(this, [done = std::move(done)](const Result &r) {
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
                         picks.append(QVariantMap{
                             {"itemId", id},
                             {"src", ref.isEmpty() ? QVariant()
                                                   : QVariant(QStringLiteral("/api/media/") + ref
                                                              + QStringLiteral("?recipe=thumb"))},
                             {"available", !ref.isEmpty()},
                             {"tags", p.value("tags").toArray().toVariantList()}});
                     }
                 }
                 done(picks);
             }));
}

void SavedSearchesController::loadPreview(const QString &query, const QStringList &ratings,
                                          const QJSValue &callback)
{
    loadPreview(query, ratings, [this, callback](const QVariantList &picks) {
        library::callJs(this, callback, {QVariant(picks)});
    });
}
