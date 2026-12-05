// BlacklistController (docs/features/tag-blacklist.md, Settings > Blacklist and Editor): the
// switch per workspace, saving, Clear with Undo, counts, the tag check, and the editor's text
// helpers (paste splitting, Space, accepted suggestions).

#include "backend/blacklist/blacklistservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"
#include "blacklistcontroller.h"
#include "fakehttpserver.h"

#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
QString createWorkspace(TestBackend &tb, const QString &name)
{
    return tb.run(&WorkspaceService::create, name, false).data.toObject()["id"].toString();
}

QString stored(TestBackend &tb, const QString &workspaceId, const char *list)
{
    return tb.run(&BlacklistService::lists, workspaceId).data[list]["text"].toString();
}
} // namespace

class TstBlacklistController : public QObject
{
    Q_OBJECT

private slots:
    void loadsListsAndCounts()
    {
        TestBackend tb;
        const QString main = createWorkspace(tb, "Main");
        QVERIFY(tb.run(&BlacklistService::saveList, QString("global"),
                       QString("# body horror\ngore\nblood\n-comic\nrating:e"))
                    .ok);
        QVERIFY(tb.run(&BlacklistService::saveList, main, QString("spider\ninsect")).ok);

        BlacklistController c(tb.backend.get());
        QTRY_VERIFY(c.loaded());
        QCOMPARE(c.workspaceId(), main);
        QVERIFY(c.useGlobal());
        QCOMPARE(c.globalCount(), 3); // gore, blood, rating:explicit; -comic is ignored
        QCOMPARE(c.workspaceCount(), 2);
        QCOMPARE(c.workspaceText(), QString("spider\ninsect"));
    }

    void editSavesAfterDelay()
    {
        TestBackend tb;
        const QString main = createWorkspace(tb, "Main");
        BlacklistController c(tb.backend.get());
        QTRY_VERIFY(c.loaded());
        QSignalSpy saved(&c, &BlacklistController::saved);

        c.edit("global", "gore");
        c.edit("global", "gore\nblood");
        QCOMPARE(c.globalCount(), 2);                    // counted at once
        QCOMPARE(stored(tb, main, "global"), QString()); // not yet: debounced
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 3000);
        QCOMPARE(stored(tb, main, "global"), QString("gore\nblood"));
        QCOMPARE(tb.backend->blacklist().tags, QStringList({"gore", "blood"}));

        // flush() sends at once.
        c.edit("workspace", "spider");
        c.flush();
        QTRY_COMPARE(saved.size(), 2);
        QCOMPARE(stored(tb, main, "workspace"), QString("spider"));
        QTest::qWait(BlacklistController::kSaveDelayMs + 100);
        QCOMPARE(saved.size(), 2); // the timer was stopped
    }

    void clearAndUndo()
    {
        TestBackend tb;
        const QString main = createWorkspace(tb, "Main");
        QVERIFY(tb.run(&BlacklistService::saveList, main, QString("spider\n# bugs\ninsect")).ok);
        BlacklistController c(tb.backend.get());
        QTRY_VERIFY(c.loaded());
        QSignalSpy saved(&c, &BlacklistController::saved);

        c.clearWorkspace();
        QCOMPARE(c.workspaceText(), QString());
        QCOMPARE(c.workspaceCount(), 0);
        QVERIFY(c.canUndoClear());
        QTRY_COMPARE(saved.size(), 1); // no delay
        QCOMPARE(stored(tb, main, "workspace"), QString());
        QVERIFY(tb.backend->blacklist().isEmpty());

        c.undoClear();
        QVERIFY(!c.canUndoClear());
        QCOMPARE(c.workspaceText(), QString("spider\n# bugs\ninsect")); // comments come back too
        QCOMPARE(c.workspaceCount(), 2);
        QTRY_COMPARE(saved.size(), 2);
        QCOMPARE(stored(tb, main, "workspace"), QString("spider\n# bugs\ninsect"));

        // An edit after Clear drops the undo; Clear on an empty list does nothing.
        c.clearWorkspace();
        c.edit("workspace", "gore");
        QVERIFY(!c.canUndoClear());
        c.edit("workspace", "");
        c.flush();
        QTRY_COMPARE(saved.size(), 4);
        c.clearWorkspace();
        QVERIFY(!c.canUndoClear());
    }

    void switchPerWorkspace()
    {
        TestBackend tb;
        const QString a = createWorkspace(tb, "A");
        QVERIFY(tb.run(&BlacklistService::saveList, QString("global"), QString("gore")).ok);
        BlacklistController c(tb.backend.get());
        QTRY_VERIFY(c.loaded());
        QCOMPARE(c.workspaceId(), a);
        QCOMPARE(tb.backend->blacklist().tags, QStringList({"gore"}));

        c.setUseGlobal(false);
        QVERIFY(!c.useGlobal());
        QTRY_VERIFY(tb.backend->blacklist().isEmpty());
        QVERIFY(!tb.run(&BlacklistService::lists, a).data["useGlobal"].toBool());

        // Opening another workspace follows it: its own switch (on), its own list.
        const QString b = createWorkspace(tb, "B");
        QTRY_COMPARE(c.workspaceId(), b);
        QTRY_VERIFY(c.useGlobal());
        QCOMPARE(c.globalCount(), 1);
        QCOMPARE(c.workspaceCount(), 0);

        // A's switch stayed off.
        QVERIFY(!tb.run(&BlacklistService::lists, a).data["useGlobal"].toBool());
    }

    void pendingEditSurvivesWorkspaceSwitch()
    {
        TestBackend tb;
        const QString a = createWorkspace(tb, "A");
        BlacklistController c(tb.backend.get());
        QTRY_VERIFY(c.loaded());
        c.edit("workspace", "spider");
        createWorkspace(tb, "B"); // switches before the save delay ran out
        QTRY_COMPARE(stored(tb, a, "workspace"), QString("spider"));
        QTRY_COMPARE(c.workspaceText(), QString());
    }

    void tagCheck()
    {
        TestBackend tb;
        createWorkspace(tb, "Main");
        int requests = 0;
        FakeHttpServer server([&requests](const FakeRequest &) {
            ++requests;
            return FakeResponse::json(200,
                                      R"({"tag": [{"id": 1, "name": "gore", "count": 10, "type": 0},
                                 {"id": 2, "name": "artist_name", "count": 5, "type": 1}]})");
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        BlacklistController c(tb.backend.get());
        QSignalSpy info(&c, &BlacklistController::tagInfoChanged);

        c.checkTags("# comment\ngore\nartist_name\ntentcles\nrating:e\n-comic");
        QTRY_COMPARE(info.size(), 1);
        QCOMPARE(requests, 1); // one request for all lines
        const QVariantMap m = c.tagInfo();
        QCOMPARE(m.size(), 3); // tags only: no comment, rating or ignored line
        QCOMPARE(m["gore"].toMap()["category"].toString(), QString("general"));
        QCOMPARE(m["artist_name"].toMap()["category"].toString(), QString("artist"));
        QVERIFY(!m["gore"].toMap()["unknown"].toBool());
        QVERIFY(m["tentcles"].toMap()["unknown"].toBool());

        // Known names are not asked again.
        c.checkTags("gore\ntentcles");
        QTest::qWait(200);
        QCOMPARE(requests, 1);
    }

    void tagCheckOffline()
    {
        TestBackend tb;
        createWorkspace(tb, "Main");
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(503, "{}"); });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        BlacklistController c(tb.backend.get());
        QSignalSpy info(&c, &BlacklistController::tagInfoChanged);
        c.checkTags("gore\ntentcles");
        QTest::qWait(1500);
        QCOMPARE(info.size(), 0); // nothing is marked
        QVERIFY(c.tagInfo().isEmpty());
    }

    void parseLines()
    {
        BlacklistController c;
        const QVariantList lines = c.parseLines("# x\ngore\n-comic\nrating:e\n\nblood guro");
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines[0].toMap()["kind"].toString(), QString("comment"));
        QCOMPARE(lines[1].toMap()["kind"].toString(), QString("tag"));
        QCOMPARE(lines[2].toMap()["message"].toString(), QString("Ignored: no exceptions"));
        QCOMPARE(lines[3].toMap()["term"].toString(), QString("explicit"));
        QCOMPARE(lines[4].toMap()["kind"].toString(), QString("blank"));
        QCOMPARE(lines[5].toMap()["message"].toString(), QString("Ignored: one tag per line"));
    }

    void pasteSplits()
    {
        BlacklistController c;
        const QVariantMap r = c.splitPaste("gore\nblood guro\nfeet socks\n-comic");
        QCOMPARE(r["text"].toString(), QString("gore\nblood\nguro\nfeet\nsocks\n-comic"));
        QCOMPARE(r["splitLines"].toInt(), 2);
        QCOMPARE(r["splitTags"].toInt(), 4);
        QCOMPARE(c.splitPaste("gore\nblood")["splitLines"].toInt(), 0); // silent
    }

    void spaceStartsLine()
    {
        BlacklistController c;
        QVariantMap r = c.typeSpace("gore", 4);
        QCOMPARE(r["text"].toString(), QString("gore\n"));
        QCOMPARE(r["cursor"].toInt(), 5);

        r = c.typeSpace("# body", 6); // comment: a real space
        QCOMPARE(r["text"].toString(), QString("# body "));
        QCOMPARE(r["cursor"].toInt(), 7);

        r = c.typeSpace("gore\n", 5); // blank line: nothing
        QCOMPARE(r["text"].toString(), QString("gore\n"));
        QCOMPARE(r["cursor"].toInt(), 5);

        r = c.typeSpace("goreblood", 4); // in the middle: splits
        QCOMPARE(r["text"].toString(), QString("gore\nblood"));
    }

    void suggestionStartsLine()
    {
        BlacklistController c;
        QVariantMap r = c.acceptSuggestion("gore\ninsec", 10, "insect");
        QCOMPARE(r["text"].toString(), QString("gore\ninsect\n"));
        QCOMPARE(r["cursor"].toInt(), 12);

        r = c.acceptSuggestion("insec\nblood", 3, "insect");
        QCOMPARE(r["text"].toString(), QString("insect\n\nblood"));
        QCOMPARE(r["cursor"].toInt(), 7);

        r = c.acceptSuggestion("insec\n\nblood", 5, "insect"); // reuses the blank line
        QCOMPARE(r["text"].toString(), QString("insect\n\nblood"));
        QCOMPARE(r["cursor"].toInt(), 7);

        QCOMPARE(c.termAt("gore\n# ins", 9), QString());
        QCOMPARE(c.termAt("gore\ninsec", 10), QString("insec"));
    }

    void replaceLine()
    {
        BlacklistController c;
        const QVariantMap r = c.replaceLine("gore\non_knees\nblood", 1, "kneeling");
        QCOMPARE(r["text"].toString(), QString("gore\nkneeling\nblood"));
        QCOMPARE(r["cursor"].toInt(), 13);
    }
};

QTEST_MAIN(TstBlacklistController)
#include "tst_blacklistcontroller.moc"
