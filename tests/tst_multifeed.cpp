#include "core/exploresearch.h"
#include "fakesite.h"
#include "multifeed.h"
#include "sourcecontroller.h"

#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;
namespace core = panbooru::core;

namespace
{

constexpr int kNever = 600'000; ///< a first-screen wait that no test reaches
constexpr int kLong = 20'000;   ///< for what must happen, however loaded the machine is

QStringList ids(const QVariantList &posts)
{
    QStringList out;
    for (const QVariant &post : posts)
        out.append(post.toMap().value("id").toString());
    return out;
}

qsizetype distinct(const QVariantList &posts)
{
    const QStringList all = ids(posts);
    return QSet<QString>(all.cbegin(), all.cend()).size();
}

/// What a feed did, and the list its view would show.
struct Recorder {
    QVariantList posts;
    int placed = 0;
    int updated = 0;
    int changed = 0;
    QStringList failures;

    explicit Recorder(MultiFeed &feed)
    {
        QObject::connect(&feed, &MultiFeed::placed, &feed, [this](const QVariantList &list) {
            ++placed;
            posts += list;
        });
        QObject::connect(&feed, &MultiFeed::updated, &feed, [this](const QVariantList &list) {
            ++updated;
            for (const QVariant &post : list)
                for (QVariant &shown : posts)
                    if (shown.toMap().value("id") == post.toMap().value("id"))
                        shown = post;
        });
        QObject::connect(&feed, &MultiFeed::changed, &feed, [this] { ++changed; });
        QObject::connect(&feed, &MultiFeed::failedAll, &feed,
                         [this](const QString &code) { failures.append(code); });
    }
};

QString stateOf(const MultiFeed &feed, const QString &booru, const char *field = "state")
{
    for (const QVariant &state : feed.booruStates())
        if (state.toMap().value("id").toString() == booru)
            return state.toMap().value(field).toString();
    return {};
}

} // namespace

class TstMultiFeed : public QObject
{
    Q_OBJECT

    /// Two sites, the better one first.
    struct Fixture {
        TestBackend tb;
        FakeSite s{"safebooru.org"};
        FakeSite t{"tbib.org"};
        SourceController source{tb.backend.get()};

        Fixture()
        {
            if (!s.join(tb) || !t.join(tb))
                qFatal("the sites could not be added");
            // A retry right after a HTTP 500 is sent, not held back.
            qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())->setBackoff(1, 1);
        }

        MultiFeed::Config config() const
        {
            MultiFeed::Config c;
            c.query = "cat";
            c.filters = core::defaultSearchFilters();
            c.boorus = {s.id, t.id};
            return c;
        }
        /// "name candidate posts" of every typed tag's evidence row.
        QStringList evidence()
        {
            QStringList out;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.exec("select name, candidate, posts from tag_evidence where name <> '' "
                       "order by name, candidate");
                while (q.next())
                    out << QStringList{q.value(0).toString(), q.value(1).toString(),
                                       q.value(2).toString()}
                               .join(' ');
            });
            return out;
        }
    };

private slots:
    void mergesByDate()
    {
        Fixture fx;
        fx.s.posts = {{13, "a", 50}, {12, "b", 30}, {11, "c", 10}};
        fx.t.posts = {{23, "d", 40}, {22, "e", 20}, {21, "f", 5}};
        fx.t.hold = true;
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        QVERIFY(!feed.firstScreenDone());
        feed.start();
        // One booru answered: the feed waits for the other.
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.s.id), QString("ok"), kLong);
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.held(), 1, kLong);
        QCOMPARE(stateOf(feed, fx.t.id), QString("loading"));
        QCOMPARE(seen.placed, 0);
        QVERIFY(!feed.firstScreenDone());
        fx.t.server.release();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(13), fx.t.key(23), fx.s.key(12),
                                               fx.t.key(22), fx.s.key(11), fx.t.key(21)}));
        QVERIFY(feed.firstScreenDone());
        QVERIFY(!feed.placing());
        QVERIFY(seen.failures.isEmpty());
        QVERIFY(!seen.posts.first().toMap().contains("copies"));
        QVERIFY(!seen.posts.first().toMap().contains("actId"));
    }

    void oldestFirstReversesTheOrder()
    {
        Fixture fx;
        fx.s.posts = {{12, "a", 30}, {11, "b", 10}};
        fx.t.posts = {{22, "c", 20}, {21, "d", 5}};
        MultiFeed::Config config = fx.config();
        config.filters.sort = "Oldest";
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.t.key(21), fx.s.key(11), fx.t.key(22),
                                               fx.s.key(12)}));
        QCOMPARE(FakeSite::tagsOf(fx.s.server.requests().first()), QString("cat sort:id:asc"));
    }

    // G45: a sort typed in the search text orders the boorus' answers, so the feed follows it as it
    // follows the Order filter: oldest first by date, scores in turns (they aren't comparable).
    void typedSortOrdersTheFeed_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QStringList>("expected");
        // The sites answer sort:id:asc from the end of their list, and any other order as listed.
        QTest::newRow("oldest") << "sort:id:asc"
                                << QStringList{"t:21", "s:11", "t:22", "s:12"};
        QTest::newRow("score") << "sort:score"
                               << QStringList{"s:12", "t:22", "s:11", "t:21"};
    }
    void typedSortOrdersTheFeed()
    {
        QFETCH(QString, typed);
        QFETCH(QStringList, expected);
        Fixture fx;
        fx.s.posts = {{12, "a", 30}, {11, "b", 10}};
        fx.t.posts = {{22, "c", 20}, {21, "d", 5}};
        if (typed == "sort:score") // best first: t's best post is older than everything of s
            fx.t.posts = {{22, "c", 1}, {21, "d", 50}};
        MultiFeed::Config config = fx.config();
        config.query = "cat " + typed;
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(FakeSite::tagsOf(fx.s.server.requests().first()), config.query);
        QCOMPARE(FakeSite::tagsOf(fx.t.server.requests().first()), config.query);
        for (QString &key : expected)
            key.replace("s:", fx.s.id + ':').replace("t:", fx.t.id + ':');
        QCOMPARE(ids(seen.posts), expected);
    }

    // With the real wait: the first screen comes without the slow booru, whose newer posts go
    // below it.
    void slowBooruJoinsBelow()
    {
        Fixture fx;
        fx.s.fill(45, 1000, 100, "s");
        fx.t.fill(5, 2000, 900, "t"); // all newer
        fx.t.hold = true;
        MultiFeed feed(&fx.source, fx.config());
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 20, kLong);
        QVERIFY(feed.firstScreenDone());
        QCOMPARE(stateOf(feed, fx.t.id), QString("loading"));
        const QStringList first = ids(seen.posts);

        fx.t.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("ok"), kLong);
        QCOMPARE(ids(seen.posts), first); // nobody asked for more
        feed.more();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 40, kLong);
        QCOMPARE(ids(seen.posts).first(20), first);
        for (int i = 0; i < 5; ++i)
            QCOMPARE(ids(seen.posts).at(20 + i), fx.t.key(2000 - i));
        QCOMPARE(ids(seen.posts).at(25), fx.s.key(980));
    }

    // Posts come when asked for, a screen at a time; the rest stays buffered.
    void doesNotWalkTheResult()
    {
        Fixture fx;
        fx.s.fill(200, 1000, 1000, "s");
        fx.t.fill(200, 2000, 1001, "t");
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        feed.more(); // ignored: the first screen is still to come
        QVERIFY(feed.placing());
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 20, kLong);
        QVERIFY(!feed.placing());
        // Each gave ten posts and refills its buffer with one more page, after the page gap.
        QTRY_COMPARE_WITH_TIMEOUT(fx.s.server.requests().size(), 2, kLong);
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.requests().size(), 2, kLong);
        QTest::qWait(int(3 * core::explorePageGapMs));
        QCOMPARE(fx.s.pids(), (QList<int>{0, 1}));
        QCOMPARE(fx.t.pids(), (QList<int>{0, 1}));
        QCOMPARE(seen.posts.size(), 20);
        feed.more();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 40, kLong);
        QCOMPARE(ids(seen.posts).at(39), fx.s.key(981));
    }

    void failedBooruIsLeftOutUntilRetry()
    {
        Fixture fx;
        fx.s.posts = {{12, "a", 30}, {11, "b", 10}};
        fx.t.posts = {{22, "c", 40}, {21, "d", 20}};
        fx.t.status = 500;
        MultiFeed feed(&fx.source, fx.config());
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("failed"), kLong);
        QVERIFY(!stateOf(feed, fx.t.id, "code").isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(12), fx.s.key(11)}));
        QVERIFY(seen.failures.isEmpty());
        const auto requests = fx.t.server.requests().size();
        QTest::qWait(int(2 * core::explorePageGapMs));
        QCOMPARE(fx.t.server.requests().size(), requests); // not asked by itself
        feed.retry(fx.s.id); // did not fail
        QCOMPARE(fx.s.server.requests().size(), 1);

        fx.t.status = 200;
        feed.retry(fx.t.id);
        QCOMPARE(stateOf(feed, fx.t.id), QString("loading"));
        QCOMPARE(stateOf(feed, fx.t.id, "code"), QString());
        QVERIFY(!feed.ended());
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts),
                 (QStringList{fx.s.key(12), fx.s.key(11), fx.t.key(22), fx.t.key(21)}));
    }

    // A booru that fails on a later page goes on at that page.
    void retryResumesAtTheFailedPage()
    {
        Fixture fx;
        fx.s.fill(100, 1000, 1000, "s");
        fx.t.fill(45, 2000, 1001, "t");
        fx.t.status = 403;
        fx.t.failFromPage = 1;
        MultiFeed feed(&fx.source, fx.config());
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("failed"), kLong);
        QCOMPARE(fx.t.pids(), (QList<int>{0, 1}));
        feed.more();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 40, kLong);
        QVERIFY(ids(seen.posts).contains(fx.t.key(1981))); // what it gave is still shown
        QVERIFY(!ids(seen.posts).contains(fx.t.key(1980)));

        fx.t.status = 200;
        feed.retry(fx.t.id);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("ok"), kLong);
        QCOMPARE(fx.t.pids().first(3), (QList<int>{0, 1, 1}));
        feed.more();
        QTRY_VERIFY_WITH_TIMEOUT(ids(seen.posts).contains(fx.t.key(1980)), kLong);
        QCOMPARE(distinct(seen.posts),
                 seen.posts.size());
    }

    void allFailedSaysSoOnce()
    {
        Fixture fx;
        fx.s.posts = {{11, "a", 10}};
        fx.s.status = 403;
        fx.t.status = 500;
        MultiFeed feed(&fx.source, fx.config());
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.failures.size(), 1, kLong);
        // The code of the best booru, whichever failed last.
        QCOMPARE(seen.failures.first(), QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(feed.failureMessage(), QString("Safebooru rejected the request"));
        QVERIFY(feed.allFailed());
        QVERIFY(feed.ended());
        QVERIFY(feed.firstScreenDone());
        QVERIFY(seen.posts.isEmpty());

        fx.s.status = 200;
        feed.retry(fx.s.id);
        QVERIFY(!feed.allFailed());
        QVERIFY(!feed.firstScreenDone());
        QTRY_COMPARE_WITH_TIMEOUT(ids(seen.posts), QStringList{fx.s.key(11)}, kLong);
        QCOMPARE(seen.failures.size(), 1);
        QCOMPARE(feed.failureMessage(), QString());
    }

    void duplicatesShowOnceWithTheirCopies()
    {
        Fixture fx;
        fx.s.posts = {{12, "same", 30, "cat s_tag"}, {11, "a", 10}};
        fx.t.posts = {{22, "same", 40, "cat t_tag"}};
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(12), fx.s.key(11)}));
        const QVariantMap post = seen.posts.first().toMap();
        QCOMPARE(post.value("copies").toList(),
                 (QVariantList{QVariantMap{{"id", fx.s.key(12)}, {"booru", fx.s.id}},
                               QVariantMap{{"id", fx.t.key(22)}, {"booru", fx.t.id}}}));
        QVERIFY(!post.contains("actId"));
        QCOMPARE(post.value("tags").toStringList(), (QStringList{"cat", "s_tag"}));
        QCOMPARE(seen.updated, 0);
    }

    // The better copy arrives later: the tile keeps its id and place and takes that copy's data.
    void laterBetterCopyUpdatesTheTile()
    {
        Fixture fx;
        fx.s.posts = {{12, "same", 30, "cat s_tag"}};
        fx.t.posts = {{22, "same", 40, "cat t_tag"}, {21, "b", 5}};
        fx.s.hold = true;
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(1);
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(ids(seen.posts), (QStringList{fx.t.key(22), fx.t.key(21)}),
                                  kLong);
        QTRY_COMPARE_WITH_TIMEOUT(fx.s.server.held(), 1, kLong);
        fx.s.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(seen.updated, 1, kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.t.key(22), fx.t.key(21)}));
        const QVariantMap post = seen.posts.first().toMap();
        QCOMPARE(post.value("actId").toString(), fx.s.key(12));
        QCOMPARE(post.value("tags").toStringList(), (QStringList{"cat", "s_tag"}));
        QCOMPARE(post.value("copies").toList().size(), 2);
        QCOMPARE(post.value("copies").toList().first().toMap().value("id").toString(),
                 fx.s.key(12));
    }

    // Files both boorus have teach what the default booru's tag is called on the other.
    void sharedPostsTeachATagMatch()
    {
        Fixture fx;
        QVERIFY(fx.t.know(fx.tb, "s_tag", ""));
        for (int i = 0; i < 40; ++i) { // the tag on every other file
            const QString file = QStringLiteral("f%1").arg(i);
            fx.s.posts.append({100 - i, file, 100 - i, i % 2 ? "cat s_tag" : "cat"});
            fx.t.posts.append({200 - i, file, 100 - i, i % 2 ? "cat t_tag" : "cat"});
        }
        fx.s.posts.append({1, "more", 1}); // the first file came before the tag was tracked
        fx.t.posts.append({2, "more", 1});
        MultiFeed::Config config = fx.config();
        config.defaultBooru = fx.s.id;
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        while (!feed.ended()) {
            QTRY_VERIFY_WITH_TIMEOUT(!feed.placing(), kLong);
            feed.more();
        }
        QCOMPARE(seen.posts.size(), 41);
        QString learned;
        fx.tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (q.exec("select how || ' ' || match from tag_matches where name = 's_tag'") && q.next())
                learned = q.value(0).toString();
        });
        QCOMPARE(learned, QString("learned t_tag"));
        for (const FakeSite *site : {&fx.s, &fx.t})
            for (const FakeRequest &r : site->server.requests())
                QCOMPARE(FakeSite::tagsOf(r), QString("cat")); // pages only, no lookup
    }

    // A copy that comes later teaches as well, whichever of the two it is.
    void laterCopiesTeachToo_data()
    {
        QTest::addColumn<bool>("defaultIsLate");
        QTest::newRow("the default booru's") << true;
        QTest::newRow("the other booru's") << false;
    }
    void laterCopiesTeachToo()
    {
        QFETCH(bool, defaultIsLate);
        Fixture fx;
        QVERIFY(fx.t.know(fx.tb, "s_tag", ""));
        fx.s.posts = {{12, "same", 30, "cat s_tag"}, {11, "s", 10, "cat s_tag"}};
        fx.t.posts = {{22, "same", 40, "cat t_tag"}, {21, "t", 5, "cat t_other"}};
        FakeSite &late = defaultIsLate ? fx.s : fx.t;
        late.hold = true;
        MultiFeed::Config config = fx.config();
        config.defaultBooru = fx.s.id;
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(1);
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 2, kLong);
        QCOMPARE(fx.evidence(), QStringList());
        QTRY_COMPARE_WITH_TIMEOUT(late.server.held(), 1, kLong);
        late.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(seen.updated, 1, kLong);
        QCOMPARE(fx.evidence(), (QStringList{"s_tag  1", "s_tag t_tag 1"}));
    }

    void withoutTheDefaultBoorusCopyNothingIsLearned()
    {
        Fixture fx;
        QVERIFY(fx.s.know(fx.tb, "t_tag", ""));
        QVERIFY(fx.t.know(fx.tb, "s_tag", ""));
        fx.s.posts = {{12, "same", 30, "cat s_tag"}};
        fx.t.posts = {{22, "same", 40, "cat t_tag"}};
        MultiFeed::Config config = fx.config();
        config.defaultBooru = "gelbooru";
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(seen.posts.first().toMap().value("copies").toList().size(), 2);
        QCOMPARE(fx.evidence(), QStringList());
    }

    void blacklistedCopyLeavesThePostOut()
    {
        Fixture fx;
        fx.s.posts = {{12, "same", 30}, {11, "a", 10}};
        fx.t.posts = {{22, "same", 40, "cat bad"}, {21, "b", 5}};
        MultiFeed::Config config = fx.config();
        config.blacklist.tags = {"bad"};
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(11), fx.t.key(21)}));
    }

    // The default booru's names are the typed ones; the others are asked with their own.
    void otherBoorusAreAskedWithTheirTags()
    {
        Fixture fx;
        QVERIFY(fx.s.know(fx.tb, "kitty", "cat_s"));
        QVERIFY(fx.t.know(fx.tb, "kitty", "cat_t"));
        fx.s.posts = {{11, "a", 10}};
        fx.t.posts = {{21, "b", 5}};
        MultiFeed::Config config = fx.config();
        config.query = "kitty";
        config.defaultBooru = fx.s.id;
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(11), fx.t.key(21)}));
        QCOMPARE(fx.s.server.requests().size(), 1);
        QCOMPARE(fx.t.server.requests().size(), 1);
        QCOMPARE(FakeSite::tagsOf(fx.s.server.requests().first()), QString("kitty"));
        QCOMPARE(FakeSite::tagsOf(fx.t.server.requests().first()), QString("cat_t"));
    }

    void missingTagFailsThatBooru()
    {
        Fixture fx;
        QVERIFY(fx.t.know(fx.tb, "cat", ""));
        fx.s.posts = {{11, "a", 10}};
        fx.t.posts = {{21, "b", 5}};
        MultiFeed feed(&fx.source, fx.config());
        Recorder seen(feed);
        QSignalSpy finished(&fx.source, &SourceController::searchFinished);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(stateOf(feed, fx.t.id), QString("failed"));
        QCOMPARE(stateOf(feed, fx.t.id, "code"), QString("BOORU_MISSING_TAG"));
        QCOMPARE(ids(seen.posts), QStringList{fx.s.key(11)});
        QCOMPARE(fx.t.server.requests().size(), 0);
        for (const QList<QVariant> &reply : finished)
            if (!reply.at(1).toBool()) {
                QCOMPARE(reply.at(7).toMap().value("missing").toStringList(), QStringList{"cat"});
                QVERIFY(reply.at(7).toMap().value("tagsUsed").toMap().contains("cat"));
            }

        // A retry reads the matches again.
        QVERIFY(fx.t.know(fx.tb, "cat", "cat_t"));
        feed.retry(fx.t.id);
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 2, kLong);
        QCOMPARE(FakeSite::tagsOf(fx.t.server.requests().first()), QString("cat_t"));
    }

    // Which tag each booru was asked with: unknown until it answered, also when it failed.
    void tellsWhichTagEachBooruUsed()
    {
        using Use = MultiFeed::TagUse;
        Fixture fx;
        FakeSite x{"xbooru.com"};
        QVERIFY(x.join(fx.tb));
        for (const char *tag : {"dog", "bird", "fish"})
            QVERIFY(fx.t.know(fx.tb, tag, tag));
        QVERIFY(fx.t.know(fx.tb, "cat", "cat_t"));
        QVERIFY(fx.t.know(fx.tb, "fish", ""));
        fx.t.fill(45, 2000, 1000, "t");
        fx.t.hold = true;
        x.status = 403;
        MultiFeed::Config config = fx.config();
        config.query = "cat {dog ~ fish} -bird";
        config.boorus = {fx.s.id, fx.t.id, x.id};
        config.defaultBooru = fx.s.id;
        for (const char *tag : {"dog", "bird", "fish"})
            QVERIFY(x.know(fx.tb, tag, tag));
        MultiFeed feed(&fx.source, config);
        QCOMPARE(feed.tagUse(fx.s.id, "cat"), (Use{Use::State::Same, "cat"})); // as typed, always
        QCOMPARE(feed.tagUse(fx.t.id, "cat"), Use{});
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.held(), 1, kLong);
        QCOMPARE(feed.tagUse(fx.t.id, "cat"), Use{});
        fx.t.status = 403; // from the second page on
        fx.t.failFromPage = 1;
        fx.t.hold = false;
        fx.t.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("failed"), kLong);
        // It answered before it failed: what it was asked stays known.
        QCOMPARE(feed.tagUse(fx.t.id, "cat"), (Use{Use::State::Translated, "cat_t"}));
        QCOMPARE(feed.tagUse(fx.t.id, "dog"), (Use{Use::State::Same, "dog"}));
        QCOMPARE(feed.tagUse(fx.t.id, "bird"), (Use{Use::State::Same, "bird"}));
        QCOMPARE(feed.tagUse(fx.t.id, "fish"), (Use{Use::State::Missing, ""}));
        feed.retry(fx.t.id);
        QCOMPARE(feed.tagUse(fx.t.id, "cat"), (Use{Use::State::Translated, "cat_t"}));
        // Never answered.
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, x.id), QString("failed"), kLong);
        QCOMPARE(feed.tagUse(x.id, "cat"), Use{});
        QCOMPARE(feed.tagUse("other.org", "cat"), Use{});
    }

    void booruWithoutARequiredTagTellsWhichOne()
    {
        using Use = MultiFeed::TagUse;
        Fixture fx;
        QVERIFY(fx.t.know(fx.tb, "cat", "cat_t"));
        QVERIFY(fx.t.know(fx.tb, "dog", ""));
        MultiFeed::Config config = fx.config();
        config.query = "cat dog";
        config.defaultBooru = fx.s.id;
        MultiFeed feed(&fx.source, config);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id, "code"), QString("BOORU_MISSING_TAG"),
                                  kLong);
        QCOMPARE(feed.tagUse(fx.t.id, "cat"), (Use{Use::State::Translated, "cat_t"}));
        QCOMPARE(feed.tagUse(fx.t.id, "dog"), (Use{Use::State::Missing, ""}));
        QCOMPARE(feed.tagUse(fx.s.id, "dog"), (Use{Use::State::Same, "dog"}));
        feed.retry(fx.t.id); // the matches are read again
        QCOMPARE(feed.tagUse(fx.t.id, "dog"), Use{});
    }

    // One result, one query: a match that changes is for the next search, a retry included.
    void laterPagesKeepTheFirstPagesTags()
    {
        Fixture fx;
        QVERIFY(fx.t.know(fx.tb, "cat", "cat_t"));
        fx.t.fill(45, 2000, 1000, "t");
        fx.t.status = 403;
        fx.t.failFromPage = 1;
        fx.t.hold = true;
        MultiFeed::Config config = fx.config();
        config.boorus = {fx.t.id};
        MultiFeed feed(&fx.source, config);
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.held(), 1, kLong);
        QVERIFY(fx.t.know(fx.tb, "cat", ""));
        fx.t.hold = false;
        fx.t.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("failed"), kLong);
        fx.t.status = 200;
        feed.retry(fx.t.id);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("ok"), kLong);
        QCOMPARE(fx.t.pids().first(3), (QList<int>{0, 1, 1}));
        for (const FakeRequest &r : fx.t.server.requests())
            QCOMPARE(FakeSite::tagsOf(r), QString("cat_t"));
    }

    void cancelledFeedStaysSilent()
    {
        Fixture fx;
        fx.s.fill(30, 1000, 100, "s");
        fx.t.fill(30, 2000, 100, "t");
        fx.t.hold = true;
        auto feed = std::make_unique<MultiFeed>(&fx.source, fx.config());
        feed->setWaitMs(kNever);
        Recorder seen(*feed);
        feed->start();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*feed, fx.s.id), QString("ok"), kLong);
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.held(), 1, kLong);
        feed->cancel();
        const int changed = seen.changed;
        QSignalSpy finished(&fx.source, &SourceController::searchFinished);
        fx.t.server.release();
        feed->more();
        feed->retry(fx.t.id);
        // Another search's answer comes after the cancelled one's would have.
        const int token = fx.source.search("dog", 0, {}, fx.s.id);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kLong);
        QCOMPARE(finished.first().first().toInt(), token);
        QTest::qWait(int(2 * core::explorePageGapMs));
        QCOMPARE(seen.placed, 0);
        QCOMPARE(seen.changed, changed);
        QVERIFY(seen.failures.isEmpty());
        QCOMPARE(fx.s.server.requests().size(), 2);
        feed.reset();
    }

    // A slot may end the feed, or ask for more.
    void slotsMayCallBack()
    {
        Fixture fx;
        fx.s.fill(100, 1000, 100, "s");
        fx.t.fill(100, 2000, 100, "t");
        auto *doomed = new MultiFeed(&fx.source, fx.config());
        QPointer<MultiFeed> guard(doomed);
        connect(doomed, &MultiFeed::placed, this, [doomed] { delete doomed; });
        doomed->start();
        QTRY_VERIFY_WITH_TIMEOUT(!guard, kLong);

        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        connect(&feed, &MultiFeed::placed, &feed, [&] {
            if (seen.posts.size() < 40)
                feed.more();
        });
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 40, kLong);
        QCOMPARE(ids(seen.posts).first(), fx.s.key(1000));
        QCOMPARE(distinct(seen.posts), 40);
    }

    // Each booru has its own window; a lookup that fails fails that booru, and retry looks again.
    void postedDaysAreLookedUpPerBooru()
    {
        Fixture fx;
        fx.s.posts = {{13, "a", 50}, {12, "b", 30}, {11, "c", 10}};
        fx.t.posts = {{23, "d", 40}, {22, "e", 20}, {21, "f", 5}};
        MultiFeed::Config config = fx.config();
        config.filters.postedFrom = "2026-01-01";
        config.filters.fromId = 999; // another booru's
        config.filters.booru = "gelbooru";
        QStringList asked;
        MultiFeed::WindowHandler waiting;
        config.resolveWindow = [&](const core::SearchFilters &f, MultiFeed::WindowHandler handler) {
            QVERIFY(!f.resolved());
            QCOMPARE(f.postedFrom, QString("2026-01-01"));
            asked.append(f.booru);
            if (f.booru == fx.t.id && asked.count(f.booru) == 1) {
                waiting = handler;
                return;
            }
            core::SearchFilters window;
            window.fromId = f.booru == fx.s.id ? 12 : 22;
            handler(true, window, {}); // at once, as from the cache
        };
        MultiFeed feed(&fx.source, config);
        Recorder seen(feed);
        feed.start();
        QCOMPARE(asked, (QStringList{fx.s.id, fx.t.id}));
        waiting(false, {}, "UPSTREAM_INVALID");
        QCOMPARE(stateOf(feed, fx.t.id), QString("failed"));
        QCOMPARE(stateOf(feed, fx.t.id, "code"), QString("UPSTREAM_INVALID"));
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts), (QStringList{fx.s.key(13), fx.s.key(12)}));
        QCOMPARE(fx.t.server.requests().size(), 0);

        feed.retry(fx.t.id);
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(ids(seen.posts).mid(2), (QStringList{fx.t.key(23), fx.t.key(22)}));
        QCOMPARE(FakeSite::tagsOf(fx.s.server.requests().first()), QString("cat id:>=12"));
        QCOMPARE(FakeSite::tagsOf(fx.t.server.requests().first()), QString("cat id:>=22"));
    }

    void windowOfADeadFeedIsIgnored()
    {
        Fixture fx;
        MultiFeed::Config config = fx.config();
        config.filters.postedFrom = "2026-01-01";
        QList<MultiFeed::WindowHandler> waiting;
        config.resolveWindow = [&](const core::SearchFilters &, MultiFeed::WindowHandler handler) {
            waiting.append(handler);
        };
        auto feed = std::make_unique<MultiFeed>(&fx.source, config);
        Recorder seen(*feed);
        feed->start();
        QCOMPARE(waiting.size(), 2);
        const int changed = seen.changed;
        feed->cancel();
        waiting.first()(true, {}, {});
        QCOMPARE(seen.changed, changed);
        feed.reset();
        waiting.last()(true, {}, {});
        QTest::qWait(50);
        QCOMPARE(fx.s.server.requests().size() + fx.t.server.requests().size(), 0);
    }

    void statesAndCounts()
    {
        Fixture fx;
        fx.s.fill(75, 1000, 100, "s");
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QCOMPARE(feed.booruStates(),
                 (QVariantList{QVariantMap{{"id", fx.s.id}, {"state", "loading"}, {"code", ""},
                                           {"count", -1.0}},
                               QVariantMap{{"id", fx.t.id}, {"state", "loading"}, {"code", ""},
                                           {"count", -1.0}}}));
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 20, kLong);
        QCOMPARE(feed.booruStates(),
                 (QVariantList{QVariantMap{{"id", fx.s.id}, {"state", "ok"}, {"code", ""},
                                           {"count", 75.0}},
                               QVariantMap{{"id", fx.t.id}, {"state", "ended"}, {"code", ""},
                                           {"count", 0.0}}}));
    }

    // Full pages that the reply check emptied are not the end, but ten in a row are.
    void emptiedPagesEndABooruAfterTen()
    {
        Fixture fx;
        for (int i = 0; i < 400; ++i)
            fx.t.posts.append({5000 - i, "t" + QString::number(i), 100, "cat", "e"});
        fx.s.fill(3, 1000, 100, "s");
        MultiFeed::Config config = fx.config();
        config.filters.rating = {"General"};
        MultiFeed feed(&fx.source, config);
        Recorder seen(feed);
        feed.start();
        QTRY_VERIFY_WITH_TIMEOUT(feed.ended(), kLong);
        QCOMPARE(fx.t.server.requests().size(), 10);
        QCOMPARE(stateOf(feed, fx.t.id), QString("ended"));
        QCOMPARE(seen.posts.size(), 3);
    }

    void booruSwitchedOffWhileRunningFails()
    {
        Fixture fx;
        fx.s.fill(100, 1000, 1000, "s");
        fx.t.fill(100, 2000, 1001, "t");
        MultiFeed feed(&fx.source, fx.config());
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 20, kLong);
        QTRY_COMPARE_WITH_TIMEOUT(fx.t.server.requests().size(), 2, kLong);
        QVERIFY(runOn(*fx.tb.backend, &BooruRegistry::setEnabled, fx.t.id, false).ok);
        feed.setWaitMs(1);
        for (int wanted = 40; wanted <= 80; wanted += 20) {
            feed.more();
            QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), wanted, kLong);
        }
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(feed, fx.t.id), QString("failed"), kLong);
        QCOMPARE(stateOf(feed, fx.t.id, "code"), QString("BOORU_UNAVAILABLE"));
        QCOMPARE(stateOf(feed, fx.s.id), QString("ok"));
    }

    void feedOfOneBooru()
    {
        Fixture fx;
        fx.s.fill(25, 1000, 100, "s");
        MultiFeed::Config config = fx.config();
        config.boorus = {fx.s.id};
        MultiFeed feed(&fx.source, config);
        feed.setWaitMs(kNever);
        Recorder seen(feed);
        feed.start();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 20, kLong);
        feed.more();
        QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), 25, kLong);
        QVERIFY(feed.ended());
        QCOMPARE(fx.t.server.requests().size(), 0);
    }

    // Stored posts go on without repeats, each booru at its own page; a stored tile that gains a
    // copy is updated.
    void continuesStoredPosts()
    {
        Fixture fx;
        fx.s.fill(60, 1000, 1000, "s");
        fx.t.fill(45, 2000, 1001, "t");
        fx.t.posts.append({1900, "s970", 1}); // the file of a stored post
        QVariantList shown;
        {
            MultiFeed first(&fx.source, fx.config());
            first.setWaitMs(kNever);
            Recorder seen(first);
            first.start();
            for (int wanted = 20; wanted <= 80; wanted += 20) {
                first.more();
                QTRY_COMPARE_WITH_TIMEOUT(seen.posts.size(), wanted, kLong);
            }
            shown = seen.posts;
        }
        QVERIFY(ids(shown).contains(fx.s.key(970)));
        const auto before = fx.s.server.requests().size();
        const auto beforeT = fx.t.server.requests().size();
        MultiFeed::Config config = fx.config();
        config.shown = shown;
        MultiFeed feed(&fx.source, config);
        Recorder seen(feed);
        seen.posts = shown;
        QVERIFY(feed.firstScreenDone());
        feed.start();
        while (!feed.ended()) {
            QTRY_VERIFY_WITH_TIMEOUT(!feed.placing(), kLong);
            feed.more();
        }
        // 40 of each are stored: both go on at their third page.
        QCOMPARE(fx.s.pids().at(before), 2);
        QCOMPARE(fx.t.pids().at(beforeT), 2);
        QCOMPARE(ids(seen.posts).first(80), ids(shown));
        QCOMPARE(seen.posts.size(), 105);
        QCOMPARE(distinct(seen.posts), 105);
        const QVariantMap updated =
            seen.posts.at(ids(seen.posts).indexOf(fx.s.key(970))).toMap();
        QCOMPARE(updated.value("copies").toList().size(), 2);
        QVERIFY(!updated.contains("actId"));
    }
};

QTEST_GUILESS_MAIN(TstMultiFeed)
#include "tst_multifeed.moc"
