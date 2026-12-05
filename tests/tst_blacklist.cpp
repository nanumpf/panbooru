// Tag blacklist core (docs/features/tag-blacklist.md): parsing, paste splitting, the effective
// list, the terms sent upstream and local matching.

#include "core/blacklist.h"

#include <QtTest>

using namespace panbooru::core;
using Kind = BlacklistLine::Kind;

class TstBlacklist : public QObject
{
    Q_OBJECT
private slots:
    void parseLines()
    {
        const ParsedBlacklist p = parseList(QStringLiteral("# taste\n"
                                                           "Gore\n"
                                                           "\n"
                                                           "  long_hair  \r\n"
                                                           "rating:e\n"
                                                           "rating:Explicit\n"
                                                           "-comic\n"
                                                           "blood*\n"
                                                           "blood guro\n"
                                                           "rating:nope\n"
                                                           "gore"));
        QCOMPARE(p.lines.size(), 11);
        QCOMPARE(p.lines[0].kind, Kind::Comment);
        QCOMPARE(p.lines[1], (BlacklistLine{Kind::Tag, "gore", {}}));
        QCOMPARE(p.lines[2].kind, Kind::Blank);
        QCOMPARE(p.lines[3], (BlacklistLine{Kind::Tag, "long_hair", {}}));
        QCOMPARE(p.lines[4], (BlacklistLine{Kind::Rating, "explicit", {}}));
        QCOMPARE(p.lines[5], (BlacklistLine{Kind::Rating, "explicit", {}}));
        QCOMPARE(p.lines[6], (BlacklistLine{Kind::Error, {}, "Ignored: no exceptions"}));
        QCOMPARE(p.lines[7], (BlacklistLine{Kind::Error, {}, "Ignored: no wildcards"}));
        QCOMPARE(p.lines[8], (BlacklistLine{Kind::Error, {}, "Ignored: one tag per line"}));
        QCOMPARE(p.lines[9], (BlacklistLine{Kind::Error, {}, "Ignored: unknown rating"}));
        QCOMPARE(p.lines[10], (BlacklistLine{Kind::Tag, "gore", {}}));
        QCOMPARE(p.list.tags, (QStringList{"gore", "long_hair"}));
        QCOMPARE(p.list.ratings, QStringList{"explicit"});
        QCOMPARE(p.list.size(), 3);
    }

    void parseEmpty()
    {
        const ParsedBlacklist p = parseList(QString());
        QVERIFY(p.list.isEmpty());
        QCOMPARE(p.lines.size(), 1);
        QCOMPARE(p.lines[0].kind, Kind::Blank);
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

    void pasteSplitting()
    {
        const SplitPaste split =
            splitPaste(QStringLiteral("blood guro\n# keep this comment\n\ngore\t  rating:e x\n"
                                      "single\n  spaced  "));
        QCOMPARE(split.text,
                 QStringLiteral("blood\nguro\n# keep this comment\n\ngore\nrating:e\nx\n"
                                "single\nspaced"));
        QCOMPARE(split.splitLines, 2);
        QCOMPARE(split.splitTags, 5);

        const SplitPaste single = splitPaste(QStringLiteral("a\nb\r\nc"));
        QCOMPARE(single.text, QStringLiteral("a\nb\nc"));
        QCOMPARE(single.splitLines, 0);
        QCOMPARE(single.splitTags, 0);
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
