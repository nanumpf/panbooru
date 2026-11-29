// Safe mode through the Router (docs/SAFE-MODE-PLAN.md sections 2, 4, 5 and 8): workspace rules,
// library visibility (albums, favorites, saved searches, covers), Explore rewriting and filtering,
// and the media gate.

#include "backend/media/derivativeservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "mediatestutil.h"
#include "safemodefixture.h"

#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;
using namespace safefx;

namespace
{
QJsonObject obj(const Result &r)
{
    return r.data.toObject();
}

QSet<QString> idSet(const QJsonArray &array, const char *key = "id")
{
    const QStringList list = ids(array, key);
    return QSet<QString>(list.begin(), list.end());
}

QSet<QString> setOf(const QStringList &list)
{
    return QSet<QString>(list.begin(), list.end());
}

QStringList strings(const QJsonArray &array)
{
    QStringList out;
    for (const QJsonValue &v : array)
        out.append(v.toString());
    return out;
}

QJsonObject albumIn(const QJsonArray &albums, const QString &id)
{
    for (const QJsonValue &v : albums)
        if (v.toObject().value("id").toString() == id)
            return v.toObject();
    return {};
}

/// The non-null cover slot ids of an album or saved search JSON.
QStringList coverSlotIds(const QJsonObject &collection)
{
    QStringList out;
    for (const QJsonValue &slot : collection.value("cover").toObject().value("slots").toArray())
        out.append(slot.isNull() ? QString() : slot.toObject().value("itemId").toString());
    return out;
}

QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QString::fromLatin1(r.target.mid(r.target.indexOf('?') + 1)));
}

QString upstreamTags(const FakeRequest &r)
{
    return QUrl::fromPercentEncoding(queryOf(r).queryItemValue("tags").toUtf8()).replace('+', ' ');
}

/// A Gelbooru post of the given rating; id doubles as file name.
QJsonObject gelbooruPost(qint64 id, const QString &rating)
{
    const QString name = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
    return {{"id", id},
            {"created_at", "Sat Nov 28 04:01:06 -0600 2026"},
            {"score", 1},
            {"width", 800},
            {"height", 600},
            {"md5", name},
            {"directory", "aa/bb"},
            {"image", name + ".png"},
            {"rating", rating},
            {"tags", "cat dog " + rating + "_only"},
            {"file_url", "https://img3.gelbooru.com/images/aa/bb/" + name + ".png"},
            {"preview_url", "https://img3.gelbooru.com/thumbnails/aa/bb/thumbnail_" + name + ".jpg"},
            {"sample_url", "https://img3.gelbooru.com/samples/aa/bb/sample_" + name + ".jpg"},
            {"status", "active"}};
}

const QStringList kRatings{"general", "sensitive", "questionable", "explicit"};

QByteArray postsBody(const QList<QJsonObject> &posts, qint64 count)
{
    QJsonArray array;
    for (const QJsonObject &p : posts)
        array.append(p);
    return QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"limit", 20}, {"offset", 0}, {"count", count}}},
                                     {"post", array}})
        .toJson(QJsonDocument::Compact);
}

/// Answers every search with one post per rating (ids 701..704), and `id=` lookups with that post.
FakeResponse gelbooru(const FakeRequest &request)
{
    const QUrlQuery q = queryOf(request);
    QList<QJsonObject> posts;
    for (int i = 0; i < kRatings.size(); ++i)
        posts.append(gelbooruPost(701 + i, kRatings.at(i)));
    if (q.hasQueryItem("id")) {
        const int index = q.queryItemValue("id").toInt() - 701;
        if (index < 0 || index >= posts.size())
            return FakeResponse::json(200, postsBody({}, 0));
        return FakeResponse::json(200, postsBody({posts.at(index)}, 1));
    }
    return FakeResponse::json(200, postsBody(posts, 1234));
}

QJsonObject checkpointWith(const QJsonArray &posts)
{
    return {{"version", 1},
            {"views", QJsonArray{QJsonObject{{"id", "v1"},
                                             {"query", "cat"},
                                             {"sort", "Newest"},
                                             {"posts", posts},
                                             {"postId", QJsonValue::Null},
                                             {"mode", "gallery"},
                                             {"scroll", 0},
                                             {"scrollAnchor", QJsonValue::Null}}}},
            {"activeId", "v1"},
            {"temporaryAlbums", QJsonArray{}},
            {"closed", QJsonArray{}}};
}

QJsonObject checkpointPost(const QString &id, const QString &rating, const QString &ref)
{
    return {{"id", id}, {"width", 10}, {"height", 10}, {"tags", QJsonArray{"cat"}},
            {"mediaRef", ref}, {"rating", rating}};
}
} // namespace

class TstSafeModeBackend : public QObject
{
    Q_OBJECT

    static GelbooruFetcher *attach(TestBackend &tb, FakeHttpServer &server)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        return f;
    }

private slots:
    // ---------------------------------------------------------------- workspaces

    void workspaceCreateWithAndWithoutSafeMode()
    {
        TestBackend tb;
        const Result plain = tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Plain"}});
        QCOMPARE(plain.status, 201);
        QCOMPARE(obj(plain).value("safeMode").toBool(true), false);
        QVERIFY(!tb.backend->safeMode());

        const Result safe =
            tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Safe"}, {"safeMode", true}});
        QCOMPARE(safe.status, 201);
        QCOMPARE(obj(safe).value("safeMode").toBool(), true);
        QVERIFY(tb.backend->safeMode()); // the new workspace is held

        const Result explicitOff =
            tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Off"}, {"safeMode", false}});
        QCOMPARE(obj(explicitOff).value("safeMode").toBool(true), false);
        QVERIFY(!tb.backend->safeMode());

        QCOMPARE(tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Bad"}, {"safeMode", "yes"}})
                     .status,
                 400);
        QCOMPARE(tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Bad"}, {"safeMode", 1}}).status,
                 400);

        QHash<QString, bool> listed;
        for (const QJsonValue &v : obj(tb.call("GET", "/api/workspaces")).value("workspaces").toArray())
            listed.insert(v.toObject().value("name").toString(), v.toObject().value("safeMode").toBool());
        QCOMPARE(listed.size(), 3);
        QCOMPARE(listed.value("Plain", true), false);
        QCOMPARE(listed.value("Safe"), true);
        QCOMPARE(listed.value("Off", true), false);
        const QString safeId = obj(safe).value("id").toString();
        QCOMPARE(obj(tb.call("GET", "/api/workspaces/" + safeId)).value("safeMode").toBool(), true);
    }

    void workspacePatchRejectsSafeMode()
    {
        TestBackend tb;
        const QString id = obj(tb.call("POST", "/api/workspaces",
                                       QJsonObject{{"name", "Safe"}, {"safeMode", true}}))
                               .value("id")
                               .toString();
        QCOMPARE(tb.call("PATCH", "/api/workspaces/" + id, QJsonObject{{"safeMode", false}}).status, 400);
        QCOMPARE(tb.call("PATCH", "/api/workspaces/" + id,
                         QJsonObject{{"name", "Renamed"}, {"safeMode", false}})
                     .status,
                 400);
        QCOMPARE(tb.call("PATCH", "/api/workspaces/" + id, QJsonObject{{"safeMode", true}}).status, 400);
        const QJsonObject ws = obj(tb.call("GET", "/api/workspaces/" + id));
        QCOMPARE(ws.value("name").toString(), QString("Safe"));
        QCOMPARE(ws.value("safeMode").toBool(), true);
        // Renaming alone still works and keeps the mode.
        QVERIFY(tb.call("PATCH", "/api/workspaces/" + id, QJsonObject{{"name", "Renamed"}}).ok);
        QCOMPARE(obj(tb.call("GET", "/api/workspaces/" + id)).value("safeMode").toBool(), true);
    }

    void workspaceClaimAndReleaseSetSafeMode()
    {
        TestBackend tb;
        const QString safe = obj(tb.call("POST", "/api/workspaces",
                                         QJsonObject{{"name", "Safe"}, {"safeMode", true}}))
                                 .value("id")
                                 .toString();
        const QString plain =
            obj(tb.call("POST", "/api/workspaces", QJsonObject{{"name", "Plain"}})).value("id").toString();
        QVERIFY(!tb.backend->safeMode());

        QSignalSpy changed(tb.backend.get(), &Backend::changed);
        QVERIFY(tb.call("POST", "/api/workspaces/" + safe + "/claim", QJsonObject{}).ok);
        QVERIFY(tb.backend->safeMode());
        QSet<QString> kinds;
        for (const auto &args : changed)
            kinds.insert(args.first().toString());
        for (const char *kind : {"safeMode", "albums", "items", "favorites", "saved"})
            QVERIFY2(kinds.contains(kind), kind);

        // Claiming the same mode again changes nothing.
        changed.clear();
        QVERIFY(tb.call("POST", "/api/workspaces/" + safe + "/claim", QJsonObject{}).ok);
        for (const auto &args : changed)
            QVERIFY(args.first().toString() != "safeMode");

        QVERIFY(tb.call("POST", "/api/workspaces/" + plain + "/claim", QJsonObject{}).ok);
        QVERIFY(!tb.backend->safeMode());
        // Released: nothing held, fail closed.
        QVERIFY(tb.call("POST", "/api/workspaces/" + plain + "/release", QJsonObject{}).ok);
        QVERIFY(tb.backend->safeMode());
        // A failed claim leaves the flag alone.
        QCOMPARE(tb.call("POST", "/api/workspaces/nope/claim", QJsonObject{}).status, 404);
        QVERIFY(tb.backend->safeMode());
        QVERIFY(tb.call("POST", "/api/workspaces/" + plain + "/claim", QJsonObject{}).ok);
        QVERIFY(!tb.backend->safeMode());
        QCOMPARE(tb.call("POST", "/api/workspaces/nope/claim", QJsonObject{}).status, 404);
        QVERIFY(!tb.backend->safeMode());
    }

    void workspaceClaimSeedsRatings()
    {
        TestBackend tb;
        const QString id = obj(tb.call("POST", "/api/workspaces",
                                       QJsonObject{{"name", "Safe"}, {"safeMode", true}}))
                               .value("id")
                               .toString();
        const QString goodRef = MediaRef::remote(QUrl("https://img3.gelbooru.com/images/a/b/good.png"));
        const QString badRef = MediaRef::remote(QUrl("https://img3.gelbooru.com/images/a/b/bad.png"));
        const QString bareRef = MediaRef::remote(QUrl("https://img3.gelbooru.com/images/a/b/bare.png"));
        const QString goodPreview = MediaRef::remote(QUrl("https://img3.gelbooru.com/thumbnails/a/b/good.jpg"));
        const QString badPreview = MediaRef::remote(QUrl("https://img3.gelbooru.com/thumbnails/a/b/bad.jpg"));
        QJsonObject bare = checkpointPost("503", "", bareRef);
        bare.remove("rating");
        QJsonObject good = checkpointPost("501", "general", goodRef);
        good.insert("previewRef", goodPreview);
        QJsonObject bad = checkpointPost("502", "explicit", badRef);
        bad.insert("previewRef", badPreview);
        const QJsonObject body{
            {"updatedAt", double(QDateTime::currentMSecsSinceEpoch() + 60'000)},
            {"checkpoint", checkpointWith(QJsonArray{good, bad, bare})}};
        QVERIFY(obj(tb.call("PUT", "/api/workspaces/" + id + "/checkpoint", body)).value("applied").toBool());
        QVERIFY(!tb.backend->ratings().isSafeRef(goodRef));
        QVERIFY(tb.call("POST", "/api/workspaces/" + id + "/claim", QJsonObject{}).ok);
        RatingRegistry &r = tb.backend->ratings();
        QVERIFY(r.isSafePost("501"));
        QVERIFY(r.isSafeRef(goodRef));
        QVERIFY(r.isSafeRef(goodPreview)); // restored tiles load Gelbooru's preview
        QVERIFY(!r.isSafePost("502"));
        QVERIFY(!r.isSafeRef(badRef));
        QVERIFY(!r.isSafeRef(badPreview));
        QVERIFY(!r.isSafePost("503"));
        QVERIFY(!r.isSafeRef(bareRef));
    }

    void workspaceReadHidesOtherCheckpoints()
    {
        TestBackend tb;
        const auto make = [&](const QString &name, bool safe, const QString &postId) {
            const QString id = obj(tb.call("POST", "/api/workspaces",
                                           QJsonObject{{"name", name}, {"safeMode", safe}}))
                                   .value("id")
                                   .toString();
            const QString ref = MediaRef::remote(QUrl("https://img3.gelbooru.com/images/a/b/" + postId + ".png"));
            const QJsonObject body{
                {"updatedAt", double(QDateTime::currentMSecsSinceEpoch() + 60'000)},
                {"checkpoint", checkpointWith(QJsonArray{checkpointPost(postId, safe ? "general" : "explicit", ref)})}};
            if (!obj(tb.call("PUT", "/api/workspaces/" + id + "/checkpoint", body)).value("applied").toBool())
                qFatal("checkpoint not applied");
            return id;
        };
        const QString plain = make("Plain", false, "601");
        const QString safe = make("Safe", true, "602");
        const auto posts = [&](const QString &id) {
            return jsonText(tb.call("GET", "/api/workspaces/" + id));
        };
        tb.backend->setSafeMode(false);
        QVERIFY(posts(plain).contains("\"601\""));
        QVERIFY(posts(safe).contains("\"602\""));
        tb.backend->setSafeMode(true);
        QVERIFY(!posts(plain).contains("\"601\""));
        QCOMPARE(obj(tb.call("GET", "/api/workspaces/" + plain)).value("name").toString(), QString("Plain"));
        QVERIFY(posts(safe).contains("\"602\""));
        // Claiming the normal workspace still restores its views.
        const Result claimed = tb.call("POST", "/api/workspaces/" + plain + "/claim", QJsonObject{});
        QVERIFY(jsonText(claimed).contains("\"601\""));
        QVERIFY(!tb.backend->safeMode());
    }

    void setSafeModeEmitsOnlyOnChange()
    {
        TestBackend tb;
        QSignalSpy changed(tb.backend.get(), &Backend::changed);
        tb.backend->setSafeMode(false);
        QCOMPARE(changed.count(), 0);
        tb.backend->setSafeMode(true);
        QSet<QString> kinds;
        for (const auto &args : changed)
            kinds.insert(args.first().toString());
        QCOMPARE(kinds, (QSet<QString>{"safeMode", "albums", "items", "favorites", "saved"}));
    }

    // ---------------------------------------------------------------- albums

    void albumListSidebarAndCounts()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);

        // Normal workspace: everything.
        QJsonObject list = obj(tb.call("GET", "/api/library/albums"));
        QCOMPARE(list.value("albums").toArray().size(), 6);
        QCOMPARE(albumIn(list.value("albums").toArray(), L.marked).value("itemCount").toInt(), 3);
        QCOMPARE(albumIn(list.value("albums").toArray(), L.unmarked).value("showInSafeMode").toBool(true),
                 false);
        QCOMPARE(strings(list.value("albumSidebar").toObject().value("pinned").toArray()),
                 (QStringList{L.unmarked, L.marked, L.markedSecond}));

        b.setSafeMode(true);
        list = obj(tb.call("GET", "/api/library/albums"));
        const QJsonArray albums = list.value("albums").toArray();
        QCOMPARE(idSet(albums), setOf(L.markedAlbums()));
        const QJsonObject marked = albumIn(albums, L.marked);
        QCOMPARE(marked.value("itemCount").toInt(), 1);
        QCOMPARE(marked.value("showInSafeMode").toBool(), true);
        // Stored cover [e, g1, q, -]: only g1 survives.
        QCOMPARE(coverSlotIds(marked), (QStringList{QString(), L.g1.id, QString(), QString()}));
        QCOMPARE(ids(marked.value("cover").toObject().value("firstItems").toArray(), "itemId"),
                 QStringList{L.g1.id});
        // A marked album with only hidden members stays, and looks empty.
        const QJsonObject markedEmpty = albumIn(albums, L.markedEmpty);
        QCOMPARE(markedEmpty.value("itemCount").toInt(), 0);
        QVERIFY(markedEmpty.value("cover").toObject().value("firstItems").toArray().isEmpty());
        QCOMPARE(markedEmpty.value("cover").toObject().value("fallback").toString(),
                 QString("first-items"));
        const QJsonObject sidebar = list.value("albumSidebar").toObject();
        QCOMPARE(strings(sidebar.value("pinned").toArray()), (QStringList{L.marked, L.markedSecond}));
        QVERIFY(sidebar.value("temporary").toArray().isEmpty());

        // The PAGEDATA layout carries the same filtered collections.
        const QJsonObject page = obj(tb.call("PAGEDATA", "/albums"));
        QCOMPARE(idSet(page.value("page").toObject().value("albums").toArray()), setOf(L.markedAlbums()));
        QCOMPARE(setOf(page.value("page").toObject().value("albumPosts").toObject().keys()),
                 setOf(L.markedAlbums()));
        const QJsonObject layout = page.value("layout").toObject();
        QCOMPARE(idSet(layout.value("albums").toArray()), setOf(L.markedAlbums()));
        QCOMPARE(strings(layout.value("albumSidebar").toObject().value("pinned").toArray()),
                 (QStringList{L.marked, L.markedSecond}));
        QCOMPARE(ids(page.value("page").toObject().value("albumPosts").toObject().value(L.marked).toArray()),
                 QStringList{L.g1.id});

        // Single read agrees.
        QCOMPARE(obj(tb.call("GET", "/api/library/albums/" + L.marked)).value("itemCount").toInt(), 1);
    }

    void unmarkedAlbumIsNotFoundEverywhere()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        for (const QString &id : L.unmarkedAlbums()) {
            const QString base = "/api/library/albums/" + id;
            QCOMPARE(tb.call("GET", base).status, 404);
            QCOMPARE(tb.call("PAGEDATA", "/albums/" + id).status, 404);
            QCOMPARE(tb.call("GET", base + "/suggestions?pattern=only").status, 404);
            QCOMPARE(tb.call("POST", base + "/items", QJsonObject{{"itemId", L.g2.id}}).status, 404);
            QCOMPARE(tb.call("DELETE", base + "/items/" + L.g1.id).status, 404);
            QCOMPARE(tb.call("PUT", base + "/cover", QJsonObject{{"slots", slots4(L.g1.id)}}).status, 404);
            QCOMPARE(tb.call("POST", base + "/pin", QJsonObject{{"pinned", true}}).status, 404);
            QCOMPARE(tb.call("POST", base + "/pin", QJsonObject{{"pinned", false}}).status, 404);
            QCOMPARE(tb.call("POST", base + "/name", QJsonObject{{"name", "x"}}).status, 404);
            QCOMPARE(tb.call("POST", base + "/open", QJsonObject{}).status, 404);
            QCOMPARE(tb.call("DELETE", base + "/open").status, 404);
            QCOMPARE(tb.call("DELETE", base).status, 404);
            QVERIFY(obj(tb.call("GET", "/api/library/album-lookup?albumId=" + id + "&remoteId=" +
                                           L.g1.remoteId + "&remoteId=" + L.g2.remoteId))
                        .value("members")
                        .toArray()
                        .isEmpty());
        }
        // Membership chips only name visible albums (g1 is in marked and unmarked).
        const QJsonArray memberships =
            obj(tb.call("GET", "/api/library/albums/membership?itemId=" + L.g1.id))
                .value("memberships")
                .toArray();
        QCOMPARE(ids(memberships, "albumId"), QStringList{L.marked});
        QCOMPARE(ids(obj(tb.call("GET", "/api/library/albums/membership?remoteId=" + L.g1.remoteId))
                         .value("memberships")
                         .toArray(),
                     "albumId"),
                 QStringList{L.marked});
        QVERIFY(obj(tb.call("GET", "/api/library/albums/membership?itemId=" + L.g2.id))
                    .value("memberships")
                    .toArray()
                    .isEmpty());

        // Nothing changed underneath.
        b.setSafeMode(false);
        for (const QString &id : L.unmarkedAlbums())
            QVERIFY(tb.call("GET", "/api/library/albums/" + id).ok);
        const QJsonObject unmarked = obj(tb.call("GET", "/api/library/albums/" + L.unmarked));
        QCOMPARE(unmarked.value("name").toString(), QString("Unmarked"));
        QCOMPARE(unmarked.value("itemCount").toInt(), 2);
        QCOMPARE(unmarked.value("pinned").toBool(), true);
        QCOMPARE(obj(tb.call("GET", "/api/library/albums/" + L.unmarkedOpen)).value("temporary").toBool(),
                 true);
    }

    void unsafeItemsHaveNoMemberships()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        for (const Item &it : L.unsafeItems()) {
            QVERIFY(obj(tb.call("GET", "/api/library/albums/membership?itemId=" + it.id))
                        .value("memberships")
                        .toArray()
                        .isEmpty());
            QVERIFY(obj(tb.call("GET", "/api/library/albums/membership?remoteId=" + it.remoteId))
                        .value("memberships")
                        .toArray()
                        .isEmpty());
        }
        QString lookup = "/api/library/album-lookup?albumId=" + L.marked;
        for (const Item &it : L.all())
            lookup += "&remoteId=" + it.remoteId;
        QCOMPARE(strings(obj(tb.call("GET", lookup)).value("members").toArray()),
                 QStringList{L.g1.remoteId});
        b.setSafeMode(false);
        QCOMPARE(setOf(strings(obj(tb.call("GET", lookup)).value("members").toArray())),
                 (QSet<QString>{L.g1.remoteId, L.e.remoteId, L.q.remoteId}));
    }

    void markedAlbumPageAndSuggestions()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        const QJsonObject page = obj(tb.call("PAGEDATA", "/albums/" + L.marked)).value("page").toObject();
        QCOMPARE(ids(page.value("posts").toArray()), QStringList{L.g1.id});
        QCOMPARE(page.value("album").toObject().value("itemCount").toInt(), 1);
        // A rating query cannot bring hidden posts back.
        QVERIFY(obj(tb.call("PAGEDATA", "/albums/" + L.marked + "?q=rating:explicit"))
                    .value("page")
                    .toObject()
                    .value("posts")
                    .toArray()
                    .isEmpty());
        QVERIFY(obj(tb.call("PAGEDATA", "/albums/" + L.marked + "?q=" + L.e.tag))
                    .value("page")
                    .toObject()
                    .value("posts")
                    .toArray()
                    .isEmpty());
        const QJsonObject empty = obj(tb.call("PAGEDATA", "/albums/" + L.markedEmpty)).value("page").toObject();
        QVERIFY(empty.value("posts").toArray().isEmpty());

        const QJsonArray suggestions =
            obj(tb.call("GET", "/api/library/albums/" + L.marked + "/suggestions?pattern=only"))
                .value("suggestions")
                .toArray();
        QCOMPARE(ids(suggestions, "name"), QStringList{L.g1.tag});
        const QJsonArray shared =
            obj(tb.call("GET", "/api/library/albums/" + L.marked + "/suggestions?pattern=shared"))
                .value("suggestions")
                .toArray();
        QCOMPARE(shared.size(), 1);
        QCOMPARE(shared.at(0).toObject().value("count").toInt(), 1);
        QVERIFY(obj(tb.call("GET", "/api/library/albums/" + L.markedEmpty + "/suggestions?pattern=only"))
                    .value("suggestions")
                    .toArray()
                    .isEmpty());

        b.setSafeMode(false);
        QCOMPARE(obj(tb.call("PAGEDATA", "/albums/" + L.marked)).value("page").toObject().value("posts").toArray().size(),
                 3);
        QCOMPARE(obj(tb.call("GET", "/api/library/albums/" + L.marked + "/suggestions?pattern=only"))
                     .value("suggestions")
                     .toArray()
                     .size(),
                 3);
    }

    void albumItemAddRemoveInSafeMode()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        const QString items = "/api/library/albums/" + L.marked + "/items";
        // Unsafe items can't be added (they don't exist here); a General one can.
        for (const Item &it : L.unsafeItems())
            QCOMPARE(tb.call("POST", items, QJsonObject{{"itemId", it.id}}).status, 404);
        QCOMPARE(tb.call("POST", items, QJsonObject{{"mediaRef", "i:" + L.s.id}}).status, 404);
        QVERIFY(tb.call("POST", items, QJsonObject{{"itemId", L.g2.id}}).ok);
        // A new post from Explore must be General.
        const QJsonObject explicitPost{{"remoteId", "99000000900"},
                                       {"tags", QJsonArray{"x"}},
                                       {"width", 10},
                                       {"height", 10},
                                       {"rating", "explicit"},
                                       {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/x.png"}};
        QCOMPARE(tb.call("POST", items, explicitPost).status, 404);
        QJsonObject noRating = explicitPost;
        noRating.remove("rating");
        QCOMPARE(tb.call("POST", items, noRating).status, 404);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id = '99000000900'").toInt(), 0);

        // Hidden members can't be removed; visible ones can.
        QCOMPARE(tb.call("DELETE", items + "/" + L.e.id).status, 404);
        QCOMPARE(tb.call("DELETE", items + "/" + L.q.id).status, 404);
        QVERIFY(tb.call("DELETE", items + "/" + L.g2.id).ok);
        QCOMPARE(scalar(b, "select count(*) from album_items where album_id = ?", {L.marked}).toInt(), 3);
    }

    void createAlbumMarksInSafeWorkspace()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Result normal = tb.call("POST", "/api/library/albums", QJsonObject{{"name", "Normal"}});
        QCOMPARE(obj(normal).value("showInSafeMode").toBool(true), false);
        b.setSafeMode(true);
        const Result safe = tb.call("POST", "/api/library/albums", QJsonObject{{"name", "Safe"}});
        QVERIFY(safe.ok);
        QCOMPARE(obj(safe).value("showInSafeMode").toBool(), true);
        const QString id = obj(safe).value("id").toString();
        QCOMPARE(ids(obj(tb.call("GET", "/api/library/albums")).value("albums").toArray()), QStringList{id});
        QCOMPARE(scalar(b, "select show_in_safe_mode from albums where id = ?", {id}).toInt(), 1);
        QCOMPARE(scalar(b, "select show_in_safe_mode from albums where id = ?",
                        {obj(normal).value("id").toString()})
                     .toInt(),
                 0);
    }

    void showInSafeModeRoute()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const QString id = createAlbum(b, "A");
        const QString route = "/api/library/albums/" + id + "/show-in-safe-mode";
        QCOMPARE(tb.call("POST", route, QJsonObject{}).status, 400);
        QCOMPARE(tb.call("POST", route, QJsonObject{{"showInSafeMode", 1}}).status, 400);
        QCOMPARE(tb.call("POST", "/api/library/albums/nope/show-in-safe-mode",
                         QJsonObject{{"showInSafeMode", true}})
                     .status,
                 404);
        const Result on = tb.call("POST", route, QJsonObject{{"showInSafeMode", true}});
        QVERIFY(on.ok);
        QCOMPARE(obj(on).value("showInSafeMode").toBool(), true);

        b.setSafeMode(true);
        for (bool show : {false, true}) {
            const Result refused = tb.call("POST", route, QJsonObject{{"showInSafeMode", show}});
            QCOMPARE(refused.status, 403);
            QCOMPARE(refused.code, QString("SAFE_MODE"));
        }
        // Also for an album the safe workspace can't see: no hint either way.
        const QString hidden = [&] {
            b.setSafeMode(false);
            const QString h = createAlbum(b, "Hidden");
            b.setSafeMode(true);
            return h;
        }();
        QCOMPARE(tb.call("POST", "/api/library/albums/" + hidden + "/show-in-safe-mode",
                         QJsonObject{{"showInSafeMode", true}})
                     .status,
                 403);
        QCOMPARE(scalar(b, "select show_in_safe_mode from albums where id = ?", {hidden}).toInt(), 0);
        QCOMPARE(scalar(b, "select show_in_safe_mode from albums where id = ?", {id}).toInt(), 1);

        b.setSafeMode(false);
        const Result off = tb.call("POST", route, QJsonObject{{"showInSafeMode", false}});
        QCOMPARE(obj(off).value("showInSafeMode").toBool(true), false);
    }

    void pinPositionCountsVisibleAlbums()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        // Visible pinned: [marked, markedSecond]; position 1 puts markedEmpty between them.
        const Result pinned = tb.call("POST", "/api/library/albums/" + L.markedEmpty + "/pin",
                                      QJsonObject{{"pinned", true}, {"position", 1}});
        QVERIFY2(pinned.ok, qPrintable(pinned.message));
        QCOMPARE(strings(obj(pinned).value("albumSidebar").toObject().value("pinned").toArray()),
                 (QStringList{L.marked, L.markedEmpty, L.markedSecond}));
        // Position 0 goes first among the visible ones.
        QVERIFY(tb.call("POST", "/api/library/albums/" + L.markedSecond + "/pin",
                        QJsonObject{{"pinned", true}, {"position", 0}})
                    .ok);
        QCOMPARE(strings(obj(tb.call("GET", "/api/library/albums")).value("albumSidebar").toObject().value("pinned").toArray()),
                 (QStringList{L.markedSecond, L.marked, L.markedEmpty}));
        // Unpinning keeps the hidden album pinned.
        QVERIFY(tb.call("POST", "/api/library/albums/" + L.marked + "/pin", QJsonObject{{"pinned", false}}).ok);

        b.setSafeMode(false);
        QCOMPARE(strings(obj(tb.call("GET", "/api/library/albums")).value("albumSidebar").toObject().value("pinned").toArray()),
                 (QStringList{L.unmarked, L.markedSecond, L.markedEmpty}));
    }

    void albumCoverSaveKeepsHiddenSlots()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        const QString cover = "/api/library/albums/" + L.marked + "/cover";
        // The editor can't pick hidden members.
        QCOMPARE(tb.call("PUT", cover, QJsonObject{{"slots", slots4(L.e.id)}}).status, 400);
        QCOMPARE(tb.call("PUT", cover, QJsonObject{{"slots", slots4(L.g1.id, L.q.id)}}).status, 400);
        // Stored [e, g1, q, -]; the editor saw [-, g1, -, -] and sends [g1, -, -, -].
        const Result saved = tb.call("PUT", cover, QJsonObject{{"slots", slots4(L.g1.id)}});
        QVERIFY2(saved.ok, qPrintable(saved.message));
        QCOMPARE(coverSlotIds(obj(saved)), (QStringList{L.g1.id, QString(), QString(), QString()}));
        const auto stored = [&](int column) {
            const char *names[] = {"cover_primary", "cover_support_1", "cover_support_2", "cover_support_3"};
            return scalar(b, QStringLiteral("select %1 from albums where id = ?").arg(names[column]), {L.marked})
                .toString();
        };
        QCOMPARE(stored(0), L.g1.id); // replaced by the editor's choice
        QCOMPARE(stored(1), QString()); // cleared: it held a visible member
        QCOMPARE(stored(2), L.q.id);    // cleared by the editor, but hidden: kept
        QCOMPARE(stored(3), QString());

        b.setSafeMode(false);
        QCOMPARE(coverSlotIds(obj(tb.call("GET", "/api/library/albums/" + L.marked))),
                 (QStringList{L.g1.id, QString(), L.q.id, QString()}));
    }

    void albumDeleteOnlyVisible()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        QCOMPARE(tb.call("DELETE", "/api/library/albums/" + L.unmarked).status, 404);
        QVERIFY(tb.call("DELETE", "/api/library/albums/" + L.markedSecond).ok);
        QCOMPARE(scalar(b, "select count(*) from albums").toInt(), 5);
        QCOMPARE(scalar(b, "select count(*) from albums where id = ?", {L.unmarked}).toInt(), 1);
    }

    // ---------------------------------------------------------------- favorites

    void favoritesPage()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        QCOMPARE(obj(tb.call("PAGEDATA", "/favorites")).value("page").toObject().value("favorites").toArray().size(),
                 8);
        b.setSafeMode(true);
        const QJsonArray favorites =
            obj(tb.call("PAGEDATA", "/favorites")).value("page").toObject().value("favorites").toArray();
        QCOMPARE(ids(favorites), (QStringList{L.gCaps.id, L.g2.id, L.g1.id}));
        for (const char *q : {"rating:explicit", "rating:questionable", "rating:sensitive",
                              "only_explicit_tag99000000006", "only_unrated_tag99000000008"})
            QVERIFY2(obj(tb.call("PAGEDATA", QStringLiteral("/favorites?q=") + q))
                         .value("page")
                         .toObject()
                         .value("favorites")
                         .toArray()
                         .isEmpty(),
                     q);
        // Other queries only ever find General posts.
        for (const char *q : {"-rating:general", "-rating:explicit", "~rating:explicit ~shared_tag",
                              "shared_tag", "-shared_tag"})
            for (const QString &id : ids(obj(tb.call("PAGEDATA", QStringLiteral("/favorites?q=") +
                                                                 QUrl::toPercentEncoding(q)))
                                             .value("page")
                                             .toObject()
                                             .value("favorites")
                                             .toArray()))
                QVERIFY2((QStringList{L.g1.id, L.g2.id, L.gCaps.id}).contains(id), q);
        QCOMPARE(ids(obj(tb.call("PAGEDATA", "/favorites?q=shared_tag&sort=Oldest"))
                         .value("page")
                         .toObject()
                         .value("favorites")
                         .toArray()),
                 (QStringList{L.g1.id, L.g2.id, L.gCaps.id}));
    }

    void favoritesLookupAndSuggestions()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        QString lookup = "/api/library/favorites/lookup?";
        for (const Item &it : L.all())
            lookup += "remoteId=" + it.remoteId + "&";
        QCOMPARE(obj(tb.call("GET", lookup)).value("favorites").toArray().size(), 8);
        b.setSafeMode(true);
        QCOMPARE(idSet(obj(tb.call("GET", lookup)).value("favorites").toArray(), "itemId"),
                 (QSet<QString>{L.g1.id, L.g2.id, L.gCaps.id}));

        const QJsonArray only = obj(tb.call("GET", "/api/library/favorites/suggestions?pattern=only"))
                                    .value("suggestions")
                                    .toArray();
        QCOMPARE(setOf(ids(only, "name")), (QSet<QString>{L.g1.tag, L.g2.tag, L.gCaps.tag}));
        const QJsonArray shared = obj(tb.call("GET", "/api/library/favorites/suggestions?pattern=shared"))
                                      .value("suggestions")
                                      .toArray();
        QCOMPARE(shared.at(0).toObject().value("count").toInt(), 3);
        b.setSafeMode(false);
        QCOMPARE(obj(tb.call("GET", "/api/library/favorites/suggestions?pattern=shared"))
                     .value("suggestions")
                     .toArray()
                     .at(0)
                     .toObject()
                     .value("count")
                     .toInt(),
                 8);
    }

    void favoritesSaveAndDelete()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        for (const Item &it : L.unsafeItems())
            QCOMPARE(tb.call("DELETE", "/api/library/favorites/" + it.id).status, 404);
        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 8);
        QVERIFY(tb.call("DELETE", "/api/library/favorites/" + L.g2.id).ok);
        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 7);

        // Saving: an unsafe library item or Explore post is refused; General goes through.
        QVERIFY(!tb.call("POST", "/api/library/favorites", QJsonObject{{"itemId", L.e.id}}).ok);
        QJsonObject post{{"remoteId", "99000000950"},
                         {"tags", QJsonArray{"x"}},
                         {"width", 10},
                         {"height", 10},
                         {"rating", "questionable"},
                         {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/y.png"}};
        QVERIFY(!tb.call("POST", "/api/library/favorites", post).ok);
        post.remove("rating");
        QVERIFY(!tb.call("POST", "/api/library/favorites", post).ok);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id = '99000000950'").toInt(), 0);
        post.insert("rating", "general");
        QVERIFY(tb.call("POST", "/api/library/favorites", post).ok);
        QVERIFY(tb.call("POST", "/api/library/favorites", QJsonObject{{"itemId", L.g2.id}}).ok);
    }

    void undoPreviewsOnlyVisible()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        for (const Item &it : {L.e, L.g2}) {
            sql(b, "insert into media_objects (id, content_hash, relative_path, state) values (?, ?, ?, 'ready')",
                {"m-" + it.id, "h-" + it.id, "originals/" + it.id + ".png"});
            sql(b, "update saved_items set media_id = ? where id = ?", {"m-" + it.id, it.id});
        }
        const auto removalId = [&] {
            return obj(tb.call("PAGEDATA", "/settings")).value("layout").toObject().value("removalId").toString();
        };
        const auto undo = [&](const Item &it) {
            b.setSafeMode(false);
            const Result removed = tb.call("DELETE", "/api/library/favorites/" + it.id);
            if (!removed.ok)
                qFatal("remove failed");
            const QString action = removalId();
            b.setSafeMode(true);
            return tb.call("POST", "/api/library/removals/" + action + "/undo", QJsonObject{});
        };
        const Result hidden = undo(L.e);
        QVERIFY2(hidden.ok, qPrintable(hidden.message));
        QVERIFY(obj(hidden).value("previews").toArray().isEmpty());
        QVERIFY(!jsonText(hidden).contains(L.e.id));
        const Result shown = undo(L.g2);
        QVERIFY(shown.ok);
        QCOMPARE(strings(obj(shown).value("previews").toArray()),
                 QStringList{"/api/library/originals/" + L.g2.id});
    }

    void originalsRouteGated()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        for (const Item &it : L.unsafeItems())
            QCOMPARE(tb.call("GET", "/api/library/originals/" + it.id).status, 404);
    }

    // ---------------------------------------------------------------- saved searches

    void savedSearchCovers()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        const auto unsafeFlag = [&](const QString &id) {
            return scalar(b, "select cover_unsafe from saved_searches where id = ?", {id}).toInt();
        };
        QCOMPARE(unsafeFlag(L.savedSafeCover), 0);
        QCOMPARE(unsafeFlag(L.savedUnsafeCover), 1);
        QCOMPARE(unsafeFlag(L.savedItemCover), 0);
        QCOMPARE(unsafeFlag(L.savedMixedItems), 1);
        QCOMPARE(unsafeFlag(L.savedPlain), 0);

        const auto find = [&](const QJsonArray &list, const QString &id) {
            for (const QJsonValue &v : list)
                if (v.toObject().value("id").toString() == id)
                    return v.toObject();
            return QJsonObject();
        };
        QJsonArray list = obj(tb.call("GET", "/api/library/saved-searches")).value("savedSearches").toArray();
        QCOMPARE(coverSlotIds(find(list, L.savedUnsafeCover)),
                 (QStringList{L.remoteSafeA, L.remoteUnsafeA, L.remoteUnsafeB, QString()}));

        b.setSafeMode(true);
        list = obj(tb.call("GET", "/api/library/saved-searches")).value("savedSearches").toArray();
        QCOMPARE(list.size(), 5); // saved searches themselves are never hidden
        QCOMPARE(coverSlotIds(find(list, L.savedSafeCover)),
                 (QStringList{L.remoteSafeA, L.remoteSafeB, QString(), QString()}));
        QCOMPARE(coverSlotIds(find(list, L.savedItemCover)),
                 (QStringList{L.g1.id, L.g2.id, QString(), QString()}));
        for (const QString &id : {L.savedUnsafeCover, L.savedMixedItems}) {
            const QJsonObject s = find(list, id);
            QCOMPARE(coverSlotIds(s), (QStringList{QString(), QString(), QString(), QString()}));
            QCOMPARE(s.value("cover").toObject().value("saved").toBool(true), false);
            const QJsonObject one = obj(tb.call("GET", "/api/library/saved-searches/" + id));
            QCOMPARE(coverSlotIds(one), (QStringList{QString(), QString(), QString(), QString()}));
            const QJsonObject opened = obj(tb.call("POST", "/api/library/saved-searches/" + id + "/open", QJsonObject{}));
            QCOMPARE(coverSlotIds(opened), (QStringList{QString(), QString(), QString(), QString()}));
        }
        const QJsonObject page = obj(tb.call("PAGEDATA", "/saved"));
        QCOMPARE(coverSlotIds(find(page.value("page").toObject().value("savedSearches").toArray(), L.savedUnsafeCover)),
                 (QStringList{QString(), QString(), QString(), QString()}));
        QCOMPARE(coverSlotIds(find(page.value("layout").toObject().value("savedSearches").toArray(), L.savedMixedItems)),
                 (QStringList{QString(), QString(), QString(), QString()}));
    }

    void savedSearchCoverSaveInSafeMode()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        const Library L = buildLibrary(b);
        b.setSafeMode(true);
        const QString route = "/api/library/saved-searches/" + L.savedPlain + "/cover";
        QCOMPARE(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteUnsafeA)}}).status, 400);
        QCOMPARE(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteUnsafeB)}}).status, 400);
        QCOMPARE(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.e.id)}}).status, 400);
        QCOMPARE(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteSafeA, L.s.id)}}).status, 400);
        QCOMPARE(scalar(b, "select cover_saved from saved_searches where id = ?", {L.savedPlain}).toInt(), 0);
        const Result ok = tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteSafeA, L.g1.id)}});
        QVERIFY2(ok.ok, qPrintable(ok.message));
        QCOMPARE(coverSlotIds(obj(ok)), (QStringList{L.remoteSafeA, L.g1.id, QString(), QString()}));
        QCOMPARE(scalar(b, "select cover_unsafe from saved_searches where id = ?", {L.savedPlain}).toInt(), 0);

        // In a normal workspace anything goes, and the flag records it.
        b.setSafeMode(false);
        QVERIFY(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteUnsafeB)}}).ok);
        QCOMPARE(scalar(b, "select cover_unsafe from saved_searches where id = ?", {L.savedPlain}).toInt(), 1);
        // A post remembered as General later doesn't clear a stored flag by itself...
        b.ratings().rememberPost(L.remoteUnsafeB, "general");
        b.setSafeMode(true);
        QCOMPARE(coverSlotIds(obj(tb.call("GET", "/api/library/saved-searches/" + L.savedPlain))),
                 (QStringList{QString(), QString(), QString(), QString()}));
        // ...but saving it again does.
        QVERIFY(tb.call("PUT", route, QJsonObject{{"slots", slots4(L.remoteUnsafeB)}}).ok);
        QCOMPARE(scalar(b, "select cover_unsafe from saved_searches where id = ?", {L.savedPlain}).toInt(), 0);
    }

    // ---------------------------------------------------------------- source

    void sourceSafeSearchRewritesTags_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QStringList>("ratings");
        QTest::addColumn<QString>("tags");
        QTest::newRow("no restriction") << "cat" << QStringList() << "cat rating:general";
        QTest::newRow("empty query") << "" << QStringList() << "rating:general";
        QTest::newRow("general selected") << "cat" << QStringList{"general"} << "cat rating:general";
        QTest::newRow("general among others")
            << "cat" << QStringList{"general", "sensitive", "explicit"} << "cat rating:general";
        QTest::newRow("every rating")
            << "cat" << QStringList{"general", "sensitive", "questionable", "explicit"}
            << "cat rating:general";
        QTest::newRow("typed rating term") << "cat rating:explicit" << QStringList() << "cat rating:general";
        QTest::newRow("negated rating term") << "-rating:general cat" << QStringList() << "cat rating:general";
        QTest::newRow("tilde rating term")
            << "cat ~rating:explicit ~dog" << QStringList() << "cat ~dog rating:general";
        QTest::newRow("or group")
            << "{cat ~ rating:explicit} dog" << QStringList() << "cat dog rating:general";
        QTest::newRow("or group kept")
            << "{cat ~ dog ~ rating:q}" << QStringList() << "{cat ~ dog} rating:general";
        QTest::newRow("mixed case") << "RATING:Explicit cat" << QStringList{"General"} << "cat rating:general";
    }
    void sourceSafeSearchRewritesTags()
    {
        QFETCH(QString, query);
        QFETCH(QStringList, ratings);
        QFETCH(QString, tags);
        TestBackend tb;
        FakeHttpServer server(gelbooru);
        attach(tb, server);
        tb.backend->setSafeMode(true);
        const Result r = tb.call("POST", "/api/source/gelbooru/search",
                                 QJsonObject{{"query", query}, {"ratings", QJsonArray::fromStringList(ratings)}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(upstreamTags(server.requests().first()), tags);
        // The canned reply has one post of each rating: only General comes back.
        const QJsonArray posts = obj(r).value("posts").toArray();
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), QString("701"));
        QCOMPARE(posts.at(0).toObject().value("rating").toString(), QString("general"));
        QCOMPARE(obj(r).value("total").toInteger(), 1234);
        const QString text = jsonText(r);
        for (const char *id : {"702", "703", "704"})
            QVERIFY(!text.contains(QStringLiteral("\"%1\"").arg(id)));
        for (int i = 2; i <= 4; ++i) {
            const QString ref = MediaRef::remote(
                QUrl(gelbooruPost(700 + i, "x").value("file_url").toString()));
            QVERIFY(!text.contains(ref));
        }
    }

    void sourceSafeSearchWithoutGeneralSkipsUpstream()
    {
        TestBackend tb;
        FakeHttpServer server(gelbooru);
        attach(tb, server);
        tb.backend->setSafeMode(true);
        for (const QStringList &ratings :
             {QStringList{"explicit"}, QStringList{"sensitive", "questionable", "explicit"}}) {
            const Result r = tb.call("POST", "/api/source/gelbooru/search",
                                     QJsonObject{{"query", "cat"}, {"ratings", QJsonArray::fromStringList(ratings)}});
            QVERIFY(r.ok);
            QVERIFY(obj(r).value("posts").toArray().isEmpty());
            QCOMPARE(obj(r).value("total").toInt(-1), 0);
        }
        QCOMPARE(server.requests().size(), 0);
    }

    void sourceNormalSearchUnchanged()
    {
        TestBackend tb;
        FakeHttpServer server(gelbooru);
        attach(tb, server);
        const Result r = tb.call("POST", "/api/source/gelbooru/search",
                                 QJsonObject{{"query", "cat rating:explicit"}, {"ratings", QJsonArray()}});
        QVERIFY(r.ok);
        QCOMPARE(upstreamTags(server.requests().first()), QString("cat rating:explicit"));
        QCOMPARE(obj(r).value("posts").toArray().size(), 4);
        // Every handed-out post and ref is remembered with its rating.
        RatingRegistry &reg = tb.backend->ratings();
        QVERIFY(reg.isSafePost("701"));
        for (const char *id : {"702", "703", "704"})
            QVERIFY(!reg.isSafePost(id));
        for (const QJsonValue &v : obj(r).value("posts").toArray()) {
            const QJsonObject p = v.toObject();
            const bool safe = p.value("rating").toString() == "general";
            for (const char *key : {"mediaRef", "previewRef", "sampleRef"}) {
                const QString ref = p.value(key).toString();
                QVERIFY(ref.startsWith("r:"));
                QCOMPARE(reg.isSafeRef(ref), safe);
            }
        }
    }

    void sourceSinglePost()
    {
        TestBackend tb;
        FakeHttpServer server(gelbooru);
        attach(tb, server);
        for (int i = 0; i < 4; ++i)
            QVERIFY(tb.call("GET", QStringLiteral("/api/source/gelbooru/posts/%1").arg(701 + i)).ok);
        tb.backend->setSafeMode(true);
        const Result general = tb.call("GET", "/api/source/gelbooru/posts/701");
        QVERIFY(general.ok);
        QCOMPARE(obj(general).value("post").toObject().value("id").toString(), QString("701"));
        for (int i = 1; i < 4; ++i) {
            const Result r = tb.call("GET", QStringLiteral("/api/source/gelbooru/posts/%1").arg(701 + i));
            QCOMPARE(r.status, 404);
            QVERIFY(!jsonText(r).contains(QStringLiteral("%1").arg(701 + i)));
        }
        // Still remembered as unsafe after the safe lookup.
        QVERIFY(!tb.backend->ratings().isSafePost("704"));
    }

    // ---------------------------------------------------------------- media gate

    void mediaGateItemRefs()
    {
        QTemporaryDir dir;
        mt::Env env(dir.path() + "/m");
        Backend &b = *env.backend;
        const Item safe = seedItem(b, "general", "99000000301", 10);
        const Item unsafe = seedItem(b, "explicit", "99000000302", 20);
        const Item blank = seedItem(b, "", "99000000303", 30);
        const QByteArray png = mt::encode(mt::gradient(64, 32), "png");
        env.storeOriginal(safe.id, png, "png");
        env.storeOriginal(unsafe.id, mt::encode(mt::gradient(65, 32), "png"), "png");
        env.storeOriginal(blank.id, mt::encode(mt::gradient(66, 32), "png"), "png");

        for (Recipe recipe : {Recipe::None, Recipe::Thumb}) {
            b.setSafeMode(false);
            for (const Item &it : {safe, unsafe, blank}) {
                const auto r = derive(env, MediaRef::item(it.id), recipe);
                QVERIFY2(r.ok, qPrintable(r.code + " " + r.error));
            }
            b.setSafeMode(true);
            QVERIFY(derive(env, MediaRef::item(safe.id), recipe).ok);
            for (const Item &it : {unsafe, blank}) {
                const auto r = derive(env, MediaRef::item(it.id), recipe);
                QVERIFY(!r.ok);
                QCOMPARE(r.code, QString("NOT_FOUND"));
                QVERIFY(r.path.isEmpty());
            }
        }
    }

    void mediaGateRemoteRefs()
    {
        QTemporaryDir dir;
        mt::Env env(dir.path() + "/m");
        Backend &b = *env.backend;
        const QString base = "https://img3.gelbooru.com/images/aa/bb/";
        QStringList urls;
        for (const char *name : {"unknown.png", "general.png", "explicit.png", "flipped.png"}) {
            urls.append(base + name);
            env.fetcher->files[base + name] = mt::encode(mt::gradient(40 + urls.size(), 20), "png");
        }
        const QString unknown = MediaRef::remote(QUrl(urls[0]));
        const QString general = MediaRef::remote(QUrl(urls[1]));
        const QString explicitRef = MediaRef::remote(QUrl(urls[2]));
        const QString flipped = MediaRef::remote(QUrl(urls[3]));
        b.ratings().rememberRef(general, "general");
        b.ratings().rememberRef(explicitRef, "explicit");
        b.ratings().rememberRef(flipped, "general");
        b.ratings().rememberRef(flipped, "questionable"); // newest answer wins

        b.setSafeMode(true);
        const int before = env.fetcher->fetches + env.fetcher->downloads;
        for (const QString &ref : {unknown, explicitRef, flipped})
            for (Recipe recipe : {Recipe::None, Recipe::Thumb}) {
                const auto r = derive(env, ref, recipe);
                QVERIFY(!r.ok);
                QCOMPARE(r.code, QString("NOT_FOUND"));
            }
        QCOMPARE(env.fetcher->fetches + env.fetcher->downloads, before); // refused before any fetch
        QVERIFY2(derive(env, general, Recipe::Thumb).ok, "general ref is served");
        QVERIFY(derive(env, general, Recipe::None).ok);

        b.setSafeMode(false);
        for (const QString &ref : {unknown, explicitRef, flipped})
            QVERIFY(derive(env, ref, Recipe::Thumb).ok);
        // Cached derivatives of an unsafe ref are not served in safe mode either.
        b.setSafeMode(true);
        QCOMPARE(derive(env, explicitRef, Recipe::Thumb).code, QString("NOT_FOUND"));
    }

private:
    static DerivativeService::Result derive(mt::Env &env, const QString &ref, Recipe recipe)
    {
        DerivativeService::Result out;
        bool done = false;
        DerivativeService::Request req;
        req.ref = ref;
        req.recipe = recipe;
        env.svc<DerivativeService>()->request(req, env.backend.get(),
                                              [&](const DerivativeService::Result &r) {
                                                  out = r;
                                                  done = true;
                                              });
        mt::waitFor([&] { return done; });
        return out;
    }
};

QTEST_MAIN(TstSafeModeBackend)
#include "tst_safemodebackend.moc"
