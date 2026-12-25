#include "albumscontroller.h"
#include "appcontext.h"

#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "backendaccess.h"
#include "backend/jobs/collectionimportservice.h"
#include "removalscontroller.h"

#include <QJsonArray>
#include <QJsonObject>
#include <memory>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;

namespace
{

QStringList slotIds(const QVariantList &coverIds)
{
    QStringList out;
    for (const QVariant &slot : coverIds)
        out.append(slot.toString());
    return out;
}
} // namespace

AlbumsModel::AlbumsModel(QObject *parent)
    : VariantMapListModel({"id", "name", "itemCount", "createdAt", "updatedAt", "pinned", "pinOrder",
                           "temporary", "temporaryOpenedAt", "cover", "showInSafeMode"},
                          parent)
{
}

AlbumsController::AlbumsController(QObject *parent)
    : QObject(parent), m_model(new AlbumsModel(this))
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, [this] {
        refresh([](const Result &) {});
        emit contentChanged();
    });
}

AlbumsController::AlbumsController(panbooru::backend::Backend *backend, QObject *parent) : AlbumsController(parent)
{
    setBackend(backend);
}

AlbumsController *AlbumsController::create(QQmlEngine *engine, QJSEngine *)
{
    return new AlbumsController(panbooru::app::AppContext::backendOf(engine));
}

void AlbumsController::backendChanged()
{
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, &AlbumsController::onBackendChanged);
}

void AlbumsController::onBackendChanged(const QString &kind)
{
    // "blacklist": covers mark blacklisted faces with the current list.
    if (kind == QLatin1String("albums") || kind == QLatin1String("items") ||
        kind == QLatin1String("blacklist"))
        m_debounce.start();
}

void AlbumsController::setAlbums(const QVariantList &albums)
{
    if (m_albums == albums && m_loaded)
        return;
    m_albums = albums;
    m_loaded = true;
    m_model->setRows(albums);
    emit albumsChanged();
}

void AlbumsController::apply(const QJsonObject &data)
{
    if (data.contains(QStringLiteral("albums")))
        setAlbums(data.value(QStringLiteral("albums")).toArray().toVariantList());
    if (data.value(QStringLiteral("album")).isObject()) {
        const QVariantMap album = data.value(QStringLiteral("album")).toObject().toVariantMap();
        QVariantList next;
        for (const QVariant &a : std::as_const(m_albums))
            if (a.toMap().value(QStringLiteral("id")) != album.value(QStringLiteral("id")))
                next.append(a);
        next.append(album);
        setAlbums(next);
    }
    if (data.value(QStringLiteral("albumSidebar")).isObject()) {
        const QVariantMap sidebar = data.value(QStringLiteral("albumSidebar")).toObject().toVariantMap();
        if (sidebar != m_sidebar) {
            m_sidebar = sidebar;
            emit albumSidebarChanged();
        }
    }
}

void AlbumsController::refresh(Done done)
{
    albumService()->listAlbums(replyOn(this, [this, done = std::move(done)](const Result &r) {
        if (r.ok) {
            apply(r.data.toObject());
            emit albumsLoaded();
        }
        done(r);
    }));
}

void AlbumsController::refresh(const QJSValue &callback)
{
    refresh(library::jsDone(this, callback));
}

void AlbumsController::open(const QString &id, Done done)
{
    albumService()->openTemporaryAlbum(
        id, replyOn(this, [this, done = std::move(done)](const Result &r) {
            if (r.ok)
                apply(r.data.toObject());
            done(r);
        }));
}

void AlbumsController::open(const QString &id, const QJSValue &callback)
{
    open(id, library::jsDone(this, callback));
}

void AlbumsController::close(const QString &id, Done done)
{
    albumService()->closeTemporaryAlbum(
        id, replyOn(this, [this, done = std::move(done)](const Result &r) {
            if (r.ok)
                apply(r.data.toObject());
            done(r);
        }));
}

void AlbumsController::close(const QString &id, const QJSValue &callback)
{
    close(id, library::jsDone(this, callback));
}

void AlbumsController::pin(const QString &id, bool pinned, int position, bool keepOpen, Done done)
{
    albumService()->pinAlbum(id, pinned, position, keepOpen,
                       replyOn(this, [this, done = std::move(done)](const Result &r) {
                           if (r.ok)
                               apply(r.data.toObject());
                           done(r);
                       }));
}

void AlbumsController::pin(const QString &id, bool pinned, int position, bool keepOpen,
                           const QJSValue &callback)
{
    pin(id, pinned, position, keepOpen, library::jsDone(this, callback));
}

void AlbumsController::createAlbum(const QString &name, Done done)
{
    albumService()->createAlbum(name, replyOn(this, std::move(done)));
}

void AlbumsController::createAlbum(const QString &name, const QJSValue &callback)
{
    createAlbum(name, library::jsDone(this, callback));
}

void AlbumsController::rename(const QString &id, const QString &name, Done done)
{
    albumService()->renameAlbum(id, name, replyOn(this, std::move(done)));
}

void AlbumsController::rename(const QString &id, const QString &name, const QJSValue &callback)
{
    rename(id, name, library::jsDone(this, callback));
}

void AlbumsController::remove(const QString &id, Done done)
{
    albumService()->deleteAlbum(id, replyOn(this, std::move(done)));
}

void AlbumsController::remove(const QString &id, const QJSValue &callback)
{
    remove(id, library::jsDone(this, callback));
}

void AlbumsController::setCover(const QString &id, const QVariantList &coverIds, Done done)
{
    albumService()->setAlbumCover(id, slotIds(coverIds), replyOn(this, std::move(done)));
}

void AlbumsController::setCover(const QString &id, const QVariantList &coverIds,
                                const QJSValue &callback)
{
    setCover(id, coverIds, library::jsDone(this, callback));
}

void AlbumsController::setShowInSafeMode(const QString &id, bool show, Done done)
{
    albumService()->setAlbumShownInSafeMode(id, show, replyOn(this, std::move(done)));
}

void AlbumsController::setShowInSafeMode(const QString &id, bool show, const QJSValue &callback)
{
    setShowInSafeMode(id, show, library::jsDone(this, callback));
}

void AlbumsController::addPost(const QString &albumId, const QVariantMap &post, Done done)
{
    albumService()->addAlbumItem(albumId, library::dropBody(post), replyOn(this, std::move(done)));
}

void AlbumsController::addPost(const QString &albumId, const QVariantMap &post,
                               const QJSValue &callback)
{
    addPost(albumId, post, library::jsDone(this, callback));
}

void AlbumsController::removeItem(const QString &albumId, const QString &itemId, Done done)
{
    albumService()->removeAlbumItem(albumId, itemId, replyOn(this, std::move(done)));
}

void AlbumsController::removeItem(const QString &albumId, const QString &itemId,
                                  const QJSValue &callback)
{
    removeItem(albumId, itemId, library::jsDone(this, callback));
}

void AlbumsController::takeBackItem(const QString &albumId, const QString &itemId,
                                    const QJSValue &callback)
{
    albumService()->takeBackAlbumItem(albumId, itemId,
                                      replyOn(this, library::jsDone(this, callback)));
}

void AlbumsController::addPosts(const QString &target, const QVariantList &posts,
                                std::function<void(int, int)> done)
{
    const int total = int(posts.size());
    if (total == 0) {
        QMetaObject::invokeMethod(this, [done] { if (done) done(0, 0); }, Qt::QueuedConnection);
        return;
    }
    auto join = library::joinResults(total, [done, total](const QList<Result> &all) {
        int ok = 0;
        for (const Result &r : all)
            ok += r.ok ? 1 : 0;
        if (done)
            done(ok, total);
    });
    const bool favorites = target == QLatin1String("favorites");
    auto *items = service<backend::library::ItemService>();
    for (const QVariant &post : posts) {
        if (favorites) {
            if (items)
                items->addFavorite(library::dropBody(post.toMap()), replyOn(this, join));
        } else {
            albumService()->addAlbumItem(target, library::dropBody(post.toMap()),
                                         replyOn(this, join));
        }
    }
}

void AlbumsController::addPosts(const QString &target, const QVariantList &posts,
                                const QJSValue &callback)
{
    addPosts(target, posts, [this, callback](int ok, int total) {
        library::callJs(this, callback, {ok, total});
    });
}

void AlbumsController::importInto(const QVariantMap &body, Done done)
{
    if (auto *imports = service<backend::CollectionImportService>())
        imports->create(QJsonObject::fromVariantMap(body), replyOn(this, std::move(done)));
}

void AlbumsController::importInto(const QVariantMap &body, const QJSValue &callback)
{
    importInto(body, library::jsDone(this, callback));
}

void AlbumsController::importIntoNewAlbum(const QString &name, const QVariantMap &body, Done done)
{
    QJsonObject request = QJsonObject::fromVariantMap(body);
    auto *imports = service<backend::CollectionImportService>();
    std::optional<Result> refused =
        imports ? imports->refusal(request)
                : std::optional<Result>(
                      Result::internal(QStringLiteral("Imports are not available")));
    if (refused) {
        QMetaObject::invokeMethod(
            this, [done, r = *refused] { done(r); }, Qt::QueuedConnection);
        return;
    }
    createAlbum(name, [this, request, done](const Result &created) mutable {
        auto *imports = service<backend::CollectionImportService>();
        if (!created.ok || !imports) {
            done(created.ok ? Result::internal(QStringLiteral("Imports are not available"))
                            : created);
            return;
        }
        const QString albumId = created.data.toObject().value("id").toString();
        request.insert(QStringLiteral("albumId"), albumId);
        imports->create(request, replyOn(this, [this, albumId, done](const Result &r) {
                            if (r.ok) {
                                done(r);
                                return;
                            }
                            albumService()->discardAlbum(
                                albumId, replyOn(this, [done, r](const Result &) { done(r); }));
                        }));
    });
}

void AlbumsController::importIntoNewAlbum(const QString &name, const QVariantMap &body,
                                          const QJSValue &callback)
{
    importIntoNewAlbum(name, body, library::jsDone(this, callback));
}

void AlbumsController::loadPage(Done done)
{
    albumService()->albumsPage(replyOn(this, [this, done = std::move(done)](const Result &r) {
        if (r.ok)
            apply(r.data.toObject());
        done(r);
    }));
}

void AlbumsController::loadPage(const QJSValue &callback)
{
    loadPage(library::jsDone(this, callback));
}

backend::AlbumService *AlbumsController::albumService() const
{
    return service<backend::AlbumService>();
}
