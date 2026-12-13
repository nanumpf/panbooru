#include <QtTest>

#include "core/shortcuts.h"
#include "shortcutscontroller.h"
#include "vectorutil.h"

using namespace panbooru::core;

class TstShortcuts : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("shortcuts").value("cases").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        const QJsonArray presses = vectors::load("shortcuts").value("presses").toArray();
        ShortcutMap custom;
        if (testCase.value("stored").isString()) {
            const QJsonDocument doc =
                QJsonDocument::fromJson(testCase.value("stored").toString().toUtf8());
            if (doc.isObject())
                custom = parseStoredShortcuts(doc.object());
        }
        for (const QJsonValue &entry : testCase.value("results").toArray()) {
            const QString id = entry.toObject().value("id").toString();
            QJsonArray matches;
            for (int i = 0; i < presses.size(); ++i) {
                const QJsonObject press = presses.at(i).toObject();
                const KeyInput input{press.value("key").toString(),
                                     press.value("modifier").toBool(),
                                     press.value("shift").toBool(), press.value("alt").toBool()};
                if (matchesShortcut(input, id, custom))
                    matches.append(i);
            }
            QVERIFY2(vectors::same(matches, entry.toObject().value("matches")), qPrintable(id));
        }
    }

    void customBindingsRoundTrip()
    {
        ShortcutMap custom{{"favorite", {{"f", false, true, false}, {"F2", true, false, true}}},
                           {"off", {}}};
        QCOMPARE(parseStoredShortcuts(shortcutsToJson(custom)), custom);
        QVERIFY(chordsFor("off", custom).isEmpty());
        QCOMPARE(chordsFor("album", custom), defaultShortcuts().value("album"));
        QVERIFY(chordsFor("nothing", custom).isEmpty());
    }

    void defaultsAreTheWebClientsSevenActions()
    {
        QStringList ids = defaultShortcuts().keys();
        ids.sort();
        QCOMPARE(ids, (QStringList{"album", "deselect", "dismiss", "favorite", "remove",
                                   "select-all", "undo"}));
        QVERIFY(matchesShortcut({"a", true, false, false}, "select-all", {}));
        QVERIFY(!matchesShortcut({"a", false, false, false}, "select-all", {}));
        QVERIFY(matchesShortcut({"A", true, true, false}, "deselect", {}));
    }

    void notesToggleIsN()
    {
        ShortcutsController shortcuts;
        const QVariantList chords = shortcuts.chords("notes");
        QCOMPARE(chords.size(), 1);
        QCOMPARE(chords.first().toMap().value("key").toString(), QString("n"));
        QCOMPARE(chords.first().toMap().value("mod").toBool(), false);
        bool listed = false;
        for (const QVariant &d : shortcuts.definitions())
            listed |= d.toMap().value("id").toString() == "notes";
        QVERIFY(listed);
    }

    void openSourceIsB()
    {
        ShortcutsController shortcuts;
        const QVariantList chords = shortcuts.chords("open-source");
        QCOMPARE(chords.size(), 1);
        QCOMPARE(chords.first().toMap().value("key").toString(), QString("b"));
        QCOMPARE(chords.first().toMap().value("mod").toBool(), false);
        bool listed = false;
        for (const QVariant &d : shortcuts.definitions())
            listed |= d.toMap().value("id").toString() == "open-source";
        QVERIFY(listed);
    }

    void copyLinkIsShiftB()
    {
        ShortcutsController shortcuts;
        const QVariantList chords = shortcuts.chords("copy-link");
        QCOMPARE(chords.size(), 1);
        QCOMPARE(chords.first().toMap().value("key").toString(), QString("b"));
        QCOMPARE(chords.first().toMap().value("mod").toBool(), false);
        QCOMPARE(chords.first().toMap().value("shift").toBool(), true);
    }

    void openSourceEditIsE()
    {
        ShortcutsController shortcuts;
        const QVariantList chords = shortcuts.chords("open-source-edit");
        QCOMPARE(chords.size(), 1);
        QCOMPARE(chords.first().toMap().value("key").toString(), QString("e"));
        QCOMPARE(chords.first().toMap().value("mod").toBool(), false);
    }

    void openSourceEditShipsItsUserscript()
    {
        ShortcutsController shortcuts;
        for (const QVariant &d : shortcuts.definitions()) {
            const QVariantMap def = d.toMap();
            QCOMPARE(def.value("userscript").toBool(), def.value("id") == "open-source-edit");
        }
        const QString script = shortcuts.userscript("open-source-edit");
        QVERIFY(script.startsWith("// ==UserScript=="));
        QVERIFY(script.contains("#panbooru-edit"));
        QVERIFY(shortcuts.userscript("open-source").isEmpty());
    }
};

QTEST_GUILESS_MAIN(TstShortcuts)
#include "tst_shortcuts.moc"
