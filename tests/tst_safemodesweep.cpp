// Phase 5 of docs/SAFE-MODE-PLAN.md: open a safe workspace on a fixture library with every rating,
// call every read method of every service, and check that nothing hidden appears in any reply: no unsafe
// item id, unsafe remote post id, unsafe mediaRef, tag that only hidden posts carry, or album that
// is not marked "Show in safe mode".
//
// Every service method that takes a Reply is listed here, either in kRoutes (swept: a read that
// hands out library content) or in kNotSwept (writes and mode changes). `routeListIsComplete` scans
// the service headers in src/backend, so a new method fails until it is reviewed.

#include "backend/library/albumservice.h"
#include "backend/notes/notesservice.h"
#include "backend/media/mediaref.h"
#include "svccall.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "safemodefixture.h"

#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtTest>

using namespace panbooru::backend;
using namespace safefx;

namespace
{
/// Every swept read method, as `Class::method`.
const QStringList kRoutes{
    "SourceService::postById",
    "NotesService::notes",
    "SourceService::status",
    "SourceService::settings",
    "SourceService::settingsOn",
    "AlbumService::listAlbums",
    "AlbumService::albumMemberships",
    "AlbumService::albumLookup",
    "AlbumService::getAlbum",
    "AlbumService::albumSuggestions",
    "AlbumService::listSavedSearches",
    "AlbumService::getSavedSearch",
    "AlbumService::albumsPage",
    "AlbumService::albumPage",
    "AlbumService::matchSavedSearch",
    "ItemService::lookupFavorites",
    "ItemService::favoriteSuggestions",
    "ItemService::favoritesPage",
    "ItemService::currentRemoval",
    "ItemService::itemsById",
    "WorkspaceService::list",
    "WorkspaceService::get",
    "CollectionImportService::get",
    "JobService::list",
    "OriginalStore::info",
};

/// Typed service methods that are not swept, with the reason.
const QHash<QString, QString> kNotSwept{
    {"SourceService::search", "swept below in a normal workspace to collect refs; safe-mode "
                              "search filtering is covered by tst_safemodebackend"},
    {"SourceService::searchWith", "SourceService::search with a fixed tag blacklist; same "
                                  "safe-mode path (tst_blacklistupstream covers the safe terms)"},
    {"SourceService::count", "returns a total only, no posts; applies the same safe-mode "
                             "rating rewrite as search (tst_blacklistupstream)"},
    {"SourceService::dateBounds", "returns post ids only"},
    {"SourceService::searchOn", "SourceService::searchWith on a chosen booru; another booru's "
                                "safe-mode filtering is covered by tst_source "
                                "(safeWorkspaceDropsSafeRated)"},
    {"SourceService::countOn", "SourceService::count on a chosen booru: a total only"},
    {"SourceService::dateBoundsOn", "returns post ids only"},
    {"SourceService::tagsOn", "tag metadata only, no posts"},
    {"SourceService::autocompleteOn", "tag names only, no posts; safe-mode filtering is "
                                      "covered by tst_tagsafety"},
    {"SourceService::tags", "tag metadata only, no posts"},
    {"SourceService::autocomplete", "tag names only, no posts"},
    {"SourceService::saveSettings", "write"},
    {"BooruRegistry::add", "write; replies the booru id"},
    {"BooruRegistry::remove", "write; replies the booru id"},
    {"BooruRegistry::setEnabled", "write; replies the booru id"},
    {"BooruRegistry::setDefault", "write; replies the booru id"},
    {"BooruSetup::add", "write; replies the booru id"},
    {"BooruSetup::refreshIcon", "write; replies the booru id"},
    {"ImageLookupService::saveKey", "write; hidden matches are covered by tst_imagelookup"},
    {"ImageLookupService::removeKey", "write"},
    {"BooruRegistry::setIcon", "write; replies the booru id"},
    {"BlacklistService::lists", "the lists' text (tag names) only, no posts"},
    {"BlacklistService::saveList", "write; replies the list's text"},
    {"BlacklistService::setUseGlobal", "write; replies the switch"},
    {"SourceService::validateSettings", "write"},
    {"SourceService::clearSettings", "write"},
    {"SourceService::validateSettingsOn", "write"},
    {"SourceService::clearSettingsOn", "write"},
    {"ItemService::cachedTagCategories", "categories of the given tag names, no posts"},
    {"ItemService::addFavorite", "write; returns the item id only"},
    {"ItemService::removeFavorite", "write"},
    {"ItemService::removeFavorites", "write; hidden items are left out (tst_safemodebackend)"},
    {"ItemService::undoRemoval", "write; safe-mode previews are covered by tst_safemodebackend"},
    {"JobService::pauseAll", "write; replies {paused}"},
    {"JobService::resumeAll", "write; replies {paused}"},
    {"JobService::retry", "write; the job list it replies is the same filtered list as JobService::list"},
    {"JobService::dismiss", "write; replies the filtered job list"},
    {"JobService::cancel", "write; replies the filtered job list"},
    {"CollectionImportService::create", "write; returns the new import"},
    {"CollectionImportService::importGelbooruFavorites", "write; returns the new import"},
    {"CollectionImportService::removeGelbooruFavorites", "write; counts only (tst_safemodejobs)"},
    {"CollectionImportService::pauseAll", "write; replies the filtered import list (tst_safemodejobs)"},
    {"CollectionImportService::resumeAll", "write; replies the filtered import list"},
    {"CollectionImportService::pause", "write; hidden imports answer NOT_FOUND (tst_safemodejobs)"},
    {"CollectionImportService::resume", "write; hidden imports answer NOT_FOUND (tst_safemodejobs)"},
    {"CollectionImportService::cancel", "write; hidden imports answer NOT_FOUND"},
    {"CollectionImportService::retry", "write; hidden imports answer NOT_FOUND"},
    {"CollectionImportService::dismiss", "write; hidden imports answer NOT_FOUND (tst_safemodejobs)"},
    {"SearchDownloadService::create", "write; the query is frozen with the safe rewrite (tst_searchdownload)"},
    {"SearchDownloadService::preview", "counts only; the frozen query carries the safe rewrite"},
    {"SearchDownloadService::pause", "write; hidden downloads answer NOT_FOUND (tst_searchdownload)"},
    {"SearchDownloadService::resume", "write; hidden downloads answer NOT_FOUND"},
    {"SearchDownloadService::cancel", "write; hidden downloads answer NOT_FOUND"},
    {"SearchDownloadService::retry", "write; hidden downloads answer NOT_FOUND"},
    {"SearchDownloadService::retrySkipped", "write; hidden downloads answer NOT_FOUND"},
    {"SearchDownloadService::dismiss", "write; hidden downloads answer NOT_FOUND"},
    {"ExportService::exportItems", "writes a file; selection filtering is covered by tst_safemodejobs"},
    {"WorkspaceService::create", "write; returns the new, empty workspace"},
    {"WorkspaceService::rename", "write"},
    {"WorkspaceService::remove", "write"},
    {"WorkspaceService::open", "switches safe mode to the opened workspace's own"},
    {"WorkspaceService::writeCheckpoint", "write"},
    {"WorkspaceService::writeCheckpointText", "write"},
    {"AlbumService::openSavedSearch", "the same read as getSavedSearch (swept)"},
    {"AlbumService::createAlbum", "write"},
    {"AlbumService::renameAlbum", "write"},
    {"AlbumService::pinAlbum", "write"},
    {"AlbumService::setAlbumShownInSafeMode", "write; refused in a safe workspace"},
    {"AlbumService::openTemporaryAlbum", "write"},
    {"AlbumService::closeTemporaryAlbum", "write"},
    {"AlbumService::setAlbumCover", "write"},
    {"AlbumService::deleteAlbum", "write"},
    {"AlbumService::discardAlbum", "write"},
    {"AlbumService::addAlbumItem", "write"},
    {"AlbumService::removeAlbumItem", "write"},
    {"AlbumService::removeAlbumItems", "write; hidden items are left out (tst_safemodebackend)"},
    {"AlbumService::takeBackAlbumItem", "write"},
    {"AlbumService::createSavedSearch", "write"},
    {"AlbumService::updateSavedSearch", "write"},
    {"AlbumService::deleteSavedSearch", "write"},
    {"AlbumService::setSavedSearchCover", "write"},
    {"AlbumService::setPicturedSavedSearchCover", "write"},
};

/// `Class::method` of every `void method(..., Reply reply)` declared in a class derived from
/// Service in the headers under `root`.
QStringList typedServiceMethods(const QString &root)
{
    static const QRegularExpression klass(
        QStringLiteral(R"re(\bclass\s+(\w+)\s*(?:final\s*)?:\s*public\s+(?:\w+::)*Service\b)re"));
    static const QRegularExpression method(
        QStringLiteral(R"re(\bvoid\s+(\w+)\s*\(([^;{]*?)\bReply\s+\w+\s*\)\s*;)re"));
    QStringList out;
    QDirIterator it(root, {"*.h"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString text = QString::fromUtf8(f.readAll());
        auto classes = klass.globalMatch(text);
        QList<QPair<qsizetype, QString>> starts;
        while (classes.hasNext()) {
            const auto m = classes.next();
            starts.append({m.capturedStart(), m.captured(1)});
        }
        for (int i = 0; i < starts.size(); ++i) {
            const qsizetype from = starts[i].first;
            const qsizetype to = i + 1 < starts.size() ? starts[i + 1].first : text.size();
            const QString body = text.mid(from, to - from);
            // Only public methods: split the class body at its access labels.
            static const QRegularExpression access(QStringLiteral(R"re(\b(public|protected|private)\s*:)re"));
            QList<QPair<qsizetype, bool>> sections{{0, false}};
            auto labels = access.globalMatch(body);
            while (labels.hasNext()) {
                const auto l = labels.next();
                sections.append({l.capturedStart(), l.captured(1) == QLatin1String("public")});
            }
            auto methods = method.globalMatch(body);
            while (methods.hasNext()) {
                const auto m = methods.next();
                bool isPublic = false;
                for (const auto &[at, pub] : sections)
                    if (at <= m.capturedStart())
                        isPublic = pub;
                if (isPublic)
                    out.append(starts[i].second + "::" + m.captured(1));
            }
        }
    }
    out.removeDuplicates();
    out.sort();
    return out;
}

QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QString::fromLatin1(r.target.mid(r.target.indexOf('?') + 1)));
}

QJsonObject gelbooruPost(qint64 id, const QString &rating)
{
    const QString name = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
    return {{"id", id},
            {"created_at", "Sat Nov 28 04:01:06 -0600 2026"},
            {"score", 1},
            {"width", 800},
            {"height", 600},
            {"md5", name},
            {"rating", rating},
            {"tags", "cat dog " + rating + "_upstream_only"},
            {"file_url", "https://img3.gelbooru.com/images/aa/bb/" + name + ".png"},
            {"preview_url", "https://img3.gelbooru.com/thumbnails/aa/bb/thumbnail_" + name + ".jpg"},
            {"sample_url", "https://img3.gelbooru.com/samples/aa/bb/sample_" + name + ".jpg"},
            {"status", "active"}};
}

const QStringList kRatings{"general", "sensitive", "questionable", "explicit"};
constexpr qint64 kFirstPost = 88000000701;

QByteArray body(const QList<QJsonObject> &posts)
{
    QJsonArray array;
    for (const QJsonObject &p : posts)
        array.append(p);
    return QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"limit", 20}, {"offset", 0},
                                                                 {"count", qint64(posts.size())}}},
                                     {"post", array}})
        .toJson(QJsonDocument::Compact);
}

FakeResponse gelbooruServer(const FakeRequest &request)
{
    QList<QJsonObject> posts;
    for (int i = 0; i < kRatings.size(); ++i)
        posts.append(gelbooruPost(kFirstPost + i, kRatings.at(i)));
    const QUrlQuery q = queryOf(request);
    if (q.queryItemValue("s") == "note") {
        // One note per post whose text names the post, so a leak is visible in the reply.
        FakeResponse r;
        r.headers = {{"Content-Type", "text/xml"}};
        r.body = "<notes type=\"array\"><note id=\"1\" x=\"1\" y=\"1\" width=\"5\" height=\"5\" "
                 "is_active=\"true\" body=\"note_of_" + q.queryItemValue("post_id").toUtf8() + "\"/></notes>";
        return r;
    }
    if (q.hasQueryItem("id")) {
        const qint64 index = q.queryItemValue("id").toLongLong() - kFirstPost;
        return FakeResponse::json(200, index >= 0 && index < posts.size()
                                           ? body({posts.at(index)})
                                           : body({}));
    }
    return FakeResponse::json(200, body(posts));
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

} // namespace

class TstSafeModeSweep : public QObject
{
    Q_OBJECT

    struct Needle {
        QString text;
        QString what;
    };

private slots:
    void methodListIsComplete()
    {
        const QString root = QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/../src/backend";
        QStringList unreviewed;
        QStringList known;
        for (const QString &m : typedServiceMethods(root)) {
            known.append(m);
            if (!kRoutes.contains(m) && !kNotSwept.contains(m))
                unreviewed.append(m);
        }
        QVERIFY2(unreviewed.isEmpty(),
                 qPrintable("Service methods not reviewed for safe mode (add each to kRoutes and "
                            "sweep(), or to kNotSwept with a reason):\n  " + unreviewed.join("\n  ")));
        QStringList stale;
        for (const QString &r : kRoutes)
            if (!known.contains(r))
                stale.append(r);
        for (auto it = kNotSwept.begin(); it != kNotSwept.end(); ++it)
            if (!known.contains(it.key()))
                stale.append(it.key());
        QVERIFY2(stale.isEmpty(), qPrintable("Listed methods that no longer exist:\n  " + stale.join("\n  ")));
    }

    void sweep()
    {
        TestBackend tb;
        Backend &b = *tb.backend;
        FakeHttpServer server(gelbooruServer);
        qobject_cast<GelbooruFetcher *>(b.fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));

        // Explore, in a normal workspace: refs of every rating are handed out and remembered.
        const Result search = svc::search(svc::be(b), QJsonObject{{"query", "cat"}, {"ratings", QJsonArray()}});
        QVERIFY2(search.ok, qPrintable(search.message));
        const QJsonArray found = search.data.toObject().value("posts").toArray();
        QCOMPARE(found.size(), 4);
        QList<Needle> needles;
        QStringList safeRefs;
        for (const QJsonValue &v : found) {
            const QJsonObject p = v.toObject();
            const bool safe = p.value("rating").toString() == "general";
            for (const char *key : {"mediaRef", "previewRef", "sampleRef"}) {
                const QString ref = p.value(key).toString();
                QVERIFY(ref.startsWith("r:"));
                if (safe)
                    safeRefs.append(ref);
                else
                    needles.push_back({ref, QStringLiteral("unsafe remote %1 of post %2").arg(key, p.value("id").toString())});
            }
            if (!safe) {
                needles.push_back({QStringLiteral("\"%1\"").arg(p.value("id").toString()), "unsafe remote post id"});
                needles.push_back({p.value("rating").toString() + "_upstream_only", "tag of an unsafe remote post"});
            }
        }

        // Workspaces: a normal one whose checkpoint shows an unsafe post, and the safe one.
        const QJsonObject unsafePost = found.at(3).toObject();
        const QJsonObject safePost = found.at(0).toObject();
        const auto workspace = [&](const QString &name, bool safe, const QJsonObject &post) {
            const QString id = runOn(b, &WorkspaceService::create, name, safe)
                                   .data.toObject()
                                   .value("id")
                                   .toString();
            const QJsonObject cp{{"id", post.value("id")}, {"width", 1}, {"height", 1},
                                 {"tags", QJsonArray{"cat"}}, {"mediaRef", post.value("mediaRef")},
                                 {"rating", post.value("rating")}};
            const Result put = runOn(b, &WorkspaceService::writeCheckpoint, id,
                                     QDateTime::currentMSecsSinceEpoch() + 60'000,
                                     QJsonValue(checkpointWith(QJsonArray{cp})));
            if (!put.data.toObject().value("applied").toBool())
                qFatal("checkpoint not applied");
            return id;
        };
        const QString plainWs = workspace("Plain", false, unsafePost);
        const QString safeWs = workspace("Safe", true, safePost);
        b.setSafeMode(false);

        const Library L = buildLibrary(b);
        for (const Item &it : L.unsafeItems()) {
            needles.push_back({it.id, "unsafe item id (" + it.rating + ")"});
            needles.push_back({QStringLiteral("\"%1\"").arg(it.remoteId), "remote id of an unsafe item"});
            needles.push_back({it.tag, "tag only an unsafe item carries"});
        }
        for (const QString &id : L.unmarkedAlbums())
            needles.push_back({id, "unmarked album id"});
        needles.push_back({L.remoteUnsafeA, "unsafe remote post in a saved cover"});
        needles.push_back({L.remoteUnsafeB, "unknown remote post in a saved cover"});
        for (const char *name : {"Unmarked", "Unmarked open", "Unmarked empty"})
            needles.push_back({QStringLiteral("\"%1\"").arg(name), "unmarked album name"});

        // Download jobs for every item (failed, so nothing runs).
        for (const Item &it : L.all())
            sql(b,
                "insert into jobs (id, kind, item_id, dedup_key, state, attempts, progress, error, "
                "file_url) values (?, 'original', ?, ?, 'failed', 1, 0, 'HTTP 404', ?)",
                {"job-" + it.id, it.id, "dedup-" + it.id, it.fileUrl});

        // A removal the global Undo still offers (its id is in every layout).
        QVERIFY(svc::removeFavorite(svc::be(b), L.s.id).ok);

        // ---- open the safe workspace ----
        QVERIFY(runOn(b, &WorkspaceService::open, safeWs).ok);
        QVERIFY(b.safeMode());
        b.setSafeMode(true);

        QStringList allRemote;
        for (const Item &it : L.all())
            allRemote.append(it.remoteId);
        for (int i = 0; i < kRatings.size(); ++i)
            allRemote.append(QString::number(kFirstPost + i));
        allRemote += {L.remoteSafeA, L.remoteSafeB, L.remoteUnsafeA, L.remoteUnsafeB};
        QString remoteQuery;
        for (const QString &id : allRemote)
            remoteQuery += "&remoteId=" + id;

        const QStringList albums = L.markedAlbums() + L.unmarkedAlbums() + QStringList{"nope"};
        const QStringList savedIds{L.savedSafeCover, L.savedUnsafeCover, L.savedItemCover,
                                   L.savedMixedItems, L.savedPlain, "nope"};
        const QStringList patterns{"only", "shared", "e", "s", "q", "g", "u", "cat", "_"};
        QStringList itemIds;
        for (const Item &it : L.all())
            itemIds.append(it.id);
        const QStringList queries{"", "shared_tag", "rating:explicit", "rating:questionable",
                                  "rating:sensitive", "-rating:general", "~rating:explicit ~shared_tag",
                                  "-shared_tag", "only", "cat"};
        // (Queries naming a hidden tag aren't swept: the page echoes the typed query back.
        // tst_safemodebackend checks that they find nothing.)

        // route -> calls: label and the call itself
        QHash<QString, QList<QPair<QString, std::function<Result()>>>> calls;
        const auto addTyped = [&](const QString &route, const QString &label,
                                  std::function<void(Reply)> start) {
            calls[route].append({route + " " + label, [start] { return awaitReply(start); }});
        };
        for (int i = 0; i < kRatings.size(); ++i)
            addTyped("SourceService::postById", QString::number(kFirstPost + i), [&b, i](Reply r) {
                b.service<SourceService>()->postById(QString::number(kFirstPost + i), std::move(r));
            });
        auto *notesService = b.service<NotesService>();
        for (int i = 0; i < kRatings.size(); ++i) {
            const QJsonObject post{{"id", QString::number(kFirstPost + i)}, {"hasNotes", true}};
            addTyped("NotesService::notes", "remote " + QString::number(kFirstPost + i),
                     [notesService, post](Reply r) { notesService->notes(post, std::move(r)); });
        }
        for (const Item &it : L.all()) {
            const QJsonObject post{{"id", it.id}, {"remoteId", it.remoteId},
                                   {"mediaRef", "i:" + it.id}};
            addTyped("NotesService::notes", "item " + it.id,
                     [notesService, post](Reply r) { notesService->notes(post, std::move(r)); });
        }
        for (const Item &it : L.unsafeItems())
            if (!it.remoteId.isEmpty())
                needles.push_back({"note_of_" + it.remoteId, "note of an unsafe saved item"});
        for (int i = 0; i < kRatings.size(); ++i)
            if (kRatings.at(i) != "general")
                needles.push_back({"note_of_" + QString::number(kFirstPost + i), "note of an unsafe remote post"});
        addTyped("SourceService::status", "", [&b](Reply r) { b.service<SourceService>()->status(std::move(r)); });
        addTyped("SourceService::settings", "", [&b](Reply r) { b.service<SourceService>()->settings(std::move(r)); });
        addTyped("SourceService::settingsOn", "", [&b](Reply r) {
            b.service<SourceService>()->settingsOn(QStringLiteral("rule34.xxx"), std::move(r));
        });
        auto *albumService = b.service<AlbumService>();
        addTyped("AlbumService::listAlbums", "", [albumService](Reply r) { albumService->listAlbums(std::move(r)); });
        QStringList remoteIds;
        for (const Item &it : L.all()) {
            remoteIds.append(it.remoteId);
            addTyped("AlbumService::albumMemberships", "itemId=" + it.id, [albumService, it](Reply r) {
                albumService->albumMemberships(it.id, {}, std::move(r));
            });
            addTyped("AlbumService::albumMemberships", "remoteId=" + it.remoteId, [albumService, it](Reply r) {
                albumService->albumMemberships({}, it.remoteId, std::move(r));
            });
        }
        for (const QString &id : albums) {
            addTyped("AlbumService::albumLookup", id, [albumService, id, remoteIds](Reply r) {
                albumService->albumLookup(id, remoteIds, std::move(r));
            });
            addTyped("AlbumService::getAlbum", id, [albumService, id](Reply r) { albumService->getAlbum(id, std::move(r)); });
            for (const QString &p : patterns)
                addTyped("AlbumService::albumSuggestions", id + " " + p, [albumService, id, p](Reply r) {
                    albumService->albumSuggestions(id, p, std::move(r));
                });
            for (const QString &q : queries)
                for (const QString sort : {"", "Oldest"})
                    addTyped("AlbumService::albumPage", id + " " + q + " " + sort,
                             [albumService, id, q, sort](Reply r) {
                                 albumService->albumPage(id, q, sort, 0,
                                                         library::SearchBlacklist::Mode::Blur,
                                                         std::move(r));
                             });
            addTyped("AlbumService::albumPage", id, [albumService, id](Reply r) {
                albumService->albumPage(id, {}, {}, 0, library::SearchBlacklist::Mode::Blur,
                                        std::move(r));
            });
        }
        for (const QString q : {"", "cat", "dog", "fish", "rating"})
            addTyped("AlbumService::listSavedSearches", q, [albumService, q](Reply r) { albumService->listSavedSearches(q, {}, std::move(r)); });
        addTyped("AlbumService::listSavedSearches", "type=search", [albumService](Reply r) {
            albumService->listSavedSearches({}, "search", std::move(r));
        });
        for (const QString &id : savedIds)
            addTyped("AlbumService::getSavedSearch", id, [albumService, id](Reply r) { albumService->getSavedSearch(id, std::move(r)); });
        addTyped("AlbumService::albumsPage", "", [albumService](Reply r) { albumService->albumsPage(std::move(r)); });
        // The saved searches of the fixture (safemodefixture.h) by their applied query.
        for (const QString q : {"cat", "dog", "bird", "fish", "rating:explicit"})
            addTyped("AlbumService::matchSavedSearch", q, [albumService, q](Reply r) {
                albumService->matchSavedSearch(QJsonObject{{"query", q}}, std::move(r));
            });
        auto *items = b.service<library::ItemService>();
        addTyped("ItemService::lookupFavorites", "", [items, allRemote](Reply r) {
            items->lookupFavorites(allRemote, std::move(r));
        });
        for (const QString &p : patterns)
            addTyped("ItemService::favoriteSuggestions", p, [items, p](Reply r) { items->favoriteSuggestions(p, std::move(r)); });
        addTyped("ItemService::favoritesPage", "", [items](Reply r) {
            items->favoritesPage({}, {}, 0, library::SearchBlacklist::Mode::Blur, std::move(r));
        });
        for (const QString &q : queries)
            for (const QString sort : {"Newest", "Oldest", "Score", "Random"})
                addTyped("ItemService::favoritesPage", q + " " + sort, [items, q, sort](Reply r) {
                    items->favoritesPage(q, sort, 0, library::SearchBlacklist::Mode::Blur,
                                         std::move(r));
                });
        addTyped("ItemService::currentRemoval", "", [items](Reply r) { items->currentRemoval(std::move(r)); });
        addTyped("ItemService::itemsById", "", [items, itemIds](Reply r) { items->itemsById(itemIds, std::move(r)); });
        auto *workspaces = b.service<WorkspaceService>();
        addTyped("WorkspaceService::list", "", [workspaces](Reply r) { workspaces->list(std::move(r)); });
        for (const QString &id : {safeWs, plainWs})
            addTyped("WorkspaceService::get", id, [workspaces, id](Reply r) { workspaces->get(id, std::move(r)); });
        auto *imports = b.service<CollectionImportService>();
        addTyped("CollectionImportService::get", "nope", [imports](Reply r) { imports->get("nope", std::move(r)); });
        auto *jobs = b.service<JobService>();
        addTyped("JobService::list", "", [jobs](Reply r) { jobs->list(std::move(r)); });
        auto *originals = b.service<OriginalStore>();
        for (const QString &id : itemIds)
            addTyped("OriginalStore::info", id, [originals, id](Reply r) { originals->info(id, std::move(r)); });
        for (auto it = calls.begin(); it != calls.end(); ++it)
            QVERIFY2(kRoutes.contains(it.key()), qPrintable("not in kRoutes: " + it.key()));
        QCOMPARE(calls.size(), kRoutes.size());

        QStringList leaks;
        QString everything;
        for (const QString &route : kRoutes) {
            for (const auto &[c, run] : calls.value(route)) {
                const Result r = run();
                QVERIFY2(r.code != "INTERNAL", qPrintable(c + " -> " + r.message));
                const QString text = jsonText(r);
                everything += text;
                for (const Needle &n : needles)
                    if (text.contains(n.text))
                        leaks.append(QStringLiteral("%1: %2 (%3)").arg(c.left(160), n.what, n.text));
            }
        }
        leaks.removeDuplicates();

        // The sweep saw the visible library (it isn't vacuous).
        for (const Item &it : L.safeItems())
            QVERIFY2(everything.contains(it.id), qPrintable("safe item missing: " + it.id));
        for (const QString &id : L.markedAlbums())
            QVERIFY2(everything.contains(id), qPrintable("marked album missing: " + id));
        for (const QString &ref : safeRefs)
            QVERIFY2(everything.contains(ref), qPrintable("safe ref missing: " + ref));
        QVERIFY(everything.contains(L.remoteSafeA));
        QVERIFY2(everything.contains("note_of_" + L.g1.remoteId), "safe item's notes missing");

        QVERIFY2(leaks.isEmpty(), qPrintable("Hidden content in safe-mode replies:\n  " + leaks.join("\n  ")));
    }
};

QTEST_MAIN(TstSafeModeSweep)
#include "tst_safemodesweep.moc"
