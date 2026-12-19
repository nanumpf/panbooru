// What a search sends to a booru other than Gelbooru, and which posts of its reply are kept
// (backend/source/boorusearch.h).

#include "backend/source/boorusearch.h"
#include "core/booruprofile.h"

#include <QJsonArray>
#include <QtTest>

using namespace panbooru::backend;
using namespace panbooru::backend::boorusearch;
using panbooru::core::BlacklistList;

namespace
{
panbooru::core::BooruProfile booru(const QString &id)
{
    for (const auto &p : panbooru::core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru %s", qPrintable(id));
}

gelbooru::Post post(const QString &id, const QString &rating, const QStringList &tags)
{
    gelbooru::Post p;
    p.id = id;
    p.json = QJsonObject{{"id", id}, {"rating", rating}, {"tags", QJsonArray::fromStringList(tags)}};
    return p;
}

QStringList ids(const QList<gelbooru::Post> &posts)
{
    QStringList out;
    for (const gelbooru::Post &p : posts)
        out << p.id;
    return out;
}
} // namespace

class TstBooruSearch : public QObject
{
    Q_OBJECT

private slots:
    void searchTagsAddTheRatingFilter()
    {
        QCOMPARE(searchTags("sky", {}, false), std::optional<QString>("sky"));
        QCOMPARE(searchTags("sky", {"general"}, false), std::optional<QString>("sky rating:general"));
        QCOMPARE(searchTags("sky", {"general", "sensitive"}, false),
                 std::optional<QString>("sky -rating:explicit -rating:questionable"));
        // A safe workspace: the query's own rating terms go, General only.
        QCOMPARE(searchTags("sky rating:explicit", {}, true),
                 std::optional<QString>("sky rating:general"));
        QCOMPARE(searchTags("sky", {"explicit"}, true), std::nullopt);
    }

    void ratingsAreNormalized()
    {
        QCOMPARE(normalizedRatings({"General", "g", "s", "Explicit", "nope"}),
                 (QStringList{"general", "sensitive", "explicit"}));
    }

    void translatesForTheBooru()
    {
        const BooruSearch s = booruSearch("{a ~ b}", {}, {}, false, booru("safebooru.org"));
        QCOMPARE(int(s.kind), int(BooruSearch::Kind::Search));
        QCOMPARE(s.tags, QString("( a ~ b )"));
        QVERIFY(s.ratings.isEmpty());
        QVERIFY(s.excluded.tags.isEmpty());
        QCOMPARE(int(booruSearch("{a ~ b}", {}, {}, false, booru("tbib.org")).kind),
                 int(BooruSearch::Kind::Unsupported));
        QCOMPARE(int(booruSearch("a", {"explicit"}, {}, true, booru("safebooru.org")).kind),
                 int(BooruSearch::Kind::Nothing));
    }

    void ratingSetFollowsTheFilter()
    {
        const auto profile = booru("rule34.xxx");
        QCOMPARE(booruSearch("a", {"Sensitive"}, {}, false, profile).ratings,
                 QSet<QString>{"sensitive"});
        QVERIFY(booruSearch("a", {"general", "sensitive", "questionable", "explicit"}, {}, false,
                            profile)
                    .ratings.isEmpty());
        QCOMPARE(booruSearch("a", {}, {}, true, booru("safebooru.org")).ratings,
                 QSet<QString>{"general"});
    }

    void blacklistTermsAreTranslatedOrKeptLocal()
    {
        const BlacklistList list{{"flower", "{odd"}, {"explicit"}};
        const BooruSearch s = booruSearch("sky", {}, list, false, booru("safebooru.org"));
        QVERIFY2(s.tags.startsWith("sky -flower"), qPrintable(s.tags));
        QVERIFY(!s.tags.contains("{odd"));
        QVERIFY(s.tags.contains("-rating:explicit"));
        QCOMPARE(s.excluded.tags, (QStringList{"flower", "{odd"}));
        QCOMPARE(s.excluded.ratings, QStringList{"explicit"});
        // The query asks for a blacklisted tag: neither sent nor checked.
        const BooruSearch wins = booruSearch("flower", {}, list, false, booru("safebooru.org"));
        QVERIFY(!wins.excluded.tags.contains("flower"));
    }

    void blacklistInTheBoorusNames()
    {
        using panbooru::core::TagMatch;
        using How = TagMatch::How;
        const QHash<QString, TagMatch> matches{{"miku", {How::Qualifier, "miku_(vocaloid)"}},
                                               {"gone", {}},
                                               {"asked", {How::Folded, "asked_tag"}},
                                               {"sky", {How::Same, "sky"}}};
        const QStringList list{"miku", "gone", "asked", "sky", "new", "miku_(vocaloid)"};
        MatchedBlacklist m = matchedBlacklist(list, "{asked ~ b} rating:general",
                                              "{asked_tag ~ b} rating:general", matches);
        QCOMPARE(m.sent, (QStringList{"miku_(vocaloid)", "sky", "new"}));
        QCOMPARE(m.typed, (QStringList{"miku", "gone"}));
        // Already excluded by the query.
        m = matchedBlacklist(list, "asked -vocaloid", "asked_tag -miku_(vocaloid)", matches);
        QCOMPARE(m.sent, (QStringList{"sky", "new"}));
        // In the query through a match only: still active.
        m = matchedBlacklist({"miku_(vocaloid)"}, "miku", "miku_(vocaloid)", matches);
        QCOMPARE(m.sent, QStringList{"miku_(vocaloid)"});
    }

    // A blacklisted tag hides posts under its typed name and under the booru's.
    void matchedBlacklistIsCheckedUnderBothNames()
    {
        using panbooru::core::TagMatch;
        const MatchedBlacklist m =
            matchedBlacklist({"miku", "gone"}, "cat", "cat",
                             {{"miku", {TagMatch::How::Folded, "hatsune_miku"}}, {"gone", {}}});
        const auto profile = booru("safebooru.org");
        const BooruSearch s = booruSearch("cat", {}, {}, false, profile, m);
        QCOMPARE(s.tags, QString("cat -hatsune_miku"));
        const QList<gelbooru::Post> posts{
            post("1", "general", {"cat"}), post("2", "general", {"cat", "hatsune_miku"}),
            post("3", "general", {"cat", "miku"}), post("4", "general", {"cat", "gone"})};
        QCOMPARE(ids(requestedPosts(s, posts)), QStringList{"1"});
        // Whatever the query as sent asks for.
        QCOMPARE(booruSearch("{hatsune_miku ~ cat}", {}, {}, false, profile, m).excluded.tags,
                 (QStringList{"hatsune_miku", "miku", "gone"}));
    }

    void requestedPostsDropTheRest()
    {
        BooruSearch s;
        s.ratings = {"general", "sensitive"};
        s.excluded.tags = {"gore"};
        const QList<gelbooru::Post> posts{post("1", "general", {"sky"}),
                                          post("2", "questionable", {"sky"}),
                                          post("3", "sensitive", {"sky", "gore"}),
                                          post("4", "sensitive", {"tree"})};
        QCOMPARE(ids(requestedPosts(s, posts)), (QStringList{"1", "4"}));
        QCOMPARE(ids(requestedPosts(BooruSearch{}, posts)), (QStringList{"1", "2", "3", "4"}));
    }
};

QTEST_GUILESS_MAIN(TstBooruSearch)
#include "tst_boorusearch.moc"
