// BlacklistService (docs/features/tag-blacklist.md): stored lists per scope, the per-workspace
// switch, and the held workspace's effective list on the Backend.

#include "backend/blacklist/blacklistservice.h"
#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"

#include <QSignalSpy>
#include <QSqlQuery>
#include <QtTest>
#include <thread>

using namespace panbooru::backend;
using panbooru::core::BlacklistList;

class BlacklistServiceTest : public QObject
{
    Q_OBJECT
private slots:
    void listsAndSwitch()
    {
        TestBackend tb;
        const QString id =
            tb.run(&WorkspaceService::create, "Main", false).data.toObject()["id"].toString();

        Result lists = tb.run(&BlacklistService::lists, id);
        QVERIFY(lists.ok);
        QCOMPARE(lists.data["global"]["text"].toString(), QString());
        QCOMPARE(lists.data["global"]["count"].toInt(), 0);
        QCOMPARE(lists.data["workspace"]["scope"].toString(), id);
        QVERIFY(lists.data["useGlobal"].toBool());

        const Result saved = tb.run(&BlacklistService::saveList, QString("global"),
                                    QString("# mine\ngore\nrating:e\n-x"));
        QVERIFY(saved.ok);
        QCOMPARE(saved.data["count"].toInt(), 2);
        QVERIFY(tb.run(&BlacklistService::saveList, id, QString("blood")).ok);

        lists = tb.run(&BlacklistService::lists, id);
        QCOMPARE(lists.data["global"]["text"].toString(), QString("# mine\ngore\nrating:e\n-x"));
        QCOMPARE(lists.data["workspace"]["text"].toString(), QString("blood"));
        QCOMPARE(lists.data["workspace"]["count"].toInt(), 1);

        QCOMPARE(tb.run(&BlacklistService::setUseGlobal, id, false).data["useGlobal"].toBool(),
                 false);
        QVERIFY(!tb.run(&BlacklistService::lists, id).data["useGlobal"].toBool());

        QCOMPARE(tb.run(&BlacklistService::lists, QString("nope")).code, QString("NOT_FOUND"));
        QCOMPARE(tb.run(&BlacklistService::saveList, QString("nope"), QString("x")).code,
                 QString("NOT_FOUND"));
        QCOMPARE(tb.run(&BlacklistService::setUseGlobal, QString("nope"), true).code,
                 QString("NOT_FOUND"));
    }

    void heldEffectiveList()
    {
        TestBackend tb;
        Backend &be = *tb.backend;
        QVERIFY(be.blacklist().isEmpty());
        QVERIFY(tb.run(&BlacklistService::saveList, QString("global"), QString("gore")).ok);
        QVERIFY(be.blacklist().isEmpty()); // nothing claimed yet

        QSignalSpy changed(&be, &Backend::changed);
        const QString a =
            tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QCOMPARE(be.blacklistWorkspace(), a);
        QCOMPARE(be.blacklist(), (BlacklistList{{"gore"}, {}}));
        QTRY_VERIFY(changed.contains(QVariantList{QString("blacklist")}));

        QVERIFY(tb.run(&BlacklistService::saveList, a, QString("blood\ngore\nrating:q")).ok);
        QCOMPARE(be.blacklist(), (BlacklistList{{"gore", "blood"}, {"questionable"}}));

        QVERIFY(tb.run(&BlacklistService::setUseGlobal, a, false).ok);
        QCOMPARE(be.blacklist(), (BlacklistList{{"blood", "gore"}, {"questionable"}}));

        // Another workspace's edits leave the held list alone; opening it swaps.
        const QString b =
            tb.run(&WorkspaceService::create, "B", false).data.toObject()["id"].toString();
        QCOMPARE(be.blacklist(), (BlacklistList{{"gore"}, {}}));
        QVERIFY(tb.run(&BlacklistService::saveList, a, QString("spider")).ok);
        QCOMPARE(be.blacklist(), (BlacklistList{{"gore"}, {}}));
        QVERIFY(tb.run(&WorkspaceService::open, a).ok);
        QCOMPARE(be.blacklistWorkspace(), a);
        QCOMPARE(be.blacklist(), (BlacklistList{{"spider"}, {}}));

        // Global edits reach the held workspace only while it uses the global list.
        QVERIFY(tb.run(&BlacklistService::saveList, QString("global"), QString("gore\nfeet")).ok);
        QCOMPARE(be.blacklist(), (BlacklistList{{"spider"}, {}}));
        QVERIFY(tb.run(&WorkspaceService::open, b).ok);
        QCOMPARE(be.blacklist(), (BlacklistList{{"gore", "feet"}, {}}));

        // Readable from another thread.
        BlacklistList seen;
        std::thread reader([&] { seen = be.blacklist(); });
        reader.join();
        QCOMPARE(seen, (BlacklistList{{"gore", "feet"}, {}}));
    }

    void deletingAWorkspaceDeletesItsList()
    {
        TestBackend tb;
        const QString a =
            tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QVERIFY(tb.run(&BlacklistService::saveList, a, QString("gore")).ok);
        QVERIFY(tb.run(&BlacklistService::saveList, QString("global"), QString("blood")).ok);
        QVERIFY(tb.run(&WorkspaceService::remove, a).ok);
        int rows = -1;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select count(*) from blacklist_lists");
            q.next();
            rows = q.value(0).toInt();
        });
        QCOMPARE(rows, 1);
    }

    void savingANullTextStoresAnEmptyList()
    {
        TestBackend tb;
        const Result saved = tb.run(&BlacklistService::saveList, QString("global"), QString());
        QVERIFY2(saved.ok, qPrintable(saved.message));
        QCOMPARE(saved.data["count"].toInt(), 0);
        QCOMPARE(saved.data["text"].toString(), QString());
    }

    void refusedDuringMaintenance()
    {
        TestBackend tb;
        tb.backend->setMaintenance(true);
        QCOMPARE(tb.run(&BlacklistService::saveList, QString("global"), QString("x")).code,
                 QString("UNAVAILABLE"));
        tb.backend->setMaintenance(false);
    }
};

QTEST_MAIN(BlacklistServiceTest)
#include "tst_blacklistservice.moc"
