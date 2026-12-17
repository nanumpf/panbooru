#include "core/booruprofile.h"
#include "core/booruquery.h"

#include <QtTest>

using namespace panbooru::core;

namespace
{
BooruProfile site(const QString &host)
{
    for (const BooruProfile &p : knownBoorus()) {
        if (p.id == host)
            return p;
    }
    return {};
}
using Opt = std::optional<QString>;
} // namespace

class TstBooruQuery : public QObject
{
    Q_OBJECT
private slots:
    void gelbooruUnchanged()
    {
        const BooruProfile gel = gelbooruProfile();
        QCOMPARE(translateQuery("{a ~ b} c", gel), Opt("{a ~ b} c"));
        QCOMPARE(translateQuery("a rating:safe {{ broken", gel), Opt("a rating:safe {{ broken"));
    }
    void orGroups()
    {
        const BooruProfile parens = site("safebooru.org");
        const BooruProfile none = site("tbib.org");
        QCOMPARE(translateQuery("{a ~ b} -c", parens), Opt("( a ~ b ) -c"));
        QCOMPARE(translateQuery("c {a ~ -b ~ d}", parens), Opt("c ( a ~ -b ~ d )"));
        QCOMPARE(translateQuery("~a ~b c", parens), Opt("( a ~ b ) c"));
        QCOMPARE(translateQuery("c ~a d ~b", parens), Opt("c ( a ~ b ) d"));
        QCOMPARE(translateQuery("{a ~ b} {c ~ d}", parens), Opt("( a ~ b ) ( c ~ d )"));
        QCOMPARE(translateQuery("{a ~ b}", none), std::nullopt);
        QCOMPARE(translateQuery("~a ~b", none), std::nullopt);
        QCOMPARE(translateQuery("a b", none), Opt("a b"));
        QCOMPARE(translateQuery("", parens), Opt(""));
        QCOMPARE(translateQuery("  a   b ", parens), Opt("a b"));
        // A group of one term is that term, not an OR.
        QCOMPARE(translateQuery("{a}", none), Opt("a"));
        QCOMPARE(translateQuery("~a b", none), Opt("a b"));
    }
    void bracesStyleProfile()
    {
        BooruProfile braces = site("safebooru.org");
        braces.orStyle = OrStyle::Braces;
        QCOMPARE(translateQuery("{a ~ b} ~c ~d", braces), Opt("{a ~ b} {c ~ d}"));
    }
    void brokenSyntax()
    {
        const BooruProfile parens = site("safebooru.org");
        for (const char *bad : {"{a ~ b", "a ~ b}", "{a ~ {b ~ c}}", "{a b}", "{a ~ }", "a ~ b", "~"})
            QCOMPARE(translateQuery(bad, parens), std::nullopt);
    }
    void plainTermsKept()
    {
        const BooruProfile parens = site("safebooru.org");
        QCOMPARE(translateQuery("name_(series) id:<5 sort:score a*", parens),
                 Opt("name_(series) id:<5 sort:score a*"));
        QCOMPARE(translateQuery("re:zero -(tag) sort:random:42", parens),
                 Opt("re:zero -(tag) sort:random:42"));
    }
    void ratings()
    {
        const BooruProfile parens = site("safebooru.org");
        QCOMPARE(translateQuery("a rating:sensitive", parens),
                 Opt("a -rating:general -rating:questionable -rating:explicit"));
        QCOMPARE(translateQuery("a rating:safe", parens),
                 Opt("a -rating:general -rating:questionable -rating:explicit"));
        QCOMPARE(translateQuery("a -rating:sensitive", parens),
                 Opt("a -rating:sensitive -rating:safe"));
        QCOMPARE(translateQuery("a -rating:safe", parens), Opt("a -rating:sensitive -rating:safe"));
        QCOMPARE(translateQuery("a rating:general", parens), Opt("a rating:general"));
        QCOMPARE(translateQuery("a -rating:general", parens), Opt("a -rating:general"));
        QCOMPARE(translateQuery("a Rating:Q -rating:e", parens),
                 Opt("a rating:questionable -rating:explicit"));
        QCOMPARE(translateQuery("a rating:odd", parens), Opt("a rating:odd"));
    }
    void ratingsWithoutGeneral()
    {
        // No general term where the booru has no such rating.
        const BooruProfile rule34 = site("rule34.xxx");
        QVERIFY(!rule34.hasGeneral);
        QCOMPARE(translateQuery("a rating:sensitive", rule34),
                 Opt("a -rating:questionable -rating:explicit"));
        QCOMPARE(translateQuery("a -rating:sensitive", rule34),
                 Opt("a -rating:sensitive -rating:safe"));
        QCOMPARE(translateQuery("a rating:general", rule34), Opt("a rating:general"));
    }
    void ratingsInGroups()
    {
        const BooruProfile parens = site("safebooru.org");
        QCOMPARE(translateQuery("{a ~ rating:g}", parens), Opt("( a ~ rating:general )"));
        QCOMPARE(translateQuery("{a ~ rating:safe}", parens), std::nullopt);
        QCOMPARE(translateQuery("{a ~ -rating:safe}", parens), std::nullopt);
    }
    void normalize()
    {
        QCOMPARE(normalizeRating("s"), QString("sensitive"));
        QCOMPARE(normalizeRating("Safe"), QString("sensitive"));
        QCOMPARE(normalizeRating("sensitive"), QString("sensitive"));
        QCOMPARE(normalizeRating("g"), QString("general"));
        QCOMPARE(normalizeRating("q"), QString("questionable"));
        QCOMPARE(normalizeRating("E"), QString("explicit"));
        QCOMPARE(normalizeRating("odd"), QString("odd"));
    }
};

QTEST_APPLESS_MAIN(TstBooruQuery)
#include "tst_booruquery.moc"
