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
        for (const QString &query : {QStringLiteral("{solo ~ or}"), QStringLiteral("{solo ~ score:5}"),
                                     QStringLiteral("~id:3"), QStringLiteral("(solo ~ 1boy)"),
                                     QStringLiteral("solo or 1boy")}) {
            const MatchOutcome out = matchSavedPosts(posts(), query, {});
            QVERIFY2(out.indexes.isEmpty(), qPrintable(query));
            QVERIFY2(out.explanation == unsupportedExplanation(), qPrintable(query));
        }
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
};

QTEST_MAIN(TstLocalQuery)
#include "tst_localquery.moc"
