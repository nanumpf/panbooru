#include "collectioncontroller.h"

#include "backend/library/albumservice.h"
#include "backendaccess.h"
#include "removalscontroller.h"

#include <QJsonArray>
#include <QJsonObject>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;

CollectionController::CollectionController(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(60);
    connect(&m_debounce, &QTimer::timeout, this, &CollectionController::contentChanged);
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            if (kind == QLatin1String("favorites") || kind == QLatin1String("albums")
                || kind == QLatin1String("items"))
                m_debounce.start();
        });
}

void CollectionController::setKind(const QString &kind)
{
    if (m_kind == kind)
        return;
    m_kind = kind;
    emit kindChanged();
}

void CollectionController::setAlbumId(const QString &id)
{
    if (m_albumId == id)
        return;
    m_albumId = id;
    emit albumIdChanged();
}

void CollectionController::load(const QString &query, const QString &sort, Done done)
{
    if (isAlbum()) {
        service<backend::AlbumService>()->albumPage(
            m_albumId, query, sort, replyOn(this, [done = std::move(done)](const Result &r) {
                RemovalsController::instance()->refresh(std::function<void(const QString &)>());
                if (!r.ok) {
                    done(r);
                    return;
                }
                const QJsonObject page = r.data.toObject();
                Result out = r;
                out.data = QJsonObject{{"query", page.value("query")},
                                       {"searched", page.value("searched")},
                                       {"explanation", page.value("explanation")},
                                       {"sort", page.value("sort")},
                                       {"album", page.value("album")},
                                       {"items", page.value("posts")}};
                done(out);
            }));
        return;
    }
    const QString q = QStringLiteral("q=") + encodeSegment(query) + QStringLiteral("&sort=")
                      + encodeSegment(sort);
    dispatch(this, QStringLiteral("PAGEDATA"), QStringLiteral("/favorites?") + q,
             QJsonValue::Undefined, [done = std::move(done)](const Result &r) {
                 if (!r.ok) {
                     done(r);
                     return;
                 }
                 const QJsonObject root = r.data.toObject();
                 const QJsonObject page = root.value(QStringLiteral("page")).toObject();
                 RemovalsController::instance()->noteLayout(
                     root.value(QStringLiteral("layout")).toObject().toVariantMap());
                 Result out = r;
                 out.data = QJsonObject{{"query", page.value("query")},
                                        {"searched", page.value("searched")},
                                        {"explanation", page.value("explanation")},
                                        {"sort", page.value("sort")},
                                        {"items", page.value("favorites")}};
                 done(out);
             });
}

void CollectionController::load(const QString &query, const QString &sort, const QJSValue &callback)
{
    load(query, sort, library::jsDone(this, callback));
}

void CollectionController::suggest(const QString &pattern, Done done)
{
    if (isAlbum()) {
        service<backend::AlbumService>()->albumSuggestions(m_albumId, pattern,
                                                           replyOn(this, std::move(done)));
        return;
    }
    dispatch(this, QStringLiteral("GET"),
             QStringLiteral("/api/library/favorites/suggestions?pattern=") + encodeSegment(pattern),
             QJsonValue::Undefined, std::move(done));
}

void CollectionController::suggest(const QString &pattern, const QJSValue &callback)
{
    suggest(pattern, library::jsDone(this, callback));
}

void CollectionController::removeItem(const QString &itemId, Done done)
{
    if (isAlbum()) {
        service<backend::AlbumService>()->removeAlbumItem(m_albumId, itemId,
                                                          replyOn(this, std::move(done)));
        return;
    }
    dispatch(this, QStringLiteral("DELETE"),
             QStringLiteral("/api/library/favorites/") + encodeSegment(itemId),
             QJsonValue::Undefined, std::move(done));
}

void CollectionController::removeItem(const QString &itemId, const QJSValue &callback)
{
    removeItem(itemId, library::jsDone(this, callback));
}
