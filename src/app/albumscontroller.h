#pragma once

#include "backendaccess.h"

namespace panbooru::backend
{
class AlbumService;
}

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "libraryutil.h"

/// Rows of the album list; roles mirror the album maps of `AlbumService::listAlbums`.
class AlbumsModel : public panbooru::app::library::VariantMapListModel
{
    Q_OBJECT
    QML_ANONYMOUS
public:
    explicit AlbumsModel(QObject *parent = nullptr);
};

/// Albums and the sidebar's album lists. Singleton `AlbumsController`.
///
/// State (kept fresh from `Backend::changed("albums"|"items")`, no polling):
///   albums         list of album maps {id, name, itemCount, createdAt, updatedAt, pinned, pinOrder,
///                  temporary, temporaryOpenedAt, cover, showInSafeMode}
///   albumSidebar   {temporary: [ids], pinned: [ids]}
///   model          the same rows as an AlbumsModel
///   contentChanged()  emitted (debounced) whenever the backend reports album/item changes; pages
///                  that show album data reload from it.
///
/// Every operation takes an optional JS callback that receives `{ok, data, code, message}`
/// and has a C++ overload taking a `Done` (used by tests and other controllers).
class AlbumsController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AlbumsController)
    QML_SINGLETON
    Q_PROPERTY(QVariantList albums READ albums NOTIFY albumsChanged)
    Q_PROPERTY(QVariantMap albumSidebar READ albumSidebar NOTIFY albumSidebarChanged)
    Q_PROPERTY(AlbumsModel *model READ model CONSTANT)
    Q_PROPERTY(bool loaded READ loaded NOTIFY albumsChanged)

public:
    using Done = panbooru::app::library::Done;

    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit AlbumsController(QObject *parent);
    explicit AlbumsController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    /// The engine's backend (AppContext).
    static AlbumsController *create(QQmlEngine *engine, QJSEngine *);

    QVariantList albums() const { return m_albums; }
    QVariantMap albumSidebar() const { return m_sidebar; }
    AlbumsModel *model() const { return m_model; }
    bool loaded() const { return m_loaded; }

    /// Reloads `albums`/`albumSidebar` (AlbumService::listAlbums).
    Q_INVOKABLE void refresh(const QJSValue &callback = QJSValue());
    void refresh(Done done);

    Q_INVOKABLE void open(const QString &id, const QJSValue &callback = QJSValue());
    void open(const QString &id, Done done);
    /// Closes a temporary album's sidebar entry.
    Q_INVOKABLE void close(const QString &id, const QJSValue &callback = QJSValue());
    void close(const QString &id, Done done);
    /// `position < 0` appends; unpinning with `keepOpen` leaves a temporary entry.
    Q_INVOKABLE void pin(const QString &id, bool pinned, int position = -1, bool keepOpen = false,
                         const QJSValue &callback = QJSValue());
    void pin(const QString &id, bool pinned, int position, bool keepOpen, Done done);

    /// `data.id` is the new album's id.
    Q_INVOKABLE void createAlbum(const QString &name, const QJSValue &callback = QJSValue());
    void createAlbum(const QString &name, Done done);
    Q_INVOKABLE void rename(const QString &id, const QString &name,
                            const QJSValue &callback = QJSValue());
    void rename(const QString &id, const QString &name, Done done);
    Q_INVOKABLE void remove(const QString &id, const QJSValue &callback = QJSValue());
    void remove(const QString &id, Done done);
    /// `slots` are item ids (null/empty for an unset slot).
    Q_INVOKABLE void setCover(const QString &id, const QVariantList &coverIds,
                              const QJSValue &callback = QJSValue());
    void setCover(const QString &id, const QVariantList &coverIds, Done done);
    /// Marks an album "Show in safe mode"; `data` is the album map. Only possible in a normal
    /// workspace: a safe workspace replies `SAFE_MODE`. The list follows via
    /// `Backend::changed("albums")`.
    Q_INVOKABLE void setShowInSafeMode(const QString &id, bool show,
                                       const QJSValue &callback = QJSValue());
    void setShowInSafeMode(const QString &id, bool show, Done done);

    /// Adds one post (a drag/library post map, see `QuickAlbum.dragPost`) to an album.
    Q_INVOKABLE void addPost(const QString &albumId, const QVariantMap &post,
                             const QJSValue &callback = QJSValue());
    void addPost(const QString &albumId, const QVariantMap &post, Done done);
    Q_INVOKABLE void removeItem(const QString &albumId, const QString &itemId,
                                const QJSValue &callback = QJSValue());
    void removeItem(const QString &albumId, const QString &itemId, Done done);
    /// Takes back an add: unlike `removeItem` it opens no removal and leaves an open one alone.
    Q_INVOKABLE void takeBackItem(const QString &albumId, const QString &itemId,
                                  const QJSValue &callback = QJSValue());

    /// Adds dropped posts to "favorites" or an album id. `callback(okCount, total)`.
    Q_INVOKABLE void addPosts(const QString &target, const QVariantList &posts,
                              const QJSValue &callback = QJSValue());
    void addPosts(const QString &target, const QVariantList &posts,
                  std::function<void(int ok, int total)> done);

    /// Starts a background import of a query/selection into an album
    /// (`CollectionImportService::create` with a body built by `Selection.importRequest`).
    Q_INVOKABLE void importInto(const QVariantMap &body, const QJSValue &callback = QJSValue());
    void importInto(const QVariantMap &body, Done done);
    /// Creates the album `name` and imports `body` (an import request without `albumId`) into
    /// it. A request the import service refuses up front (`CollectionImportService::refusal`)
    /// creates no album; when the import is refused once the album exists, the album is taken back
    /// (it opens no removal). The reply is the import's (or the album's, when it could not be created).
    Q_INVOKABLE void importIntoNewAlbum(const QString &name, const QVariantMap &body,
                                        const QJSValue &callback = QJSValue());
    void importIntoNewAlbum(const QString &name, const QVariantMap &body, Done done);

    /// Page data of the albums grid: `data` is `{albums, albumSidebar, albumPosts}` (`albumPosts`:
    /// album id -> library posts for the cover editor). Also refreshes the removal id.
    Q_INVOKABLE void loadPage(const QJSValue &callback = QJSValue());
    void loadPage(Done done);

signals:
    void albumsChanged();
    void albumSidebarChanged();
    /// After a successful `refresh`.
    void albumsLoaded();
    void contentChanged();

protected:
    void backendChanged() override;
    panbooru::backend::AlbumService *albumService() const;

private:
    void apply(const QJsonObject &data);
    void setAlbums(const QVariantList &albums);
    void onBackendChanged(const QString &kind);

    QVariantList m_albums;
    QVariantMap m_sidebar{{"temporary", QVariantList()}, {"pinned", QVariantList()}};
    AlbumsModel *m_model;
    QTimer m_debounce;
    bool m_loaded = false;
};
