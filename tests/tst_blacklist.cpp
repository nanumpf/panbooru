// Tag blacklist core (docs/features/tag-blacklist.md): parsing, the effective
// list, the terms sent upstream and local matching.

#include "core/blacklist.h"

#include <QtTest>

using namespace panbooru::core;
using Kind = BlacklistTerm::Kind;

class TstBlacklist : public QObject
{
    Q_OBJECT
private slots:
    void parseTerms()
    {
        const ParsedBlacklist p = parseList(QStringLiteral("# taste\n"
                                                           "Gore  blood\n"
                                                           "\n"
                                                           "  long_hair\trating:e \r\n"
                                                           "-comic blo*d rating:nope\n"
                                                           "gore #note"));
        QCOMPARE(p.terms.size(), 9);
        const auto check = [&](int i, Kind kind, const QString &term, const QString &message,
                               int line) {
            QCOMPARE(p.terms[i].kind, kind);
            QCOMPARE(p.terms[i].term, term);
            QCOMPARE(p.terms[i].message, message);
            QCOMPARE(p.terms[i].line, line);
        };
        check(0, Kind::Tag, "gore", {}, 1);
        check(1, Kind::Tag, "blood", {}, 1);
        check(2, Kind::Tag, "long_hair", {}, 3);
        check(3, Kind::Rating, "explicit", {}, 3);
        check(4, Kind::Error, {}, "Ignored: no exceptions", 4);
        check(5, Kind::Error, {}, "Ignored: no wildcards", 4);
        check(6, Kind::Error, {}, "Ignored: unknown rating", 4);
        check(7, Kind::Tag, "gore", {}, 5);
        check(8, Kind::Tag, "#note", {}, 5);
        QCOMPARE(p.list.tags, (QStringList{"gore", "blood", "long_hair", "#note"}));
        QCOMPARE(p.list.ratings, QStringList{"explicit"});
        QCOMPARE(p.list.size(), 5);
    }

    void termPositions()
    {
        const ParsedBlacklist p = parseList(QStringLiteral("a\n  bb\tccc"));
        QCOMPARE(p.terms.size(), 3);
        QCOMPARE((QList<int>{p.terms[0].line, p.terms[0].start, p.terms[0].length}),
                 (QList<int>{0, 0, 1}));
        QCOMPARE((QList<int>{p.terms[1].line, p.terms[1].start, p.terms[1].length}),
                 (QList<int>{1, 4, 2}));
        QCOMPARE((QList<int>{p.terms[2].line, p.terms[2].start, p.terms[2].length}),
                 (QList<int>{1, 7, 3}));

        const ParsedBlacklist crlf = parseList(QStringLiteral("x\r\ny"));
        QCOMPARE(crlf.terms.size(), 2);
        QCOMPARE((QList<int>{crlf.terms[1].line, crlf.terms[1].start, crlf.terms[1].length}),
                 (QList<int>{1, 3, 1}));
    }

    void parseOldFormatUnchanged()
    {
        const ParsedBlacklist p =
            parseList(QStringLiteral("# c\ngore\n\nrating:explicit\r\nlong_hair"));
        QCOMPARE(p.list.tags, (QStringList{"gore", "long_hair"}));
        QCOMPARE(p.list.ratings, QStringList{"explicit"});
    }

    void parseEmpty()
    {
        const ParsedBlacklist p = parseList(QString());
        QVERIFY(p.list.isEmpty());
        QVERIFY(p.terms.isEmpty());
    }

    void ratings()
    {
        QCOMPARE(normalizeRating(u"g"), QString("general"));
        QCOMPARE(normalizeRating(u"S"), QString("sensitive"));
        QCOMPARE(normalizeRating(u" questionable "), QString("questionable"));
        QCOMPARE(normalizeRating(u"Explicit"), QString("explicit"));
        QCOMPARE(normalizeRating(u"safe"), QString());
        QCOMPARE(normalizeRating(u""), QString());
    }

    void effective()
    {
        const BlacklistList global{{"gore", "blood"}, {"explicit"}};
        const BlacklistList own{{"blood", "spider"}, {"explicit", "questionable"}};
        QCOMPARE(effectiveList(global, true, own),
                 (BlacklistList{{"gore", "blood", "spider"}, {"explicit", "questionable"}}));
        QCOMPARE(effectiveList(global, false, own), own);
        QCOMPARE(effectiveList(global, true, {}), global);
        QVERIFY(effectiveList(global, false, {}).isEmpty());
    }

    void upstreamPlain()
    {
        const BlacklistList list{{"gore", "blood"}, {"explicit"}};
        const UpstreamTerms t = upstreamTerms(list, "forest", {}, false);
        QCOMPARE(t.terms, (QStringList{"-gore", "-blood", "-rating:explicit"}));
        QVERIFY(t.skipped.isEmpty());
        QVERIFY(upstreamTerms({}, "forest", {}, false).terms.isEmpty());
    }

    void upstreamQueryWins()
    {
        const BlacklistList list{{"gore", "blood", "spider"}, {}};
        // Asked for by name, inside an OR group, and already excluded; case-insensitive.
        const UpstreamTerms t = upstreamTerms(list, "GORE {cat ~ spider} -blood", {}, false);
        QCOMPARE(t.terms, QStringList{});
        QCOMPARE(t.skipped, (QStringList{"gore", "spider"}));

        const UpstreamTerms tilde = upstreamTerms(list, "~blood ~cat", {}, false);
        QCOMPARE(tilde.terms, (QStringList{"-gore", "-spider"}));
        QCOMPARE(tilde.skipped, QStringList{"blood"});
    }

    // One alternative of an OR group says nothing about the posts the others find.
    void upstreamAlternatives()
    {
        const BlacklistList list{{"gore"}, {"explicit"}};
        const QStringList both{"-gore", "-rating:explicit"};
        for (const char *query :
             {"{cat ~ -gore}", "{cat ~ -gore ~ dog}", "~cat ~-gore", "{rating:general ~ cat}",
              "{cat ~ -rating:explicit}", "~cat ~rating:general", "{cat ~-gore"}) {
            const UpstreamTerms t = upstreamTerms(list, query, {}, false);
            QVERIFY2(t.terms == both, query);
            QVERIFY2(t.skipped.isEmpty(), query);
        }
        // Asked for by name: the query wins, for that rating only.
        UpstreamTerms t =
            upstreamTerms({{}, {"explicit", "questionable"}}, "{rating:e ~ cat}", {}, false);
        QCOMPARE(t.terms, QStringList{"-rating:questionable"});
        QCOMPARE(t.skipped, QStringList{"rating:explicit"});
        // A group of one term is that term.
        t = upstreamTerms(list, "{-gore} {rating:general}", {}, false);
        QVERIFY(t.terms.isEmpty());
        QVERIFY(t.skipped.isEmpty());
    }

    void upstreamRatings()
    {
        const BlacklistList list{{"gore"}, {"explicit", "questionable"}};
        // The filter selects explicit: skipped. Questionable is left out by the filter already.
        UpstreamTerms t = upstreamTerms(list, "cat", {"General", "Explicit"}, false);
        QCOMPARE(t.terms, QStringList{"-gore"});
        QCOMPARE(t.skipped, QStringList{"rating:explicit"});

        // The query asks for a rating.
        t = upstreamTerms(list, "cat rating:e", {}, false);
        QCOMPARE(t.terms, QStringList{"-gore"});
        QCOMPARE(t.skipped, QStringList{"rating:explicit"});

        // The query excludes one already.
        t = upstreamTerms(list, "cat -rating:explicit", {}, false);
        QCOMPARE(t.terms, (QStringList{"-gore", "-rating:questionable"}));
        QVERIFY(t.skipped.isEmpty());

        // Safe: no rating terms, none skipped; tags still sent.
        t = upstreamTerms(list, "rating:general cat", {"General"}, true);
        QCOMPARE(t.terms, QStringList{"-gore"});
        QVERIFY(t.skipped.isEmpty());
    }

    void matching()
    {
        const BlacklistList list{{"gore", "blood"}, {"explicit"}};
        QCOMPARE(matchingTag(list, {"cat", "blood", "gore"}, "general"), QString("blood"));
        QCOMPARE(matchingTag(list, {"cat", "Gore"}, "general"), QString("gore"));
        QCOMPARE(matchingTag(list, {"cat"}, "e"), QString("rating:explicit"));
        QCOMPARE(matchingTag(list, {"cat"}, "general"), QString());
        QCOMPARE(matchingTag({}, {"gore"}, "explicit"), QString());
        QVERIFY(BlacklistMatcher().isEmpty());
        QVERIFY(!BlacklistMatcher(list).isEmpty());
    }

    void json()
    {
        const BlacklistList list{{"gore", "long_hair"}, {"explicit"}};
        QCOMPARE(blacklistFromJson(blacklistToJson(list)), list);
        QVERIFY(blacklistFromJson(QJsonValue()).isEmpty());
        QVERIFY(blacklistFromJson(QJsonValue("x")).isEmpty());
        const QJsonObject messy{{"tags", QJsonArray{"GORE", 3, "", "a b", "gore"}},
                                {"ratings", QJsonArray{"E", "nope"}}};
        QCOMPARE(blacklistFromJson(messy), (BlacklistList{{"gore"}, {"explicit"}}));
    }
};

QTEST_APPLESS_MAIN(TstBlacklist)
#include "tst_blacklist.moc"
