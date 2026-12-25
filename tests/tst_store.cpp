#include "backend/library/itemstore.h"
#include "backendtestutil.h"
#include "store/migrations.h"

#include "store/dbthread.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <optional>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#endif

using namespace panbooru;

namespace
{
/// Turns a migrated database back into a version-17 one.
void undoVersion18(QSqlDatabase &db)
{
    QSqlQuery q(db);
    QVERIFY(q.exec("alter table saved_searches drop column cover_tags"));
    QVERIFY(q.exec("delete from schema_migrations where version = 18"));
}

/// Turns a migrated database back into a version-16 one.
void undoVersion17(QSqlDatabase &db)
{
    undoVersion18(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("alter table collection_imports drop column undo_lost"));
    QVERIFY(q.exec("delete from schema_migrations where version = 17"));
}

/// Version 16 changed only data: forgetting it is enough to run it again.
void undoVersion16(QSqlDatabase &db)
{
    undoVersion17(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("delete from schema_migrations where version = 16"));
}

/// Turns a migrated database back into a version-14 one.
void undoVersion15(QSqlDatabase &db)
{
    undoVersion16(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop index saved_items_media"));
    QVERIFY(q.exec("alter table collection_imports drop column safe"));
    QVERIFY(q.exec("delete from schema_migrations where version = 15"));
}

/// Turns a migrated database back into a version-13 one.
void undoVersion14(QSqlDatabase &db)
{
    undoVersion15(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop index saved_searches_applied"));
    for (const char *table : {"tag_matches", "tag_evidence", "tag_evidence_posts"})
        QVERIFY(q.exec(QStringLiteral("drop table ") + QLatin1String(table)));
    QVERIFY(q.exec("alter table saved_searches drop column multi"));
    QVERIFY(q.exec("alter table saved_searches drop column left_out"));
    QVERIFY(q.exec("create unique index saved_searches_applied on saved_searches (query, rating, "
                   "media, sort, posted_from, posted_to, booru)"));
    QVERIFY(q.exec("delete from schema_migrations where version = 14"));
}

/// Version 13 changed only data: forgetting it is enough to run it again.
void undoVersion13(QSqlDatabase &db)
{
    undoVersion14(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("delete from schema_migrations where version = 13"));
}

/// Turns a migrated database back into a version-11 one.
void undoVersion12(QSqlDatabase &db)
{
    undoVersion13(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("drop index saved_items_md5"));
    QVERIFY(q.exec("alter table saved_items drop column md5"));
    QVERIFY(q.exec("alter table saved_items drop column posted_at"));
    QVERIFY(q.exec("drop table boorus"));
    QVERIFY(q.exec("drop index saved_searches_applied"));
    QVERIFY(q.exec("alter table saved_searches drop column booru"));
    QVERIFY(q.exec("create unique index saved_searches_applied on saved_searches (query, rating, "
                   "media, sort, posted_from, posted_to)"));
    QVERIFY(q.exec("alter table collection_imports drop column booru"));
    QVERIFY(q.exec("delete from schema_migrations where version = 12"));
}

/// Version 11 changed only data: forgetting it is enough to run it again.
void undoVersion11(QSqlDatabase &db)
{
    undoVersion12(db);
    QSqlQuery q(db);
    QVERIFY(q.exec("delete from schema_migrations where version = 11"));
}

/// Runs `sql` with `args`; a failure ends the test run.
void execOrDie(QSqlDatabase &db, const QString &sql, const QVariantList &args = {})
{
    QSqlQuery x(db);
    x.prepare(sql);
    for (const QVariant &a : args)
        x.addBindValue(a);
    if (!x.exec())
        qFatal("%s: %s", qPrintable(sql), qPrintable(x.lastError().text()));
}

/// Saves an item into a version-11 library (no md5 or posted_at columns yet).
void saveV11Item(QSqlDatabase &db, const QString &id, const QString &source,
                 const QString &remoteId, const QString &fileUrl, std::optional<double> postedAt)
{
    backend::library::PostMetadata m;
    m.source = source;
    m.remoteId = remoteId;
    m.tags = {"solo"};
    m.width = 800;
    m.height = 600;
    m.fileUrl = fileUrl;
    m.rating = "general";
    m.postedAt = postedAt;
    execOrDie(db,
              "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
              "source, remote_id, media_id, retention_state) values (?, ?, 1, 1, ?, ?, ?, null, "
              "'retained')",
              {id, backend::library::metadataHash(m), "s-" + id, source, remoteId});
    execOrDie(db,
              "insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
              "values (?, ?, ?, ?, ?, 1)",
              {"s-" + id, id, backend::library::snapshotJson(m), source, remoteId});
}

/// `select <column> from saved_items where id = <id>`.
QVariant itemColumn(QSqlDatabase &db, const QString &column, const QString &id)
{
    QSqlQuery q(db);
    q.prepare("select " + column + " from saved_items where id = ?");
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return {};
    return q.value(0);
}

void undoVersion10(QSqlDatabase &db)
{
    undoVersion11(db);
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
    // An upgrade first copies the library next to itself, so it can be undone by hand.
    void migrationBacksTheLibraryUpFirst()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("library.sqlite");
        const auto maxVersion = [](const QString &file) {
            QSqlDatabase db = store::openConnection(file, "backup-check");
            QSqlQuery q(db);
            q.exec("select max(version) from schema_migrations");
            const int v = q.next() ? q.value(0).toInt() : -1;
            q.finish();
            db.close();
            return v;
        };
        {
            QSqlDatabase db = store::openConnection(path, "backup-test");
            QString err;
            // A new library has nothing to keep.
            QVERIFY2(store::migrate(db, &err, dir.path()), qPrintable(err));
            QVERIFY(QDir(dir.path()).entryList({"*backup*"}).isEmpty());
            undoVersion18(db);

            // Without room for the copy, nothing is migrated.
            QVERIFY(!store::migrate(db, &err, dir.filePath("missing")));
            QVERIFY(err.contains("back the library up"));

            QVERIFY2(store::migrate(db, &err, dir.path()), qPrintable(err));
            db.close();
        }
        QSqlDatabase::removeDatabase("backup-test");
        const QString backup = dir.filePath(store::backupFileName(store::latestVersion() - 1));
        QVERIFY(QFileInfo::exists(backup));
        QVERIFY(!QFileInfo::exists(backup + ".part"));
        QCOMPARE(maxVersion(backup), store::latestVersion() - 1);
        QSqlDatabase::removeDatabase("backup-check");
        QCOMPARE(maxVersion(path), store::latestVersion());
        QSqlDatabase::removeDatabase("backup-check");
    }

    // G1: an upgrade that ran out of disk space finishes on a later start with room again. The
    // file size limit stands for the full disk: the version-12 rows no longer fit into the write
    // ahead log, which shows at the commit, while the small step after it would still fit.
    void upgradeInterruptedByAFullDiskFinishesLater()
    {
#ifndef Q_OS_UNIX
        QSKIP("Needs a file size limit");
#else
        QTemporaryDir dir;
        const QString path = dir.filePath("library.sqlite");
        QString err;
        {
            QSqlDatabase db = store::openConnection(path, "full-disk");
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            undoVersion12(db);
            QVERIFY(db.transaction());
            for (int i = 0; i < 4000; ++i)
                saveV11Item(db, QStringLiteral("item-%1").arg(i), "gelbooru", QString::number(i + 1),
                            QStringLiteral("https://img4.gelbooru.com/images/aa/bb/%1.jpg")
                                .arg(i, 32, 16, QLatin1Char('0')),
                            1000.0 + i);
            QVERIFY(db.commit());
            db.close(); // empties the write ahead log
        }
        QSqlDatabase::removeDatabase("full-disk");

        bool upgraded = false;
        {
            QSqlDatabase db = store::openConnection(path, "full-disk");
            rlimit before{};
            QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);
            const auto handler = std::signal(SIGXFSZ, SIG_IGN); // the write fails instead
            rlimit full = before;
            full.rlim_cur = 256 * 1024;
            QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
            upgraded = store::migrate(db, &err);
            QCOMPARE(setrlimit(RLIMIT_FSIZE, &before), 0);
            std::signal(SIGXFSZ, handler);
            db.close();
        }
        QSqlDatabase::removeDatabase("full-disk");
        QVERIFY(!upgraded);

        // The next start, with free space.
        {
            QSqlDatabase db = store::openConnection(path, "full-disk");
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QSqlQuery q(db);
            QVERIFY(q.exec("select count(*) from saved_items where posted_at is not null and md5 is "
                           "not null"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 4000);
            q.finish();
            db.close();
        }
        QSqlDatabase::removeDatabase("full-disk");
#endif
    }

    // Schema 18 (G11): an unfinished add goes on with everything it matches, as when it was queued;
    // a removal stays limited to General posts.
    void v18KeepsWhatOlderAddsTake()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion18(db);
            for (const char *row : {"'add1', 'add', 'paused'", "'add2', 'add', 'succeeded'",
                                    "'rem1', 'remove', 'paused'"})
                execOrDie(db, QStringLiteral(
                                  "insert into collection_imports (id, operation, state, "
                                  "destination_kind, source_kind, query, rating, media, sort, "
                                  "random_seed, excluded_ids, page_cursor, added_count, created_at, "
                                  "updated_at, safe) values (%1, 'favorite', 'gelbooru', 'cat', "
                                  "'[]', '[]', 'Newest', 1, '[]', 10, 150, 1, 1, 1)")
                                  .arg(QLatin1String(row)));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QSqlQuery q(db);
            QVERIFY(q.exec("select group_concat(id || safe) from (select * from "
                           "collection_imports order by id)"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("add10,add20,rem11"));
        });
    }

    // Schema 17 (G159): imports from before still have their undo.
    void v17KeepsTheUndoOfOlderImports()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion17(db);
            execOrDie(db,
                      "insert into collection_imports (id, operation, destination_kind, "
                      "source_kind, query, rating, media, sort, random_seed, excluded_ids, "
                      "page_cursor, added_count, state, created_at, updated_at) values "
                      "('old', 'remove', 'favorite', 'gelbooru', 'cat', '[]', '[]', 'Newest', 1, "
                      "'[]', 10, 150, 'queued', 1, 1)");
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QSqlQuery q(db);
            QVERIFY(q.exec("select undo_lost from collection_imports where id = 'old'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }

    // Schema 16 (G53): an unfinished import of Animated images and Videos reads its search from the
    // start, since that search now leaves the still images out and has other pages.
    void v16RestartsImportsOfAnimatedAndVideos()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion16(db);
            const QString both = R"(["Animated images","Videos"])";
            const auto add = [&](const char *id, const char *source, const QString &media,
                                 const char *state) {
                execOrDie(db,
                          "insert into collection_imports (id, operation, destination_kind, "
                          "source_kind, query, rating, media, sort, random_seed, excluded_ids, "
                          "page_cursor, added_count, total, state, created_at, updated_at) values "
                          "(?, 'add', 'favorite', ?, 'cat', '[]', ?, 'Newest', 1, '[]', 10, 150, "
                          "900, ?, 1, 1)",
                          {id, source, media, state});
            };
            add("queued", "gelbooru", both, "queued");
            add("leased", "gelbooru", both, "leased");
            add("paused", "saved-search", R"(["Videos","Animated images"])", "paused");
            add("failed", "gelbooru", both, "failed");
            add("keep-done", "gelbooru", both, "succeeded");
            add("keep-local", "favorites", both, "queued");
            add("keep-videos", "gelbooru", R"(["Videos"])", "queued");
            add("keep-all", "gelbooru", R"(["Images","Animated images","Videos"])", "queued");
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QSqlQuery q(db);
            QVERIFY(q.exec("select id, page_cursor, total, added_count from collection_imports"));
            int rows = 0;
            for (; q.next(); ++rows) {
                const QString id = q.value(0).toString();
                const bool kept = id.startsWith("keep-");
                QVERIFY2(q.value(1).toInt() == (kept ? 10 : 0), qPrintable(id));
                QVERIFY2(q.value(2).isNull() != kept, qPrintable(id));
                QCOMPARE(q.value(3).toInt(), 150);
            }
            QCOMPARE(rows, 8);
        });
    }

    // Schema 14: saved searches gain `multi` and `left_out`; rows keep their content and identity.
    void v14AddsMultiBooruToSavedSearches()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion14(db);
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into saved_searches (id, name, type, query, rating, media, sort, "
                           "posted_from, posted_to, booru, cover_saved, created_at, updated_at) "
                           "values ('s1', 'Sky', 'search', 'sky', '[]', '[]', 'Newest', '', '', "
                           "'rule34.xxx', 0, 1, 2)"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QVERIFY(q.exec("select name, query, booru, multi, left_out, created_at "
                           "from saved_searches where id = 's1'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("Sky"));
            QCOMPARE(q.value(1).toString(), QString("sky"));
            QCOMPARE(q.value(2).toString(), QString("rule34.xxx"));
            QCOMPARE(q.value(3).toInt(), 0);
            QCOMPARE(q.value(4).toString(), QString());
            QCOMPARE(q.value(5).toInt(), 1);
            q.finish();
            // The index has both columns: the same search with Multi-Booru is another row, and
            // the same one twice is refused.
            const QString insert = "insert into saved_searches (id, name, type, query, rating, "
                                   "media, sort, posted_from, posted_to, booru, multi, left_out, "
                                   "cover_saved, created_at, updated_at) values ('%1', 'n', "
                                   "'search', 'sky', '[]', '[]', 'Newest', '', '', 'rule34.xxx', "
                                   "%2, '%3', 0, 1, 2)";
            QVERIFY(q.exec(insert.arg("s2", "1", "")));
            QVERIFY(q.exec(insert.arg("s3", "1", "a.org")));
            QVERIFY(!q.exec(insert.arg("s4", "1", "a.org")));
            QVERIFY(!q.exec(insert.arg("s5", "0", "")));
        });
    }

    // Schema 14: the tag match tables, empty; a tag already known stays as it is.
    void v14AddsTagMatchTables()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion14(db);
            QSqlQuery q(db);
            QVERIFY(!q.exec("select count(*) from tag_matches"));
            QVERIFY(q.exec("insert into source_tags (source, name, category, count, fetched_at) "
                           "values ('rule34.xxx', 'sky', 'general', 7, 9)"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            for (const char *table : {"tag_matches", "tag_evidence", "tag_evidence_posts"}) {
                QVERIFY2(q.exec(QStringLiteral("select count(*) from ") + QLatin1String(table)), table);
                QVERIFY(q.next());
                QCOMPARE(q.value(0).toInt(), 0);
            }
            QVERIFY(q.exec("select category, count, fetched_at from source_tags"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("general"));
            QCOMPARE(q.value(1).toInt(), 7);
            QCOMPARE(q.value(2).toInt(), 9);
            q.finish();
            // One row per booru and name; a miss has no match.
            const QString match = "insert into tag_matches values ('%1', 'sky', NULL, 'missing', 1)";
            QVERIFY(q.exec(match.arg("a.org")));
            QVERIFY(q.exec(match.arg("b.org")));
            QVERIFY(!q.exec(match.arg("a.org")));
            QVERIFY(q.exec("insert into tag_evidence values ('a.org', 'sky', '', 3, 4)"));
            const QString evidence = "insert into tag_evidence (source, name, candidate, posts) "
                                     "values ('a.org', 'sky', 'clouds', 2)";
            QVERIFY(q.exec(evidence));
            QVERIFY(!q.exec(evidence));
            QVERIFY(q.exec("select against from tag_evidence where candidate = 'clouds'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 0);
            q.finish();
            QVERIFY(q.exec("insert into tag_evidence_posts values ('a.org', 'm')"));
            QVERIFY(!q.exec("insert into tag_evidence_posts values ('a.org', 'm')"));
        });
    }

    void tagSafetyTables()
    {
        TestBackend tb;
        QCOMPARE(store::latestVersion(), 18);
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into tag_safety values ('gelbooru', 'hat', 10, 100, 1)"));
            QVERIFY(q.exec("insert into tag_safety_warmup (source, next_page) values ('gelbooru', 0)"));
            QVERIFY(q.exec("select done from tag_safety_warmup"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }

    // Schema 13: checks stored before aliases were caught are forgotten, and the warm-up restarts.
    void v13ForgetsTagChecks()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion13(db);
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into tag_safety values ('gelbooru', 'yuri_sex', 75934, 197854, 1)"));
            QVERIFY(q.exec("insert into tag_safety_warmup values ('gelbooru', 200, 1)"));
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            for (const char *table : {"tag_safety", "tag_safety_warmup"}) {
                QVERIFY(q.exec(QStringLiteral("select count(*) from ") + QLatin1String(table)));
                QVERIFY(q.next());
                QCOMPARE(q.value(0).toInt(), 0);
            }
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
    // G4: purging removed items asks for each original whether another item still uses it
    // (library::unretainedPaths, and the foreign key check of the deleted media row). That may not
    // read the whole library per item: the writer is blocked meanwhile.
    void itemsOfAnOriginalAreFoundByIndex()
    {
        TestBackend tb;
        QString plan;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("explain query plan select 1 from saved_items where media_id = 'x'"));
            while (q.next())
                plan += q.value(3).toString() + QLatin1Char('\n');
        });
        QVERIFY2(plan.contains("SEARCH saved_items"), qPrintable(plan));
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
    // Bug hunt F15: version 11 decodes the HTML entities older saves and legacy imports left in
    // stored tags, and merges the duplicate a decoded re-save of the same post created.
    void version11DecodesTagsAndMergesDuplicates()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            undoVersion11(db);
            const auto exec = [&](const QString &sql, const QVariantList &args = {}) {
                QSqlQuery x(db);
                x.prepare(sql);
                for (const QVariant &a : args)
                    x.addBindValue(a);
                if (!x.exec())
                    qFatal("%s: %s", qPrintable(sql), qPrintable(x.lastError().text()));
            };
            const auto meta = [](const QString &remoteId, const QStringList &tags) {
                backend::library::PostMetadata m;
                m.remoteId = remoteId;
                m.tags = tags;
                m.width = 800;
                m.height = 600;
                m.fileUrl = "https://img4.gelbooru.com/images/aa/bb/" + remoteId + ".jpg";
                m.rating = "general";
                return m;
            };
            // An item as a version-10 library stored it.
            const auto save = [&](const QString &id, qint64 savedAt, const backend::library::PostMetadata &m,
                                  const QVariant &media, const QString &hash = {}) {
                exec("insert into saved_items values (?, ?, 1, ?, ?, 'gelbooru', ?, ?, 'retained')",
                     {id, hash.isEmpty() ? backend::library::metadataHash(m) : hash, savedAt,
                      "s-" + id, m.remoteId, media});
                exec("insert into post_snapshots values (?, ?, ?, 'gelbooru', ?, ?)",
                     {"s-" + id, id, backend::library::snapshotJson(m), m.remoteId, savedAt});
            };
            const QStringList escaped{"girls&#039;_frontline", "solo"};
            const QStringList plain{"girls'_frontline", "solo"};
            exec("insert into media_objects values ('m1', 'h1', 'originals/h1.jpg', 'image/jpeg', 1, 1, 'ready')");
            exec("insert into media_objects values ('m2', 'h2', 'originals/h2.jpg', 'image/jpeg', 1, 1, 'ready')");
            exec("insert into media_objects values ('m3', 'h3', 'originals/h3.jpg', 'image/jpeg', 1, 1, 'ready')");

            // Post 100: saved escaped (older, with its original), then again decoded.
            save("old", 100, meta("100", escaped), "m1");
            exec("insert into albums (id, name, created_at) values ('a1', 'One', 1)");
            exec("insert into albums (id, name, created_at, cover_saved, cover_primary) values "
                 "('a2', 'Two', 1, 1, 'new')");
            exec("insert into album_items values ('a1', 'old', 150)");
            save("new", 200, meta("100", plain), QVariant());
            exec("insert into jobs values ('j-new', 'original', 'new', 'original:new', 'queued', 0, "
                 "null, null, 0, null, 'https://img4.gelbooru.com/images/aa/bb/100.jpg', null)");
            exec("insert into favorites (item_id, favorited_at) values ('new', 210)");
            exec("insert into album_items values ('a1', 'new', 220)");
            exec("insert into album_items values ('a2', 'new', 230)");
            exec("insert into post_notes values ('new', '[]', 240)");
            exec("insert into workspaces (id, name, checkpoint, updated_at, last_accessed_at, "
                 "created_at) values ('w1', 'Main', ?, 0, 0, 0)",
                 {R"({"selected":"new","posts":[{"id":"7","mediaRef":"r:1","tags":["a&amp;b","c"]}]})"});
            // Post 300: escaped only.
            save("solo", 300, meta("300", escaped), QVariant());
            // Post 400: a hash this snapshot did not produce stays.
            save("odd", 400, meta("400", escaped), QVariant(), "not-a-hash");
            // Post 500: escaped and decoded with different originals: both kept.
            save("e", 500, meta("500", escaped), "m2");
            save("f", 600, meta("500", plain), "m3");
            exec("insert into source_tags values ('gelbooru', 'girls&#039;_frontline', 'copyright', 1, 1)");
            exec("insert into source_tags values ('gelbooru', 'girls''_frontline', 'copyright', 2, 2)");
            exec("insert into source_tags values ('gelbooru', 'a&amp;b', 'general', 3, 3)");
            exec("insert into tag_safety values ('gelbooru', 'a&amp;b', 1, 2, 3)");
            exec("insert into collection_imports (id, operation, destination_kind, source_kind, "
                 "query, rating, media, sort, random_seed, excluded_ids, page_cursor, added_count, "
                 "state, created_at, updated_at) values ('i1', 'add', 'favorite', "
                 "'gelbooru-favorites', '', '[]', '[]', 'Newest', 0, '[]', 0, 0, 'paused', 0, 0)");
            exec("insert into favorite_import_entries (import_id, position, post_id, metadata) "
                 "values ('i1', 0, '900', ?)",
                 {backend::library::snapshotJson(meta("900", escaped))});

            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));

            const auto value = [&](const QString &sql) {
                QSqlQuery x(db);
                if (!x.exec(sql) || !x.next())
                    return QVariant();
                return x.value(0);
            };
            const auto tagsOf = [&](const QString &item) {
                QStringList out;
                const QJsonObject s = QJsonDocument::fromJson(
                    value("select s.snapshot from post_snapshots s join saved_items i on i.snapshot_id = s.id "
                          "where i.id = '" + item + "'").toString().toUtf8())
                                          .object();
                for (const QJsonValue &t : s.value("tags").toArray())
                    out << t.toString();
                return out;
            };

            // The older item stays, with the newer one's memberships, notes and cover slot.
            QCOMPARE(value("select count(*) from saved_items where remote_id = '100'").toInt(), 1);
            QCOMPARE(value("select metadata_hash from saved_items where id = 'old'").toString(),
                     backend::library::metadataHash(meta("100", plain)));
            QCOMPARE(value("select media_id from saved_items where id = 'old'").toString(), QString("m1"));
            QCOMPARE(tagsOf("old"), plain);
            QCOMPARE(value("select count(*) from post_snapshots where item_id = 'new'").toInt(), 0);
            // The newer item's snapshot stays, as an older snapshot of the keeper.
            QCOMPARE(value("select count(*) from post_snapshots where item_id = 'old'").toInt(), 2);
            QCOMPARE(value("select favorited_at from favorites where item_id = 'old'").toInt(), 210);
            QCOMPARE(value("select added_at from album_items where album_id = 'a1' and item_id = 'old'").toInt(), 150);
            QCOMPARE(value("select added_at from album_items where album_id = 'a2' and item_id = 'old'").toInt(), 230);
            QCOMPARE(value("select count(*) from album_items where item_id = 'new'").toInt(), 0);
            QCOMPARE(value("select count(*) from post_notes where item_id = 'old'").toInt(), 1);
            QCOMPARE(value("select cover_primary from albums where id = 'a2'").toString(), QString("old"));
            QCOMPARE(value("select count(*) from jobs").toInt(), 0); // the kept item has its original
            const QJsonObject checkpoint =
                QJsonDocument::fromJson(value("select checkpoint from workspaces").toString().toUtf8()).object();
            QCOMPARE(checkpoint.value("selected").toString(), QString("old"));
            QCOMPARE(checkpoint.value("posts").toArray().at(0).toObject().value("tags").toArray().at(0).toString(),
                     QString("a&b"));

            // Post 300 is rehashed; post 400 keeps its unknown hash but gets decoded tags.
            QCOMPARE(tagsOf("solo"), plain);
            QCOMPARE(value("select metadata_hash from saved_items where id = 'solo'").toString(),
                     backend::library::metadataHash(meta("300", plain)));
            QCOMPARE(tagsOf("odd"), plain);
            QCOMPARE(value("select metadata_hash from saved_items where id = 'odd'").toString(), QString("not-a-hash"));
            // Two different originals are never merged, and no media is deleted.
            QCOMPARE(value("select count(*) from saved_items where remote_id = '500'").toInt(), 2);
            QCOMPARE(value("select count(*) from media_objects").toInt(), 3);

            QCOMPARE(value("select group_concat(name, ' ') from (select name from source_tags order by name)").toString(),
                     QString("a&b girls'_frontline"));
            QCOMPARE(value("select count from source_tags where name = 'girls''_frontline'").toInt(), 2);
            // Version 13 forgets the tag checks, decoded or not.
            QCOMPARE(value("select count(*) from tag_safety").toInt(), 0);
            QVERIFY(value("select metadata from favorite_import_entries").toString().contains(
                "\"tags\":[\"girls'_frontline\",\"solo\"]"));

            QVERIFY(q.exec("pragma foreign_key_check"));
            QVERIFY(!q.next());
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

    // Schema 12: md5 and upload date per item.
    void v12FillsMd5AndPostedAt()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion12(db);
            const QString md5 = "0123456789abcdef0123456789ABCDEF";
            saveV11Item(db, "a", "gelbooru", "100",
                        "https://img4.gelbooru.com/images/01/23/" + md5 + ".jpg", 1700000000000.0);
            // Not 32 hex digits, and an archive import's placeholder URL: no md5.
            saveV11Item(db, "b", "gelbooru", "101",
                        "https://img4.gelbooru.com/images/01/23/sample_" + md5 + ".jpg", 5.0);
            saveV11Item(db, "c", "tbib.org", md5, "https://import.panbooru.invalid/tbib.org/" + md5,
                        std::nullopt);
            // Only Gelbooru names files by md5.
            saveV11Item(db, "d", "tbib.org", "7", "https://tbib.org/images/1/" + md5 + ".jpg",
                        std::nullopt);
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QCOMPARE(itemColumn(db, "md5", "a").toString(), md5.toLower());
            QCOMPARE(itemColumn(db, "posted_at", "a").toLongLong(), 1700000000000LL);
            QVERIFY(itemColumn(db, "md5", "b").isNull());
            QCOMPARE(itemColumn(db, "posted_at", "b").toLongLong(), 5LL);
            QVERIFY(itemColumn(db, "md5", "c").isNull());
            QVERIFY(itemColumn(db, "posted_at", "c").isNull());
            QVERIFY(itemColumn(db, "id", "d").isValid());
            QVERIFY(itemColumn(db, "md5", "d").isNull());

            QSqlQuery q(db);
            QVERIFY(q.exec("select id, profile, enabled, is_default, position from boorus"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("gelbooru"));
            QCOMPARE(q.value(1).toString(), QString("{}"));
            QCOMPARE(q.value(2).toInt(), 1);
            QCOMPARE(q.value(3).toInt(), 1);
            QCOMPARE(q.value(4).toInt(), 0);
            QVERIFY(!q.next());
            // Indexed: looking an item up by md5 does not scan the table.
            QVERIFY(q.exec("explain query plan select id from saved_items where md5 = 'x'"));
            QVERIFY(q.next());
            QVERIFY2(q.value(3).toString().contains("saved_items_md5"),
                     qPrintable(q.value(3).toString()));
        });
    }

    void v12EstimatesMissingDates()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion12(db);
            const auto url = [](const QString &id) {
                return "https://img4.gelbooru.com/images/aa/bb/file" + id + ".jpg";
            };
            saveV11Item(db, "i10", "gelbooru", "10", url("10"), 1000.0);
            saveV11Item(db, "i20", "gelbooru", "20", url("20"), std::nullopt);
            saveV11Item(db, "i30", "gelbooru", "30", url("30"), 3000.0);
            // A sampled post is known too: 45 takes the date of sample 40, newer than item 30.
            execOrDie(db, "insert into posted_id_samples values ('gelbooru', 40, 3500)");
            execOrDie(db, "insert into posted_id_samples values ('gelbooru', 50, 9000)");
            saveV11Item(db, "i45", "gelbooru", "45", url("45"), std::nullopt);
            // Older than anything known, and undated on another booru: unknown.
            saveV11Item(db, "i5", "gelbooru", "5", url("5"), std::nullopt);
            saveV11Item(db, "r25", "rule34.xxx", "25", url("r25"), std::nullopt);
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QCOMPARE(itemColumn(db, "posted_at", "i10").toLongLong(), 1000LL);
            QCOMPARE(itemColumn(db, "posted_at", "i20").toLongLong(), 1000LL);
            QCOMPARE(itemColumn(db, "posted_at", "i30").toLongLong(), 3000LL);
            QCOMPARE(itemColumn(db, "posted_at", "i45").toLongLong(), 3500LL);
            QVERIFY(itemColumn(db, "posted_at", "i5").isNull());
            QVERIFY(itemColumn(db, "posted_at", "r25").isNull());
        });
    }

    void v12KeepsSavedSearches()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            undoVersion12(db);
            const QString insert =
                "insert into saved_searches (id, name, type, query, rating, media, sort, "
                "created_at, updated_at%1) values (?, 'n', 'search', 'cat', '[]', '[]', 'Newest', "
                "1, "
                "1%2)";
            execOrDie(db, insert.arg("", ""), {"s1"});
            execOrDie(db,
                      "insert into collection_imports (id, operation, destination_kind, "
                      "source_kind, query, rating, media, sort, random_seed, excluded_ids, "
                      "page_cursor, added_count, state, created_at, updated_at) values ('c1', "
                      "'add', 'favorite', 'gelbooru', 'cat', '[]', '[]', 'Newest', 1, '[]', 0, 0, "
                      "'queued', 1, 1)");
            QString err;
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
            QSqlQuery q(db);
            QVERIFY(q.exec("select booru from saved_searches where id = 's1'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("gelbooru"));
            QVERIFY(q.exec("select booru from collection_imports where id = 'c1'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QString("gelbooru"));
            q.finish();
            // The same search on another booru is another saved search; twice on one is not.
            QSqlQuery x(db);
            x.prepare(insert.arg(", booru", ", ?"));
            x.addBindValue("s2");
            x.addBindValue("rule34.xxx");
            QVERIFY2(x.exec(), qPrintable(x.lastError().text()));
            x.addBindValue("s3");
            x.addBindValue("gelbooru");
            QVERIFY(!x.exec());
        });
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
