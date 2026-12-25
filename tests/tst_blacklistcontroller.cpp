// BlacklistController (docs/features/tag-blacklist.md, Settings > Blacklist and Editor): the
// switch per workspace, saving, category lookups, and the field's text helpers (terms, the term at
// the cursor, accepted suggestions).

#include "backend/blacklist/blacklistservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"
#include "blacklistcontroller.h"
#include "fakehttpserver.h"

#include <QSignalSpy>
#include <QSqlQuery>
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
    void loadsLists()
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
        QCOMPARE(c.globalText(), QString("# body horror\ngore\nblood\n-comic\nrating:e"));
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
        QCOMPARE(c.globalText(), QString("gore"));
        QCOMPARE(c.workspaceText(), QString());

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

    void categoriesForColoring()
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
        QSignalSpy changed(&c, &BlacklistController::tagCategoriesChanged);

        c.lookupCategories("# comment\ngore artist_name\ntentcles rating:e -comic");
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(requests, 1); // one request for all tags
        // Only the tags Gelbooru knows; nothing is marked for the others.
        QCOMPARE(c.tagCategories(), (QVariantMap{{"gore", "general"}, {"artist_name", "artist"}}));

        // Names already asked are not asked again, found or not.
        c.lookupCategories("gore\ntentcles");
        QTest::qWait(200);
        QCOMPARE(requests, 1);
    }

    // G168: a tag whose lookup failed is asked again after the next edit, also when other tags of
    // the list were known already.
    void categoriesAskAgainForTagsWhoseLookupFailed()
    {
        TestBackend tb;
        createWorkspace(tb, "Main");
        int status = 403; // a 5xx would also hold back the second request
        FakeHttpServer server([&status](const FakeRequest &) {
            return FakeResponse::json(
                status, status == 200 ? R"({"tag": [{"id": 1, "name": "ann", "count": 3, "type": 1}]})" : "");
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into source_tags (source, name, category, count, fetched_at) values "
                      "('gelbooru', 'gore', 'general', 100, ?)");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
        BlacklistController c(tb.backend.get());
        QSignalSpy changed(&c, &BlacklistController::tagCategoriesChanged);

        c.lookupCategories("gore ann");
        QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 10000);
        QCOMPARE(c.tagCategories(), (QVariantMap{{"gore", "general"}}));
        status = 200;
        c.lookupCategories("gore ann"); // the next edit
        QTRY_COMPARE(c.tagCategories(), (QVariantMap{{"gore", "general"}, {"ann", "artist"}}));
    }

    void categoriesOffline()
    {
        TestBackend tb;
        createWorkspace(tb, "Main");
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(503, "{}"); });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        BlacklistController c(tb.backend.get());
        QSignalSpy changed(&c, &BlacklistController::tagCategoriesChanged);
        c.lookupCategories("gore\ntentcles");
        QTest::qWait(1500);
        QCOMPARE(changed.size(), 0);
        QVERIFY(c.tagCategories().isEmpty());
    }

    void parseTerms()
    {
        BlacklistController c;
        const QVariantList terms = c.parseTerms("# x\ngore -comic\nrating:e");
        QCOMPARE(terms.size(), 3);
        QCOMPARE(terms[0].toMap()["kind"].toString(), QString("tag"));
        const QVariantMap error = terms[1].toMap();
        QCOMPARE(error["kind"].toString(), QString("error"));
        QCOMPARE(error["message"].toString(), QString("Ignored: no exceptions"));
        QCOMPARE(error["line"].toInt(), 1);
        QCOMPARE(error["start"].toInt(), 9);
        QCOMPARE(error["end"].toInt(), 15);
        QCOMPARE(terms[2].toMap()["term"].toString(), QString("explicit"));
    }

    void suggestionReplacesTermOnly()
    {
        BlacklistController c;
        QVariantMap r = c.acceptSuggestion("gore insec blood", 10, "insect");
        QCOMPARE(r["text"].toString(), QString("gore insect blood"));
        QCOMPARE(r["cursor"].toInt(), 12);

        r = c.acceptSuggestion("gore insec", 10, "insect");
        QCOMPARE(r["text"].toString(), QString("gore insect "));
        QCOMPARE(r["cursor"].toInt(), 12);

        r = c.acceptSuggestion("-insec", 6, "insect");
        QCOMPARE(r["text"].toString(), QString("-insect "));
        QCOMPARE(r["cursor"].toInt(), 8);

        // A line break or tab already ends the term: no space before it.
        r = c.acceptSuggestion("gore insec\nblood", 10, "insect");
        QCOMPARE(r["text"].toString(), QString("gore insect\nblood"));
        QCOMPARE(r["cursor"].toInt(), 11);
        r = c.acceptSuggestion("insec\tblood", 5, "insect");
        QCOMPARE(r["text"].toString(), QString("insect\tblood"));
        QCOMPARE(r["cursor"].toInt(), 7);
    }

    void termAtWord()
    {
        BlacklistController c;
        QCOMPARE(c.termAt("gore insec", 10), QString("insec"));
        QCOMPARE(c.termAt("gore insec", 4), QString("gore"));
        QCOMPARE(c.termAt("gore  x", 5), QString());
        QCOMPARE(c.termAt("# ins", 5), QString());
        QCOMPARE(c.termAt("gore\ninsec", 10), QString("insec"));
    }
};

QTEST_MAIN(TstBlacklistController)
#include "tst_blacklistcontroller.moc"
