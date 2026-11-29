#pragma once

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
///   favoritesChanged()      debounced `Backend::changed("favorites")`
class FavoritesController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(FavoritesController)
    QML_SINGLETON

public:
    using Done = panbooru::app::library::Done;

    explicit FavoritesController(QObject *parent = nullptr);

    Q_INVOKABLE void lookup(const QStringList &remoteIds, const QJSValue &callback = QJSValue());
    void lookup(const QStringList &remoteIds, Done done);
    Q_INVOKABLE void add(const QVariantMap &post, const QJSValue &callback = QJSValue());
    void add(const QVariantMap &post, Done done);
    Q_INVOKABLE void remove(const QString &itemId, const QJSValue &callback = QJSValue());
    void remove(const QString &itemId, Done done);

signals:
    void favoritesChanged();

private:
    QTimer m_debounce;
};
