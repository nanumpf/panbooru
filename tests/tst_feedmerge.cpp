#include "core/feedmerge.h"
#include "core/postkey.h"

#include <QRandomGenerator>
#include <QtTest>

#include <algorithm>

using namespace panbooru::core;

namespace
{

using State = FeedMerge::State;

const QString g = QStringLiteral("gelbooru");
const QString s = QStringLiteral("safebooru.org");
const QString t = QStringLiteral("tbib.org");

FeedPost post(const QString &key, const QString &md5, std::optional<qint64> postedAt = {})
{
    return {key, md5, postedAt};
}

QStringList keys(const QList<FeedTile> &tiles)
{
    QStringList out;
    for (const FeedTile &tile : tiles)
        out.append(tile.key);
    return out;
}

/// One booru's result, cut into pages.
struct Page {
    QList<FeedPost> posts;
    QStringList dropped;
    bool last = false;
};
using Pages = QList<Page>;

/// Results of three boorus: files shared between them (never twice within one), some posts without
/// a date or md5, empty pages, pages that repeat the post before them; `drops` adds failing copies.
QHash<QString, Pages> randomResults(QRandomGenerator &rng, FeedOrder order, bool drops)
{
    QHash<QString, Pages> out;
    for (const QString &booru : {g, s, t}) {
        QStringList files;
        for (int i = 0; i < 30; ++i)
            files.append("file" + QString::number(i));
        std::shuffle(files.begin(), files.end(), rng);
        files.resize(rng.bounded(0, 22));
        qint64 date = 1000;
        int id = 0;
        QList<FeedPost> posts;
        Pages pages;
        Page page;
        for (const QString &file : std::as_const(files)) {
            if (drops && rng.bounded(8) == 0) {
                page.dropped.append(file);
                continue;
            }
            date += (order == FeedOrder::Oldest ? 1 : -1) * rng.bounded(0, 40);
            FeedPost p = post(PostKey{booru, QString::number(++id)}.toString(), file, date);
            if (rng.bounded(8) == 0)
                p.postedAt.reset();
            if (rng.bounded(10) == 0)
                p.md5.clear();
            posts.append(p);
            page.posts.append(p);
            while (rng.bounded(4) == 0) {
                pages.append(page);
                page = {};
                if (rng.bounded(3) == 0)
                    page.posts.append(posts.last());
            }
        }
        page.last = true;
        pages.append(page);
        out.insert(booru, pages);
    }
    return out;
}

} // namespace

class TstFeedMerge : public QObject
{
    Q_OBJECT
private slots:
    void orderOfSort()
    {
        QCOMPARE(feedOrder("Newest"), FeedOrder::Newest);
        QCOMPARE(feedOrder("Oldest"), FeedOrder::Oldest);
        QCOMPARE(feedOrder("Highest score"), FeedOrder::Turns);
        QCOMPARE(feedOrder("Random"), FeedOrder::Turns);
        QCOMPARE(feedOrder(""), FeedOrder::Turns);
    }

    void orderOfTypedSort()
    {
        QCOMPARE(feedOrder("cat", "Newest"), FeedOrder::Newest);
        QCOMPARE(feedOrder("cat", "Oldest"), FeedOrder::Oldest);
        QCOMPARE(feedOrder("resort:id:asc -sort:score", "Newest"), FeedOrder::Newest);
        QCOMPARE(feedOrder("cat sort:id:asc", "Newest"), FeedOrder::Oldest);
        QCOMPARE(feedOrder("SORT:ID:ASC cat", "Oldest"), FeedOrder::Oldest);
        QCOMPARE(feedOrder("cat sort:id", "Newest"), FeedOrder::Newest);
        QCOMPARE(feedOrder("cat sort:id:desc", "Newest"), FeedOrder::Newest);
        QCOMPARE(feedOrder("cat sort:score", "Newest"), FeedOrder::Turns);
        QCOMPARE(feedOrder("cat sort:random:4", "Newest"), FeedOrder::Turns);
        QCOMPARE(feedOrder("cat sort:updated:asc", "Newest"), FeedOrder::Turns);
        // Two orders at once: which one a booru follows isn't known.
        QCOMPARE(feedOrder("cat sort:id:asc", "Highest score"), FeedOrder::Turns);
        QCOMPARE(feedOrder("cat sort:id:desc", "Oldest"), FeedOrder::Turns);
        QCOMPARE(feedOrder("sort:id:asc sort:id:desc", "Newest"), FeedOrder::Turns);
    }

    void states()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        QCOMPARE(m.state(g), State::Waiting);
        m.pageArrived(g, {post("9", "a", 900)}, {}, true);
        QCOMPARE(m.state(g), State::OnTime); // its last post is still buffered
        m.pageArrived(s, {}, {}, true);
        QCOMPARE(m.state(s), State::Exhausted);
        QCOMPARE(keys(m.take().placed), QStringList{"9"});
        QCOMPARE(m.state(g), State::Exhausted);
    }

    void newestMergesByDate()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("7", "b", 700)}, {}, false);
        QVERIFY(m.take().placed.isEmpty()); // safebooru.org still Waiting
        m.pageArrived(s, {post("safebooru.org:5", "c", 800)}, {}, true);
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "safebooru.org:5", "7"}));
    }

    void oldestMergesByDate()
    {
        FeedMerge m({g, s}, FeedOrder::Oldest, 2);
        m.pageArrived(g, {post("7", "b", 700), post("9", "a", 900)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:5", "c", 800)}, {}, true);
        QCOMPARE(keys(m.take().placed), (QStringList{"7", "safebooru.org:5", "9"}));
    }

    void emptyBufferBlocksUntilTheNextPage()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("5", "b", 500)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:8", "c", 800)}, {}, false);
        // safebooru.org may still have something newer than 5.
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "safebooru.org:8"}));
        QVERIFY(m.blocked());
        m.pageArrived(s, {post("safebooru.org:6", "d", 600)}, {}, true);
        QVERIFY(!m.blocked());
        QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:6", "5"}));
    }

    void emptyPageThatIsNotTheLastStillBlocks()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900)}, {}, true);
        m.pageArrived(s, {}, {}, false);
        QCOMPARE(m.state(s), State::OnTime);
        QVERIFY(m.blocked());
        QCOMPARE(m.wanted(), QStringList{s});
        QVERIFY(m.take().placed.isEmpty());
        QVERIFY(!m.ended());
        m.pageArrived(s, {}, {}, true);
        QCOMPARE(keys(m.take().placed), QStringList{"9"});
        QVERIFY(m.ended());
    }

    void postWithoutDateTakesTheOneBefore()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 3);
        m.pageArrived(g, {post("9", "a", 900), post("8", "b")}, {}, false);
        // Also across pages.
        m.pageArrived(g, {post("7", "c"), post("6", "d", 600)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:5", "e", 899), post("safebooru.org:4", "f", 700)},
                      {}, true);
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "8", "7", "safebooru.org:5",
                                                     "safebooru.org:4", "6"}));
    }

    void firstPostWithoutDateComesAtOnce()
    {
        for (const FeedOrder order : {FeedOrder::Newest, FeedOrder::Oldest}) {
            FeedMerge m({g, s}, order, 2);
            m.pageArrived(g, {post("9", "a", 900)}, {}, true);
            m.pageArrived(s, {post("safebooru.org:5", "b")}, {}, true);
            QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5", "9"}));
        }
    }

    void equalDatesPutTheBetterBooruFirst()
    {
        // The booru counts, not the order the pages came in.
        for (const FeedOrder order : {FeedOrder::Newest, FeedOrder::Oldest}) {
            FeedMerge m({s, g}, order, 2);
            m.pageArrived(g, {post("1", "a", 900)}, {}, true);
            m.pageArrived(s, {post("safebooru.org:5", "b", 900)}, {}, true);
            QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5", "1"}));
        }
    }

    void lateBooruJoinsBelow()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("7", "b", 700)}, {}, true);
        QVERIFY(m.blocked());
        m.deadlinePassed();
        QCOMPARE(m.state(s), State::Late);
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "7"}));
        QVERIFY(!m.ended());
        m.pageArrived(s, {post("safebooru.org:5", "c", 950)}, {}, true);
        QCOMPARE(m.state(s), State::OnTime);
        QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5"})); // below, although newer
        QVERIFY(m.ended());
    }

    void onTimeBooruTurnsLateInTheMiddle()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("5", "b", 500)}, {}, false);
        m.pageArrived(s, {post("safebooru.org:8", "c", 800)}, {}, false);
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "safebooru.org:8"}));
        m.deadlinePassed();
        QCOMPARE(m.state(g), State::OnTime); // it doesn't block
        QCOMPARE(m.state(s), State::Late);
        QCOMPARE(m.wanted(), (QStringList{g, s}));
        QCOMPARE(keys(m.take().placed), QStringList{"5"});
    }

    void deadlineWithoutPostsWaits()
    {
        FeedMerge m({g, s, t}, FeedOrder::Newest, 2);
        m.deadlinePassed();
        QCOMPARE(m.state(g), State::Waiting);
        m.pageArrived(s, {}, {}, true);
        m.pageArrived(t, {}, {}, false);
        QVERIFY(!m.blocked());
        m.deadlinePassed();
        QCOMPARE(m.state(g), State::Waiting);
        QCOMPARE(m.state(t), State::OnTime);
    }

    void duplicateShowsOnceBestBooruWins()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(s, {post("safebooru.org:5", "a", 900)}, {}, true);
        m.pageArrived(g, {post("9", "a", 800)}, {}, true);
        const Step step = m.take();
        QCOMPARE(step.placed.size(), 1);
        QCOMPARE(step.placed.first().key, QString("9"));
        QCOMPARE(step.placed.first().copies, (QStringList{"9", "safebooru.org:5"}));
        QCOMPARE(step.placed.first().actKey, QString("9"));
        QVERIFY(step.updated.isEmpty());
        QVERIFY(m.ended());
    }

    void betterCopyArrivingLaterKeepsTheTile()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(s, {post("safebooru.org:5", "a", 900)}, {}, true);
        m.deadlinePassed();
        QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5"}));
        m.pageArrived(g, {post("9", "a", 800)}, {}, true);
        const Step step = m.take();
        QVERIFY(step.placed.isEmpty());
        QCOMPARE(step.updated,
                 (QList<FeedTile>{{"safebooru.org:5", {"9", "safebooru.org:5"}, "9"}}));
        QVERIFY(m.take().updated.isEmpty()); // reported once
        QVERIFY(m.ended());
    }

    void threeBoorusHoldTheSameFile()
    {
        {
            FeedMerge m({g, s, t}, FeedOrder::Newest, 2);
            m.pageArrived(t, {post("tbib.org:1", "a", 900)}, {}, true);
            m.pageArrived(s, {post("safebooru.org:5", "a", 800)}, {}, true);
            m.pageArrived(g, {post("9", "a", 700)}, {}, true);
            QCOMPARE(m.take().placed,
                     (QList<FeedTile>{{"9", {"9", "safebooru.org:5", "tbib.org:1"}, "9"}}));
        }
        // Arriving one by one: the tile keeps its key, the copies stay ranked.
        FeedMerge m({g, s, t}, FeedOrder::Newest, 2);
        m.pageArrived(s, {post("safebooru.org:5", "a", 800)}, {}, true);
        m.deadlinePassed();
        QCOMPARE(keys(m.take().placed), QStringList{"safebooru.org:5"});
        m.pageArrived(t, {post("tbib.org:1", "a", 900)}, {}, true);
        QCOMPARE(m.take().updated,
                 (QList<FeedTile>{{"safebooru.org:5", {"safebooru.org:5", "tbib.org:1"},
                                   "safebooru.org:5"}}));
        m.pageArrived(g, {post("9", "a", 700)}, {}, true);
        QCOMPARE(m.take().updated,
                 (QList<FeedTile>{{"safebooru.org:5", {"9", "safebooru.org:5", "tbib.org:1"},
                                   "9"}}));
    }

    void duplicateHeadOfAPlacedTileIsSkipped()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("5", "b", 500)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:8", "c", 950)}, {}, false);
        QCOMPARE(keys(m.take().placed), QStringList{"safebooru.org:8"});
        m.deadlinePassed();
        QCOMPARE(keys(m.take(1).placed), QStringList{"9"});
        m.pageArrived(s, {post("safebooru.org:7", "a", 890), post("safebooru.org:6", "d", 600)},
                      {}, true);
        const Step step = m.take();
        QCOMPARE(keys(step.placed), (QStringList{"safebooru.org:6", "5"}));
        QCOMPARE(step.updated, (QList<FeedTile>{{"9", {"9", "safebooru.org:7"}, "9"}}));

        // A page of duplicates only leaves nothing to place: the booru blocks again.
        FeedMerge only({g, s}, FeedOrder::Newest, 2);
        only.pageArrived(g, {post("9", "a", 900), post("5", "b", 500)}, {}, true);
        only.deadlinePassed();
        QCOMPARE(keys(only.take(1).placed), QStringList{"9"});
        only.pageArrived(s, {post("safebooru.org:7", "a", 890)}, {}, false);
        QVERIFY(only.take().placed.isEmpty());
        QVERIFY(only.blocked());
        QCOMPARE(only.wanted(), QStringList{s});
    }

    void unknownMd5IsNeverADuplicate()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "", 900), post("8", "", 800)}, {""}, true);
        m.pageArrived(s, {post("safebooru.org:5", "", 850)}, {""}, true);
        const Step step = m.take();
        QCOMPARE(keys(step.placed), (QStringList{"9", "safebooru.org:5", "8"}));
        QCOMPARE(step.placed.first().copies, QStringList{"9"});
    }

    void droppedCopyLeavesThePostOut()
    {
        // The good copy is buffered when the failing one becomes known, or comes after it.
        for (const bool goodFirst : {true, false}) {
            FeedMerge m({g, s}, FeedOrder::Newest, 2);
            if (goodFirst)
                m.pageArrived(g, {post("9", "a", 900), post("8", "b", 800)}, {}, true);
            m.pageArrived(s, {}, {"a"}, true);
            if (!goodFirst)
                m.pageArrived(g, {post("9", "a", 900), post("8", "b", 800)}, {}, true);
            QCOMPARE(keys(m.take().placed), QStringList{"8"});
            QVERIFY(m.ended());
        }
        // Known only after the tile: the tile stays, and a good copy still joins it.
        FeedMerge m({g, s, t}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900)}, {}, true);
        m.deadlinePassed();
        QCOMPARE(keys(m.take().placed), QStringList{"9"});
        m.pageArrived(s, {}, {"a"}, true);
        Step step = m.take();
        QVERIFY(step.placed.isEmpty() && step.updated.isEmpty());
        m.pageArrived(t, {post("tbib.org:1", "a", 900)}, {}, true);
        step = m.take();
        QVERIFY(step.placed.isEmpty());
        QCOMPARE(step.updated, (QList<FeedTile>{{"9", {"9", "tbib.org:1"}, "9"}}));
    }

    void sameFileTwiceOnOneBooruShowsOnce()
    {
        FeedMerge m({g}, FeedOrder::Newest, 3);
        m.pageArrived(g, {post("9", "a", 900), post("8", "a", 800)}, {}, false);
        QCOMPARE(m.take().placed, (QList<FeedTile>{{"9", {"9", "8"}, "9"}}));
        m.pageArrived(g, {post("7", "a", 700)}, {}, true);
        QCOMPARE(m.take().updated, (QList<FeedTile>{{"9", {"9", "8", "7"}, "9"}}));
    }

    void repeatsAreIgnored()
    {
        FeedMerge m({g}, FeedOrder::Newest, 3);
        m.pageArrived(g, {post("9", "a", 900), post("8", "", 800)}, {}, false);
        m.pageArrived(g, {post("8", "", 800), post("7", "c", 700)}, {}, false);
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "8", "7"}));
        m.pageArrived(g, {post("9", "a", 900), post("7", "c", 700)}, {}, true);
        const Step step = m.take();
        QVERIFY(step.placed.isEmpty() && step.updated.isEmpty());
    }

    void turnsAlternate()
    {
        FeedMerge m({g, s}, FeedOrder::Turns, 2);
        m.pageArrived(s, {post("safebooru.org:1", "d", 999), post("safebooru.org:2", "e", 1)}, {},
                      true);
        m.pageArrived(g, {post("1", "a", 1), post("2", "b", 2), post("3", "c", 3),
                          post("4", "f", 4)},
                      {}, true);
        QCOMPARE(keys(m.take().placed),
                 (QStringList{"1", "safebooru.org:1", "2", "safebooru.org:2", "3", "4"}));
    }

    void turnsContinueWhereTheyStopped()
    {
        FeedMerge m({g, s}, FeedOrder::Turns, 2);
        m.pageArrived(g, {post("1", "a"), post("2", "b")}, {}, true);
        m.pageArrived(s, {post("safebooru.org:1", "c")}, {}, false);
        QCOMPARE(keys(m.take(1).placed), QStringList{"1"});
        QCOMPARE(keys(m.take().placed), QStringList{"safebooru.org:1"});
        QVERIFY(m.blocked()); // turns wait for the next page like dates do
        m.pageArrived(s, {post("safebooru.org:2", "d")}, {}, true);
        QCOMPARE(keys(m.take().placed), (QStringList{"2", "safebooru.org:2"}));
    }

    void takeStopsAtTheLimit()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900), post("7", "b", 700), post("5", "c", 500)}, {}, true);
        m.deadlinePassed();
        QCOMPARE(keys(m.take(2).placed), (QStringList{"9", "7"}));
        m.pageArrived(s, {post("safebooru.org:1", "b", 700), post("safebooru.org:2", "a", 600)},
                      {}, true);
        const Step step = m.take(0);
        QVERIFY(step.placed.isEmpty());
        QCOMPARE(keys(step.updated), (QStringList{"9", "7"})); // complete, in feed order
        QVERIFY(!m.ended());
        QCOMPARE(keys(m.take(2).placed), QStringList{"5"});
        QVERIFY(m.ended());
    }

    void wantedBelowOnePage()
    {
        FeedMerge m({g, s, t}, FeedOrder::Newest, 2);
        QCOMPARE(m.wanted(), (QStringList{g, s, t}));
        m.pageArrived(g, {post("9", "a", 900), post("8", "b", 800)}, {}, false);
        m.pageArrived(s, {post("safebooru.org:5", "c", 850)}, {}, true);
        QCOMPARE(m.wanted(), QStringList{t});
        m.failed(t);
        QCOMPARE(m.wanted(), QStringList());
        QCOMPARE(keys(m.take(1).placed), QStringList{"9"});
        QCOMPARE(m.wanted(), QStringList{g});
    }

    void failedBooruDoesNotBlockAndRetryRejoins()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.retry(s); // nothing to retry
        QCOMPARE(m.state(s), State::Waiting);
        m.pageArrived(g, {post("9", "a", 900), post("7", "b", 700)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:8", "c", 800)}, {}, false);
        m.failed(s);
        QCOMPARE(m.state(s), State::Failed);
        QVERIFY(!m.blocked());
        QVERIFY(!m.ended()); // its buffered post is still placed
        QCOMPARE(keys(m.take().placed), (QStringList{"9", "safebooru.org:8", "7"}));
        QVERIFY(m.ended());
        QVERIFY(!m.allFailed());
        m.retry(s);
        QCOMPARE(m.state(s), State::Late);
        QVERIFY(!m.ended());
        QCOMPARE(m.wanted(), QStringList{s});
        m.pageArrived(s, {post("safebooru.org:6", "d", 750)}, {}, false);
        QCOMPARE(m.state(s), State::OnTime);
        QCOMPARE(keys(m.take().placed), QStringList{"safebooru.org:6"});
    }

    void allFailed()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.failed(g);
        QVERIFY(!m.allFailed());
        m.failed(s);
        QVERIFY(m.allFailed());
        QVERIFY(m.ended());
        m.retry(g);
        QVERIFY(!m.allFailed());
        QVERIFY(!m.ended());
    }

    void endedWhenAllExhausted()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.pageArrived(g, {post("9", "a", 900)}, {}, true);
        m.pageArrived(s, {}, {}, true);
        QVERIFY(!m.ended());
        m.take();
        QVERIFY(m.ended());
        QVERIFY(!m.allFailed());
    }

    void seedKeepsRefetchedPostsOut()
    {
        FeedMerge m({g, s}, FeedOrder::Newest, 2);
        m.seed({{"safebooru.org:5", {"9", "safebooru.org:5"}, "9"}, {"8", {"8"}, "8"}},
               {{"safebooru.org:5", "a"}, {"8", "b"}});
        m.pageArrived(g, {post("9", "a", 900), post("8", "b", 800), post("7", "c", 700)}, {}, true);
        m.pageArrived(s, {post("safebooru.org:5", "a", 900), post("safebooru.org:4", "b", 800)}, {},
                      true);
        const Step step = m.take();
        QCOMPARE(keys(step.placed), QStringList{"7"});
        // A copy the stored feed didn't know joins its tile.
        QCOMPARE(step.updated, (QList<FeedTile>{{"8", {"8", "safebooru.org:4"}, "8"}}));
    }

    /// Without deadlines and failures the feed doesn't depend on when the pages come.
    void arrivalOrderDoesNotMatter()
    {
        for (quint32 seed = 0; seed < 300; ++seed) {
            QRandomGenerator rng(seed);
            const auto order = FeedOrder(seed % 3);
            const QHash<QString, Pages> results = randomResults(rng, order, false);
            // Every tile's copies, in feed order.
            const auto run = [&](bool shuffled) {
                FeedMerge m({g, s, t}, order, 4);
                QHash<QString, Pages> left = results;
                QList<FeedTile> tiles;
                const auto apply = [&](const Step &step) {
                    for (const FeedTile &tile : step.updated)
                        tiles[keys(tiles).indexOf(tile.key)] = tile;
                    tiles += step.placed;
                };
                QStringList open{g, s, t};
                while (!open.isEmpty()) {
                    const QString booru = open.at(shuffled ? rng.bounded(int(open.size())) : 0);
                    const Page page = left[booru].takeFirst();
                    if (page.last)
                        open.removeOne(booru);
                    m.pageArrived(booru, page.posts, page.dropped, page.last);
                    if (shuffled)
                        apply(m.take(rng.bounded(5)));
                }
                apply(m.take());
                QList<QStringList> copies;
                for (const FeedTile &tile : std::as_const(tiles))
                    copies.append(tile.copies);
                return copies;
            };
            QVERIFY2(run(true) == run(false), qPrintable(QString("seed %1").arg(seed)));
        }
    }

    void invariantsHoldInAnyInterleaving()
    {
        for (quint32 seed = 0; seed < 1500; ++seed) {
            randomFeed(seed);
            if (QTest::currentTestFailed()) {
                qWarning("failed with seed %u", seed);
                return;
            }
        }
    }

private:
    using Step = FeedMerge::Step;

    /// Feeds three boorus' pages in a random order, with failures, retries, deadlines and limits
    /// in between, and checks every step.
    void randomFeed(quint32 seed)
    {
        QRandomGenerator rng(seed);
        const auto order = FeedOrder(seed % 3);
        QHash<QString, Pages> left = randomResults(rng, order, true);
        const QStringList boorus{g, s, t};
        FeedMerge m(boorus, order, 4);

        QList<FeedTile> tiles;
        QHash<QString, QString> md5Of;            // every post that arrived
        QHash<QString, QStringList> arrived;      // per booru, in page order
        QSet<QString> placedMd5, dropped, shown;  // `shown`: the keys of every tile's copies
        const auto settled = [&](const QString &key) {
            return shown.contains(key) || dropped.contains(md5Of.value(key));
        };

        int steps = 0;
        while (!m.ended() || std::any_of(boorus.cbegin(), boorus.cend(), [&](const QString &b) {
                   return m.state(b) == State::Failed;
               })) {
            QVERIFY2(++steps < 5000, "the feed never ends");
            const QString booru = boorus.at(rng.bounded(3));
            switch (rng.bounded(8)) {
            case 0:
                if (!left[booru].isEmpty())
                    m.failed(booru);
                break;
            case 1:
            case 2:
                m.retry(booru);
                break;
            case 3: {
                const bool blocked = m.blocked();
                m.deadlinePassed();
                QVERIFY(!m.blocked());
                if (blocked)
                    QVERIFY(!m.ended());
                break;
            }
            default:
                if (m.wanted().contains(booru)) {
                    QVERIFY(!left[booru].isEmpty());
                    const Page page = left[booru].takeFirst();
                    for (const QString &md5 : page.dropped)
                        if (!placedMd5.contains(md5))
                            dropped.insert(md5);
                    for (const FeedPost &p : page.posts)
                        if (!md5Of.contains(p.key)) {
                            md5Of.insert(p.key, p.md5);
                            arrived[booru].append(p.key);
                        }
                    m.pageArrived(booru, page.posts, page.dropped, page.last);
                }
            }

            const bool blocked = m.blocked();
            const int max = rng.bounded(6);
            const Step step = m.take(max);
            QVERIFY(step.placed.size() <= max);
            if (blocked)
                QVERIFY(step.placed.isEmpty());
            for (const FeedTile &tile : step.updated) {
                // Placed before, under the same key, and it only gained copies.
                const int index = int(keys(tiles).indexOf(tile.key));
                QVERIFY(index >= 0);
                QVERIFY(tile.copies.size() > tiles.at(index).copies.size());
                for (const QString &key : tiles.at(index).copies)
                    QVERIFY(tile.copies.contains(key));
                tiles[index] = tile;
                checkTile(tile, boorus, md5Of);
                for (const QString &key : tile.copies)
                    shown.insert(key);
            }
            for (const FeedTile &tile : step.placed) {
                const QString md5 = md5Of.value(tile.key);
                QCOMPARE(tile.key, tile.actKey);
                QVERIFY(!dropped.contains(md5));
                QVERIFY(md5.isEmpty() || !placedMd5.contains(md5));
                for (const QString &key : tile.copies)
                    QVERIFY(!shown.contains(key));
                checkTile(tile, boorus, md5Of);
                // It was some booru's turn: everything that booru gave before it is settled.
                QVERIFY(std::any_of(
                    tile.copies.cbegin(), tile.copies.cend(), [&](const QString &key) {
                        const QStringList &own = arrived[PostKey::parse(key).booru];
                        return std::all_of(own.cbegin(), own.cbegin() + own.indexOf(key), settled);
                    }));
                for (const QString &key : tile.copies)
                    shown.insert(key);
                if (!md5.isEmpty())
                    placedMd5.insert(md5);
                tiles.append(tile);
            }
        }
        // Nothing is lost but the dropped files, and no booru is left half read.
        for (const QString &booru : boorus) {
            QCOMPARE(m.state(booru), State::Exhausted);
            QVERIFY(left[booru].isEmpty());
        }
        for (auto it = md5Of.cbegin(); it != md5Of.cend(); ++it)
            QCOMPARE(shown.contains(it.key()), !dropped.contains(it.value()));
        const Step after = m.take();
        QVERIFY(after.placed.isEmpty() && after.updated.isEmpty());
    }

    /// The copies are the same file, one per booru, best booru first.
    static void checkTile(const FeedTile &tile, const QStringList &boorus,
                          const QHash<QString, QString> &md5Of)
    {
        QVERIFY(tile.copies.contains(tile.key));
        QCOMPARE(tile.actKey, tile.copies.first());
        int rank = -1;
        for (const QString &key : tile.copies) {
            const int own = int(boorus.indexOf(PostKey::parse(key).booru));
            QVERIFY(own > rank);
            rank = own;
            QCOMPARE(md5Of.value(key), md5Of.value(tile.key));
        }
    }
};

QTEST_APPLESS_MAIN(TstFeedMerge)
#include "tst_feedmerge.moc"
