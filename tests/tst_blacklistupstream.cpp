// Tag blacklist sent upstream (docs/features/tag-blacklist.md, "Explore: left out upstream" and
// the Gelbooru and import parts of "Behavior and rules").

#include "backend/jobs/collectionimportservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backendtestutil.h"
#include "core/exploresearch.h"
#include "core/navigation.h"
#include "exploresearch.h"
#include "fakehttpserver.h"
#include "jobsfakes.h"
#include "selectioncontroller.h"
#include "sourcecontroller.h"
#include "svccall.h"
#include "workspacecontroller.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

using namespace panbooru::backend;
namespace core = panbooru::core;

namespace
{

QJsonObject samplePost()
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/gelbooru/posts.json");
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture posts.json");
    return QJsonDocument::fromJson(f.readAll()).object().value("post").toArray().first().toObject();
}

/// Gelbooru page `pid` of a result set of `total` posts.
QByteArray gelbooruPage(int pid, int total)
{
    static const QJsonObject sample = samplePost();
    const int perPage = core::explorePageSize;
    QJsonArray posts;
    for (int i = pid * perPage; i < std::min(total, (pid + 1) * perPage); ++i) {
        QJsonObject p = sample;
        const int id = 1'000'000 + total - i;
        p.insert("id", id);
        const QString md5 = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
        p.insert("md5", md5);
        p.insert("image", md5 + ".jpg");
        posts.append(p);
    }
    QJsonObject root{
        {"@attributes",
         QJsonObject{{"limit", perPage}, {"offset", pid * perPage}, {"count", total}}}};
    if (!posts.isEmpty())
        root.insert("post", posts);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QUrlQuery queryOf(const FakeRequest &request)
{
    return QUrlQuery(QUrl(QString::fromUtf8(request.target)).query());
}

QString tagsOf(const FakeRequest &request)
{
    return queryOf(request).queryItemValue("tags", QUrl::FullyDecoded);
}

core::BlacklistList list(const QStringList &tags, const QStringList &ratings = {})
{
    core::BlacklistList l;
    l.tags = tags;
    l.ratings = ratings;
    return l;
}

QVariantMap filters(const core::SearchFilters &f = core::defaultSearchFilters())
{
    return core::filtersToMap(f);
}

} // namespace

class TstBlacklistUpstream : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

    struct Fixture {
        TestBackend tb;
        FakeHttpServer server;
        SourceController source;
        WorkspaceController workspace;
        ExploreSearch search;

        Fixture()
            // 45 posts, 40 of them without `gore` (the blacklist hides 5).
            : server([](const FakeRequest &r) {
                  const int total = tagsOf(r).split(' ').contains("-gore") ? 40 : 45;
                  return FakeResponse::json(
                      200, gelbooruPage(queryOf(r).queryItemValue("pid").toInt(), total));
              }),
              source(tb.backend.get()), workspace(tb.backend.get())
        {
            auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
            f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
            search.setSource(&source);
            search.setWorkspace(&workspace);
        }

        bool openWorkspace(bool safe = false)
        {
            workspace.createWorkspace("Test", safe);
            if (!QTest::qWaitFor([&] { return workspace.phase() == "ready"; }, 5000))
                return false;
            if (workspace.activeId().isEmpty())
                workspace.startSearch();
            search.setReady(true);
            return !workspace.activeId().isEmpty();
        }

        void setBlacklist(const core::BlacklistList &l)
        {
            tb.backend->setBlacklist(tb.backend->blacklistWorkspace(), l);
        }

        bool waitIdle(int ms = 5000)
        {
            return QTest::qWaitFor([&] { return !search.loading() && !search.paging(); }, ms);
        }

        static bool isCount(const FakeRequest &r) { return queryOf(r).queryItemValue("limit") == "1"; }
        /// Page requests only (the "N hidden" count requests one post).
        QList<FakeRequest> pageRequests() const
        {
            QList<FakeRequest> out;
            for (const FakeRequest &r : server.requests())
                if (!isCount(r))
                    out << r;
            return out;
        }
        QList<FakeRequest> countRequests() const
        {
            QList<FakeRequest> out;
            for (const FakeRequest &r : server.requests())
                if (isCount(r))
                    out << r;
            return out;
        }
        QString lastTags() const { return tagsOf(pageRequests().last()); }

        /// A search from the search row, as ExplorePage runs it: the view's query, then restart.
        void run(const QString &query)
        {
            workspace.replaceTag(query);
            search.restart(workspace.activeId(), query, filters());
        }
    };

private slots:
    void initTestCase()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    // ---- core ----

    void termsForBlacklistedAskedAndExcludedTags()
    {
        const core::BlacklistList l =
            list({"gore", "blood", "spider", "artist_name"}, {"explicit"});
        // Normal workspace: the query asks for blood (skipped), already excludes spider (not sent
        // twice), and every rating is selected (no restriction).
        core::UpstreamTerms t = core::searchBlacklistTerms(
            "scenery blood -spider", {"General", "Sensitive", "Questionable", "Explicit"}, l,
            false);
        QCOMPARE(t.terms, (QStringList{"-gore", "-artist_name", "-rating:explicit"}));
        QCOMPARE(t.skipped, (QStringList{"blood"}));
        // A rating the filter selects wins as well.
        t = core::searchBlacklistTerms("scenery", {"explicit"}, l, false);
        QCOMPARE(t.terms, (QStringList{"-gore", "-blood", "-spider", "-artist_name"}));
        QCOMPARE(t.skipped, (QStringList{"rating:explicit"}));

        // Safe workspace: no rating terms, and the query's own rating terms are dropped first.
        t = core::searchBlacklistTerms("scenery blood -spider rating:explicit", {}, l, true);
        QCOMPARE(t.terms, (QStringList{"-gore", "-artist_name"}));
        QCOMPARE(t.skipped, (QStringList{"blood"}));

        QVERIFY(core::searchBlacklistTerms("cat", {}, {}, false).terms.isEmpty());
    }

    void viewBlacklistFollowsTheAppliedQuery()
    {
        const core::BlacklistList l = list({"gore"});
        const QVariantMap applied = core::appliedMap("cat", core::defaultSearchFilters(), l);
        core::ViewBlacklist vb = core::viewBlacklist({{"query", "cat"}, {"applied", applied}});
        QVERIFY(vb.applied);
        QCOMPARE(vb.list, l);
        QVERIFY(!vb.off);
        QCOMPARE(vb.sent(), l);
        // Another query: a new search.
        QVERIFY(!core::viewBlacklist({{"query", "dog"}, {"applied", applied}}).applied);
        // Searched without the blacklist: nothing is sent.
        const QVariantMap off = core::appliedMap("cat", core::defaultSearchFilters(), l, true);
        vb = core::viewBlacklist({{"query", "cat"}, {"applied", off}});
        QVERIFY(vb.off);
        QVERIFY(vb.sent().isEmpty());

        // The map round-trips through AppliedView (the checkpoint's form).
        const auto parsed = core::appliedFromJson(QJsonObject::fromVariantMap(off));
        QVERIFY(parsed);
        QCOMPARE(parsed->blacklist, l);
        QVERIFY(parsed->blacklistOff);
    }

    void indicatorStates()
    {
        const core::BlacklistList l = list({"gore", "blood"});
        core::ViewBlacklist on{l, false, true};
        core::BlacklistIndicator i = core::blacklistIndicator(on, "scenery blood", {}, l, false);
        QCOMPARE(i.state, QString("on"));
        QCOMPARE(i.leftOut, (QStringList{"gore"}));
        QCOMPARE(i.skipped, (QStringList{"blood"}));
        // A view searched with an empty list shows nothing.
        QCOMPARE(core::blacklistIndicator({{}, false, true}, "cat", {}, l, false).state, QString());
        // "Blacklist off" shows while there is a list to search with.
        QCOMPARE(core::blacklistIndicator({l, true, true}, "cat", {}, l, false).state,
                 QString("off"));
        QCOMPARE(core::blacklistIndicator({l, true, true}, "cat", {}, {}, false).state, QString());
    }

    // ---- Explore searches ----

    void searchSendsTheFixedList()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore", "blood", "spider"}, {"explicit"}));
        fx.run("scenery blood -spider");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("scenery blood -spider -gore -rating:explicit"));
        const QVariantMap indicator = fx.search.blacklistIndicator(fx.workspace.activeViewMap());
        QCOMPARE(indicator.value("state").toString(), QString("on"));
        QCOMPARE(indicator.value("leftOut").toStringList(),
                 (QStringList{"gore", "rating:explicit"}));
        QCOMPARE(indicator.value("skipped").toStringList(), (QStringList{"blood"}));

        // Editing the blacklist affects only the next search: the next page keeps the old list.
        fx.setBlacklist(list({"cat"}));
        fx.search.loadMore();
        QTRY_COMPARE(fx.pageRequests().size(), 2);
        QVERIFY(fx.waitIdle());
        QCOMPARE(queryOf(fx.pageRequests().last()).queryItemValue("pid"), QString("1"));
        QCOMPARE(fx.lastTags(), QString("scenery blood -spider -gore -rating:explicit"));

        // A new search takes the current list.
        fx.run("scenery");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("scenery -cat"));
    }

    void safeWorkspaceSendsNoRatingTerms()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace(true));
        fx.setBlacklist(list({"gore", "blood"}, {"explicit"}));
        fx.run("scenery blood rating:explicit");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("scenery blood rating:general -gore"));
    }

    void countSendsNoBlacklistAndOnePost()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}, {"explicit"}));
        const Result r = fx.tb.run(&SourceService::count, QString("cat"), QStringList());
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("total").toInt(), 45);
        QCOMPARE(fx.server.requests().size(), 1);
        const QUrlQuery q = queryOf(fx.server.requests().last());
        QCOMPARE(tagsOf(fx.server.requests().last()), QString("cat"));
        QCOMPARE(q.queryItemValue("limit"), QString("1"));

        // Safe workspace: the same rating rewrite as the search.
        Fixture safe;
        QVERIFY(safe.openWorkspace(true));
        safe.setBlacklist(list({"gore"}));
        QVERIFY(safe.tb.run(&SourceService::count, QString("cat rating:explicit"), QStringList()).ok);
        QCOMPARE(tagsOf(safe.server.requests().last()), QString("cat rating:general"));
    }

    void hiddenCountIsTheDifferenceOfTotals()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        QTRY_COMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), 5);
        QCOMPARE(fx.countRequests().size(), 1);
        QCOMPARE(tagsOf(fx.countRequests().last()), QString("cat"));

        // Later pages don't count again.
        fx.search.loadMore();
        QTRY_COMPARE(fx.pageRequests().size(), 2);
        QVERIFY(fx.waitIdle());
        QTest::qWait(100);
        QCOMPARE(fx.countRequests().size(), 1);

        // "Blacklist off": no count.
        fx.search.toggleBlacklist(fx.workspace.activeViewMap().value("id").toString());
        QVERIFY(fx.waitIdle());
        QTest::qWait(100);
        QCOMPARE(fx.countRequests().size(), 1);
        QCOMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), -1);
    }

    void repeatedSearchDropsTheOldNumberAtOnce()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        QTRY_COMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), 5);
        // The same search again: no number until its own count answers.
        fx.run("cat");
        QCOMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), -1);
        QVERIFY(fx.waitIdle());
        QTRY_COMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), 5);
    }

    void noCountWithoutBlacklistTerms()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        QTest::qWait(100);
        QVERIFY(fx.countRequests().isEmpty());
        QCOMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), -1);
    }

    void staleCountDoesNotLabelANewerSearch()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        fx.run("cat");
        // A new search in the same view before the count answers: its own count, its own tags.
        fx.run("dog");
        QVERIFY(fx.waitIdle());
        QTRY_COMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("hidden").toInt(), 5);
        QCOMPARE(tagsOf(fx.countRequests().last()), QString("dog"));
    }

    void newViewTakesTheCurrentListOnFirstLoad()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        // A branched view has no applied search: its first load is a new search.
        const QString id = fx.workspace.newView("cat", true);
        fx.search.load(id, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat -gore"));
        const core::ViewBlacklist vb = core::viewBlacklist(fx.workspace.viewById(id));
        QVERIFY(vb.applied);
        QCOMPARE(vb.list, list({"gore"}));
    }

    void blacklistOffViewSendsNoTerms()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}, {"explicit"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat -gore -rating:explicit"));

        // "Blacklist on" clicked: the same search without the blacklist, in the same view.
        const QString viewId = fx.workspace.activeViewMap().value("id").toString();
        const int views = fx.workspace.viewCount();
        fx.search.toggleBlacklist(viewId);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.workspace.viewCount(), views);
        QCOMPARE(fx.workspace.activeViewMap().value("id").toString(), viewId);
        QCOMPARE(fx.lastTags(), QString("cat"));
        QCOMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("state").toString(),
            QString("off"));
        fx.search.loadMore();
        QTRY_COMPARE(fx.pageRequests().size(), 3);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat"));

        // "Blacklist off" clicked: with the current list again.
        fx.setBlacklist(list({"spider"}));
        fx.search.toggleBlacklist(viewId);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.workspace.viewCount(), views);
        QCOMPARE(fx.lastTags(), QString("cat -spider"));
        QCOMPARE(
            fx.search.blacklistIndicator(fx.workspace.activeViewMap()).value("state").toString(),
            QString("on"));
    }

    void switchedOffStaysOffForTheViewsLaterSearches()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        const QString viewId = fx.workspace.activeId();
        const auto state = [&fx] {
            return fx.search.blacklistIndicator(fx.workspace.activeViewMap())
                .value("state")
                .toString();
        };
        fx.search.toggleBlacklist(viewId);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat"));

        // Another query, then the same one with another filter.
        fx.run("dog");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("dog"));
        QCOMPARE(state(), QString("off"));
        core::SearchFilters oldest = core::defaultSearchFilters();
        oldest.sort = QStringLiteral("Oldest");
        fx.search.restart(viewId, "dog", filters(oldest));
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("dog sort:id:asc"));
        QCOMPARE(state(), QString("off"));

        // A query changed while the view wasn't shown is searched by load().
        fx.workspace.replaceTag("bird");
        fx.search.load(viewId, "bird", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("bird"));
        QCOMPARE(state(), QString("off"));

        // A new tab starts with the blacklist; the first one keeps its switch.
        const QString other = fx.workspace.newView("fish", false);
        fx.search.load(other, "fish", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("fish -gore"));
        QCOMPARE(state(), QString("on"));
        fx.workspace.chooseView(viewId);
        QCOMPARE(state(), QString("off"));

        // Switched on again, it stays on.
        fx.search.toggleBlacklist(viewId);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("bird -gore"));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat -gore"));
        QCOMPARE(state(), QString("on"));
    }

    void listSurvivesTheCheckpoint()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}, {"explicit"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        fx.workspace.flushCheckpoint();

        auto storedApplied = [&]() -> std::optional<core::AppliedView> {
            QString text;
            fx.tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.exec("select checkpoint from workspaces");
                if (q.next())
                    text = q.value(0).toString();
            });
            const QJsonObject checkpoint = QJsonDocument::fromJson(text.toUtf8()).object();
            for (const QJsonValue &v : checkpoint.value("views").toArray()) {
                const core::ExplorationView view = core::viewFromJson(v.toObject());
                if (view.query == "cat")
                    return view.applied;
            }
            return std::nullopt;
        };
        QTRY_VERIFY(storedApplied().has_value() && !storedApplied()->blacklist.isEmpty());
        QCOMPARE(storedApplied()->blacklist, list({"gore"}, {"explicit"}));
        QVERIFY(!storedApplied()->blacklistOff);
    }

    // ---- collection imports ----

    void importSendsTheListItWasQueuedWith()
    {
        jobstest::DataDir data;
        QString id;
        {
            auto backend = data.open();
            backend->setBlacklist(QStringLiteral("w"), list({"gore", "blood"}, {"explicit"}));
            auto fake = std::make_unique<FakeFetcher>();
            fake->handler = [](const QUrlQuery &q) -> std::optional<QByteArray> {
                const int pid = q.queryItemValue("pid").toInt();
                if (pid >= 1)
                    return std::nullopt; // the process dies while this request is in flight
                return jobstest::postsPage(pid, 45);
            };
            FakeFetcher *raw = fake.get();
            backend->setFetcher(std::move(fake));
            const Result created =
                svc::createImport(*backend, QJsonObject{{"destination", "favorite"},
                                                        {"source", "gelbooru"},
                                                        {"query", "cat blood"}});
            QVERIFY(created.ok);
            id = created.data.toObject().value("import").toObject().value("id").toString();
            QTRY_VERIFY_WITH_TIMEOUT(raw->pids() == (QList<int>{0, 1}), 10000);
            QCOMPARE(raw->requests.at(0).queryItemValue("tags", QUrl::FullyDecoded),
                     QString("cat blood -gore -rating:explicit"));
        }
        {
            // Resumed after a restart with another list: the stored one is still sent.
            auto backend = data.open();
            backend->setBlacklist(QStringLiteral("w"), list({"spider"}));
            auto fake = std::make_unique<FakeFetcher>();
            fake->handler = [](const QUrlQuery &q) -> std::optional<QByteArray> {
                return jobstest::postsPage(q.queryItemValue("pid").toInt(), 45);
            };
            FakeFetcher *raw = fake.get();
            backend->setFetcher(std::move(fake));
            QTRY_COMPARE_WITH_TIMEOUT(svc::getImport(*backend, id)
                                          .data.toObject()
                                          .value("import")
                                          .toObject()
                                          .value("state")
                                          .toString(),
                                      QString("succeeded"), 10000);
            QVERIFY(!raw->requests.isEmpty());
            for (const QUrlQuery &q : raw->requests)
                QCOMPARE(q.queryItemValue("tags", QUrl::FullyDecoded),
                         QString("cat blood -gore -rating:explicit"));
        }
    }

    void localAndFavoriteImportsStoreNoList()
    {
        jobstest::DataDir data;
        auto backend = data.open();
        backend->setBlacklist(QStringLiteral("w"), list({"gore"}));
        const Result created = svc::createImport(
            *backend,
            QJsonObject{{"destination", "favorite"}, {"source", "favorites"}, {"query", ""}});
        QVERIFY2(created.ok, qPrintable(created.message));
        QVariant stored;
        backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select blacklist from collection_imports");
            if (q.next())
                stored = q.value(0);
        });
        QVERIFY(stored.isNull());
    }

    // G98: "All 45 matching posts selected" in a view whose blacklist is off means those 45: the
    // whole search is added as the view shows it, not as the current list would leave it.
    void wholeSearchOfABlacklistOffViewIsTakenAsShown()
    {
        Fixture fx;
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({"gore"}));
        fx.run("cat");
        QVERIFY(fx.waitIdle());
        fx.search.toggleBlacklist(fx.workspace.activeId());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.lastTags(), QString("cat"));
        QCOMPARE(int(fx.search.total()), 45);

        QVERIFY(svc::pauseJobs(*fx.tb.backend).ok); // no media host here: originals stay queued
        // Select all, then Favorite, as Gallery.qml does.
        SelectionController selection;
        QStringList loaded;
        for (const QVariant &post : fx.search.posts())
            loaded << post.toMap().value("id").toString();
        const QString key = fx.workspace.activeId();
        selection.selectLoaded(key, loaded, fx.search.scopeOf(fx.workspace.activeViewMap()));
        const QVariantMap body =
            selection.importRequest(key, {{"operation", "add"}, {"destination", "favorite"}}).toMap();
        const Result created =
            svc::createImport(*fx.tb.backend, QJsonObject::fromVariantMap(body));
        QVERIFY2(created.ok, qPrintable(created.message));
        const QString id = created.data.toObject().value("import").toObject().value("id").toString();
        QTRY_COMPARE_WITH_TIMEOUT(svc::getImport(*fx.tb.backend, id).data.toObject()
                                      .value("import").toObject().value("state").toString(),
                                  QString("succeeded"), 10000);
        QCOMPARE(fx.lastTags(), QString("cat"));
        QCOMPARE(jobstest::scalar(*fx.tb.backend, "select count(*) from favorites").toInt(), 45);
    }

    // G165: "Open post N" asks for that one post, so the blacklist does not leave it out
    // (docs/features/tag-blacklist.md, "Viewer": a post opened by id is one the blacklist can match).
    // It is marked, so the page blurs it, when the blacklist does match it.
    void aPostOpenedByIdIsNotLeftOut_data()
    {
        QTest::addColumn<bool>("marked");
        QTest::newRow("matched") << true;
        QTest::newRow("not matched") << false;
    }
    void aPostOpenedByIdIsNotLeftOut()
    {
        QFETCH(bool, marked);
        const QString tag = marked ? samplePost().value("tags").toString().split(' ').first()
                                   : QStringLiteral("gore");
        QVERIFY(!tag.isEmpty());
        Fixture fx;
        FakeHttpServer server([tag](const FakeRequest &r) {
            const QStringList tags = tagsOf(r).split(' ');
            const bool found = tags.contains("id:1000001") && !tags.contains("-" + tag);
            return FakeResponse::json(200, gelbooruPage(0, found ? 1 : 0));
        });
        auto *f = qobject_cast<GelbooruFetcher *>(fx.tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QVERIFY(fx.openWorkspace());
        fx.setBlacklist(list({tag}));

        const QString id = fx.workspace.newPostView("1000001");
        const QVariantMap view = fx.workspace.viewById(id);
        fx.search.load(id, view.value("query").toString(), fx.search.filtersOf(view));
        QVERIFY(fx.waitIdle());
        QVERIFY(!server.requests().isEmpty());
        QVERIFY2(fx.search.posts().size() == 1,
                 qPrintable("no post for " + tagsOf(server.requests().last())));
        QCOMPARE(fx.search.posts().first().toMap().value("id").toString(), QString("1000001"));
        QCOMPARE(fx.search.posts().first().toMap().value("blacklisted").toBool(), marked);
        // The same when the view is shown again from its stored posts.
        QVERIFY(fx.search.adopt(id));
        QCOMPARE(fx.search.posts().first().toMap().value("blacklisted").toBool(), marked);
    }

};

QTEST_MAIN(TstBlacklistUpstream)
#include "tst_blacklistupstream.moc"
