#include "backend/library/itemservice.h"
#include "backend/media/derivativeservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "backendaccess.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "core/exploresearch.h"
#include "exploresearch.h"
#include "fakehttpserver.h"
#include "fakesite.h"
#include "libraryutil.h"
#include "sourcecontroller.h"
#include "workspacecontroller.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUrlQuery>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <functional>
#include <optional>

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

/// Page `pid` of an XML search on `host` over `total` posts with ids total, total-1, ...; the
/// posts at the indexes `questionable` says are rated "q", the others "g".
FakeResponse booruPage(const QString &host, int pid, int total,
                       const std::function<bool(int index)> &questionable)
{
    QByteArray body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"" +
                      QByteArray::number(total) + "\" offset=\"0\">";
    for (int i = pid * core::explorePageSize;
         i < std::min(total, (pid + 1) * core::explorePageSize); ++i) {
        const int id = 1'000 + total - i;
        const QString md5 = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
        body += QStringLiteral("<post id=\"%1\" rating=\"%2\" tags=\"cat\" md5=\"%3\" "
                               "file_url=\"https://%4/images/1/%3.jpg\" "
                               "preview_url=\"https://%4/thumbnails/1/thumbnail_%3.jpg\" "
                               "width=\"10\" height=\"10\" "
                               "created_at=\"Thu Dec 17 20:26:08 +0100 2026\"/>")
                    .arg(id)
                    .arg(questionable(i) ? "q" : "g", md5, host)
                    .toUtf8();
    }
    FakeResponse r;
    r.add("Content-Type", "text/xml");
    r.body = body + "</posts>";
    return r;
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

    /// Two keyless sites besides Gelbooru (which answers `total` posts of its own) and a
    /// Multi-Booru view for "cat".
    struct MultiFixture : Fixture {
        FakeSite s{"safebooru.org"};
        FakeSite t{"tbib.org"};
        QString view;

        explicit MultiFixture(int total = 0)
            : Fixture([total](const FakeRequest &r) {
                  return FakeResponse::json(200, gelbooruPage(pidOf(r), total));
              })
        {
            qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())->setBackoff(1, 1);
        }

        bool open()
        {
            if (!s.join(tb) || !t.join(tb) || !openWorkspace())
                return false;
            view = workspace.activeId();
            workspace.replaceTag("cat");
            workspace.setViewMulti(view, true);
            return true;
        }
        void start(const core::SearchFilters &f = core::defaultSearchFilters())
        {
            search.restart(view, "cat", filters(f));
        }
        QString state(const QString &booru) const
        {
            for (const QVariant &state : search.booruStates())
                if (state.toMap().value("id").toString() == booru)
                    return state.toMap().value("state").toString();
            return {};
        }
        bool waitState(const QString &booru, const QString &wanted)
        {
            return QTest::qWaitFor([&] { return state(booru) == wanted; }, 20'000);
        }
        bool waitPosts(int count)
        {
            return QTest::qWaitFor(
                [&] { return search.posts().size() == count && !search.paging(); }, 20'000);
        }
    };

    static QStringList idsOf(const QVariantList &posts)
    {
        QStringList out;
        for (const QVariant &post : posts)
            out.append(post.toMap().value("id").toString());
        return out;
    }

    // Post id 1000 + n was uploaded n hours after 1 May 2024, up to 9 May.
    static constexpr int kFirst = 1000;
    static constexpr int kLast = kFirst + 200;
    static FakeResponse hourlyPosts(const FakeRequest &r)
    {
        const QDateTime epoch(QDate(2024, 5, 1), QTime(0, 0), QTimeZone::systemTimeZone());
        static const QJsonObject sample = samplePost();
        const QUrlQuery query(QUrl(QString::fromUtf8(r.target)).query());
        if (query.queryItemValue("s") != "post")
            return FakeResponse::json(200, "[]");
        int low = kFirst;
        int high = kLast;
        bool ascending = false;
        for (const QString &tag : FakeSite::tagsOf(r).split(' ', Qt::SkipEmptyParts)) {
            if (tag.startsWith("id:>="))
                low = std::max(low, tag.mid(5).toInt());
            else if (tag.startsWith("id:<"))
                high = std::min(high, tag.mid(4).toInt() - 1);
            else if (tag == "sort:id:asc")
                ascending = true;
        }
        const int limit = query.queryItemValue("limit").toInt();
        const int skip = query.queryItemValue("pid").toInt() * limit;
        QJsonArray posts;
        for (int i = skip; i < skip + limit && low + i <= high; ++i) {
            const int id = ascending ? low + i : high - i;
            const QDateTime at = epoch.addSecs((id - kFirst) * 3600).toUTC();
            const QString md5 = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
            QJsonObject p = sample;
            p.insert("id", id);
            p.insert("md5", md5);
            p.insert("image", md5 + ".jpg");
            p.insert("created_at",
                     QLocale::c().toString(at, "ddd MMM dd HH:mm:ss +0000 yyyy"));
            posts.append(p);
        }
        QJsonObject root{{"@attributes", QJsonObject{{"limit", limit}, {"offset", skip},
                                                     {"count", std::max(0, high - low + 1)}}}};
        if (!posts.isEmpty())
            root.insert("post", posts);
        return FakeResponse::json(200, QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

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
        QCOMPARE(core::mediaTag({"Animated images", "Videos"}), QString("{animated ~ video}"));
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

    void multiStateJoinsPayloadAndScope()
    {
        core::SearchFilters f = core::defaultSearchFilters();
        // Off: the same maps as before Multi-Booru, also with boorus left out.
        QCOMPARE(core::savedSearchPayload("a", f, false, {"rule34.xxx"}),
                 core::savedSearchPayload("a", f));
        QVERIFY(!core::searchScope("a", f, false).contains("multi"));
        QCOMPARE(core::searchScope("a", f, false), core::searchScope("a", f));
        // On: `multi` and the boorus left out, the latter only when there are some.
        QVariantMap payload = core::savedSearchPayload("a", f, true);
        QCOMPARE(payload.value("multi").toBool(), true);
        QVERIFY(!payload.contains("leftOut"));
        payload = core::savedSearchPayload("a", f, true, {"rule34.xxx", "safebooru.org"});
        QCOMPARE(payload.value("leftOut").toStringList(),
                 (QStringList{"rule34.xxx", "safebooru.org"}));
        QCOMPARE(core::searchScope("a", f, true).value("multi").toBool(), true);

        // A view map carries them to ExploreSearch's payload.
        const QVariantMap view{{"query", "a"}, {"multi", true}, {"leftOut", QStringList{"x.org"}}};
        QCOMPARE(core::viewMulti(view), true);
        QCOMPARE(core::viewLeftOut(view), QStringList{"x.org"});
        QCOMPARE(core::viewMulti({{"query", "a"}}), false);
        QVERIFY(core::viewLeftOut({{"query", "a"}}).isEmpty());
        ExploreSearch search;
        QCOMPARE(search.savedPayload(view).value("multi").toBool(), true);
        QCOMPARE(search.savedPayload(view).value("leftOut").toStringList(), QStringList{"x.org"});
        QVERIFY(!search.savedPayload({{"query", "a"}}).contains("multi"));
        // Its selection scope says so too, which makes "select all" stay with the loaded posts.
        QCOMPARE(search.scopeOf(view).value("multi").toBool(), true);
        QVERIFY(!search.scopeOf({{"query", "a"}}).contains("multi"));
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

    // A view whose booru was unavailable searches again, once, when the booru becomes usable.
    void unavailableViewSearchesWhenItsBooruReturns()
    {
        Fixture fx([](const FakeRequest &r) {
            return booruPage("safebooru.org", pidOf(r), 5, [](int) { return false; });
        });
        QVERIFY(addBooru(fx.tb, fx.server, "safebooru.org"));
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false)
                    .ok);
        QVERIFY(fx.openWorkspace());
        QSignalSpy finished(&fx.source, &SourceController::searchFinished);
        const QString view = fx.workspace.newView("cat", false, "safebooru.org");
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        // Another change while it is still off: nothing.
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setIcon, QString("gelbooru"),
                      QByteArray("\x89PNG", 4))
                    .ok);
        QTest::qWait(100);
        QCOMPARE(finished.count(), 1);

        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), true)
                    .ok);
        QVERIFY(QTest::qWaitFor([&] { return finished.count() == 2; }, 3000));
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString());
        QCOMPARE(fx.search.posts().size(), 5);
        QCOMPARE(fx.server.requests().size(), 1);
        // Later changes don't search again.
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setIcon, QString("safebooru.org"),
                      QByteArray("\x89PNG", 4))
                    .ok);
        QTest::qWait(100);
        QCOMPARE(finished.count(), 2);
        QCOMPARE(fx.server.requests().size(), 1);
    }

    // Picking the view's own booru again in the menu (`retryUnavailable`) searches again while the
    // view is unavailable, and does nothing otherwise.
    void retryUnavailableSearchesAgain()
    {
        Fixture fx([](const FakeRequest &r) {
            return booruPage("rule34.xxx", pidOf(r), 5, [](int) { return false; });
        });
        QVERIFY(addBooru(fx.tb, fx.server, "rule34.xxx"));
        QVERIFY(fx.openWorkspace());
        QSignalSpy finished(&fx.source, &SourceController::searchFinished);
        const QString view = fx.workspace.newView("cat", false, "rule34.xxx");
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE")); // no key stored

        // The keys appear without the registry saying so; the menu pick tries again.
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QVERIFY(fx.tb.backend->secrets().set(keys.userId, "7"));
        QVERIFY(fx.tb.backend->secrets().set(keys.apiKey, "k"));
        QTest::qWait(100);
        QCOMPARE(finished.count(), 1);
        fx.search.retryUnavailable();
        QVERIFY(fx.search.loading());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString());
        QCOMPARE(fx.search.posts().size(), 5);
        QCOMPARE(fx.server.requests().size(), 1);

        fx.search.retryUnavailable();
        QVERIFY(!fx.search.loading());
        QTest::qWait(100);
        QCOMPARE(finished.count(), 2);
        QCOMPARE(fx.server.requests().size(), 1);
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

    // Another booru's reply check drops what the search did not ask for: the booru's page still
    // held 20, so it is not the end; a short page of the booru's is.
    void droppedPostsDoNotEndTheFeed()
    {
        constexpr int total = 45; // the booru's pages: 20, 20, 5
        Fixture fx([](const FakeRequest &r) {
            return booruPage("safebooru.org", pidOf(r), total, [](int i) { return i % 20 == 3; });
        });
        QVERIFY(addBooru(fx.tb, fx.server, "safebooru.org"));
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.newView("cat", false, "safebooru.org");
        core::SearchFilters f = core::defaultSearchFilters();
        f.rating = {"General"};
        fx.search.restart(view, "cat", filters(f));
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 19);
        QVERIFY(!fx.search.exhausted());
        QVERIFY(!fx.workspace.resultsFilled(view));

        QTest::qWait(300);
        fx.search.loadMore();
        QVERIFY(fx.search.paging());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 38);
        QVERIFY(!fx.search.exhausted());

        QTest::qWait(300);
        fx.search.loadMore();
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 42);
        QVERIFY(fx.search.exhausted());
        QVERIFY(fx.workspace.resultsFilled(view));
        QList<int> pids;
        for (const FakeRequest &r : fx.server.requests())
            pids.append(pidOf(r));
        QCOMPARE(pids, (QList<int>{0, 1, 2}));
    }

    // G26: the same on Gelbooru, where a safe workspace leaves out a post whose file is saved from
    // another booru under a rating other than General.
    void postHiddenBySafeModeDoesNotEndTheFeed()
    {
        constexpr int total = 45; // Gelbooru's pages: 20, 20, 5
        Fixture fx([](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), total));
        });
        fx.tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            const QString md5 = QStringLiteral("%1").arg(1'000'000 + total - 3, 32, 10,
                                                         QLatin1Char('0'));
            QVERIFY(q.exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                           "snapshot_id, source, remote_id, retention_state, md5) values "
                           "('copy','h1',1,0,'snap','safebooru.org','91','kept','" + md5 + "')"));
            QVERIFY(q.exec("insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                           "fetched_at) values ('snap','copy','{\"rating\":\"questionable\"}',"
                           "'safebooru.org','91',0)"));
        });
        fx.workspace.createWorkspace("Safe", true);
        QTRY_COMPARE(fx.workspace.phase(), QString("ready"));
        fx.search.setReady(true);
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 19);
        QVERIFY2(!fx.search.exhausted(), "the search ended after its first page");
        fx.search.loadMore();
        QTRY_COMPARE(fx.search.posts().size(), 39);
    }

    // A page whose every post the reply check dropped asks for the next one by itself (after the
    // page gap), the first page too; at most ten such pages in a row.
    void pageOfDroppedPostsLoadsTheNext()
    {
        constexpr int total = 45;
        Fixture fx([](const FakeRequest &r) {
            return booruPage("safebooru.org", pidOf(r), total, [](int i) { return i < 40; });
        });
        QVERIFY(addBooru(fx.tb, fx.server, "safebooru.org"));
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.newView("cat", false, "safebooru.org");
        core::SearchFilters f = core::defaultSearchFilters();
        f.rating = {"General"};
        fx.search.restart(view, "cat", filters(f));
        QVERIFY(QTest::qWaitFor([&] { return fx.search.exhausted(); }, 5000));
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 5);
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.server.requests().size(), 3);

        // A booru that keeps answering full pages of dropped posts is not walked to its end.
        Fixture endless([](const FakeRequest &r) {
            return booruPage("safebooru.org", pidOf(r), 10'000, [](int) { return true; });
        });
        QVERIFY(addBooru(endless.tb, endless.server, "safebooru.org"));
        QVERIFY(endless.openWorkspace());
        const QString other = endless.workspace.newView("cat", false, "safebooru.org");
        endless.search.restart(other, "cat", filters(f));
        QVERIFY(QTest::qWaitFor([&] { return endless.server.requests().size() == 11; }, 10000));
        QTest::qWait(600);
        QCOMPARE(endless.server.requests().size(), 11);
        QVERIFY(endless.search.posts().isEmpty());
        QVERIFY(!endless.search.exhausted());
    }

    // G131: posts uploaded since the last page push the ones already shown onto the next page. That
    // page is no end: the one after it follows by itself, since the gallery asks no further after a
    // page that brought nothing (asksNothingAfterAPageWithoutPosts in tst_gallerypreload).
    void pageOfKnownPostsLoadsTheNext()
    {
        std::atomic<int> total = 60;
        Fixture fx([&total](const FakeRequest &r) {
            return FakeResponse::json(200, gelbooruPage(pidOf(r), total));
        });
        QVERIFY(fx.openWorkspace());
        fx.search.restart(fx.workspace.activeId(), "", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 20);
        const QStringList first = idsOf(fx.search.posts());

        total = 80;
        QTest::qWait(300); // the gap between two pages
        fx.search.loadMore();
        QVERIFY(fx.waitIdle());
        QTRY_COMPARE_WITH_TIMEOUT(fx.search.posts().size(), 40, 3000);
        const QStringList shown = idsOf(fx.search.posts());
        QCOMPARE(shown.first(20), first);
        QCOMPARE(QSet<QString>(shown.begin(), shown.end()).size(), 40);
        QCOMPARE(shown.last(), QString::number(1'000'000 + 21));
        QVERIFY(!fx.search.exhausted());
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

    void rateLimitedSearchNamesTheBooruAndTriesAgain()
    {
        std::atomic<bool> limited{true};
        Fixture fx([&limited](const FakeRequest &r) {
            return limited ? FakeResponse::json(429, "{}")
                           : FakeResponse::json(200, gelbooruPage(pidOf(r), 45));
        });
        qobject_cast<GelbooruFetcher *>(fx.tb.backend->fetcher())->setBackoff(400, 400);
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "", filters());
        QVERIFY(fx.waitIdle());
        const QString message =
            "Gelbooru is rate limiting requests. Trying again in a moment.";
        QCOMPARE(fx.search.error(), message);
        QCOMPARE(fx.search.errorCode(), QString("RATE_LIMITED"));
        limited = false;
        QTRY_COMPARE(fx.search.posts().size(), 20);
        QCOMPARE(fx.search.error(), QString());

        // A later page as well.
        limited = true;
        QTest::qWait(300); // the page gap
        fx.search.loadMore();
        QTRY_COMPARE(fx.search.batchError(), message);
        limited = false;
        QTRY_COMPARE(fx.search.posts().size(), 40);
        QCOMPARE(fx.search.batchError(), QString());
    }

    void rateLimitedSearchStopsTryingAgain()
    {
        Fixture fx([](const FakeRequest &) { return FakeResponse::json(429, "{}"); });
        qobject_cast<GelbooruFetcher *>(fx.tb.backend->fetcher())->setBackoff(20, 20);
        QVERIFY(fx.openWorkspace());
        fx.search.restart(fx.workspace.activeId(), "", filters());
        QTRY_COMPARE(fx.search.error(), QString("Gelbooru is rate limiting requests."));
        const auto sent = fx.server.requests().size();
        QCOMPARE(sent, 6); // the search and five more tries
        QTest::qWait(300);
        QCOMPARE(fx.server.requests().size(), sent);
    }

    void rateLimitRetryIsDroppedWithItsSearch()
    {
        Fixture fx([](const FakeRequest &r) {
            return r.target.contains("refused") ? FakeResponse::json(429, "{}")
                                                : FakeResponse::json(200, gelbooruPage(pidOf(r), 2));
        });
        qobject_cast<GelbooruFetcher *>(fx.tb.backend->fetcher())->setBackoff(300, 300);
        QVERIFY(fx.openWorkspace());
        fx.search.restart(fx.workspace.activeId(), "refused", filters());
        QVERIFY(fx.waitIdle());
        fx.search.cancel();
        const auto sent = fx.server.requests().size();
        QTest::qWait(600);
        QCOMPARE(fx.server.requests().size(), sent);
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

    // G107: a saved post that leaves the library stays usable in the open view: it can be saved
    // again and still has its image. (A second removal ends the first one's undo at once.)
    void postRemovedFromTheLibraryStaysUsable()
    {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(&buffer, "PNG"));
        Fixture fx([png](const FakeRequest &r) {
            if (r.target.contains("s=post"))
                return FakeResponse::json(200, gelbooruPage(pidOf(r), 2));
            FakeResponse media;
            media.add("Content-Type", "image/png");
            media.body = png;
            return media;
        });
        qobject_cast<GelbooruFetcher *>(fx.tb.backend->fetcher())
            ->setTestHostOverride("img3.gelbooru.com", QUrl(fx.server.baseUrl()));
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 2);

        // Favorites as the tiles add them, then the search is run again with both saved.
        Backend &backend = *fx.tb.backend;
        const auto favorite = [&](int index) {
            return runOn(backend, &library::ItemService::addFavorite,
                         panbooru::app::library::favoriteBody(
                             fx.search.posts().at(index).toMap()));
        };
        QStringList items;
        for (int i = 0; i < 2; ++i) {
            const Result saved = favorite(i);
            QVERIFY2(saved.ok, qPrintable(saved.message));
            items << saved.data.toObject().value("itemId").toString();
        }
        fx.search.restart(view, "cat", filters());
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 2);

        for (const QString &item : std::as_const(items))
            QVERIFY(runOn(backend, &library::ItemService::removeFavorite, item).ok);
        int left = -1;
        backend.db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("select count(*) from saved_items where id = ?");
            q.addBindValue(items.first());
            if (q.exec() && q.next())
                left = q.value(0).toInt();
        });
        QCOMPARE(left, 0);

        // The view may be told of it a moment later.
        QString failure;
        const auto hasImage = [&] {
            std::optional<DerivativeService::Result> out;
            backend.service<DerivativeService>()->request(
                {fx.search.posts().first().toMap().value("previewRef").toString(), Recipe::Thumb, 0,
                 {}, {}},
                &backend, [&](const DerivativeService::Result &r) { out = r; });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                qFatal("no media reply");
            failure = out->code + " " + out->error;
            return out->ok;
        };
        const auto savedAgain = [&] {
            const Result r = favorite(0);
            failure = r.code + " " + r.message;
            return r.ok;
        };
        const bool shown = QTest::qWaitFor(hasImage, 2000);
        const QString imageFailure = failure;
        const bool savable = QTest::qWaitFor(savedAgain, 2000);
        QVERIFY2(shown && savable,
                 qPrintable("image: " + (shown ? QString("ok") : imageFailure) +
                            ", favorite: " + (savable ? QString("ok") : failure)));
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

    // ---- Multi-Booru views ----

    // The default booru's tag names are the typed ones, whatever is stored for it.
    void defaultBooruIsSearchedAsTyped()
    {
        MultiFixture fx(1);
        fx.s.posts = {{11, "a", 10}};
        QVERIFY(fx.open());
        QVERIFY(fx.s.know(fx.tb, "cat", "cat_s"));
        QVERIFY(awaitReply([&](Reply reply) {
                    fx.tb.svc<SourceService>()->tagMatcher().setUserMatch("gelbooru", "cat", "other",
                                                                          std::move(reply));
                }).ok);
        fx.start();
        QVERIFY(fx.waitPosts(2));
        QCOMPARE(FakeSite::tagsOf(fx.server.requests().first()), QString("cat"));
        QCOMPARE(FakeSite::tagsOf(fx.s.server.requests().first()), QString("cat_s"));
    }

    // What the hover card shows, and a correction stored from it.
    void tagMatchesPerBooru()
    {
        MultiFixture fx(1);
        fx.t.hold = true;
        fx.s.posts = {{11, "a", 10}};
        fx.t.posts = {{21, "b", 10}};
        QVERIFY(fx.open());
        QVERIFY(fx.s.know(fx.tb, "cat", "cat_s"));
        QVERIFY(fx.t.know(fx.tb, "dog", ""));
        const auto rows = [&](const QString &tag) {
            QStringList out;
            for (const QVariant &row : fx.search.tagMatches().value(tag).toList()) {
                const QVariantMap r = row.toMap();
                out << QStringList{r.value("booru").toString(), r.value("name").toString(),
                                   r.value("used").toString(), r.value("state").toString()}
                           .join(' ');
            }
            return out;
        };
        QVERIFY(fx.search.tagMatches().isEmpty());
        // A view without a feed (restored): nothing is known of the others.
        fx.search.adopt(fx.view);
        QCOMPARE(rows("cat"), (QStringList{"gelbooru Gelbooru cat same",
                                           "safebooru.org Safebooru  unknown",
                                           "tbib.org TBIB  unknown"}));
        QCOMPARE(fx.server.requests().size() + fx.s.server.requests().size(), 0);

        fx.workspace.replaceTag("cat -dog rating:general b*");
        fx.search.restart(fx.view, "cat -dog rating:general b*",
                          filters(core::defaultSearchFilters()));
        QVERIFY(fx.s.know(fx.tb, "dog", "dog"));
        QVERIFY(QTest::qWaitFor([&] { return fx.t.server.held() == 1; }, 20'000));
        QVERIFY(fx.waitState("safebooru.org", "ended"));
        QCOMPARE(rows("cat"), (QStringList{"gelbooru Gelbooru cat same",
                                           "safebooru.org Safebooru cat_s translated",
                                           "tbib.org TBIB  unknown"}));
        fx.t.hold = false;
        fx.t.server.release();
        QVERIFY(fx.waitState("tbib.org", "ended"));
        QCOMPARE(rows("cat").last(), QString("tbib.org TBIB cat same"));
        QCOMPARE(rows("dog").last(), QString("tbib.org TBIB  missing"));
        QCOMPARE(fx.search.tagMatches().keys(), (QStringList{"cat", "dog"})); // plain tags only

        // A correction is for the next search; the running one keeps its tags.
        QSignalSpy saved(&fx.source, &SourceController::tagMatchSaved);
        const int refused = fx.source.setTagMatch("tbib.org", "cat", "two words");
        const int stored = fx.source.setTagMatch("tbib.org", "cat", "kitty");
        QVERIFY(refused != stored);
        QTRY_COMPARE(saved.size(), 2);
        // Each answer names its save, in whatever order they come.
        QHash<int, bool> answers;
        for (const QList<QVariant> &reply : saved)
            answers.insert(reply.at(0).toInt(), reply.at(1).toBool());
        QCOMPARE(answers, (QHash<int, bool>{{refused, false}, {stored, true}}));
        QCOMPARE(rows("cat").last(), QString("tbib.org TBIB cat same"));
        QSignalSpy changed(&fx.search, &ExploreSearch::tagMatchesChanged);
        fx.workspace.replaceTag("cat");
        fx.start();
        QVERIFY(fx.waitState("tbib.org", "ended"));
        QCOMPARE(rows("cat").last(), QString("tbib.org TBIB kitty translated"));
        QCOMPARE(FakeSite::tagsOf(fx.t.server.requests().last()), QString("kitty"));
        QVERIFY(!changed.isEmpty());

        // Not for a single-booru view.
        fx.workspace.setViewMulti(fx.view, false);
        QVERIFY(fx.search.tagMatches().isEmpty());
        fx.workspace.setViewMulti(fx.view, true); // no feed now
        QCOMPARE(rows("cat").size(), 3);
        fx.workspace.setViewMulti(fx.view, false);
        QVERIFY(fx.search.tagMatches().isEmpty());
    }

    // Another default booru is for the next search: the running one keeps the booru it searches as
    // typed.
    void tagMatchesKeepTheFeedsDefault()
    {
        MultiFixture fx(1);
        QVERIFY(fx.open());
        const auto typedOn = [&] {
            QStringList out;
            for (const QVariant &row : fx.search.tagMatches().value("cat").toList())
                if (row.toMap().value("isDefault").toBool())
                    out << row.toMap().value("booru").toString();
            return out;
        };
        fx.start();
        QVERIFY(fx.waitState("gelbooru", "ended"));
        QCOMPARE(typedOn(), QStringList{"gelbooru"});
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setDefault, fx.s.id).ok);
        QCOMPARE(typedOn(), QStringList{"gelbooru"});
        fx.start();
        QCOMPARE(typedOn(), QStringList{fx.s.id});
        fx.workspace.setViewLeftOut(fx.view, {"tbib.org"}); // no feed now
        QCOMPARE(typedOn(), QStringList{fx.s.id});
    }

    void multiViewGoesThroughItsFeed()
    {
        MultiFixture fx(5);
        fx.s.fill(30, 1000, 100, "s");
        fx.t.status = 403;
        QVERIFY(fx.open());
        QVERIFY(fx.search.booruStates().isEmpty());
        fx.start();
        QVERIFY(fx.search.loading());
        QVERIFY(fx.waitPosts(20));
        QVERIFY(!fx.search.loading());
        QVERIFY(!fx.search.exhausted());
        QCOMPARE(fx.search.settledKey(), fx.view + ":cat");
        QVERIFY(fx.waitState("tbib.org", "failed"));
        // One failing booru is no error of the search; the default booru comes first.
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.errorCode(), QString());
        QStringList boorus;
        for (const QVariant &state : fx.search.booruStates())
            boorus.append(state.toMap().value("id").toString());
        QCOMPARE(boorus, (QStringList{"gelbooru", "safebooru.org", "tbib.org"}));

        fx.search.loadMore();
        QVERIFY(QTest::qWaitFor([&] { return fx.search.exhausted(); }, 20'000));
        QCOMPARE(fx.search.posts().size(), 35);
        QVERIFY(!fx.search.paging());
        QCOMPARE(idsOf(fx.workspace.postsFor(fx.view)), idsOf(fx.search.posts()));
        QCOMPARE(fx.search.indexOf(fx.search.posts().at(30).toMap().value("id").toString()), 30);
        // No total, and nothing is asked to count what the blacklist hid.
        QCOMPARE(fx.search.total(), -1.0);
        QCOMPARE(fx.workspace.activeViewMap().value("total").toDouble(), 0.0);
        for (const FakeRequest &r : fx.server.requests())
            QCOMPARE(FakeSite::queryOf(r).queryItemValue("limit"), QString("20"));

        // Retry brings the failed booru's posts below.
        fx.t.status = 200;
        fx.t.posts = {{2000, "late", 5000}};
        const QStringList before = idsOf(fx.search.posts());
        fx.search.retryBooru("tbib.org");
        QVERIFY(fx.waitPosts(36));
        QCOMPARE(idsOf(fx.search.posts()), before + QStringList{fx.t.key(2000)});
        QCOMPARE(fx.workspace.postCount(fx.view), 36);
    }

    // Other boorus are there, but the view asks only its own, as before.
    void singleViewIgnoresOtherBoorus()
    {
        MultiFixture fx(45);
        QVERIFY(fx.open());
        fx.workspace.setViewMulti(fx.view, false);
        fx.start();
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 20);
        QCOMPARE(fx.search.total(), 45.0);
        fx.search.loadMore();
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 40);
        QVERIFY(fx.search.booruStates().isEmpty());
        QList<int> pids;
        for (const FakeRequest &r : fx.server.requests())
            pids.append(pidOf(r));
        QCOMPARE(pids, (QList<int>{0, 1}));
        QCOMPARE(fx.s.server.requests().size() + fx.t.server.requests().size(), 0);
    }

    // A better copy of a shown post arrives late: the list keeps its order and says which posts
    // changed, after `posts` has them.
    void lateCopiesAreAnnounced()
    {
        MultiFixture fx;
        fx.s.posts = {{12, "same", 1000}, {11, "other", 900}};
        fx.t.posts = {{31, "same", 1000}};
        fx.s.hold = true;
        QVERIFY(fx.open());
        fx.start();
        QTRY_COMPARE_WITH_TIMEOUT(fx.search.posts().size(), 1, 20'000); // the feed still waits
        const QString key = fx.t.key(31);
        QCOMPARE(idsOf(fx.search.posts()), QStringList{key});
        QStringList announced;
        QString inList;
        connect(&fx.search, &ExploreSearch::postsUpdated, this, [&](const QVariantList &posts) {
            announced += idsOf(posts);
            inList = fx.search.posts().first().toMap().value("actId").toString();
        });
        fx.s.server.release();
        QVERIFY(fx.waitPosts(2));
        QCOMPARE(idsOf(fx.search.posts()), (QStringList{key, fx.s.key(11)}));
        QCOMPARE(announced, QStringList{key});
        QCOMPARE(inList, fx.s.key(12));
    }

    void switchingViewsKeepsTheFeed()
    {
        MultiFixture fx;
        fx.s.fill(100, 1000, 1000, "s");
        fx.t.fill(100, 2000, 1001, "t");
        QVERIFY(fx.open());
        fx.start();
        QVERIFY(fx.waitPosts(20));
        const QStringList first = idsOf(fx.search.posts());

        const QString other = fx.workspace.newView("dog");
        QVERIFY(!fx.search.adopt(other));
        QVERIFY(fx.search.booruStates().isEmpty());
        fx.workspace.chooseView(fx.view);
        fx.search.loadMore(); // not adopted yet: the list shown is the other view's
        QVERIFY(fx.search.adopt(fx.view));
        QCOMPARE(idsOf(fx.search.posts()), first);
        QCOMPARE(fx.search.booruStates().size(), 3);
        QVERIFY(!fx.search.loading());
        fx.search.loadMore();
        QVERIFY(fx.waitPosts(40));
        QCOMPARE(idsOf(fx.search.posts()).first(20), first);
        QCOMPARE(fx.s.pids().count(0), 1);
        QCOMPARE(fx.t.pids().count(0), 1);
        QCOMPARE(fx.workspace.postCount(other), 0);
    }

    // A page the single view put off for the page gap is not asked of the view shown next, nor
    // after `cancel`.
    void putOffPageStaysWithItsView_data()
    {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("adopt") << false;
        QTest::newRow("cancel") << true;
    }
    void putOffPageStaysWithItsView()
    {
        QFETCH(bool, cancel);
        MultiFixture fx(100);
        QVERIFY(fx.open());
        fx.start();
        QVERIFY(fx.waitPosts(20));
        const QString single = fx.workspace.newView("dog");
        QVERIFY(!fx.search.adopt(single));
        fx.search.load(single, "dog", filters());
        QVERIFY(fx.waitIdle());
        fx.search.loadMore();
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.posts().size(), 40);
        fx.search.loadMore(); // too soon: put off
        QVERIFY(!fx.search.paging());
        if (cancel) {
            fx.search.cancel();
        } else {
            fx.workspace.chooseView(fx.view);
            QVERIFY(fx.search.adopt(fx.view));
        }
        QTest::qWait(int(3 * core::explorePageGapMs));
        QCOMPARE(fx.workspace.postCount(fx.view), 20);
        QCOMPARE(fx.workspace.postCount(single), 40);
        QVERIFY(!fx.search.paging());
    }

    // Posts that arrive while another view is active go to the feed's own view.
    void backgroundFeedStaysInItsView()
    {
        MultiFixture fx(5);
        fx.s.fill(3, 1000, 1000, "s");
        fx.s.hold = true;
        QVERIFY(fx.open());
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru", "tbib.org"});
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return fx.s.server.held() == 1; }, 20'000));

        // Back before anything arrived: still the same search.
        const QString other = fx.workspace.newView("dog");
        QVERIFY(!fx.search.adopt(other));
        fx.workspace.chooseView(fx.view);
        QVERIFY(fx.search.adopt(fx.view));
        QVERIFY(fx.search.loading());

        fx.workspace.chooseView(other);
        QVERIFY(!fx.search.adopt(other));
        fx.search.load(other, "dog", filters());
        QVERIFY(fx.waitIdle());
        const QStringList shown = idsOf(fx.search.posts());
        QCOMPARE(shown.size(), 5);
        QSignalSpy posts(&fx.search, &ExploreSearch::postsChanged);
        fx.s.server.release();
        QVERIFY(QTest::qWaitFor([&] { return fx.workspace.postCount(fx.view) == 3; }, 20'000));
        QCOMPARE(posts.count(), 0);
        QCOMPARE(idsOf(fx.search.posts()), shown);
        QCOMPARE(idsOf(fx.workspace.postsFor(other)), shown);
        QCOMPARE(fx.search.total(), 5.0);

        fx.workspace.chooseView(fx.view);
        QVERIFY(fx.search.adopt(fx.view));
        QCOMPARE(fx.search.posts().size(), 3);
        QVERIFY(fx.search.exhausted());
        QCOMPARE(fx.search.settledKey(), fx.view + ":cat");
        QCOMPARE(fx.s.server.requests().size(), 1);
    }

    void changingTheBoorusEndsTheFeed()
    {
        MultiFixture fx;
        fx.s.fill(3, 1000, 1000, "s");
        fx.t.fill(3, 2000, 1000, "t");
        fx.t.hold = true;
        QVERIFY(fx.open());
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return fx.search.posts().size() == 3; }, 20'000));
        QVERIFY(fx.search.paging());
        QVERIFY(QTest::qWaitFor([&] { return fx.t.server.held() == 1; }, 20'000));
        fx.workspace.setViewLeftOut(fx.view, {"tbib.org"});
        QVERIFY(fx.search.posts().isEmpty());
        QVERIFY(!fx.search.paging());
        QVERIFY(fx.search.booruStates().isEmpty());
        fx.t.server.release();
        QTest::qWait(300);
        QCOMPARE(fx.workspace.postCount(fx.view), 0);
        QVERIFY(fx.search.posts().isEmpty());

        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return fx.search.exhausted(); }, 20'000));
        QCOMPARE(fx.search.booruStates().size(), 2);
        QCOMPARE(fx.search.posts().size(), 3);
        QCOMPARE(fx.t.server.requests().size(), 1);
    }

    void aFeedEndsWithItsSearch_data()
    {
        QTest::addColumn<QString>("how");
        for (const char *how : {"query", "close", "restart", "cancel", "workspace", "multi off"})
            QTest::newRow(how) << QString(how);
    }
    void aFeedEndsWithItsSearch()
    {
        QFETCH(QString, how);
        MultiFixture fx;
        fx.s.fill(3, 1000, 1000, "s");
        fx.s.hold = true;
        QVERIFY(fx.open());
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru", "tbib.org"});
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return fx.s.server.held() == 1; }, 20'000));
        fx.s.hold = false;
        fx.s.posts.clear(); // what a new search finds
        if (how == "query") {
            fx.workspace.replaceTag("dog");
        } else if (how == "close") {
            fx.workspace.removeView(fx.view);
            fx.workspace.reopenClosed(); // the same view id
            QCOMPARE(fx.workspace.activeId(), fx.view);
        } else if (how == "restart") {
            fx.start();
        } else if (how == "cancel") {
            fx.search.cancel();
        } else if (how == "workspace") {
            const QString id = fx.workspace.currentId();
            fx.workspace.switchWorkspace();
            QTRY_COMPARE(fx.workspace.phase(), QString("picker"));
            fx.workspace.openWorkspace(id);
            QTRY_COMPARE(fx.workspace.phase(), QString("ready"));
            QVERIFY(!fx.workspace.viewById(fx.view).isEmpty());
        } else {
            fx.workspace.setViewMulti(fx.view, false);
        }
        if (how != "restart") {
            QVERIFY(fx.search.booruStates().isEmpty());
            QVERIFY(!fx.search.loading());
        }
        fx.s.server.release();
        QTest::qWait(300);
        QCOMPARE(fx.workspace.postCount(fx.view), 0);
        QVERIFY(fx.search.posts().isEmpty());
    }

    // After an app start the view has its posts and no feed.
    void restoredViewContinues()
    {
        MultiFixture fx;
        fx.s.fill(60, 1000, 1000, "s");
        fx.t.fill(60, 2000, 1001, "t");
        QVERIFY(fx.open());
        fx.start();
        QVERIFY(fx.waitPosts(20));
        fx.search.loadMore();
        QVERIFY(fx.waitPosts(40));
        const QStringList before = idsOf(fx.search.posts());
        const QString id = fx.workspace.currentId();
        fx.workspace.switchWorkspace();
        QTRY_COMPARE(fx.workspace.phase(), QString("picker"));
        fx.workspace.openWorkspace(id);
        QTRY_COMPARE(fx.workspace.phase(), QString("ready"));
        QCOMPARE(fx.workspace.activeId(), fx.view);

        ExploreSearch search; // the page of the new session
        search.setSource(&fx.source);
        search.setWorkspace(&fx.workspace);
        search.setReady(true);
        QVERIFY(search.adopt(fx.view));
        QCOMPARE(idsOf(search.posts()), before);
        QVERIFY(!search.exhausted());
        QVERIFY(search.booruStates().isEmpty());
        const auto requests = fx.s.server.requests().size();
        search.loadMore();
        QVERIFY(!search.loading());
        QVERIFY(search.paging());
        QVERIFY(QTest::qWaitFor([&] { return !search.paging(); }, 20'000));
        QCOMPARE(search.posts().size(), 60);
        while (!search.exhausted()) {
            search.loadMore();
            QVERIFY(QTest::qWaitFor([&] { return !search.paging(); }, 20'000));
        }
        const QStringList all = idsOf(search.posts());
        QCOMPARE(all.first(40), before);
        QCOMPARE(all.size(), 120);
        QCOMPARE(QSet<QString>(all.cbegin(), all.cend()).size(), 120);
        QCOMPARE(idsOf(fx.workspace.postsFor(fx.view)), all);
        QVERIFY(!fx.s.pids().mid(requests).contains(0));
    }

    void allBoorusFailing()
    {
        MultiFixture fx;
        fx.s.fill(3, 1000, 1000, "s");
        fx.s.status = fx.t.status = 403;
        QVERIFY(fx.open());
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru"});
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return !fx.search.error().isEmpty(); }, 20'000));
        QCOMPARE(fx.search.error(), QString("No booru answered"));
        QCOMPARE(fx.search.errorCode(), QString("SOURCE_AUTH_REQUIRED"));
        QVERIFY(!fx.search.loading());
        fx.s.status = 200;
        fx.search.retry();
        QVERIFY(fx.search.loading());
        QCOMPARE(fx.search.error(), QString());
        QVERIFY(QTest::qWaitFor([&] { return fx.search.posts().size() == 3; }, 20'000));
        QVERIFY(fx.waitState("tbib.org", "failed"));
        QCOMPARE(fx.search.error(), QString());

        // A single booru says itself what is wrong.
        fx.s.status = 403;
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru", "tbib.org"});
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return !fx.search.error().isEmpty(); }, 20'000));
        QCOMPARE(fx.search.error(), QString("Safebooru rejected the request"));
    }

    // Every booru fails below posts that are shown: the list stays, Retry goes on from there.
    void allBoorusFailingLater()
    {
        MultiFixture fx;
        fx.s.fill(30, 1000, 1000, "s");
        fx.s.status = 403;
        fx.s.failFromPage = 1;
        QVERIFY(fx.open());
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru", "tbib.org"});
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return !fx.search.batchError().isEmpty(); }, 20'000));
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), 20);
        // A slideshow goes on asking: this is no end of the results.
        QVERIFY(fx.search.exhausted() && fx.search.moreComing());
        fx.s.status = 200;
        fx.search.loadMore(); // scrolling does not try again
        QVERIFY(!fx.search.batchError().isEmpty());
        fx.search.keepLoading();
        QCOMPARE(fx.search.batchError(), QString());
        QVERIFY(QTest::qWaitFor([&] { return fx.search.exhausted(); }, 20'000));
        QVERIFY(!fx.search.moreComing());
        QCOMPARE(fx.search.posts().size(), 30);
        QCOMPARE(fx.s.pids(), (QList<int>{0, 1, 1}));
    }

    // No booru takes part: the view says so and searches once one is usable.
    void noBooruTakesPart()
    {
        MultiFixture fx(3);
        fx.s.fill(3, 1000, 1000, "s");
        QVERIFY(fx.s.join(fx.tb));
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, fx.s.id, false).ok);
        QVERIFY(fx.openWorkspace());
        fx.view = fx.workspace.activeId();
        fx.workspace.replaceTag("cat");
        fx.workspace.setViewMulti(fx.view, true);
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru"});
        fx.start();
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        QVERIFY(!fx.search.error().isEmpty());
        QVERIFY(!fx.search.loading());
        QVERIFY(fx.search.noBooruLeft());
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, fx.s.id, true).ok);
        QVERIFY(QTest::qWaitFor([&] { return fx.search.posts().size() == 3; }, 20'000));
        QCOMPARE(fx.search.errorCode(), QString());
        QVERIFY(!fx.search.noBooruLeft());
        QCOMPARE(fx.server.requests().size(), 0);

        // Posts that are shown stay.
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, fx.s.id, false).ok);
        QVERIFY(!fx.search.noBooruLeft());
        fx.start();
        QVERIFY(fx.search.noBooruLeft());
        // Taken back in: one usable booru is searched as any.
        fx.workspace.setViewLeftOut(fx.view, {});
        QVERIFY(!fx.search.noBooruLeft());
        fx.start();
        QVERIFY(fx.waitPosts(3));
        // A single-booru view has its own state.
        fx.workspace.setViewBooru(fx.view, fx.s.id);
        fx.workspace.setViewMulti(fx.view, false);
        fx.start();
        QVERIFY(fx.waitIdle());
        QCOMPARE(fx.search.errorCode(), QString("BOORU_UNAVAILABLE"));
        QVERIFY(!fx.search.noBooruLeft());
    }

    void safeWorkspaceAsksGelbooruAlone_data()
    {
        QTest::addColumn<QStringList>("leftOut");
        QTest::newRow("nothing left out") << QStringList();
        QTest::newRow("Gelbooru left out") << QStringList{"gelbooru"};
    }
    void safeWorkspaceAsksGelbooruAlone()
    {
        QFETCH(QStringList, leftOut);
        MultiFixture fx(25);
        QVERIFY(fx.s.join(fx.tb));
        fx.workspace.createWorkspace("Safe", true);
        QTRY_COMPARE(fx.workspace.phase(), QString("ready"));
        fx.search.setReady(true);
        fx.view = fx.workspace.activeId();
        fx.workspace.replaceTag("cat");
        fx.workspace.setViewMulti(fx.view, true);
        fx.workspace.setViewLeftOut(fx.view, leftOut);
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return !fx.search.loading(); }, 20'000));
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.booruStates().size(), 1);
        QCOMPARE(fx.search.booruStates().first().toMap().value("id").toString(),
                 QString("gelbooru"));
        QVERIFY(!fx.server.requests().isEmpty());
        QCOMPARE(fx.s.server.requests().size(), 0);
    }

    // G46: a search up to today has no upper bound on that day. Run again on a later day, it still
    // ends with the day it names.
    void rangeThatEndedTodayKeepsItsEnd()
    {
        Fixture fx(hourlyPosts);
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.workspace.replaceTag("cat");
        // What the search stored on 2 May, when there was no post after that day yet.
        core::SearchFilters f = core::defaultSearchFilters();
        f.postedFrom = "2024-05-01";
        f.postedTo = "2024-05-02";
        f.fromId = kFirst;
        fx.workspace.setApplied(view, core::appliedMap("cat", f));

        // Search again, as the page does: same days, another order.
        const QVariantMap requested{{"rating", core::exploreRatingChoices()},
                                    {"media", core::exploreMediaChoices()},
                                    {"sort", "Newest"},
                                    {"postedFrom", f.postedFrom},
                                    {"postedTo", f.postedTo}};
        fx.search.restart(view, "cat",
                          fx.search.submittedFilters(requested, fx.workspace.viewById(view)));
        QVERIFY(fx.waitIdle(20'000));
        QCOMPARE(fx.search.error(), QString());
        QCOMPARE(fx.search.posts().size(), core::explorePageSize);
        // The newest post of 2 May comes first, not the newest of all.
        QCOMPARE(fx.search.posts().first().toMap().value("id").toString(),
                 QString::number(kFirst + 47));
    }

    // G46: so do the posts a later session restores: what "more" adds is still in the range.
    void restoredRangeThatEndedTodayKeepsItsEnd()
    {
        Fixture fx(hourlyPosts);
        QVERIFY(fx.openWorkspace());
        const QString view = fx.workspace.activeId();
        fx.workspace.replaceTag("cat");
        core::SearchFilters f = core::defaultSearchFilters();
        f.postedFrom = "2024-05-01";
        f.postedTo = "2024-05-02";
        f.fromId = kFirst;
        fx.workspace.setApplied(view, core::appliedMap("cat", f));
        QVariantList stored;
        for (int id = kFirst + 47; id > kFirst + 47 - core::explorePageSize; --id)
            stored.append(QVariantMap{{"id", QString::number(id)}, {"rating", "general"}});
        fx.workspace.storePosts(stored);
        QVERIFY(fx.search.adopt(view));

        fx.search.loadMore();
        QVERIFY(fx.waitIdle(20'000));
        QCOMPARE(fx.search.batchError(), QString());
        const QVariantList posts = fx.search.posts();
        QCOMPARE(posts.size(), 2 * core::explorePageSize);
        for (int i = 0; i < posts.size(); ++i)
            QCOMPARE(posts.at(i).toMap().value("id").toString(), QString::number(kFirst + 47 - i));
    }

    // G47: a dated search left while its days were looked up doesn't show that lookup in the view
    // switched to, whose own first posts are still to come.
    void dateLookupStaysWithItsView()
    {
        MultiFixture fx;
        fx.s.posts = {{11, "a", 10}};
        fx.t.posts = {{21, "b", 5}};
        QVERIFY(fx.open());
        fx.s.hold = fx.t.hold = true;
        fx.start();
        QVERIFY(QTest::qWaitFor([&] { return fx.s.server.held() == 1 && fx.t.server.held() == 1; },
                                20'000));
        QVERIFY(fx.search.loading());
        QVERIFY(!fx.search.resolvingDates());

        const QString dated = fx.workspace.newView("cat", false, "safebooru.org");
        fx.search.adopt(dated);
        core::SearchFilters f = core::defaultSearchFilters();
        f.postedFrom = "2026-01-01";
        fx.search.restart(dated, "cat", filters(f));
        QVERIFY(fx.search.resolvingDates());

        fx.workspace.chooseView(fx.view);
        QVERIFY(fx.search.adopt(fx.view)); // its feed is still at work
        QVERIFY(fx.search.loading());
        // The page says "Finding posts from 1 Jan 2026" while both are set.
        QVERIFY(!fx.search.resolvingDates());
        fx.s.server.release();
        fx.t.server.release();
        QVERIFY(fx.waitPosts(2));
    }

    // G53: Animated and Videos without Images leaves the still images out.
    void mediaWithoutImagesShowsNone()
    {
        // Three kinds of post in turn. Gelbooru's videos are tagged `video` and `animated`.
        struct Kind {
            const char *ext;
            QStringList tags;
        };
        static const QList<Kind> kinds{{"jpg", {"cat"}},
                                       {"gif", {"cat", "animated"}},
                                       {"mp4", {"cat", "animated", "video"}}};
        static const QJsonObject sample = samplePost();
        Fixture fx([](const FakeRequest &r) {
            const QUrlQuery query(QUrl(QString::fromUtf8(r.target)).query());
            if (query.queryItemValue("s") != "post")
                return FakeResponse::json(200, "[]");
            QString tags = FakeSite::tagsOf(r);
            // `{a ~ b}` groups, then what is left: each a list of alternatives.
            QList<QStringList> wanted;
            static const QRegularExpression group(R"(\{([^}]*)\})");
            for (const auto &m : group.globalMatch(tags))
                wanted.append(m.captured(1).remove(' ').split('~', Qt::SkipEmptyParts));
            tags.remove(group);
            for (const QString &tag : tags.split(' ', Qt::SkipEmptyParts))
                wanted.append(QStringList{tag});
            QJsonArray posts;
            for (int i = 0; i < 12; ++i) {
                const Kind &kind = kinds.at(i % 3);
                const auto matches = [&](const QString &tag) {
                    return tag.startsWith('-') ? !kind.tags.contains(tag.mid(1))
                                               : kind.tags.contains(tag);
                };
                if (!std::ranges::all_of(wanted, [&](const QStringList &any) {
                        return std::ranges::any_of(any, matches);
                    }))
                    continue;
                const int id = 1000 - i;
                const QString md5 = QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0'));
                const QString file = md5 + '.' + kind.ext;
                QJsonObject p = sample;
                p.insert("id", id);
                p.insert("md5", md5);
                p.insert("image", file);
                p.insert("file_url", "https://img3.gelbooru.com/images/00/00/" + file);
                p.insert("tags", kind.tags.join(' '));
                posts.append(p);
            }
            const QJsonObject root{{"@attributes", QJsonObject{{"limit", 20}, {"offset", 0},
                                                               {"count", posts.size()}}},
                                   {"post", posts}};
            return FakeResponse::json(200, QJsonDocument(root).toJson(QJsonDocument::Compact));
        });
        QVERIFY(fx.openWorkspace());
        fx.workspace.replaceTag("cat");
        const auto shown = [&](const QStringList &media) {
            core::SearchFilters f = core::defaultSearchFilters();
            f.media = media;
            fx.search.restart(fx.workspace.activeId(), "cat", filters(f));
            if (!fx.waitIdle(20'000) || !fx.search.error().isEmpty())
                qFatal("the search failed");
            return idsOf(fx.search.posts());
        };
        QCOMPARE(shown(core::exploreMediaChoices()).size(), 12);
        QCOMPARE(shown({"Images"}), (QStringList{"1000", "997", "994", "991"}));
        QCOMPARE(shown({"Animated images", "Videos"}),
                 (QStringList{"999", "998", "996", "995", "993", "992", "990", "989"}));
    }

    // The posted days become a window of post ids on each booru; none is stored on the view.
    void datedMultiSearch()
    {
        MultiFixture fx;
        for (int day = 20; day > 0; --day) {
            fx.s.posts.append({1000 + day, "s" + QString::number(day), day * 24 * 60});
            fx.t.posts.append({7000 + day, "t" + QString::number(day), day * 24 * 60});
        }
        QVERIFY(fx.open());
        fx.workspace.setViewLeftOut(fx.view, {"gelbooru"});
        core::SearchFilters f = core::defaultSearchFilters();
        f.postedFrom = "2026-01-14";
        fx.start(f);
        QVERIFY(QTest::qWaitFor([&] { return fx.search.exhausted(); }, 20'000));
        QCOMPARE(fx.search.error(), QString());
        const auto window = [](const FakeSite &site) {
            for (const FakeRequest &r : site.server.requests())
                if (const QString tags = FakeSite::tagsOf(r); tags.startsWith("cat id:>="))
                    return tags.mid(9).toInt();
            return 0;
        };
        const int from = window(fx.s);
        QVERIFY2(from > 1000 && from < 1020, qPrintable(QString::number(from)));
        QCOMPARE(window(fx.t), from + 6000);
        QCOMPARE(fx.search.posts().size(), 2 * (1020 - from + 1));
        const QVariantMap applied = fx.workspace.activeViewMap().value("applied").toMap();
        QCOMPARE(applied.value("postedFrom").toString(), QString("2026-01-14"));
        QVERIFY(!applied.contains("fromId"));
    }
};

QTEST_MAIN(TstExploreSearch)
#include "tst_exploresearch.moc"
