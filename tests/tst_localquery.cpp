#include <QtTest>

#include "backend/library/query.h"

using namespace panbooru::backend::library;

// Native OR groups in the local search (`{a ~ b}`, `~a ~b`). The legacy matcher had none, so these
// are native tests rather than vectors (see tst_libraryvectors, `usesOrSyntax`).
class TstLocalQuery : public QObject
{
    Q_OBJECT

    static QList<MatchCandidate> posts()
    {
        return {
            {{"solo", "1girl", "blue_hair"}, "general"},    // 0
            {{"solo", "1boy"}, "general"},                  // 1
            {{"2girls", "blue_hair"}, "explicit"},          // 2
            {{"1girl", "red_hair", "smile"}, "sensitive"}, // 3
            {{"landscape"}, "general"},                     // 4
        };
    }

    static QList<int> match(const QString &query, const QStringList &ratings = {})
    {
        return matchSavedPosts(posts(), query, ratings).indexes;
    }

private slots:
    void groupMatchesAnyTerm()
    {
        QCOMPARE(match("{1boy ~ 2girls}"), (QList<int>{1, 2}));
        QCOMPARE(match("{1boy ~ 2girls ~ landscape}"), (QList<int>{1, 2, 4}));
        QCOMPARE(match("{ 1boy ~ 2girls }"), (QList<int>{1, 2}));
        QCOMPARE(match("{1boy ~2girls}"), (QList<int>{1, 2}));
        QCOMPARE(match("{solo}"), (QList<int>{0, 1}));
    }

    void groupsCombineWithAnd()
    {
        QCOMPARE(match("blue_hair {solo ~ 2girls}"), (QList<int>{0, 2}));
        QCOMPARE(match("{1girl ~ 1boy} {blue_hair ~ smile}"), (QList<int>{0, 3}));
        QCOMPARE(match("{1girl ~ 1boy} -solo"), (QList<int>{3}));
    }

    void negatedTermsInGroups()
    {
        // Has blue hair, or is not solo.
        QCOMPARE(match("{blue_hair ~ -solo}"), (QList<int>{0, 2, 3, 4}));
    }

    void looseTildeTermsFormOneGroup()
    {
        QCOMPARE(match("~1boy ~2girls"), (QList<int>{1, 2}));
        QCOMPARE(match("solo ~1boy ~blue_hair"), (QList<int>{0, 1}));
        QCOMPARE(match("~landscape"), (QList<int>{4}));
    }

    void ratingsStillApply()
    {
        QCOMPARE(match("{1boy ~ 2girls}", {"general"}), (QList<int>{1}));
    }

    void tagsAreExact()
    {
        QCOMPARE(match("{Solo ~ 1BOY}"), QList<int>{});
    }

    void malformedGroupsExplain()
    {
        const QStringList bad = {"{solo", "solo}", "{}", "{ }", "{solo ~}", "{~ solo}", "{solo ~ ~ 1boy}",
                                 "{solo 1boy}", "{{solo}}", "{a ~ {b}}", "solo{", "x{y}", "-{solo ~ 1boy}",
                                 "~", "~-", "{-}", "solo ~ 1boy"};
        for (const QString &query : bad) {
            const MatchOutcome out = matchSavedPosts(posts(), query, {});
            QVERIFY2(out.indexes.isEmpty(), qPrintable(query));
            QVERIFY2(out.explanation == malformedGroupExplanation(), qPrintable(query));
        }
    }

    void unsupportedOperatorsWinOverGroups()
    {
        for (const QString &query : {QStringLiteral("{solo ~ or}"), QStringLiteral("{solo ~ user:bob}"),
                                     QStringLiteral("date:2024"), QStringLiteral("sort:score"),
                                     QStringLiteral("~pool:3"), QStringLiteral("(solo ~ 1boy)"),
                                     QStringLiteral("solo or 1boy")}) {
            const MatchOutcome out = matchSavedPosts(posts(), query, {});
            QVERIFY2(out.indexes.isEmpty(), qPrintable(query));
            QVERIFY2(out.explanation == unsupportedExplanation(), qPrintable(query));
        }
    }

    void wildcards()
    {
        QCOMPARE(match("*_hair"), (QList<int>{0, 2, 3}));
        QCOMPARE(match("blue_*"), (QList<int>{0, 2}));
        QCOMPARE(match("*girl*"), (QList<int>{0, 2, 3}));
        QCOMPARE(match("-*hair"), (QList<int>{1, 4}));
        QCOMPARE(match("{1b* ~ land*}"), (QList<int>{1, 4}));
        QCOMPARE(match("b*e_h*r"), (QList<int>{0, 2}));
        QCOMPARE(match("Blue_*"), QList<int>{}); // case-sensitive, like exact tags
    }

    static QList<MatchCandidate> numbered()
    {
        // score, width, height, id, md5
        return {
            {{"a"}, "general", 10.0, 800.0, 600.0, 100.0, "0123456789abcdef0123456789abcdef"},
            {{"a"}, "explicit", 50.0, 1920.0, 1080.0, 200.0, "fedcba9876543210fedcba9876543210"},
            {{"a"}, "Sensitive", std::nullopt, 1000.0, 1000.0, 300.0, QString()},
        };
    }

    static QList<int> matchNumbered(const QString &query)
    {
        const MatchOutcome out = matchSavedPosts(numbered(), query, {});
        if (!out.explanation.isEmpty())
            qWarning() << query << out.explanation;
        return out.indexes;
    }

    void numericMetaTags()
    {
        QCOMPARE(matchNumbered("score:>=10"), (QList<int>{0, 1}));
        QCOMPARE(matchNumbered("score:>10"), QList<int>{1});
        QCOMPARE(matchNumbered("score:10"), QList<int>{0});
        QCOMPARE(matchNumbered("-score:>20"), (QList<int>{0, 2})); // unknown score never compares
        QCOMPARE(matchNumbered("width:>=1000 height:<=1000"), QList<int>{2});
        QCOMPARE(matchNumbered("id:<200"), QList<int>{0});
        QCOMPARE(matchNumbered("ID:=300"), QList<int>{2});
        QCOMPARE(matchNumbered("{score:>40 ~ id:300}"), (QList<int>{1, 2}));
    }

    void ratingAndMd5()
    {
        QCOMPARE(matchNumbered("rating:explicit"), QList<int>{1});
        QCOMPARE(matchNumbered("rating:s"), QList<int>{2});
        QCOMPARE(matchNumbered("-rating:g"), (QList<int>{1, 2}));
        QCOMPARE(matchNumbered("rating:safe"), QList<int>{0});
        QCOMPARE(matchNumbered("md5:0123456789ABCDEF0123456789ABCDEF"), QList<int>{0});
        QCOMPARE(matchNumbered("md5:fed*"), QList<int>{1});
        QCOMPARE(matchNumbered("-md5:fed*"), (QList<int>{0, 2}));
    }

    void unreadableValuesExplain()
    {
        for (const QString &query : {QStringLiteral("score:abc"), QStringLiteral("width:>"),
                                     QStringLiteral("rating:x"), QStringLiteral("md5:xyz"),
                                     QStringLiteral("{a ~ id:}")}) {
            const MatchOutcome out = matchSavedPosts(numbered(), query, {});
            QVERIFY2(out.indexes.isEmpty(), qPrintable(query));
            QVERIFY2(out.explanation.startsWith("Local search could not read"), qPrintable(query));
        }
    }

    void md5FromFileName()
    {
        QCOMPARE(md5FromFileUrl("https://img4.gelbooru.com/images/ab/cd/ABCDEF0123456789abcdef0123456789.jpg"),
                 QStringLiteral("abcdef0123456789abcdef0123456789"));
        QCOMPARE(md5FromFileUrl("https://example.com/images/preview.jpg"), QString());
    }

    void parsedShape()
    {
        const LocalQuery q = parseLocalQuery("a {b ~ -c} ~d ~e -f");
        QVERIFY(q.explanation.isEmpty());
        QCOMPARE(q.groups.size(), 4);
        QCOMPARE(q.groups.at(0).size(), 1);
        QCOMPARE(q.groups.at(1).size(), 2);
        QCOMPARE(q.groups.at(1).at(1).name, QStringLiteral("c"));
        QVERIFY(q.groups.at(1).at(1).negated);
        QVERIFY(q.groups.at(2).at(0).negated); // -f
        QCOMPARE(q.groups.at(3).size(), 2);    // ~d ~e, added last
    }

    // G161: parentheses are part of many tag names (saber_(fate)), which the suggestions and the
    // viewer's tags offer as they are; only as grouping are they unsupported.
    void tagNamesWithParentheses()
    {
        const QList<MatchCandidate> saved = {{{"saber_(fate)", "solo"}, "general"},
                                             {{"saber_(fate)", "2girls"}, "general"},
                                             {{"solo"}, "general"}};
        const QList<std::pair<QString, QList<int>>> cases = {
            {"saber_(fate)", {0, 1}},
            {"-saber_(fate)", {2}},
            {"saber_(fate) solo", {0}},
            {"{saber_(fate) ~ solo}", {0, 1, 2}}};
        for (const auto &[query, expected] : cases) {
            const MatchOutcome out = matchSavedPosts(saved, query, {});
            QVERIFY2(out.explanation.isEmpty(), qPrintable(query + ": " + out.explanation));
            QCOMPARE(out.indexes, expected);
        }
        QCOMPARE(matchSavedPosts(saved, "(solo ~ 2girls)", {}).explanation, unsupportedExplanation());
    }
};

QTEST_MAIN(TstLocalQuery)
#include "tst_localquery.moc"
