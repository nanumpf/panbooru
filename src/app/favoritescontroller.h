#pragma once

#include "backendaccess.h"

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantMap>

#include "libraryutil.h"

/// Favorites of the library. Singleton `FavoritesController`. (The reactive per-post cache for
/// galleries is the `Favorites` QML singleton, built on these calls.)
///
///   lookup(remoteIds, cb)   cb({ok, data: {favorites: [{remoteId, itemId}]}})
///   add(post, cb)           post: {remoteId|id, tags, width, height, mediaRef, rating, score,
///                           fileSize, postedAt}; cb({ok, data: {itemId}})
///   remove(itemId, cb)      unfavorite by library item id
///   removeAll(itemIds, cb)  unfavorite several as one removal (one undo restores them all);
///                           cb({ok, data: {itemIds}}) with those that were favorites
///   favoritesChanged()      debounced `Backend::changed("favorites")`
class FavoritesController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(FavoritesController)
    QML_SINGLETON

public:
    using Done = panbooru::app::library::Done;

    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit FavoritesController(QObject *parent);
    explicit FavoritesController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    /// The engine's backend (AppContext).
    static FavoritesController *create(QQmlEngine *engine, QJSEngine *);

    Q_INVOKABLE void lookup(const QStringList &remoteIds, const QJSValue &callback = QJSValue());
    void lookup(const QStringList &remoteIds, Done done);
    Q_INVOKABLE void add(const QVariantMap &post, const QJSValue &callback = QJSValue());
    void add(const QVariantMap &post, Done done);
    Q_INVOKABLE void remove(const QString &itemId, const QJSValue &callback = QJSValue());
    void remove(const QString &itemId, Done done);
    Q_INVOKABLE void removeAll(const QStringList &itemIds, const QJSValue &callback = QJSValue());
    void removeAll(const QStringList &itemIds, Done done);

signals:
    /// Favorites changed in bulk (an import, an undo): cached favorite flags are stale.
    void favoritesChanged();
    /// One post became (`on`) or stopped being a favorite.
    void favoriteChanged(const QString &remoteId, const QString &itemId, bool on);

protected:
    void backendChanged() override;

private:
    QTimer m_debounce;
    bool m_patched = false; ///< The `changed` of this event was covered by favoriteChanged.
};
