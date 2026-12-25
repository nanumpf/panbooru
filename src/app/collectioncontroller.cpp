#include "collectioncontroller.h"
#include "appcontext.h"

#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "backendaccess.h"
#include "core/exploresearch.h"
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
}

CollectionController::CollectionController(panbooru::backend::Backend *backend, QObject *parent) : CollectionController(parent)
{
    setBackend(backend);
}

void CollectionController::componentComplete()
{
    if (!appBackend())
        setBackend(panbooru::app::AppContext::backendOf(this));
}

void CollectionController::backendChanged()
{
    backend::Backend *be = appBackend();
    if (!be)
        return;
    connect(be, &backend::Backend::delta, this, &CollectionController::onDelta);
    connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("blacklist")) {
            m_debounce.start(); // collections use the current list
            return;
        }
        if (kind != QLatin1String("favorites") && kind != QLatin1String("albums")
            && kind != QLatin1String("items"))
            return;
        if (!m_patched)
            m_debounce.start();
    });
}

void CollectionController::onDelta(const backend::LibraryDelta &change)
{
    using Kind = backend::LibraryDelta::Kind;
    const bool mine = isAlbum() ? change.albumId == m_albumId : change.albumId.isEmpty();
    switch (change.kind) {
    case Kind::FavoriteRemoved:
    case Kind::AlbumItemRemoved:
        if (!mine || (isAlbum() != (change.kind == Kind::AlbumItemRemoved)))
            return; // another collection; its own `changed` may still reload this one
        if (m_removed.isEmpty())
            QTimer::singleShot(0, this, [this] { emit postsRemoved(std::exchange(m_removed, {})); });
        m_removed.append(change.itemId);
        break;
    case Kind::ItemUpdated:
        if (auto *items = service<backend::library::ItemService>())
            items->itemsById({change.itemId}, mode(),
                             replyOn(this, [this, id = change.itemId](const Result &r) {
                                 const QVariantList rows =
                                     r.data.toObject().value("items").toArray().toVariantList();
                                 if (r.ok && !rows.isEmpty())
                                     emit postsUpdated(rows);
                                 else if (r.ok && m_blacklistMode == QLatin1String("hide"))
                                     emit postsRemoved({id}); // its new tags are blacklisted
                             }));
        break;
    case Kind::FavoriteAdded:
    case Kind::AlbumItemAdded:
        if (!mine || (isAlbum() != (change.kind == Kind::AlbumItemAdded)))
            return; // another collection; its own `changed` may still reload this one
        // The view decides where the post goes (it knows its query and sort), or reloads.
        if (auto *items = service<backend::library::ItemService>())
            items->itemsById(
                {change.itemId}, mode(), replyOn(this, [this](const Result &r) {
                    const QVariantList rows =
                        r.data.toObject().value("items").toArray().toVariantList();
                    if (r.ok && !rows.isEmpty())
                        emit postsAdded(rows);
                    else
                        m_debounce.start(); // not readable here (e.g. hidden in safe mode): reload
                }));
        break;
    default:
        return;
    }
    // The coarse `changed` of this same event is covered.
    m_patched = true;
    QTimer::singleShot(0, this, [this] { m_patched = false; });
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

void CollectionController::setBlacklistMode(const QString &mode)
{
    if (m_blacklistMode == mode)
        return;
    m_blacklistMode = mode;
    emit blacklistModeChanged();
    if (appBackend())
        m_debounce.start();
}

backend::library::SearchBlacklist::Mode CollectionController::mode() const
{
    return backend::library::SearchBlacklist::modeFromString(m_blacklistMode);
}

void CollectionController::load(const QString &query, const QString &sort, Done done, qint64 seed)
{
    // Every load also refreshes the undoable removal (it used to ride along in the page layout).
    const auto shape = [](const QJsonObject &page, const QString &itemsKey, bool album) {
        QJsonObject data{{"query", page.value("query")},
                         {"searched", page.value("searched")},
                         {"explanation", page.value("explanation")},
                         {"sort", page.value("sort")},
                         {"items", page.value(itemsKey)}};
        if (album)
            data.insert(QStringLiteral("album"), page.value("album"));
        return data;
    };
    auto finish = [done = std::move(done), shape](const Result &r, const QString &itemsKey,
                                                  bool album) {
        if (!r.ok) {
            done(r);
            return;
        }
        Result out = r;
        out.data = shape(r.data.toObject(), itemsKey, album);
        done(out);
    };
    if (isAlbum()) {
        service<backend::AlbumService>()->albumPage(
            m_albumId, query, sort, seed, mode(),
            replyOn(this, [finish](const Result &r) { finish(r, QStringLiteral("posts"), true); }));
        return;
    }
    if (auto *items = service<backend::library::ItemService>())
        items->favoritesPage(query, sort, seed, mode(), replyOn(this, [finish](const Result &r) {
                                 finish(r, QStringLiteral("favorites"), false);
                             }));
}

void CollectionController::load(const QString &query, const QString &sort, const QJSValue &callback,
                                qint64 seed)
{
    load(query, sort, library::jsDone(this, callback), seed);
}

double CollectionController::newSeed(double current) const
{
    double seed = panbooru::core::newRandomSeed();
    while (seed == current)
        seed = panbooru::core::newRandomSeed();
    return seed;
}

void CollectionController::suggest(const QString &pattern, Done done)
{
    if (isAlbum()) {
        service<backend::AlbumService>()->albumSuggestions(m_albumId, pattern,
                                                           replyOn(this, std::move(done)));
        return;
    }
    if (auto *items = service<backend::library::ItemService>())
        items->favoriteSuggestions(pattern, replyOn(this, std::move(done)));
}

void CollectionController::suggest(const QString &pattern, const QJSValue &callback)
{
    suggest(pattern, library::jsDone(this, callback));
}

void CollectionController::tagCategories(const QStringList &names, Done done)
{
    if (auto *items = service<backend::library::ItemService>())
        items->cachedTagCategories(names, replyOn(this, std::move(done)));
}

void CollectionController::tagCategories(const QStringList &names, const QJSValue &callback)
{
    tagCategories(names, library::jsDone(this, callback));
}

void CollectionController::removeItems(const QStringList &itemIds, Done done)
{
    if (isAlbum()) {
        service<backend::AlbumService>()->removeAlbumItems(m_albumId, itemIds,
                                                           replyOn(this, std::move(done)));
        return;
    }
    if (auto *items = service<backend::library::ItemService>())
        items->removeFavorites(itemIds, replyOn(this, std::move(done)));
}

void CollectionController::removeItems(const QStringList &itemIds, const QJSValue &callback)
{
    removeItems(itemIds, library::jsDone(this, callback));
}
