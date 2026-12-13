#include "backendtestutil.h"
#include "store/migrations.h"

#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include "store/dbthread.h"
#include <QtTest>

using namespace panbooru;

namespace
{
void undoVersion10(QSqlDatabase &db)
{
    QSqlQuery q(db);
    QVERIFY(q.exec("drop table tag_safety_warmup"));
    QVERIFY(q.exec("drop table tag_safety"));
    QVERIFY(q.exec("delete from schema_migrations where version = 10"));
}

void undoVersion9(QSqlDatabase &db)
{
    undoVersion10(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop table search_download_files"));
    QVERIFY(q.exec("drop table search_downloads"));
    QVERIFY(q.exec("delete from schema_migrations where version = 9"));
}

void undoVersion8(QSqlDatabase &db)
{
    undoVersion9(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop table post_notes"));
    QVERIFY(q.exec("delete from schema_migrations where version = 8"));
}

void undoVersion7(QSqlDatabase &db)
{
    undoVersion8(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("alter table collection_imports drop column blacklist"));
    QVERIFY(q.exec("delete from schema_migrations where version = 7"));
}

/// Turns a migrated database back into a version-5 one.
void undoVersion6(QSqlDatabase &db)
{
    undoVersion7(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop trigger workspaces_delete_blacklist"));
    QVERIFY(q.exec("drop table blacklist_lists"));
    QVERIFY(q.exec("alter table workspaces drop column blacklist_global"));
    QVERIFY(q.exec("delete from schema_migrations where version = 6"));
}
} // namespace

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
    void tagSafetyTables()
    {
        TestBackend tb;
        QCOMPARE(store::latestVersion(), 10);
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into tag_safety values ('gelbooru', 'hat', 10, 100, 1)"));
            QVERIFY(q.exec("insert into tag_safety_warmup (source, next_page) values ('gelbooru', 0)"));
            QVERIFY(q.exec("select done from tag_safety_warmup"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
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
            undoVersion6(db);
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
    void blacklistListsComeWithVersion6()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            // A version-5 database with a workspace gets the switch on by default.
            undoVersion6(db);
            QVERIFY(q.exec("insert into workspaces (id, name, checkpoint, updated_at, "
                           "last_accessed_at, created_at) values ('w1', 'Main', '{}', 0, 0, 0)"));
            QVERIFY(q.exec("insert into workspaces (id, name, checkpoint, updated_at, "
                           "last_accessed_at, created_at) values ('w2', 'Other', '{}', 0, 0, 0)"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QVERIFY(q.exec("select blacklist_global from workspaces where id = 'w1'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 1);

            QVERIFY(q.exec("insert into blacklist_lists (scope, text) values ('global', 'gore'), "
                           "('w1', 'blood'), ('w2', 'spider')"));
            QVERIFY(q.exec("delete from workspaces where id = 'w1'"));
            QVERIFY(q.exec("select scope from blacklist_lists order by scope"));
            QStringList scopes;
            while (q.next())
                scopes << q.value(0).toString();
            QCOMPARE(scopes, (QStringList{"global", "w2"}));
        });
    }
    void importBlacklistComesWithVersion7()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            undoVersion7(db);
            QVERIFY(
                q.exec("insert into collection_imports (id, operation, destination_kind, "
                       "source_kind, query, rating, media, sort, posted_from, posted_to, "
                       "random_seed, excluded_ids, page_cursor, added_count, state, created_at, "
                       "updated_at) values ('i1', 'add', 'favorite', 'gelbooru', 'cat', '[]', "
                       "'[]', 'Newest', '', '', 0, '[]', 0, 0, 'queued', 0, 0)"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            // Imports queued before the blacklist send no terms.
            QVERIFY(q.exec("select blacklist from collection_imports where id = 'i1'"));
            QVERIFY(q.next());
            QVERIFY(q.value(0).isNull());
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

    // Schema 9: search downloads (docs/features/search-downloads.md).
    void searchDownloadTables()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select count(*) from search_downloads"));
            QVERIFY(q.exec("select count(*) from search_download_files"));
            QVERIFY(q.exec("insert into search_downloads (id, name, folder, search, tags, options, state, "
                           "created_at, updated_at) values ('a', 'n', '/f', '{}', 't', '{}', 'queued', 1, 1)"));
            QVERIFY(!q.exec("insert into search_downloads (id, name, folder, search, tags, options, state, "
                            "created_at, updated_at) values ('b', 'n', '/f', '{}', 't', '{}', 'bogus', 1, 1)"));
            QVERIFY(q.exec("insert into search_download_files (download_id, post_id, state, post) "
                           "values ('a', 1, 'written', '{}')"));
            QVERIFY(!q.exec("insert into search_download_files (download_id, post_id, state, post) "
                            "values ('a', 2, 'bogus', '{}')"));
        });
    }
};

QTEST_MAIN(StoreTest)
#include "tst_store.moc"
