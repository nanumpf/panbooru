#include "backendtestutil.h"
#include "store/migrations.h"

#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include "store/dbthread.h"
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
    void lookupIndexesComeWithVersion5()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            // Turn the database back into a version-4 one, then migrate it again.
            for (const char *index : {"album_items_item", "saved_items_remote", "post_snapshots_item",
                                      "jobs_item", "jobs_queue"})
                QVERIFY(q.exec(QStringLiteral("drop index %1").arg(QLatin1String(index))));
            QVERIFY(q.exec("delete from schema_migrations where version = 5"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            q.exec("select count(*) from sqlite_master where type = 'index' and name in "
                   "('album_items_item','saved_items_remote','post_snapshots_item','jobs_item',"
                   "'jobs_queue')");
            q.next();
            QCOMPARE(q.value(0).toInt(), 5);
            auto plan = [&](const QString &sql) {
                QSqlQuery p(db);
                p.exec(QStringLiteral("explain query plan ") + sql);
                QString out;
                while (p.next())
                    out += p.value(3).toString() + QLatin1Char('\n');
                return out;
            };
            QVERIFY(plan("select id from saved_items where source = 'gelbooru' and remote_id = '1'")
                        .contains("saved_items_remote"));
            QVERIFY(plan("select 1 from album_items where item_id = 'x'").contains("album_items_item"));
        });
    }
    void readsRunBesideWrites()
    {
        QTemporaryDir dir;
        store::DbThread db;
        QVERIFY(db.open(dir.path() + "/r.sqlite"));
        db.runBlocking([](QSqlDatabase &c) {
            QSqlQuery q(c);
            QVERIFY(q.exec("create table t (v integer)"));
            QVERIFY(q.exec("insert into t values (7)"));
        });
        // A slow write holds the write thread; a read still answers, from committed data.
        std::atomic_bool writing{true};
        db.run([&writing](QSqlDatabase &) {
            QThread::msleep(500);
            writing = false;
        });
        int value = 0;
        bool readDone = false;
        bool duringWrite = false;
        bool writeRefused = false;
        QObject context;
        db.read(
            [&](QSqlDatabase &c) {
                QSqlQuery q(c);
                if (q.exec("select v from t") && q.next())
                    value = q.value(0).toInt();
                duringWrite = writing;
                // Read-only: writes fail on this connection.
                writeRefused = !QSqlQuery(c).exec("insert into t values (1)");
            },
            &context, [&] { readDone = true; });
        QTRY_VERIFY(readDone);
        QCOMPARE(value, 7);
        QVERIFY(duringWrite);
        QVERIFY(writeRefused);
        db.close();
    }
};

QTEST_MAIN(StoreTest)
#include "tst_store.moc"
