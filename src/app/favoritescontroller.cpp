#include "favoritescontroller.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "backend/library/itemservice.h"

using namespace panbooru::app;
namespace backend = panbooru::backend;

FavoritesController::FavoritesController(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, &FavoritesController::favoritesChanged);
}

FavoritesController::FavoritesController(panbooru::backend::Backend *backend, QObject *parent) : FavoritesController(parent)
{
    setBackend(backend);
}

FavoritesController *FavoritesController::create(QQmlEngine *engine, QJSEngine *)
{
    return new FavoritesController(panbooru::app::AppContext::backendOf(engine));
}

void FavoritesController::backendChanged()
{
    backend::Backend *be = appBackend();
    if (!be)
        return;
    connect(be, &backend::Backend::delta, this, [this](const backend::LibraryDelta &change) {
        using Kind = backend::LibraryDelta::Kind;
        if (change.kind != Kind::FavoriteAdded && change.kind != Kind::FavoriteRemoved)
            return;
        emit favoriteChanged(change.remoteId, change.itemId, change.kind == Kind::FavoriteAdded);
        m_patched = true;
        QTimer::singleShot(0, this, [this] { m_patched = false; });
    });
    connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("favorites") && !m_patched)
            m_debounce.start();
    });
}

void FavoritesController::lookup(const QStringList &remoteIds, Done done)
{
    if (auto *items = service<backend::library::ItemService>())
        items->lookupFavorites(remoteIds, replyOn(this, std::move(done)));
}

void FavoritesController::lookup(const QStringList &remoteIds, const QJSValue &callback)
{
    lookup(remoteIds, library::jsDone(this, callback));
}

void FavoritesController::add(const QVariantMap &post, Done done)
{
    if (auto *items = service<backend::library::ItemService>())
        items->addFavorite(library::favoriteBody(post), replyOn(this, std::move(done)));
}

void FavoritesController::add(const QVariantMap &post, const QJSValue &callback)
{
    add(post, library::jsDone(this, callback));
}

void FavoritesController::remove(const QString &itemId, Done done)
{
    if (auto *items = service<backend::library::ItemService>())
        items->removeFavorite(itemId, replyOn(this, std::move(done)));
}

void FavoritesController::remove(const QString &itemId, const QJSValue &callback)
{
    remove(itemId, library::jsDone(this, callback));
}

void FavoritesController::removeAll(const QStringList &itemIds, Done done)
{
    if (auto *items = service<backend::library::ItemService>())
        items->removeFavorites(itemIds, replyOn(this, std::move(done)));
}

void FavoritesController::removeAll(const QStringList &itemIds, const QJSValue &callback)
{
    removeAll(itemIds, library::jsDone(this, callback));
}
