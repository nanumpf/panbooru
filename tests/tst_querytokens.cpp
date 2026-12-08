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
        QCOMPARE(invalid("{a ~ score:5}", true), (QStringList{"score", ":", "5"}));
        QCOMPARE(invalid("x_(y)", true), QStringList{"x_(y)"});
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
        QueryEdit e = replaceQueryWord("{blu ~ x}", 4, "blue_hair");
        QCOMPARE(e.text, QStringLiteral("{blue_hair ~ x}"));
        QCOMPARE(e.cursor, 11);
        e = replaceQueryWord("{a ~ re}", 7, "red_hair");
        QCOMPARE(e.text, QStringLiteral("{a ~ red_hair} "));
        QCOMPARE(e.cursor, 15);
        e = replaceQueryWord("solo -sm", 8, "smile");
        QCOMPARE(e.text, QStringLiteral("solo -smile "));
        e = replaceQueryWord("~ca", 3, "cat");
        QCOMPARE(e.text, QStringLiteral("~cat "));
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
