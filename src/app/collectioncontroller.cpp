#include "collectioncontroller.h"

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
    const QString route = isAlbum() ? QStringLiteral("/albums/") + encodeSegment(m_albumId)
                                    : QStringLiteral("/favorites");
    const QString q = QStringLiteral("q=") + encodeSegment(query) + QStringLiteral("&sort=")
                      + encodeSegment(sort);
    dispatch(this, QStringLiteral("PAGEDATA"), route + QLatin1Char('?') + q, QJsonValue::Undefined,
             [this, done = std::move(done)](const Result &r) {
                 if (!r.ok) {
                     done(r);
                     return;
                 }
                 const QJsonObject root = r.data.toObject();
                 const QJsonObject page = root.value(QStringLiteral("page")).toObject();
                 RemovalsController::instance()->noteLayout(
                     root.value(QStringLiteral("layout")).toObject().toVariantMap());
                 QJsonObject data{{"query", page.value("query")},
                                  {"searched", page.value("searched")},
                                  {"explanation", page.value("explanation")},
                                  {"sort", page.value("sort")}};
                 if (isAlbum()) {
                     data.insert(QStringLiteral("album"), page.value("album"));
                     data.insert(QStringLiteral("items"), page.value("posts"));
                 } else {
                     data.insert(QStringLiteral("items"), page.value("favorites"));
                 }
                 Result out = r;
                 out.data = data;
                 done(out);
             });
}

void CollectionController::load(const QString &query, const QString &sort, const QJSValue &callback)
{
    load(query, sort, library::jsDone(this, callback));
}

void CollectionController::suggest(const QString &pattern, Done done)
{
    const QString base = isAlbum() ? QStringLiteral("/api/library/albums/") + encodeSegment(m_albumId)
                                         + QStringLiteral("/suggestions")
                                   : QStringLiteral("/api/library/favorites/suggestions");
    dispatch(this, QStringLiteral("GET"), base + QStringLiteral("?pattern=") + encodeSegment(pattern),
             QJsonValue::Undefined, std::move(done));
}

void CollectionController::suggest(const QString &pattern, const QJSValue &callback)
{
    suggest(pattern, library::jsDone(this, callback));
}

void CollectionController::removeItem(const QString &itemId, Done done)
{
    const QString path = isAlbum() ? QStringLiteral("/api/library/albums/") + encodeSegment(m_albumId)
                                         + QStringLiteral("/items/") + encodeSegment(itemId)
                                   : QStringLiteral("/api/library/favorites/") + encodeSegment(itemId);
    dispatch(this, QStringLiteral("DELETE"), path, QJsonValue::Undefined, std::move(done));
}

void CollectionController::removeItem(const QString &itemId, const QJSValue &callback)
{
    removeItem(itemId, library::jsDone(this, callback));
}
