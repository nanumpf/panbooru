#include "favoritescontroller.h"

#include "backendaccess.h"

using namespace panbooru::app;
namespace backend = panbooru::backend;

FavoritesController::FavoritesController(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, &FavoritesController::favoritesChanged);
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            if (kind == QLatin1String("favorites"))
                m_debounce.start();
        });
}

void FavoritesController::lookup(const QStringList &remoteIds, Done done)
{
    QStringList parts;
    for (const QString &id : remoteIds)
        parts.append(QStringLiteral("remoteId=") + encodeSegment(id));
    dispatch(this, QStringLiteral("GET"),
             QStringLiteral("/api/library/favorites/lookup?") + parts.join(QLatin1Char('&')),
             QJsonValue::Undefined, std::move(done));
}

void FavoritesController::lookup(const QStringList &remoteIds, const QJSValue &callback)
{
    lookup(remoteIds, library::jsDone(this, callback));
}

void FavoritesController::add(const QVariantMap &post, Done done)
{
    dispatch(this, QStringLiteral("POST"), QStringLiteral("/api/library/favorites"),
             library::favoriteBody(post), std::move(done));
}

void FavoritesController::add(const QVariantMap &post, const QJSValue &callback)
{
    add(post, library::jsDone(this, callback));
}

void FavoritesController::remove(const QString &itemId, Done done)
{
    dispatch(this, QStringLiteral("DELETE"),
             QStringLiteral("/api/library/favorites/") + encodeSegment(itemId),
             QJsonValue::Undefined, std::move(done));
}

void FavoritesController::remove(const QString &itemId, const QJSValue &callback)
{
    remove(itemId, library::jsDone(this, callback));
}
