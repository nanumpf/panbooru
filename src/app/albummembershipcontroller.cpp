#include "albummembershipcontroller.h"
#include "appcontext.h"

#include "backend/library/albumservice.h"
#include "backendaccess.h"
#include "core/selection.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <memory>

using namespace panbooru::app;
namespace backend = panbooru::backend;
using panbooru::backend::Result;
using panbooru::core::DragPost;

namespace
{
DragPost dragFrom(const QVariantMap &map)
{
    DragPost post;
    post.remoteId = map.value("remoteId").toString();
    post.tags = map.value("tags").toStringList();
    post.width = map.value("width").toDouble();
    post.height = map.value("height").toDouble();
    post.mediaRef = map.value("mediaRef").toString();
    post.previewRef = map.value("previewRef").toString();
    post.rating = map.value("rating").toString();
    auto number = [&](const char *key) -> std::optional<double> {
        const QVariant v = map.value(QLatin1String(key));
        if (!v.isValid() || v.isNull())
            return std::nullopt;
        return v.toDouble();
    };
    post.score = number("score");
    post.fileSize = number("fileSize");
    post.postedAt = number("postedAt");
    post.itemId = map.value("itemId").toString();
    return post;
}

} // namespace

AlbumMembershipController::AlbumMembershipController(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(40);
    connect(&m_debounce, &QTimer::timeout, this, &AlbumMembershipController::membershipChanged);
}

AlbumMembershipController::AlbumMembershipController(panbooru::backend::Backend *backend, QObject *parent) : AlbumMembershipController(parent)
{
    setBackend(backend);
}

AlbumMembershipController *AlbumMembershipController::create(QQmlEngine *engine, QJSEngine *)
{
    return new AlbumMembershipController(panbooru::app::AppContext::backendOf(engine));
}

void AlbumMembershipController::backendChanged()
{
    if (backend::Backend *be = appBackend())
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            if (kind == QLatin1String("albums"))
                m_debounce.start();
        });
}

void AlbumMembershipController::lookup(const QString &albumId, const QStringList &remoteIds,
                                       Done done)
{
    albumService()->albumLookup(albumId, remoteIds, replyOn(this, std::move(done)));
}

void AlbumMembershipController::lookup(const QString &albumId, const QStringList &remoteIds,
                                       const QJSValue &callback)
{
    lookup(albumId, remoteIds, library::jsDone(this, callback));
}

void AlbumMembershipController::loadChoices(
    const QVariantList &posts,
    std::function<void(bool, const QVariantList &, const QVariantList &)> done)
{
    albumService()->listAlbums(
        replyOn(this, [this, posts, done = std::move(done)](const Result &list) {
            if (!list.ok) {
                done(false, {}, {});
                return;
            }
            const QVariantList albums =
                list.data.toObject().value(QStringLiteral("albums")).toArray().toVariantList();
            QStringList queries;
            for (const QVariant &post : posts) {
                const QString query = panbooru::core::membershipQuery(dragFrom(post.toMap()));
                if (!query.isEmpty())
                    queries.append(query);
            }
            if (queries.isEmpty()) {
                done(true, albums, {});
                return;
            }
            auto join = library::joinResults(
                int(queries.size()), [albums, done](const QList<Result> &all) {
                    QVariantList memberships;
                    for (const Result &r : all) {
                        if (!r.ok)
                            continue;
                        const QJsonArray rows =
                            r.data.toObject().value(QStringLiteral("memberships")).toArray();
                        for (const QJsonValue &row : rows)
                            memberships.append(row.toObject().toVariantMap());
                    }
                    done(true, albums, memberships);
                });
            for (const QString &query : std::as_const(queries)) {
                // `itemId=...` or `remoteId=...` (core::membershipQuery).
                const QUrlQuery q(query);
                albumService()->albumMemberships(
                    q.queryItemValue("itemId", QUrl::FullyDecoded),
                    q.queryItemValue("remoteId", QUrl::FullyDecoded), replyOn(this, join));
            }
        }));
}

void AlbumMembershipController::loadChoices(const QVariantList &posts, const QJSValue &callback)
{
    loadChoices(posts, [this, callback](bool ok, const QVariantList &albums,
                                        const QVariantList &memberships) {
        if (!ok) {
            library::callJs(this, callback, {QVariant()});
            return;
        }
        library::callJs(this, callback,
                        {QVariantMap{{"albums", albums}, {"memberships", memberships}}});
    });
}

void AlbumMembershipController::applyChoice(const QString &albumId, const QVariantList &posts,
                                            const QVariantList &memberships,
                                            std::function<void(const QString &)> done)
{
    QList<panbooru::core::AlbumMembership> rows;
    for (const QVariant &v : memberships) {
        const QVariantMap m = v.toMap();
        rows.push_back({m.value("albumId").toString(), m.value("itemId").toString()});
    }
    const auto plan = panbooru::core::planAlbumChange(albumId, posts.size(), rows);
    using Kind = panbooru::core::AlbumPlan::Kind;
    // Each call starts one service request with the reply it is given.
    QList<std::function<void(backend::Reply)>> calls;
    QString kind = QStringLiteral("noop");
    if (plan.kind == Kind::Remove && !plan.removeItemIds.isEmpty()) {
        // One removal, so that one undo restores all of it.
        const qsizetype count = plan.removeItemIds.size();
        albumService()->removeAlbumItems(
            albumId, plan.removeItemIds, replyOn(this, [done, count](const Result &r) {
                const bool all =
                    r.ok && r.data.toObject().value(QStringLiteral("itemIds")).toArray().size() == count;
                done(all ? QStringLiteral("remove") : QStringLiteral("failed"));
            }));
        return;
    }
    if (plan.kind == Kind::Add) {
        kind = QStringLiteral("add");
        for (const QVariant &post : posts) {
            const QJsonObject payload = panbooru::core::membershipPayload(dragFrom(post.toMap()));
            calls.push_back([this, albumId, payload](backend::Reply reply) {
                albumService()->addAlbumItem(albumId, payload, std::move(reply));
            });
        }
    }
    if (calls.isEmpty()) {
        QMetaObject::invokeMethod(this, [done] { done(QStringLiteral("noop")); },
                                  Qt::QueuedConnection);
        return;
    }
    auto join = library::joinResults(int(calls.size()), [kind, done](const QList<Result> &all) {
        bool bad = false;
        for (const Result &r : all)
            bad = bad || !r.ok;
        done(bad ? QStringLiteral("failed") : kind);
    });
    for (const auto &call : std::as_const(calls))
        call(replyOn(this, join));
}

void AlbumMembershipController::applyChoice(const QString &albumId, const QVariantList &posts,
                                            const QVariantList &memberships,
                                            const QJSValue &callback)
{
    applyChoice(albumId, posts, memberships, [this, callback](const QString &kind) {
        library::callJs(this, callback, {kind});
    });
}

backend::AlbumService *AlbumMembershipController::albumService() const
{
    return service<backend::AlbumService>();
}
