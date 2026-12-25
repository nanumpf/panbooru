#include "core/tagmatch.h"

#include <QtTest>

using namespace panbooru::core;

namespace
{
using How = TagMatch::How;
TagMatch same(const QString &n) { return {How::Same, n}; }
TagMatch missing() { return {}; }
} // namespace

class TstTagMatch : public QObject
{
    Q_OBJECT
private slots:
    void fold_data()
    {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("out");
        QTest::newRow("case") << "Re_Zero" << "rezero";
        QTest::newRow("separators") << "re-zero" << "rezero";
        QTest::newRow("spaces") << "re zero" << "rezero";
        QTest::newRow("colon kept") << "re:zero" << "re:zero";
    }
    void fold()
    {
        QFETCH(QString, in);
        QFETCH(QString, out);
        QCOMPARE(foldTagName(in), out);
    }
    void qualifier_data()
    {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("out");
        QTest::newRow("qualified") << "saber_(fate)" << "saber";
        QTest::newRow("plain") << "saber" << "saber";
        QTest::newRow("inner kept") << "a_(b)_c" << "a_(b)_c";
        QTest::newRow("only qualifier") << "_(x)" << "_(x)";
    }
    void qualifier()
    {
        QFETCH(QString, in);
        QFETCH(QString, out);
        QCOMPARE(withoutQualifier(in), out);
    }
    void pickSameFirst()
    {
        QCOMPARE(pickTagMatch("re-zero", "copyright", true, {{"rezero", "copyright", 5}}),
                 same("re-zero"));
    }
    void pickFolded()
    {
        QCOMPARE(pickTagMatch("re-zero", "copyright", false, {{"re_zero", "copyright", 5}}),
                 (TagMatch{How::Folded, "re_zero"}));
    }
    void pickFoldedMostPosts()
    {
        const QList<TagCandidate> c = {{"re_zero", "", 5}, {"rezero", "", 90}, {"re-zero", "", 7}};
        QCOMPARE(pickTagMatch("Re Zero", "", false, c), (TagMatch{How::Folded, "rezero"}));
    }
    void colonIsNotFolded()
    {
        QCOMPARE(pickTagMatch("re:zero", "copyright", false, {{"re_zero", "copyright", 5}}),
                 missing());
    }
    void pickQualifier()
    {
        const QList<TagCandidate> one = {{"saber_(fate)", "character", 9},
                                         {"saber_(weapon)", "general", 4}};
        QCOMPARE(pickTagMatch("saber", "character", false, one),
                 (TagMatch{How::Qualifier, "saber_(fate)"}));
        const QList<TagCandidate> two = {{"saber_(fate)", "character", 9},
                                         {"saber_(weapon)", "character", 4}};
        QCOMPARE(pickTagMatch("saber", "character", false, two), missing());
        QCOMPARE(pickTagMatch("saber", "general", false, one),
                 (TagMatch{How::Qualifier, "saber_(weapon)"}));
        QCOMPARE(pickTagMatch("saber", "character", false, {{"saber_(weapon)", "general", 4}}),
                 missing());
    }
    void qualifierIsAddedOrRemovedNeverSwapped()
    {
        const QList<TagCandidate> weapon = {{"saber_(weapon)", "character", 4}};
        QCOMPARE(pickTagMatch("saber_(fate)", "character", false, weapon), missing());
        const QList<TagCandidate> bare = {{"saber", "character", 4}};
        QCOMPARE(pickTagMatch("saber_(fate)", "character", false, bare),
                 (TagMatch{How::Qualifier, "saber"}));
        const QList<TagCandidate> both = {{"saber_(weapon)", "character", 4},
                                          {"saber", "character", 9}};
        QCOMPARE(pickTagMatch("saber_(fate)", "character", false, both),
                 (TagMatch{How::Qualifier, "saber"}));
        QCOMPARE(pickTagMatch("saber", "character", false, {{"saber_(fate)", "character", 1}}),
                 (TagMatch{How::Qualifier, "saber_(fate)"}));
        QCOMPARE(pickTagMatch("saber_(fate)", "general", false, bare), missing());
    }
    void qualifierIgnoresCase()
    {
        QCOMPARE(pickTagMatch("Saber", "character", false, {{"saber_(fate)", "character", 1}}),
                 (TagMatch{How::Qualifier, "saber_(fate)"}));
        QCOMPARE(pickTagMatch("Saber_(Fate)", "character", false, {{"saber", "character", 1}}),
                 (TagMatch{How::Qualifier, "saber"}));
        QCOMPARE(pickTagMatch("Saber_(Fate)", "character", false,
                              {{"saber_(weapon)", "character", 1}}),
                 missing());
    }
    void qualifierNeedsKnownCategory()
    {
        const QList<TagCandidate> one = {{"saber_(fate)", "", 9}};
        QCOMPARE(pickTagMatch("saber", "", false, one), missing());
        QCOMPARE(pickTagMatch("saber", "unknown", false, {{"saber_(fate)", "unknown", 9}}),
                 missing());
    }
    void nothing()
    {
        QCOMPARE(pickTagMatch("x", "general", false, {}), missing());
    }
    void matchable_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QStringList>("tags");
        QTest::newRow("plain") << "a -b c" << QStringList{"a", "b", "c"};
        QTest::newRow("repeat") << "a -a {a ~ b}" << QStringList{"a", "b"};
        QTest::newRow("groups") << "{a ~ -b} ~c ~d" << QStringList{"a", "b", "c", "d"};
        QTest::newRow("meta") << "rating:general sort:score id:<5 -score:>3 a"
                              << QStringList{"a"};
        QTest::newRow("wildcard") << "blue_* -*_hair a" << QStringList{"a"};
        QTest::newRow("colon tag") << "re:zero" << QStringList{"re:zero"};
        QTest::newRow("broken") << "{a ~ " << QStringList{};
        QTest::newRow("empty") << "" << QStringList{};
    }
    void matchable()
    {
        QFETCH(QString, query);
        QFETCH(QStringList, tags);
        QCOMPARE(matchableTags(query), tags);
    }
    void applyKeepsUnmatched()
    {
        const MatchedQuery r = applyTagMatches("a -b {c ~ d} rating:general", {});
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("a -b {c ~ d} rating:general"));
        QVERIFY(r.used.isEmpty());
    }
    void applyReplaces()
    {
        const QHash<QString, TagMatch> m = {{"re-zero", {How::Folded, "re_zero"}},
                                            {"b", {How::Learned, "bb"}}};
        const MatchedQuery r = applyTagMatches("re-zero -b {b ~ c}", m);
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("re_zero -bb {bb ~ c}"));
        QCOMPARE(r.used.value("re-zero"), QString("re_zero"));
        QCOMPARE(r.used.value("b"), QString("bb"));
    }
    void applyMissingRequired()
    {
        const MatchedQuery r = applyTagMatches("a missing_tag", {{"missing_tag", missing()}});
        QCOMPARE(r.kind, MatchedQuery::Kind::MissingRequired);
        QCOMPARE(r.missing, QStringList{"missing_tag"});
    }
    void applyExcludedLeftOut()
    {
        const MatchedQuery r = applyTagMatches("a -missing_tag b", {{"missing_tag", missing()}});
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("a b"));
        QVERIFY(r.used.contains("missing_tag"));
        QCOMPARE(r.used.value("missing_tag"), QString());
    }
    void applyGroups()
    {
        const QHash<QString, TagMatch> m = {{"missing", missing()},
                                            {"missing1", missing()},
                                            {"missing2", missing()}};
        MatchedQuery r = applyTagMatches("{a ~ missing} c", m);
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("a c"));
        r = applyTagMatches("{missing1 ~ missing2}", m);
        QCOMPARE(r.kind, MatchedQuery::Kind::MissingRequired);
        QCOMPARE(r.missing, (QStringList{"missing1", "missing2"}));
        r = applyTagMatches("~a ~missing ~b", m);
        QCOMPARE(r.query, QString("{a ~ b}"));
        r = applyTagMatches("{a ~ -missing}", m);
        QCOMPARE(r.query, QString("a"));
        r = applyTagMatches("x {-missing1 ~ missing2}", m);
        QCOMPARE(r.kind, MatchedQuery::Kind::MissingRequired);
        QCOMPARE(r.missing, (QStringList{"missing1", "missing2"}));
    }
    void applyLooseOrWrittenAsBraces()
    {
        // Deliberate: loose `~a ~b` terms form one OR group and come back as `{a ~ b}`, which
        // `translateQuery` reads the same way.
        const MatchedQuery r = applyTagMatches("c ~a ~b", {{"a", {How::Folded, "aa"}}});
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("c {aa ~ b}"));
    }
    void applyMetaAndWildcardUntouched()
    {
        const QHash<QString, TagMatch> m = {{"rating:general", missing()}, {"blue_*", missing()}};
        const MatchedQuery r = applyTagMatches("rating:general sort:score blue_* a", m);
        QCOMPARE(r.kind, MatchedQuery::Kind::Ok);
        QCOMPARE(r.query, QString("rating:general sort:score blue_* a"));
    }
    void everyPostHasOneOf()
    {
        const QSet<QString> names{"a", "b"};
        for (const char *query : {"a", "c A", "{a ~ b} c", "~a ~b", "-c b"})
            QVERIFY2(everyPostHas(query, names), query);
        for (const char *query : {"", "c", "-a", "{a ~ c}", "{a ~ -b}", "a*", "{a ~ b", "rating:a"})
            QVERIFY2(!everyPostHas(query, names), query);
    }
    void excludedOnEveryPost()
    {
        QCOMPARE(excludedTags("a -B {c ~ -d ~ e} ~-f ~g {-h} -rating:general"),
                 (QSet<QString>{"b", "h", "rating:general"}));
        QVERIFY(excludedTags("-a {b ~ c").isEmpty());
    }
    void applyBroken()
    {
        QCOMPARE(applyTagMatches("{a ~ ", {}).kind, MatchedQuery::Kind::Broken);
        QCOMPARE(applyTagMatches("a }", {}).kind, MatchedQuery::Kind::Broken);
    }
};

QTEST_APPLESS_MAIN(TstTagMatch)
#include "tst_tagmatch.moc"
