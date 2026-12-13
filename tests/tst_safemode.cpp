// Safe mode core: the rating predicate, the safe rating selection, rating-term stripping, and the
// remote rating registry (docs/SAFE-MODE-PLAN.md sections 2, 3, 5, 8).

#include "backend/ratingregistry.h"
#include "core/safemode.h"

#include <QtTest>

using namespace panbooru;

class TstSafeMode : public QObject
{
    Q_OBJECT
private slots:
    void isSafeRating_data()
    {
        QTest::addColumn<QString>("rating");
        QTest::addColumn<bool>("safe");
        QTest::newRow("general") << "general" << true;
        QTest::newRow("General") << "General" << true;
        QTest::newRow("GENERAL") << "GENERAL" << true;
        QTest::newRow("padded") << " general " << true;
        QTest::newRow("empty") << "" << false;
        QTest::newRow("blank") << "   " << false;
        QTest::newRow("null") << QString() << false;
        QTest::newRow("sensitive") << "sensitive" << false;
        QTest::newRow("questionable") << "questionable" << false;
        QTest::newRow("explicit") << "explicit" << false;
        QTest::newRow("g") << "g" << false;
        QTest::newRow("safe") << "safe" << false;
        QTest::newRow("generals") << "generals" << false;
        QTest::newRow("rating:general") << "rating:general" << false;
    }
    void isSafeRating()
    {
        QFETCH(QString, rating);
        QFETCH(bool, safe);
        QCOMPARE(core::isSafeRating(rating), safe);
    }

    void safeRatings_data()
    {
        QTest::addColumn<QStringList>("requested");
        QTest::addColumn<QStringList>("expected");
        const QStringList general{"general"};
        QTest::newRow("no restriction") << QStringList() << general;
        QTest::newRow("general only") << QStringList{"general"} << general;
        QTest::newRow("mixed case") << QStringList{"General"} << general;
        QTest::newRow("general among others")
            << QStringList{"sensitive", "general", "explicit"} << general;
        QTest::newRow("every rating")
            << QStringList{"general", "sensitive", "questionable", "explicit"} << general;
        QTest::newRow("no general") << QStringList{"questionable", "explicit"} << QStringList();
        QTest::newRow("sensitive") << QStringList{"sensitive"} << QStringList();
        QTest::newRow("abbreviation") << QStringList{"g"} << QStringList();
    }
    void safeRatings()
    {
        QFETCH(QStringList, requested);
        QFETCH(QStringList, expected);
        QCOMPARE(core::safeRatings(requested), expected);
    }

    void stripRatingTerms_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("expected");
        QTest::newRow("empty") << "" << "";
        QTest::newRow("no rating") << "1girl solo" << "1girl solo";
        QTest::newRow("only rating") << "rating:explicit" << "";
        QTest::newRow("plain") << "1girl rating:explicit solo" << "1girl solo";
        QTest::newRow("negated") << "1girl -rating:general" << "1girl";
        QTest::newRow("tilde") << "a ~rating:explicit b" << "a b";
        QTest::newRow("mixed case") << "RATING:Explicit cat Rating:q" << "cat";
        QTest::newRow("negated mixed case") << "-Rating:General dog" << "dog";
        QTest::newRow("whitespace") << "  cat \t  rating:e \n  dog  " << "cat dog";
        QTest::newRow("or group keeps one") << "{a ~ rating:explicit}" << "a";
        QTest::newRow("or group rating first") << "{rating:explicit ~ a}" << "a";
        QTest::newRow("or group all ratings") << "{rating:e ~ rating:q}" << "";
        QTest::newRow("or group keeps two") << "{a ~ b ~ rating:s}" << "{a ~ b}";
        QTest::newRow("or group middle") << "{a ~ rating:s ~ b}" << "{a ~ b}";
        QTest::newRow("or group with context")
            << "cat {rating:e ~ rating:q} dog" << "cat dog";
        QTest::newRow("or group untouched") << "{a ~ b} c" << "{a ~ b} c";
        QTest::newRow("or group spaced braces") << "{ a ~ rating:e ~ b }" << "{a ~ b}";
        QTest::newRow("dangling tilde") << "~ a" << "a";
        QTest::newRow("parentheses untouched")
            << "link_(zelda) rating:explicit saber_(fate)" << "link_(zelda) saber_(fate)";
        QTest::newRow("tag containing rating text") << "high_rating rating_board" << "high_rating rating_board";
        QTest::newRow("other metatags") << "score:>10 rating:e sort:score" << "score:>10 sort:score";
    }
    void stripRatingTerms()
    {
        QFETCH(QString, query);
        QFETCH(QString, expected);
        QCOMPARE(core::stripRatingTerms(query), expected);
    }

    void registryUnknownIsUnsafe()
    {
        backend::RatingRegistry r;
        QVERIFY(!r.isSafePost("1"));
        QVERIFY(!r.isSafeRef("r:abc"));
        QVERIFY(!r.isSafePost(QString()));
        r.rememberPost("1", "general");
        r.rememberRef("r:abc", "General");
        r.rememberPost("2", "explicit");
        r.rememberPost("3", "");
        QVERIFY(r.isSafePost("1"));
        QVERIFY(r.isSafeRef("r:abc"));
        QVERIFY(!r.isSafePost("2"));
        QVERIFY(!r.isSafePost("3"));
        // Post ids and refs are separate namespaces.
        QVERIFY(!r.isSafeRef("1"));
        QVERIFY(!r.isSafePost("r:abc"));
        // An empty key is never remembered.
        r.rememberPost(QString(), "general");
        QVERIFY(!r.isSafePost(QString()));
    }

    void registryNewestAnswerWins()
    {
        backend::RatingRegistry r;
        r.rememberPost("7", "general");
        QVERIFY(r.isSafePost("7"));
        r.rememberPost("7", "questionable");
        QVERIFY(!r.isSafePost("7"));
        r.rememberPost("7", "general");
        QVERIFY(r.isSafePost("7"));
        r.rememberRef("r:x", "general");
        r.rememberRef("r:x", "sensitive");
        QVERIFY(!r.isSafeRef("r:x"));
    }

    void registryEvictsOldest()
    {
        backend::RatingRegistry r;
        const int cap = backend::RatingRegistry::kCapacity;
        for (int i = 0; i < cap; ++i)
            r.rememberPost(QString::number(i), "general");
        QVERIFY(r.isSafePost("0"));
        QVERIFY(r.isSafePost(QString::number(cap - 1)));
        // Updating an existing entry neither grows the registry nor refreshes its age.
        r.rememberPost("0", "general");
        r.rememberPost(QString::number(cap), "general");
        QVERIFY(!r.isSafePost("0")); // oldest forgotten: unknown again, so unsafe
        QVERIFY(r.isSafePost("1"));
        QVERIFY(r.isSafePost(QString::number(cap)));
        r.rememberRef("r:new", "general");
        QVERIFY(!r.isSafePost("1"));
        QVERIFY(r.isSafePost("2"));
        QVERIFY(r.isSafeRef("r:new"));
    }

    // ---- tag suggestions (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md)

    void isLiteralSearchTag_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("literal");
        QTest::newRow("hat") << "hat" << true;
        QTest::newRow("kumi_(vtuber)") << "kumi_(vtuber)" << true;
        QTest::newRow("re:zero") << "re:zero" << true;
        QTest::newRow("-_-") << "-_-" << false;
        QTest::newRow("~") << "~" << false;
        QTest::newRow("*_(cosplay)") << "*_(cosplay)" << false;
        QTest::newRow("{") << "{" << false;
        QTest::newRow("}") << "}" << false;
        QTest::newRow("space") << "a b" << false;
        QTest::newRow("empty") << "" << false;
    }
    void isLiteralSearchTag()
    {
        QFETCH(QString, name);
        QFETCH(bool, literal);
        QCOMPARE(core::isLiteralSearchTag(name), literal);
    }

    void isTagShownInSafeMode_data()
    {
        QTest::addColumn<qint64>("general");
        QTest::addColumn<qint64>("total");
        QTest::addColumn<bool>("shown");
        QTest::newRow("zero") << qint64(0) << qint64(100) << false;
        QTest::newRow("fivePercent") << qint64(5) << qint64(100) << false;
        QTest::newRow("tenPercent") << qint64(10) << qint64(100) << true;
        QTest::newRow("half") << qint64(50) << qint64(100) << true;
        QTest::newRow("generalAboveTotal") << qint64(120) << qint64(100) << true;
        QTest::newRow("zeroTotal") << qint64(3) << qint64(0) << true;
    }
    void isTagShownInSafeMode()
    {
        QFETCH(qint64, general);
        QFETCH(qint64, total);
        QFETCH(bool, shown);
        QCOMPARE(core::isTagShownInSafeMode(general, total), shown);
    }

    void isTagCheckFresh_data()
    {
        QTest::addColumn<qint64>("stored");
        QTest::addColumn<qint64>("current");
        QTest::addColumn<qint64>("ageMs");
        QTest::addColumn<bool>("fresh");
        const qint64 max = core::kTagCheckMaxAgeMs;
        QTest::newRow("same") << qint64(1000) << qint64(1000) << qint64(0) << true;
        QTest::newRow("plus20") << qint64(1000) << qint64(1200) << qint64(0) << true;
        QTest::newRow("plus21") << qint64(1000) << qint64(1210) << qint64(0) << false;
        QTest::newRow("minus21") << qint64(1000) << qint64(790) << qint64(0) << false;
        QTest::newRow("storedZero") << qint64(0) << qint64(5) << qint64(0) << false;
        QTest::newRow("bothZero") << qint64(0) << qint64(0) << qint64(0) << true;
        QTest::newRow("old") << qint64(1000) << qint64(1000) << max + 1 << false;
        QTest::newRow("edgeAge") << qint64(1000) << qint64(1000) << max << true;
    }
    void isTagCheckFresh()
    {
        QFETCH(qint64, stored);
        QFETCH(qint64, current);
        QFETCH(qint64, ageMs);
        QFETCH(bool, fresh);
        const qint64 now = qint64(2000000000000);
        QCOMPARE(core::isTagCheckFresh(stored, current, now - ageMs, now), fresh);
    }
};

QTEST_GUILESS_MAIN(TstSafeMode)
#include "tst_safemode.moc"
