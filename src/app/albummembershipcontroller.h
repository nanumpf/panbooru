#pragma once

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "libraryutil.h"

/// Which albums hold which posts, and adding/removing posts to/from an album in bulk
/// (the backend half of `QuickAlbum` and the album picker). Singleton `AlbumMembershipController`.
///
/// Posts are drag posts (`QuickAlbum.dragPost`): {remoteId, tags, width, height, mediaRef, rating,
/// score, fileSize, postedAt, itemId}.
///
///   lookup(albumId, remoteIds, cb)       cb({ok, data: {members: [remoteId]}})
///   loadChoices(posts, cb)               cb({albums, memberships: [{albumId, itemId}]}) or cb(null)
///   applyChoice(albumId, posts, memberships, cb)   cb("add" | "remove" | "failed" | "noop"):
///       removes the posts from the album when all are in it, else adds the missing ones
///   membershipChanged()                  debounced `Backend::changed("albums")`
class AlbumMembershipController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AlbumMembershipController)
    QML_SINGLETON

public:
    using Done = panbooru::app::library::Done;

    explicit AlbumMembershipController(QObject *parent = nullptr);

    Q_INVOKABLE void lookup(const QString &albumId, const QStringList &remoteIds,
                            const QJSValue &callback = QJSValue());
    void lookup(const QString &albumId, const QStringList &remoteIds, Done done);

    Q_INVOKABLE void loadChoices(const QVariantList &posts, const QJSValue &callback);
    /// `ok == false` when the album list could not be read.
    void loadChoices(const QVariantList &posts,
                     std::function<void(bool ok, const QVariantList &albums,
                                        const QVariantList &memberships)> done);

    Q_INVOKABLE void applyChoice(const QString &albumId, const QVariantList &posts,
                                 const QVariantList &memberships, const QJSValue &callback);
    void applyChoice(const QString &albumId, const QVariantList &posts,
                     const QVariantList &memberships, std::function<void(const QString &)> done);

signals:
    void membershipChanged();

private:
    QTimer m_debounce;
};
