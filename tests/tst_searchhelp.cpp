#include <QtTest>

#include "core/searchhelp.h"
#include "querysyntax.h"

using namespace panbooru::core;

// Native help data (no TypeScript original): every example must be valid for the place it is
// shown in, checked against the same tokenizer the search fields use.
class TstSearchHelp : public QObject
{
    Q_OBJECT

    static bool hasInvalid(const QString &example, bool local)
    {
        for (const QuerySpan &s : tokenizeQuery(example, local))
            if (s.invalid)
                return true;
        return false;
    }
    static bool invalidLocally(const QString &example) { return hasInvalid(example, true); }
    static bool invalidAnywhere(const QString &example) { return hasInvalid(example, false); }

private slots:
    void entriesAreComplete()
    {
        const auto all = searchHelpEntries();
        QVERIFY(!all.isEmpty());
        for (const SearchHelpEntry &e : all) {
            QVERIFY(!e.group.isEmpty());
            QVERIFY(!e.example.isEmpty());
            QVERIFY(!e.meaning.isEmpty());
            QVERIFY2(e.group == "Tags" || e.group == "Filters", qPrintable(e.example));
            for (const QString &f : {e.group, e.example, e.meaning})
                QVERIFY2(!f.contains(QChar(0x00B7)), qPrintable(e.example));
        }
    }

    void placesFilter()
    {
        const auto all = searchHelpEntries();
        const auto local = searchHelpEntries(true);
        const auto explore = searchHelpEntries(false);
        QVERIFY(!local.isEmpty());
        QVERIFY(!explore.isEmpty());
        qsizetype both = 0;
        for (const SearchHelpEntry &e : all)
            both += e.where == SearchHelpWhere::Both;
        for (const SearchHelpEntry &e : local)
            QVERIFY(e.where != SearchHelpWhere::Explore);
        for (const SearchHelpEntry &e : explore)
            QVERIFY(e.where != SearchHelpWhere::Local);
        QCOMPARE(local.size() + explore.size(), all.size() + both);
    }

    void noEntryBreaksSyntax()
    {
        for (const SearchHelpEntry &e : searchHelpEntries())
            QVERIFY2(!invalidAnywhere(e.example), qPrintable(e.example));
    }

    void localEntriesAreValidLocally()
    {
        for (const SearchHelpEntry &e : searchHelpEntries(true))
            QVERIFY2(!invalidLocally(e.example), qPrintable(e.example));
    }

    void exploreOnlyEntriesAreInvalidLocally()
    {
        for (const SearchHelpEntry &e : searchHelpEntries())
            if (e.where == SearchHelpWhere::Explore)
                QVERIFY2(invalidLocally(e.example), qPrintable(e.example));
    }

    void notesDiffer()
    {
        const QString local = searchHelpNote(true);
        const QString explore = searchHelpNote(false);
        QVERIFY(!local.isEmpty());
        QVERIFY(!explore.isEmpty());
        QVERIFY(local != explore);
        QVERIFY(!local.contains(QChar(0x00B7)));
        QVERIFY(!explore.contains(QChar(0x00B7)));
    }

    void appendHandlesSpacing()
    {
        QueryEdit r = appendQueryExample("", "-hat");
        QCOMPARE(r.text, QString("-hat "));
        QCOMPARE(r.cursor, 5);
        r = appendQueryExample("cat", "-hat");
        QCOMPARE(r.text, QString("cat -hat "));
        QCOMPARE(r.cursor, 9);
        r = appendQueryExample("cat  ", "-hat");
        QCOMPARE(r.text, QString("cat -hat "));
        QCOMPARE(r.cursor, 9);
    }

    void appendKeepsUnfinishedGroup()
    {
        const QueryEdit r = appendQueryExample("{cat ~ ", "*_hair");
        QCOMPARE(r.text, QString("{cat ~ *_hair "));
        QCOMPARE(r.cursor, 14);
    }

    // The QML bridge hands out the core data unchanged.
    void bridgeMatchesCore()
    {
        const QuerySyntax q;
        QCOMPARE(q.helpEntries(true).size(), searchHelpEntries(true).size());
        QCOMPARE(q.helpEntries(false).size(), searchHelpEntries(false).size());
        const QVariantMap first = q.helpEntries(false).first().toMap();
        const SearchHelpEntry core = searchHelpEntries(false).first();
        QCOMPARE(first.value("group").toString(), core.group);
        QCOMPARE(first.value("example").toString(), core.example);
        QCOMPARE(first.value("meaning").toString(), core.meaning);
        QCOMPARE(q.helpNote(true), searchHelpNote(true));
        QCOMPARE(q.helpNote(false), searchHelpNote(false));
        const QVariantMap edit = q.appendExample("cat", "-hat");
        QCOMPARE(edit.value("text").toString(), QString("cat -hat "));
        QCOMPARE(edit.value("cursor").toInt(), 9);
    }
};

QTEST_APPLESS_MAIN(TstSearchHelp)
#include "tst_searchhelp.moc"
