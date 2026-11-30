#include "backendtestutil.h"
#include "store/migrations.h"

#include <QSqlQuery>
#include <QtTest>

using namespace panbooru;

class StoreTest : public QObject
{
    Q_OBJECT
private slots:
    void migratesAndRefusesNewer()
    {
        TestBackend tb;
        int tables = 0;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select count(*) from sqlite_master where type='table' and name in "
                   "('saved_items','favorites','albums','jobs','workspaces','collection_imports')");
            q.next();
            tables = q.value(0).toInt();
            q.exec("select max(version) from schema_migrations");
            q.next();
            QCOMPARE(q.value(0).toInt(), store::latestVersion());
            q.exec("insert into schema_migrations values (999, 0, 'x')");
            QString err;
            QVERIFY(!store::migrate(db, &err));
            QVERIFY(err.contains("newer"));
        });
        QCOMPARE(tables, 6);
    }
};

QTEST_MAIN(StoreTest)
#include "tst_store.moc"
