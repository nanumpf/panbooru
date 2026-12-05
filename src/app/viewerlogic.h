#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

/// `ViewerLogic` QML singleton: the viewer's navigation decisions (core/viewernav), taking the
/// viewer's post maps as they are.
///   step(posts, currentId, delta)   -> index, -1 at the ends
///   stepUnblurred(posts, currentId, delta, revealed) -> index like `step`, stepping over posts
///                                   that are blurred (`blacklisted` and not in `revealed`, a map
///                                   id -> true of posts shown with Show on the page)
///   isBlurred(post, revealed)       -> bool
///   wantsMore(index, count)         -> bool: ask the host to load more posts
///   afterRemoval(posts, removedId)  -> {nextId, direction}
///   downloadName(post), externalUrl(post)
class ViewerLogic : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit ViewerLogic(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE int indexOfId(const QVariantList &posts, const QString &id) const;
    Q_INVOKABLE int step(const QVariantList &posts, const QString &currentId, int delta) const;
    Q_INVOKABLE int stepUnblurred(const QVariantList &posts, const QString &currentId, int delta,
                                  const QVariantMap &revealed) const;
    Q_INVOKABLE bool isBlurred(const QVariantMap &post, const QVariantMap &revealed) const;
    Q_INVOKABLE bool wantsMore(int index, int count) const;
    Q_INVOKABLE QVariantMap afterRemoval(const QVariantList &posts, const QString &removedId) const;
    Q_INVOKABLE QString downloadName(const QVariantMap &post) const;
    Q_INVOKABLE QString externalUrl(const QVariantMap &post) const;

    static QStringList idsOf(const QVariantList &posts);
};
