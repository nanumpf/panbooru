#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backendaccess.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "core/exploresearch.h"
#include "exploresearch.h"
#include "fakehttpserver.h"
#include "sourcecontroller.h"
#include "workspacecontroller.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

#include <atomic>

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

/// Gelbooru page `pid` of a result set of `total` posts with ids total, total-1, ...
QByteArray gelbooruPage(int pid, int total, int perPage = core::explorePageSize)
{
    static const QJsonObject sample = samplePost();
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
    QJsonObject root{{"@attributes", QJsonObject{{"limit", perPage}, {"offset", pid * perPage},
                                                 {"count", total}}}};
    if (!posts.isEmpty())
        root.insert("post", posts);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

int pidOf(const FakeRequest &request)
{
    return QUrlQuery(QUrl(QString::fromUtf8(request.target)).query()).queryItemValue("pid").toInt();
}

QVariantMap filters(const core::SearchFilters &f = core::defaultSearchFilters())
{
    return core::filtersToMap(f);
}

QByteArray booruFixture(const QString &path)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/boorus/" + path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(path));
    return f.readAll();
}

/// Adds the known booru `id` and points its API host at `server`.
bool addBooru(TestBackend &tb, FakeHttpServer &server, const QString &id)
{
    for (const auto &profile : core::knownBoorus()) {
        if (profile.id != id)
            continue;
        if (!runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok)
            return false;
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
        return true;
    }
    return false;
}

} // namespace

class TstExploreSearch : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

    struct Fixture {
        TestBackend tb;
        FakeHttpServer server;
        SourceController source;
        WorkspaceController workspace;
        ExploreSearch search;

        explicit Fixture(FakeHttpServer::Handler handler)
            : server(std::move(handler)), source(tb.backend.get()), workspace(tb.backend.get())
        {
            auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
            f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
            search.setSource(&source);
            search.setWorkspace(&workspace);
        }

        bool openWorkspace()
        {
            QSignalSpy phase(&workspace, &WorkspaceController::phaseChanged);
            workspace.createWorkspace("Test", false);
            if (!QTest::qWaitFor([&] { return workspace.phase() == "ready"; }, 5000))
                return false;
            if (workspace.activeId().isEmpty())
                workspace.startSearch();
            search.setReady(true);
            return !workspace.activeId().isEmpty();
        }

        bool waitIdle(int ms = 5000)
        {
            return QTest::qWaitFor([&] { return !search.loading() && !search.paging(); }, ms);
        }
    };

private slots:
    void initTestCase()
    {
        // Keep WorkspaceController's "last workspace" out of the user's settings.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    // ---- core ----

    void sortAndMediaTags()
    {
        QCOMPARE(core::sortTag("Newest", 0), QString());
        QCOMPARE(core::sortTag("Oldest", 0), QString("sort:id:asc"));
        QCOMPARE(core::sortTag("Highest score", 0), QString("sort:score"));
        QCOMPARE(core::sortTag("Random", 42), QString("sort:random:42"));

        QCOMPARE(core::mediaTag({"Images", "Animated images", "Videos"}), QString());
        QCOMPARE(core::mediaTag({}), QString());
        QCOMPARE(core::mediaTag({"Videos"}), QString("video"));
        QCOMPARE(core::mediaTag({"Animated images"}), QString("animated"));
        QCOMPARE(core::mediaTag({"Animated images", "Videos"}), QString());
        QCOMPARE(core::mediaTag({"Images"}), QString("-video -animated"));
        QCOMPARE(core::mediaTag({"Images", "Videos"}), QString("-animated"));
        QCOMPARE(core::mediaTag({"Images", "Animated images"}), QString("-video"));
    }

    void upstreamQueryAddsWindowSortAndMedia()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        QCOMPARE(core::upstreamQuery(" cat ", f), QString(" cat ")); // untouched without extras
        f.sort = "Oldest";
        f.media = {"Videos"};
        f.fromId = 100;
        f.toId = 200;
        QCOMPARE(core::upstreamQuery("cat", f), QString("cat id:>=100 id:<200 sort:id:asc video"));
        QCOMPARE(core::upstreamQuery("", f), QString("id:>=100 id:<200 sort:id:asc video"));
    }

    void loneTag()
    {
        QCOMPARE(core::loneTag("  cat  "), QString("cat"));
        QCOMPARE(core::loneTag("cat dog"), QString());
        QCOMPARE(core::loneTag("-cat"), QString());
        QCOMPARE(core::loneTag("rating:general"), QString());
        QCOMPARE(core::loneTag(""), QString());
    }

    void viewFiltersFollowTheAppliedQuery()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        f.sort = "Random";
        f.seed = 7;
        f.rating = {"General"};
        f.postedFrom = "2024-05-01";
        f.fromId = 5;
        const QVariantMap applied = core::appliedMap("cat", f);
        QCOMPARE(applied.value("seed").toDouble(), 7.0);
        QVERIFY(!applied.contains("postedTo"));
        QVERIFY(!applied.contains("toId"));

        QCOMPARE(core::viewFilters({{"query", "cat"}, {"applied", applied}}), f);
        // An applied map of another query is ignored.
        QCOMPARE(core::viewFilters({{"query", "dog"}, {"applied", applied}}),
                 core::defaultSearchFilters());
        QCOMPARE(core::viewFilters({{"query", "dog"}, {"applied", QVariant()}}),
                 core::defaultSearchFilters());
        // The seed is stored for Random only.
        f.sort = "Newest";
        QVERIFY(!core::appliedMap("cat", f).contains("seed"));
    }

    void filtersRoundTripThroughMaps()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        QCOMPARE(core::filtersFromMap(core::filtersToMap(f)), f);
        QVERIFY(!core::filtersToMap(f).contains("fromId"));
        f.toId = 9;
        QCOMPARE(core::filtersFromMap(core::filtersToMap(f)), f);
    }

    void submittedFiltersKeepResolvedIdsForTheSameDays()
    {
        core::SearchFilters prev = core::defaultSearchFilters();
        prev.postedFrom = "2024-05-01";
        prev.fromId = 11;
        prev.toId = 22;
        QVariantMap requested{{"rating", QStringList{"General"}},
                              {"media", QStringList{"Images"}},
                              {"sort", "Random"},
                              {"postedFrom", "2024-05-01"}};
        core::SearchFilters next = core::submittedFilters(requested, prev, 33);
        QCOMPARE(next.sort, QString("Random"));
        QCOMPARE(next.seed, 33.0);
        QCOMPARE(next.fromId, std::optional<qint64>(11));
        QCOMPARE(next.toId, std::optional<qint64>(22));

        requested.insert("postedFrom", "2024-06-01");
        requested.insert("sort", "Bogus");
        next = core::submittedFilters(requested, prev, 33);
        QCOMPARE(next.sort, QString("Newest"));
        QCOMPARE(next.seed, 0.0);
        QVERIFY(!next.resolved());
    }

    void tagActionFilters()
    {
        core::SearchFilters prev = core::defaultSearchFilters();
        prev.sort = "Oldest";
        QCOMPARE(core::tagActionFilters(prev, true), prev);
        QCOMPARE(core::tagActionFilters(prev, false), core::defaultSearchFilters());
    }

    void payloadScopeAndSafeFilter()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        QCOMPARE(core::savedSearchPayload(" cat ", f), (QVariantMap{{"query", "cat"}}));
        f.rating = {"Explicit"};
        f.sort = "Oldest";
        f.postedTo = "2024-01-01";
        const QVariantMap payload = core::savedSearchPayload("cat", f);
        QCOMPARE(payload.value("rating").toStringList(), QStringList{"Explicit"});
        QCOMPARE(payload.value("sort").toString(), QString("Oldest"));
        QCOMPARE(payload.value("postedTo").toString(), QString("2024-01-01"));
        QVERIFY(!payload.contains("media"));

        const QVariantMap scope = core::searchScope(" cat ", f);
        QCOMPARE(scope.value("source").toString(), QString("gelbooru"));
        QCOMPARE(scope.value("query").toString(), QString("cat"));
        QVERIFY(!scope.contains("postedFrom"));

        QVERIFY(core::safeFilterEmpty(f, true));
        QVERIFY(!core::safeFilterEmpty(f, false));
        f.rating = {"General", "Explicit"};
        QVERIFY(!core::safeFilterEmpty(f, true));
        f.rating = {};
        QVERIFY(!core::safeFilterEmpty(f, true));

        QCOMPARE(core::ratingRestriction(core::defaultSearchFilters()), QStringList());
        QCOMPARE(core::ratingRestriction(f), QStringList());
        f.rating = {"General"};
        QCOMPARE(core::ratingRestriction(f), QStringList{"General"});
    }

    void mergePageSkipsLoadedIds()
    {
        QSet<QString> seen{"1", "2"};
        const QVariantList page{QVariantMap{{"id", "2"}}, QVariantMap{{"id", "3"}},
                                QVariantMap{{"id", "3"}}};
        const core::PageMerge merge = core::mergePage(page, seen, 3);
        QCOMPARE(merge.fresh.size(), 1);
        QCOMPARE(merge.fresh.first().toMap().value("id").toString(), QString("3"));
        QVERIFY(!merge.filled);
        QVERIFY(seen.contains("3"));
        QVERIFY(core::mergePage({}, seen, 3).filled);
    }

    void decideMore()
    {
        core::MoreState s{true, false, false, false, false, 20, 10'000, 0};
        QCOMPARE(core::decideMore(s), core::MoreDecision::Fetch);
        s.lastPageAt = 10'000 - core::explorePageGapMs + 1;
        QCOMPARE(core::decideMore(s), core::MoreDecision::Later);
        s.lastPageAt = 0;
        for (auto change : {&core::MoreState::loading, &core::MoreState::paging,
                            &core::MoreState::failed, &core::MoreState::exhausted}) {
            core::MoreState t = s;
            t.*change = true;
            QCOMPARE(core::decideMore(t), core::MoreDecision::Skip);
        }
        core::MoreState t = s;
        t.ready = false;
        QCOMPARE(core::decideMore(t), core::MoreDecision::Skip);
        t = s;
        t.loaded = 0;
        QCOMPARE(core::decideMore(t), core::MoreDecision::Skip);
    }


    // ---- the view's booru ----

    void booruComesFromTheView()
    {
        const QVariantMap bare{{"query", "a"}, {"booru", "rule34.xxx"}, {"applied", QVariant()}};
        QCOMPARE(core::viewFilters(bare).booru, QString("rule34.xxx"));
        // The applied map knows no booru: the view's counts, also when the search matches.
        core::SearchFilters f = core::defaultSearchFilters();
        f.sort = "Oldest";
        const QVariantMap applied{
            {"query", "a"}, {"booru", "rule34.xxx"}, {"applied", core::appliedMap("a", f)}};
        QCOMPARE(core::viewFilters(applied).booru, QString("rule34.xxx"));
        QCOMPARE(core::viewFilters(applied).sort, QString("Oldest"));

        f.booru = "rule34.xxx";
        QCOMPARE(core::filtersToMap(f).value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(core::filtersFromMap(core::filtersToMap(f)), f);
        QCOMPARE(core::savedSearchPayload("a", f).value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(core::searchScope("a", f).value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(core::searchScope("a", f).value("source").toString(), QString("gelbooru"));
    }

    void oldViewsAreGelbooru()
    {
        QCOMPARE(core::defaultSearchFilters().booru, QString("gelbooru"));
        QCOMPARE(core::filtersFromMap({}).booru, QString("gelbooru"));
        QCOMPARE(core::filtersFromMap({{"booru", ""}}).booru, QString("gelbooru"));
        QCOMPARE(core::viewFilters({{"query", "a"}}).booru, QString("gelbooru"));
        QCOMPARE(core::viewFilters({{"query", "a"}, {"booru", ""}}).booru, QString("gelbooru"));
        const core::SearchFilters f = core::defaultSearchFilters();
        QCOMPARE(core::viewFilters({{"query", "a"}, {"applied", core::appliedMap("a", f)}}), f);
        // A Gelbooru search's saved-search body is what it was before boorus.
        QCOMPARE(core::savedSearchPayload("a", f), (QVariantMap{{"query", "a"}}));
        QCOMPARE(core::searchScope("a", f).value("booru").toString(), QString("gelbooru"));
    }

    void tagActionsKeepTheBooru()
    {
        core::SearchFilters prev = core::defaultSearchFilters();
        prev.booru = "rule34.xxx";
        prev.sort = "Oldest";
        prev.rating = {"Explicit"};
        core::SearchFilters expected = core::defaultSearchFilters();
        expected.booru = "rule34.xxx";
        QCOMPARE(core::tagActionFilters(prev, false), expected);
        QCOMPARE(core::tagActionFilters(prev, true), prev);
        const QVariantMap requested{{"rating", QStringList{"General"}}, {"sort", "Newest"}};
        QCOMPARE(core::submittedFilters(requested, prev, 1).booru, QString("rule34.xxx"));
    }

    void changingBooruDropsPostIds()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        f.sort = "Random";
        f.seed = 4;
        f.rating = {"General"};
        f.media = {"Videos"};
        f.postedFrom = "2024-05-01";
        f.postedTo = "2024-05-03";
        f.fromId = 100;
        f.toId = 200;
        const core::SearchFilters moved = core::filtersOnBooru(f, "safebooru.org");
        core::SearchFilters expected = f;
        expected.booru = "safebooru.org";
        expected.fromId.reset();
        expected.toId.reset();
        QCOMPARE(moved, expected);
        QCOMPARE(core::filtersOnBooru(f, "gelbooru"), f); // the same booru keeps its ids

        // The workspace: query, filters and days stay; ids, posts and paging of the old booru go.
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 30));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.workspace.replaceTag("cat");
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        fx.workspace.setApplied(view, core::appliedMap("cat", f));
        fx.workspace.showPost(fx.search.posts().first().toMap().value("id").toString());
        QVERIFY(fx.workspace.postCount(view) > 0);
        QVERIFY(!fx.workspace.resultTagsFor(view).isEmpty());

        QSignalSpy posts(&fx.workspace, &WorkspaceController::postsChanged);
        fx.workspace.setViewBooru(view, "safebooru.org");
        const QVariantMap after = fx.workspace.viewById(view);
        QCOMPARE(after.value("booru").toString(), QString("safebooru.org"));
        QCOMPARE(after.value("query").toString(), QString("cat"));
        QCOMPARE(after.value("mode").toString(), QString("gallery"));
        QVERIFY(after.value("postId").isNull());
        QCOMPARE(core::viewFilters(after), expected);
        QCOMPARE(fx.workspace.postCount(view), 0);
        QCOMPARE(posts.count(), 1);
        QVERIFY(fx.workspace.resultTagsFor(view).isEmpty());
        QVERIFY(!fx.workspace.resultsFilled(view));
        QCOMPARE(fx.workspace.resultPage(view, 0, core::explorePageSize), 0);
        QCOMPARE(after.value("total").toDouble(), 0.0);

        // The same booru again changes nothing.
        fx.workspace.storeViewPosts(view, {QVariantMap{{"id", "safebooru.org:1"},
                                                       {"mediaRef", "r:1"},
                                                       {"width", 1},
                                                       {"height", 1},
                                                       {"tags", QStringList{"a"}}}});
        fx.workspace.setViewBooru(view, "safebooru.org");
        QCOMPARE(fx.workspace.postCount(view), 1);
        // Gelbooru is stored as no booru and shows as "gelbooru".
        fx.workspace.setViewBooru(view, "gelbooru");
        QCOMPARE(fx.workspace.viewById(view).value("booru").toString(), QString("gelbooru"));
        QVERIFY(fx.workspace.navigation().views.first().booru.isEmpty());
    }

    void dateWindowsArePerBooru()
    {
        // Gelbooru's lookup never answers; a view on another booru must not wait for it.
        Fixture fx([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        QVERIFY(fx.openWorkspace());
        core::SearchFilters f = core::defaultSearchFilters();
        f.postedFrom = "2024-05-01";
        f.postedTo = "2024-05-02";
        fx.search.restart(fx.workspace.activeId(), "cat", filters(f));
        QVERIFY(fx.search.resolvingDates());
        const QString other = fx.workspace.newView("cat", false, "safebooru.org");
        fx.search.restart(other, "cat", filters(f));
        QVERIFY(fx.waitIdle(3000));
        QVERIFY(!fx.search.resolvingDates());
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        QVERIFY(!fx.workspace.viewById(other).value("applied").toMap().contains("fromId"));
    }

    void unavailableBooruSaysSo()
    {
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 5));
        });
        QVERIFY(fx.openWorkspace());
        const QString gelbooru = fx.workspace.activeId();
        QSignalSpy finished(&fx.source, &SourceController::searchFinished);
        const QString view = fx.workspace.newView("cat", false, "safebooru.org");
        QElapsedTimer timer;
        timer.start();
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QVERIFY2(timer.elapsed() < 2000, "a booru error is not retried");
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        QVERIFY(!fx.search.error().isEmpty());
        QVERIFY(fx.search.posts().isEmpty());
        QTest::qWait(700); // past the first retry delay
        QCOMPARE(finished.count(), 1);
        QCOMPARE(fx.server.requests().size(), 0);
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        // The view keeps its booru, and nothing pages after the failure.
        QCOMPARE(fx.workspace.viewById(view).value("booru").toString(), QString("safebooru.org"));
        fx.search.loadMore();
        QVERIFY(!fx.search.paging());

        // A search on a booru that answers clears the code.
        fx.workspace.chooseView(gelbooru);
        fx.search.restart(gelbooru, "cat", filters());
        QCOMPARE(fx.search.errorCode(), QString());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString());
        QCOMPARE(fx.search.posts().size(), 5);
    }

    void changingBooruDropsRepliesInFlight()
    {
        Fixture fx([](const FakeRequest &r) {
            FakeResponse page = FakeResponse::json(200, gelbooruPage(pidOf(r), 60));
            if (r.target.contains("slow") || pidOf(r) > 0)
                page.delayMs = 400;
            return page;
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        // The first page is out when the booru changes.
        fx.workspace.replaceTag("slow");
        fx.search.restart(view, "slow", filters());
        QVERIFY(fx.search.loading());
        fx.workspace.setViewBooru(view, "safebooru.org");
        QVERIFY(!fx.search.loading());
        QTest::qWait(700);
        QCOMPARE(fx.workspace.postCount(view), 0);
        QVERIFY(fx.search.posts().isEmpty());

        // A later page is out when the booru changes.
        fx.workspace.setViewBooru(view, "gelbooru");
        fx.workspace.replaceTag("cat");
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 20);
        QTest::qWait(300);
        fx.search.loadMore();
        QVERIFY(fx.search.paging());
        fx.workspace.setViewBooru(view, "safebooru.org");
        QVERIFY(!fx.search.paging());
        QVERIFY(fx.search.posts().isEmpty());
        QTest::qWait(700);
        QCOMPARE(fx.workspace.postCount(view), 0);
        QVERIFY(fx.search.posts().isEmpty());
    }

    void filtersFromAnotherBooruLoseTheirIds()
    {
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 5));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.newView("cat", false, "safebooru.org");
        core::SearchFilters f = core::defaultSearchFilters(); // names Gelbooru
        f.postedFrom = "2024-05-01";
        f.fromId = 100;
        f.toId = 200;
        fx.search.restart(view, "cat", filters(f));
        QVERIFY(fx.waitIdle());
        // Gelbooru's ids are not this booru's: the days are looked up on it again.
        QCOMPARE(fx.search.error(), QString("Posted dates could not be resolved"));
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        const QVariantMap applied = fx.workspace.viewById(view).value("applied").toMap();
        QCOMPARE(applied.value("postedFrom").toString(), QString("2024-05-01"));
        QVERIFY(!applied.contains("fromId"));
        QVERIFY(!applied.contains("toId"));
    }

    void searchesGoToTheViewsBooru()
    {
        Fixture fx([](const FakeRequest &r) {
            if (r.target.contains("json=1"))
                return FakeResponse::json(200, gelbooruPage(pidOf(r), 5));
            FakeResponse xml;
            xml.add("Content-Type", "text/xml");
            xml.body = booruFixture("safebooru.org/posts.xml");
            return xml;
        });
        QVERIFY(addBooru(fx.tb, fx.server, "safebooru.org"));
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.newView("sky", false, "safebooru.org");
        // The filters QML hands in name Gelbooru (the defaults): the view's booru wins.
        fx.search.restart(view, "sky", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.error(), QString());
        QVERIFY(!fx.search.posts().isEmpty());
        for (const QVariant &post : fx.search.posts())
            QVERIFY(post.toMap().value("id").toString().startsWith("safebooru.org:"));
        QCOMPARE(fx.server.requests().size(), 1);
        QVERIFY(!fx.server.requests().first().target.contains("json=1"));
        QCOMPARE(fx.workspace.viewById(view).value("booru").toString(), QString("safebooru.org"));
    }

    // ---- controller ----

    void firstPageThenLaterPagesUntilShort()
    {
        constexpr int total = 45; // pages of 20, 20, 5
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), total));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "", filters());
        QVERIFY(fx.search.loading());
        QCOMPARE(fx.search.total(), -1.0);
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 20);
        QCOMPARE(fx.search.total(), double(total));
        QVERIFY(!fx.search.exhausted());
        QCOMPARE(fx.search.settledKey(), view + ":");
        QCOMPARE(fx.workspace.postCount(view), 20);
        QCOMPARE(fx.workspace.activeViewMap().value("total").toDouble(), double(total));
        QCOMPARE(fx.workspace.resultPage(view, 20, 20), 1);

        fx.search.loadMore();
        QVERIFY(fx.search.paging());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 40);
        QCOMPARE(fx.workspace.postCount(view), 40);

        // Too soon after the last page: deferred, then fetched by the gap timer.
        fx.search.loadMore();
        QVERIFY(!fx.search.paging());
        QVERIFY(QTest::qWaitFor([&] { return fx.search.paging(); }, 2000));
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 45);
        QVERIFY(fx.search.exhausted());
        QVERIFY(fx.workspace.resultsFilled(view));
        QCOMPARE(fx.search.indexOf(QString::number(1'000'000 + total)), 0);
        QVERIFY(fx.search.contains(QString::number(1'000'000 + 1)));

        const qsizetype requests = fx.server.requests().size();
        QTest::qWait(300);
        fx.search.loadMore();
        QTest::qWait(100);
        QCOMPARE(fx.server.requests().size(), requests);
        const QList<int> pids{0, 1, 2};
        QList<int> seen;
        for (const FakeRequest &r : fx.server.requests())
            seen.append(pidOf(r));
        QCOMPARE(seen, pids);
    }

    void failedBatchRetries()
    {
        std::atomic<bool> failing{false};
        Fixture fx([&failing](const FakeRequest &r) {
            if (failing && pidOf(r) > 0)
                return FakeResponse::json(400, "{}");
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 100));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 20);

        failing = true;
        fx.search.loadMore();
        QVERIFY(fx.waitIdle(10'000));
        QCOMPARE(fx.search.batchError(), QString("Could not load more results"));
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 20);

        failing = false;
        QTest::qWait(300);
        fx.search.retry();
        QCOMPARE(fx.search.batchError(), QString());
        QVERIFY(fx.search.paging());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 40);
    }

    void failedFirstPageRetriesTheSearch()
    {
        std::atomic<bool> failing{true};
        Fixture fx([&failing](const FakeRequest &r) {
            if (failing)
                return FakeResponse::json(400, "{}");
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 3));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "", filters());
        QVERIFY(fx.waitIdle(10'000));
        QCOMPARE(fx.search.error(), QString("Search failed"));
        QVERIFY(fx.search.posts().isEmpty());
        // A failed first page blocks paging.
        fx.search.loadMore();
        QVERIFY(!fx.search.paging());

        failing = false;
        fx.search.retry();
        QVERIFY(fx.search.loading());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 3);
        QVERIFY(fx.search.exhausted());
    }

    void newerSearchSupersedesOlder()
    {
        Fixture fx([](const FakeRequest &r) {
            const bool slow = r.target.contains("slow");
            return FakeResponse::json(200, gelbooruPage(pidOf(r), slow ? 20 : 2));
        });
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "slow", filters());
        fx.search.restart(view, "fast", filters());
        QVERIFY(fx.waitIdle());
        QTest::qWait(400);
        QCOMPARE(fx.search.posts().size(), 2);
        QCOMPARE(fx.search.settledKey(), view + ":fast");
    }

    void adoptShowsStoredResults()
    {
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 5));
        });
        QVERIFY(fx.openWorkspace());
        const QString first = fx.workspace.activeId();
        fx.search.restart(first, "", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 5);

        fx.workspace.startSearch();
        const QString second = fx.workspace.activeId();
        QVERIFY(second != first);
        QVERIFY(!fx.search.adopt(second));
        QVERIFY(fx.search.posts().isEmpty());
        QCOMPARE(fx.search.total(), -1.0);

        fx.workspace.chooseView(first);
        QVERIFY(fx.search.adopt(first));
        QCOMPARE(fx.search.posts().size(), 5);
        QCOMPARE(fx.search.total(), 5.0);
        QVERIFY(fx.search.exhausted());
        QVERIFY(fx.search.contains(QString::number(1'000'005)));
    }

    void ratingRestrictionReachesUpstream()
    {
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), 1));
        });
        QVERIFY(fx.openWorkspace());
        core::SearchFilters f = core::defaultSearchFilters();
        f.rating = {"General"};
        f.sort = "Oldest";
        fx.search.restart(fx.workspace.activeId(), "cat", filters(f));
        QVERIFY(fx.waitIdle());
        const QByteArray target = QUrl::fromPercentEncoding(fx.server.requests().first().target).toUtf8();
        QVERIFY2(target.contains("sort:id:asc"), target.constData());
        QVERIFY2(target.contains("rating:general"), target.constData());
        const QVariantMap applied = fx.workspace.activeViewMap().value("applied").toMap();
        QCOMPARE(applied.value("sort").toString(), QString("Oldest"));
        QCOMPARE(applied.value("query").toString(), QString("cat"));
    }
};

QTEST_MAIN(TstExploreSearch)
#include "tst_exploresearch.moc"
