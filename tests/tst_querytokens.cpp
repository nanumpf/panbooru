#include <QtTest>

#include "core/querytokens.h"

using namespace panbooru::core;

// Native search-field syntax (no TypeScript original): highlighting spans, the word at the caret
// and suggestion replacement for OR groups.
class TstQueryTokens : public QObject
{
    Q_OBJECT

    /// Compact form: "kind:text" per span, "!" appended when invalid.
    static QStringList shape(const QString &text, bool local = false)
    {
        static const QHash<QueryTokenKind, QString> names = {
            {QueryTokenKind::Tag, "tag"},         {QueryTokenKind::Negation, "neg"},
            {QueryTokenKind::GroupOpen, "open"},  {QueryTokenKind::GroupClose, "close"},
            {QueryTokenKind::Or, "or"},           {QueryTokenKind::MetaKey, "key"},
            {QueryTokenKind::MetaOperator, "op"}, {QueryTokenKind::MetaValue, "value"},
            {QueryTokenKind::Wildcard, "wild"},
        };
        QStringList out;
        for (const QuerySpan &s : tokenizeQuery(text, local))
            out.append(names.value(s.kind) + u':' + text.mid(s.start, s.length) + (s.invalid ? "!" : ""));
        return out;
    }

    static QStringList invalid(const QString &text, bool local = false)
    {
        QStringList out;
        for (const QuerySpan &s : tokenizeQuery(text, local))
            if (s.invalid)
                out.append(text.mid(s.start, s.length));
        return out;
    }

private slots:
    void plainTerms()
    {
        QCOMPARE(shape("solo -1boy"), (QStringList{"tag:solo", "neg:-", "tag:1boy"}));
        QCOMPARE(shape("  "), QStringList{});
        QCOMPARE(shape("re:zero"), QStringList{"tag:re:zero"});
        QCOMPARE(shape("-"), QStringList{"neg:-"});
    }

    void orGroups()
    {
        QCOMPARE(shape("{a ~ -b}"),
                 (QStringList{"open:{", "tag:a", "or:~", "neg:-", "tag:b", "close:}"}));
        QCOMPARE(shape("{a ~b}"), (QStringList{"open:{", "tag:a", "or:~", "tag:b", "close:}"}));
        QCOMPARE(shape("~a ~b"), (QStringList{"or:~", "tag:a", "or:~", "tag:b"}));
        QCOMPARE(shape("{solo}"), (QStringList{"open:{", "tag:solo", "close:}"}));
    }

    void tagNamesCoverWholeTerm()
    {
        const QList<QuerySpan> spans = tokenizeQuery("{blue_* ~ x}");
        QCOMPARE(spans.at(1).name, QStringLiteral("blue_*"));
        QCOMPARE(spans.at(2).kind, QueryTokenKind::Wildcard);
        QCOMPARE(spans.at(4).name, QStringLiteral("x"));
    }

    void metaTags()
    {
        QCOMPARE(shape("score:>=10"), (QStringList{"key:score", "op::>=", "value:10"}));
        QCOMPARE(shape("width:100..200"),
                 (QStringList{"key:width", "op::", "value:100", "op:..", "value:200"}));
        QCOMPARE(shape("-rating:explicit"), (QStringList{"neg:-", "key:rating", "op::", "value:explicit"}));
    }

    void brokenSyntax()
    {
        QCOMPARE(invalid("{a ~ b"), QStringList{"{"});
        QCOMPARE(invalid("a ~ b}"), (QStringList{"~", "}"}));
        QCOMPARE(invalid("{}"), (QStringList{"{", "}"}));
        QCOMPARE(invalid("{a ~}"), (QStringList{"{", "~", "}"}));
        QCOMPARE(invalid("{~ a}"), QStringList{"~"});
        QCOMPARE(invalid("{a b}"), QStringList{"b"});
        QCOMPARE(invalid("{a ~ {b}}"), (QStringList{"{", "}"}));
        QCOMPARE(invalid("solo{"), QStringList{"solo{"});
        QCOMPARE(invalid("~-"), (QStringList{"~", "-"}));
        QCOMPARE(invalid("{a ~ b} {c ~ d}"), QStringList{});
    }

    void localUnsupported()
    {
        QCOMPARE(invalid("solo or 1girl"), QStringList{});
        QCOMPARE(invalid("solo or 1girl", true), QStringList{"or"});
        QCOMPARE(invalid("{a ~ user:bob}", true), (QStringList{"user", ":", "bob"}));
        QCOMPARE(invalid("score:>5 width:<10 md5:ab* id:3 -rating:e", true), QStringList{});
        QCOMPARE(invalid("date:2024 sort:score", true), (QStringList{"date", ":", "2024", "sort", ":", "score"}));
        QCOMPARE(invalid("x_(y) -z_(y) {x_(y) ~ :)}", true), QStringList{});
        QCOMPARE(invalid("(a ~ b)", true), (QStringList{"(a", "~", "b)"}));
        QCOMPARE(invalid("(solo) (9) ()", true), (QStringList{"(solo)", "()"}));
        QCOMPARE(invalid("rating:general", true), QStringList{});
    }

    void wordAtCaret()
    {
        const QString text = "solo {blue_ha ~ x}";
        QueryWord w = queryWordAt(text, 11);
        QCOMPARE(w.start, 5);
        QCOMPARE(w.end, 13);
        QCOMPARE(w.prefix, QStringLiteral("{"));
        QCOMPARE(w.name, QStringLiteral("blue_ha"));
        QCOMPARE(w.typed, QStringLiteral("blue_"));
        w = queryWordAt(text, int(text.size()));
        QCOMPARE(w.name, QStringLiteral("x"));
        QCOMPARE(w.closing, QStringLiteral("}"));
        QCOMPARE(w.typed, QStringLiteral("x"));
        w = queryWordAt("a ~-bl", 6);
        QCOMPARE(w.prefix, QStringLiteral("~-"));
        QCOMPARE(w.typed, QStringLiteral("bl"));
        QCOMPARE(queryWordAt("a ", 2).typed, QString());
    }

    void replaceWordKeepsSyntax()
    {
        // Inside a group the caret moves on to the next slot.
        QueryEdit e = replaceQueryWord("{blu ~ x}", 4, "blue_hair");
        QCOMPARE(e.text, QStringLiteral("{blue_hair ~ x}"));
        QCOMPARE(e.cursor, 13);
        e = replaceQueryWord("{a ~ re}", 7, "red_hair");
        QCOMPARE(e.text, QStringLiteral("{a ~ red_hair} "));
        QCOMPARE(e.cursor, 15);
        e = replaceQueryWord("solo -sm", 8, "smile");
        QCOMPARE(e.text, QStringLiteral("solo -smile "));
        e = replaceQueryWord("~ca", 3, "cat");
        QCOMPARE(e.text, QStringLiteral("~cat "));
    }

    void autoClosedGroups()
    {
        // Typing `{` at a boundary: scaffold, caret in the first slot.
        auto e = openQueryGroup("solo ", 5);
        QVERIFY(e);
        QCOMPARE(e->text, QStringLiteral("solo { ~ }"));
        QCOMPARE(e->cursor, 6);
        QVERIFY(openQueryGroup("solo cat", 5) == std::nullopt); // `{` in front of a word
        QCOMPARE(openQueryGroup("a  b", 2)->text, QStringLiteral("a { ~ } b"));

        // Space: first slot -> second slot -> out of the group.
        e = advanceQueryGroup("{cat ~ }", 4);
        QCOMPARE(e->text, QStringLiteral("{cat ~ }"));
        QCOMPARE(e->cursor, 7);
        e = advanceQueryGroup("{cat ~ dog}", 10);
        QCOMPARE(e->text, QStringLiteral("{cat ~ dog} "));
        QCOMPARE(e->cursor, 12);
        e = advanceQueryGroup("{cat ~ dog} solo", 10);
        QCOMPARE(e->text, QStringLiteral("{cat ~ dog} solo")); // reuses the space
        QCOMPARE(e->cursor, 12);

        // Empty slots swallow the space.
        QCOMPARE(advanceQueryGroup("{ ~ }", 1)->cursor, 1);
        QCOMPARE(advanceQueryGroup("{cat ~ }", 7)->cursor, 7);

        // Elsewhere the space is typed normally.
        QVERIFY(advanceQueryGroup("solo", 4) == std::nullopt);
        QVERIFY(advanceQueryGroup("{ca ~ }", 2) == std::nullopt);       // mid-word
        QVERIFY(advanceQueryGroup("{a ~ b} c ~ d", 9) == std::nullopt); // outside braces

        // Backspace in an untouched scaffold removes it.
        e = removeEmptyQueryGroup("solo { ~ }", 6);
        QCOMPARE(e->text, QStringLiteral("solo "));
        QCOMPARE(e->cursor, 5);
        QVERIFY(removeEmptyQueryGroup("{cat ~ }", 4) == std::nullopt);
    }

    void wrapSelection()
    {
        auto e = wrapQueryGroup("solo cat dog bird", 5, 17);
        QCOMPARE(e->text, QStringLiteral("solo {cat ~ dog ~ bird}"));
        QCOMPARE(e->cursor, 23);
        // Partly selected words widen; negation stays; reversed selection works.
        e = wrapQueryGroup("solo cat -dog x", 13, 6);
        QCOMPARE(e->text, QStringLiteral("solo {cat ~ -dog} x"));
        QCOMPARE(e->cursor, 17);
        // Existing marks are dropped: no nested groups.
        e = wrapQueryGroup("{a ~ b} c ~d", 0, 12);
        QCOMPARE(e->text, QStringLiteral("{a ~ b ~ c ~ d}"));
        // One word: empty second slot, caret in it.
        e = wrapQueryGroup("solo cat", 6, 7);
        QCOMPARE(e->text, QStringLiteral("solo {cat ~ }"));
        QCOMPARE(e->cursor, 12);
        // Only whitespace selected: nothing to wrap.
        QVERIFY(wrapQueryGroup("a   b", 2, 3) == std::nullopt);
    }

    void autocompleteWalksTheGroup()
    {
        QueryEdit e = replaceQueryWord("{ca ~ }", 3, "cat");
        QCOMPARE(e.text, QStringLiteral("{cat ~ }"));
        QCOMPARE(e.cursor, 7);
        e = replaceQueryWord(e.text + QString(), 7, "dog"); // empty second slot: word is "}"
        QCOMPARE(e.text, QStringLiteral("{cat ~ dog} "));
        QCOMPARE(e.cursor, 12);
    }

    void incompleteGroups()
    {
        // While typing, a waiting group is incomplete, not broken.
        for (const QuerySpan &s : tokenizeQuery("{cat ~ }"))
            QVERIFY(!s.invalid || s.incomplete);
        for (const QuerySpan &s : tokenizeQuery("{cat"))
            QVERIFY(!s.invalid || s.incomplete);
        bool hard = false;
        for (const QuerySpan &s : tokenizeQuery("a ~ b}"))
            hard = hard || (s.invalid && !s.incomplete);
        QVERIFY(hard);
    }

    void tidyGroups()
    {
        QCOMPARE(tidyQueryGroups("{cat ~ }"), QStringLiteral("cat"));
        QCOMPARE(tidyQueryGroups("solo { ~ } x"), QStringLiteral("solo x"));
        QCOMPARE(tidyQueryGroups("{ a ~ b }  c "), QStringLiteral("{a ~ b} c"));
        QCOMPARE(tidyQueryGroups("{a ~ b ~ }"), QStringLiteral("{a ~ b}"));
    }

    void leadingTag()
    {
        QCOMPARE(leadingQueryTag("{cat ~ dog} solo"), QStringLiteral("cat"));
        QCOMPARE(leadingQueryTag("  -solo"), QStringLiteral("solo"));
        QCOMPARE(leadingQueryTag("~cat ~dog"), QStringLiteral("cat"));
        QCOMPARE(leadingQueryTag("score:>5 cat"), QString());
        QCOMPARE(leadingQueryTag("re:zero"), QStringLiteral("re:zero"));
        QCOMPARE(leadingQueryTag(""), QString());
    }
};

QTEST_MAIN(TstQueryTokens)
#include "tst_querytokens.moc"
