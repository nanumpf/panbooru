#include "albumscontroller.h"

#include "backendaccess.h"
#include "backend/library/itemservice.h"
#include "removalscontroller.h"

#include <QJsonArray>
#include <QJsonObject>
#include <memory>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;

namespace
{
const QString kAlbums = QStringLiteral("/api/library/albums");

QString albumPath(const QString &id)
{
    return kAlbums + QLatin1Char('/') + encodeSegment(id);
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
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, &AlbumsController::onBackendChanged);
}

void AlbumsController::onBackendChanged(const QString &kind)
{
    if (kind == QLatin1String("albums") || kind == QLatin1String("items"))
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
    dispatch(this, QStringLiteral("GET"), kAlbums, QJsonValue::Undefined,
             [this, done = std::move(done)](const Result &r) {
                 if (r.ok) {
                     apply(r.data.toObject());
                     emit albumsLoaded();
                 }
                 done(r);
             });
}

void AlbumsController::refresh(const QJSValue &callback)
{
    refresh(library::jsDone(this, callback));
}

void AlbumsController::open(const QString &id, Done done)
{
    dispatch(this, QStringLiteral("POST"), albumPath(id) + QStringLiteral("/open"),
             QJsonValue::Undefined, [this, done = std::move(done)](const Result &r) {
                 if (r.ok)
                     apply(r.data.toObject());
                 done(r);
             });
}

void AlbumsController::open(const QString &id, const QJSValue &callback)
{
    open(id, library::jsDone(this, callback));
}

void AlbumsController::close(const QString &id, Done done)
{
    dispatch(this, QStringLiteral("DELETE"), albumPath(id) + QStringLiteral("/open"),
             QJsonValue::Undefined, [this, done = std::move(done)](const Result &r) {
                 if (r.ok)
                     apply(r.data.toObject());
                 done(r);
             });
}

void AlbumsController::close(const QString &id, const QJSValue &callback)
{
    close(id, library::jsDone(this, callback));
}

void AlbumsController::pin(const QString &id, bool pinned, int position, bool keepOpen, Done done)
{
    QJsonObject body{{"pinned", pinned}};
    if (position >= 0)
        body.insert(QStringLiteral("position"), position);
    if (keepOpen)
        body.insert(QStringLiteral("keepOpen"), true);
    dispatch(this, QStringLiteral("POST"), albumPath(id) + QStringLiteral("/pin"), body,
             [this, done = std::move(done)](const Result &r) {
                 if (r.ok)
                     apply(r.data.toObject());
                 done(r);
             });
}

void AlbumsController::pin(const QString &id, bool pinned, int position, bool keepOpen,
                           const QJSValue &callback)
{
    pin(id, pinned, position, keepOpen, library::jsDone(this, callback));
}

void AlbumsController::create(const QString &name, Done done)
{
    dispatch(this, QStringLiteral("POST"), kAlbums, QJsonObject{{"name", name}}, std::move(done));
}

void AlbumsController::create(const QString &name, const QJSValue &callback)
{
    create(name, library::jsDone(this, callback));
}

void AlbumsController::rename(const QString &id, const QString &name, Done done)
{
    dispatch(this, QStringLiteral("POST"), albumPath(id) + QStringLiteral("/name"),
             QJsonObject{{"name", name}}, std::move(done));
}

void AlbumsController::rename(const QString &id, const QString &name, const QJSValue &callback)
{
    rename(id, name, library::jsDone(this, callback));
}

void AlbumsController::remove(const QString &id, Done done)
{
    dispatch(this, QStringLiteral("DELETE"), albumPath(id), QJsonValue::Undefined, std::move(done));
}

void AlbumsController::remove(const QString &id, const QJSValue &callback)
{
    remove(id, library::jsDone(this, callback));
}

void AlbumsController::setCover(const QString &id, const QVariantList &coverIds, Done done)
{
    QJsonArray array;
    for (const QVariant &slot : coverIds) {
        const QString s = slot.toString();
        array.append(s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s));
    }
    dispatch(this, QStringLiteral("PUT"), albumPath(id) + QStringLiteral("/cover"),
             QJsonObject{{"slots", array}}, std::move(done));
}

void AlbumsController::setCover(const QString &id, const QVariantList &coverIds,
                                const QJSValue &callback)
{
    setCover(id, coverIds, library::jsDone(this, callback));
}

void AlbumsController::setShowInSafeMode(const QString &id, bool show, Done done)
{
    dispatch(this, QStringLiteral("POST"), albumPath(id) + QStringLiteral("/show-in-safe-mode"),
             QJsonObject{{"showInSafeMode", show}}, std::move(done));
}

void AlbumsController::setShowInSafeMode(const QString &id, bool show, const QJSValue &callback)
{
    setShowInSafeMode(id, show, library::jsDone(this, callback));
}

void AlbumsController::addPost(const QString &albumId, const QVariantMap &post, Done done)
{
    dispatch(this, QStringLiteral("POST"), albumPath(albumId) + QStringLiteral("/items"),
             library::dropBody(post), std::move(done));
}

void AlbumsController::addPost(const QString &albumId, const QVariantMap &post,
                               const QJSValue &callback)
{
    addPost(albumId, post, library::jsDone(this, callback));
}

void AlbumsController::removeItem(const QString &albumId, const QString &itemId, Done done)
{
    dispatch(this, QStringLiteral("DELETE"),
             albumPath(albumId) + QStringLiteral("/items/") + encodeSegment(itemId),
             QJsonValue::Undefined, std::move(done));
}

void AlbumsController::removeItem(const QString &albumId, const QString &itemId,
                                  const QJSValue &callback)
{
    removeItem(albumId, itemId, library::jsDone(this, callback));
}

void AlbumsController::addPosts(const QString &target, const QVariantList &posts,
                                std::function<void(int, int)> done)
{
    const int total = int(posts.size());
    if (total == 0) {
        QMetaObject::invokeMethod(this, [done] { if (done) done(0, 0); }, Qt::QueuedConnection);
        return;
    }
    const bool favorites = target == QLatin1String("favorites");
    const QString path = favorites ? QString() : albumPath(target) + QStringLiteral("/items");
    auto join = library::joinResults(total, [done, total](const QList<Result> &all) {
        int ok = 0;
        for (const Result &r : all)
            ok += r.ok ? 1 : 0;
        if (done)
            done(ok, total);
    });
    auto *items = service<backend::library::ItemService>();
    for (const QVariant &post : posts) {
        if (favorites && items)
            items->addFavorite(library::dropBody(post.toMap()), replyOn(this, join));
        else
            dispatch(this, QStringLiteral("POST"), path, library::dropBody(post.toMap()), join);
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
    dispatch(this, QStringLiteral("POST"), QStringLiteral("/api/library/imports"),
             QJsonObject::fromVariantMap(body), std::move(done));
}

void AlbumsController::importInto(const QVariantMap &body, const QJSValue &callback)
{
    importInto(body, library::jsDone(this, callback));
}

void AlbumsController::loadPage(Done done)
{
    dispatch(this, QStringLiteral("PAGEDATA"), QStringLiteral("/albums"), QJsonValue::Undefined,
             [this, done = std::move(done)](const Result &r) {
                 if (!r.ok) {
                     done(r);
                     return;
                 }
                 const QJsonObject root = r.data.toObject();
                 const QJsonObject layout = root.value(QStringLiteral("layout")).toObject();
                 const QJsonObject page = root.value(QStringLiteral("page")).toObject();
                 apply(layout);
                 apply(page);
                 RemovalsController::instance()->noteLayout(layout.toVariantMap());
                 Result out = r;
                 out.data = page;
                 done(out);
             });
}

void AlbumsController::loadPage(const QJSValue &callback)
{
    loadPage(library::jsDone(this, callback));
}
