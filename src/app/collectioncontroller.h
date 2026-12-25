#pragma once

#include <QQmlParserStatus>

#include "backendaccess.h"

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "backend/library/search.h"
#include "libraryutil.h"

/// Backend access of one collection view (an album's contents or the favorites list): search with
/// sort, tag suggestions and item removal. Instantiate one per view:
///
///   CollectionController { id: data; kind: "album"; albumId: "..." }   // or kind: "favorites"
///   data.load(query, sort, function (r) { r.ok; r.data = {album, items, query, searched,
///                                         explanation, sort}; r.code === "NOT_FOUND" ... })
///
/// `blacklistMode` ("blur" | "hide" | "show", bind it to `Prefs.blacklistCollectionsMode`) is the
/// tag blacklist's treatment of the collection (docs/features/tag-blacklist.md): Blur marks items
/// `blacklisted` with their `blacklistTag`, Hide leaves them out. Changing it, or the blacklist
/// itself (`Backend::changed("blacklist")`), fires `contentChanged()`.
///
/// Changes arrive in two grades. Removals and item updates are patched in place:
/// `postsRemoved(ids)` (drop those rows) and `postsUpdated(items)` (replace those rows; same shape
/// as `load`'s items), and an added post arrives as `postsAdded(items)` (same shape; the view
/// places it, or reloads when its query or sort leaves the position open). Anything else (bulk
/// imports, other changes) fires `contentChanged()` (debounced) and the view reloads.
class CollectionController : public QObject, public panbooru::app::BackendClient, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_NAMED_ELEMENT(CollectionController)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(QString albumId READ albumId WRITE setAlbumId NOTIFY albumIdChanged)
    Q_PROPERTY(
        QString blacklistMode READ blacklistMode WRITE setBlacklistMode NOTIFY blacklistModeChanged)

public:
    using Done = panbooru::app::library::Done;

    explicit CollectionController(QObject *parent = nullptr);
    explicit CollectionController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    QString albumId() const { return m_albumId; }
    void setAlbumId(const QString &id);
    QString blacklistMode() const { return m_blacklistMode; }
    void setBlacklistMode(const QString &mode);

    /// Loads the collection (page data). Also notes the removal id of the page layout. `seed` picks
    /// the Random order (the same seed, the same order); the other sorts ignore it.
    Q_INVOKABLE void load(const QString &query, const QString &sort, const QJSValue &callback,
                          qint64 seed = 0);
    void load(const QString &query, const QString &sort, Done done, qint64 seed = 0);

    /// A seed for a new Random order, never `current`.
    Q_INVOKABLE double newSeed(double current) const;

    /// Tag suggestions for the typed term: `data.suggestions = [{name, count, category}]`.
    Q_INVOKABLE void suggest(const QString &pattern, const QJSValue &callback);
    void suggest(const QString &pattern, Done done);

    /// Categories from the local tag cache, no upstream lookup:
    /// `data.categories = {name: category}` ("unknown" when not cached). Colors the search field.
    Q_INVOKABLE void tagCategories(const QStringList &names, const QJSValue &callback);
    void tagCategories(const QStringList &names, Done done);

    /// Removes library items from the collection (album memberships or favorites) as one removal,
    /// which one undo restores: `data.itemIds` are those that were in it.
    Q_INVOKABLE void removeItems(const QStringList &itemIds, const QJSValue &callback);
    void removeItems(const QStringList &itemIds, Done done);

signals:
    void kindChanged();
    void albumIdChanged();
    void blacklistModeChanged();
    void contentChanged();
    void postsRemoved(const QStringList &ids);
    void postsUpdated(const QVariantList &items);
    void postsAdded(const QVariantList &items);

protected:
    void backendChanged() override;

private:
    bool isAlbum() const { return m_kind == QLatin1String("album"); }
    panbooru::backend::library::SearchBlacklist::Mode mode() const;

    QString m_kind = QStringLiteral("favorites");
    QString m_albumId;
    QString m_blacklistMode = QStringLiteral("blur");
    QTimer m_debounce;
    /// Set while a LibraryDelta of this event was patched in: the `changed` that follows it
    /// needs no reload.
    bool m_patched = false;
    /// Items removed since the last `postsRemoved`: a removal of many reaches the view at once.
    QStringList m_removed;
    void onDelta(const panbooru::backend::LibraryDelta &change);
};
