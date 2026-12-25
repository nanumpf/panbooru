#include "backend/jobs/backup.h"
#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"
#include "backupcontroller.h"
#include "jobsfakes.h"
#include "svccall.h"

#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QSettings>
#include <QtTest>

#ifdef Q_OS_UNIX
#include <thread>
#include <unistd.h>
#endif

using namespace panbooru::backend;
using namespace panbooru::backend::jobs;
using namespace jobstest;

namespace
{
void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        qFatal("cannot write %s", qPrintable(path));
    f.write(bytes);
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

BackupResult runBackup(Backend &b, const QString &destination)
{
    BackupResult out;
    bool finished = false;
    b.service<BackupService>()->backup(destination, &b, [&](const BackupResult &r) {
        out = r;
        finished = true;
    });
    if (!QTest::qWaitFor([&] { return finished; }, 15000))
        qFatal("backup did not finish");
    return out;
}

/// Opens the library with a fetcher that never answers, so queued originals stay off the network.
std::unique_ptr<Backend> openOffline(const DataDir &data)
{
    auto backend = data.open();
    auto fetcher = std::make_unique<FakeFetcher>();
    fetcher->holdMedia = true;
    backend->setFetcher(std::move(fetcher));
    return backend;
}

#ifdef Q_OS_UNIX
const char *const kRestoreAndDie = "PANBOORU_TEST_RESTORE_AND_DIE";

/// Another process of this test: applies the pending restore of the data folder `root` and ends
/// at once, like a killed app, while the library is moved aside.
int restoreAndDie(const QString &root)
{
    const DataPaths paths{root, root + QStringLiteral("-cache")};
    const QByteArray database = QFile::encodeName(paths.database());
    std::thread([database] {
        while (::access(database.constData(), F_OK) == 0) {
        }
        ::_exit(0);
    }).detach();
    applyPendingRestore(paths);
    return 0;
}
#endif
} // namespace

class TstBackup : public QObject
{
    Q_OBJECT

    /// A library with items, an album, a saved search, and original files of several sizes.
    static void populate(Backend &b)
    {
        for (int i = 0; i < 5; ++i) {
            const QJsonObject post{{"remoteId", QString::number(100 + i)},
                                   {"tags", QJsonArray{"cat"}},
                                   {"width", 1},
                                   {"height", 1},
                                   {"fileUrl", QString("https://img3.gelbooru.com/images/aa/bb/%1.jpg").arg(100 + i)}};
            QVERIFY(svc::addFavorite(svc::be(b), post).ok);
        }
        const Result album = svc::createAlbum(svc::be(b), QJsonObject{{"name", "Keep"}});
        QVERIFY(album.ok);
        exec(b, "insert into album_items (album_id, item_id, added_at) select '" +
                    album.data.toObject().value("id").toString() + "', id, 7 from saved_items limit 2");
        for (int i = 0; i < 4; ++i) {
            const QString hash = QString("%1").arg(i, 64, 10, QChar('a'));
            writeFile(b.paths().originals() + "/" + hash, QByteArray(1000 * (i + 1) + 17, char('a' + i)));
            exec(b, QString("insert into media_objects (id, content_hash, relative_path, mime, byte_size, state) "
                            "values ('m%1', '%2', 'originals/%2', 'image/png', %3, 'ready')")
                        .arg(i)
                        .arg(hash)
                        .arg(1000 * (i + 1) + 17));
        }
        writeFile(b.paths().originals() + "/nested/deeper/file.bin", "nested");
        exec(b, "insert into derivatives (id, source_identity, recipe, width, height, format, relative_path, "
                "byte_size) values ('d1', 'x', 'thumb', 1, 1, 'webp', 'derivatives/x', 1)");
    }

private slots:
    void backupThenRestoreIntoAnEmptyFolder()
    {
        DataDir source;
        QString backupFolder;
        int items = 0;
        {
            auto backend = source.open();
            populate(*backend);
            QTemporaryDir target;
            QSignalSpy progress(backend->service<BackupService>(), &BackupService::progress);

            const BackupResult r = runBackup(*backend, target.path() + "/chosen");
            QVERIFY2(r.ok, qPrintable(r.error));
            QVERIFY(!backend->inMaintenance());
            QCOMPARE(r.originals, 5);
            QVERIFY(r.folder.startsWith(target.path() + "/chosen/Panbooru-backup-"));
            QVERIFY(QFileInfo::exists(r.folder + "/library.sqlite"));
            QCOMPARE(readFile(r.folder + "/originals/nested/deeper/file.bin"), QByteArray("nested"));
            QCOMPARE(progress.size(), 5);
            const QJsonObject manifest = QJsonDocument::fromJson(readFile(r.folder + "/backup.json")).object();
            QCOMPARE(manifest.value("format").toString(), QString("panbooru-backup-1"));
            QCOMPARE(manifest.value("originals").toInt(), 5);
            items = scalar(*backend, "select count(*) from saved_items").toInt();
            QCOMPARE(items, 5);

            // The backup must outlive the temporary folder of this test: move it.
            backupFolder = source.dir.path() + "/kept-backup";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }

        // Restore into an empty data dir, before any Backend opens it.
        DataDir fresh;
        const DataPaths paths = fresh.paths();
        const BackupResult restored = restoreBackup(backupFolder, paths);
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QCOMPARE(restored.originals, 5);
        auto backend = fresh.open();
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), items);
        QCOMPARE(scalar(*backend, "select count(*) from favorites").toInt(), 5);
        QCOMPARE(scalar(*backend, "select count(*) from album_items").toInt(), 2);
        QCOMPARE(scalar(*backend, "select count(*) from albums").toInt(), 1);
        QCOMPARE(scalar(*backend, "select count(*) from derivatives").toInt(), 0);
        const QString hash2 = QString("%1").arg(2, 64, 10, QChar('a'));
        QCOMPARE(readFile(paths.originals() + "/" + hash2), QByteArray(3017, 'c'));
        QCOMPARE(readFile(paths.originals() + "/nested/deeper/file.bin"), QByteArray("nested"));
        QVERIFY(svc::favoriteSuggestions(svc::be(backend), "ca").ok);
    }

    void preferencesTravelWithTheBackup()
    {
        DataDir source;
        QTemporaryDir prefs;
        const QString before = prefs.path() + "/before.ini";
        {
            QSettings s(before, QSettings::IniFormat);
            s.setValue("panbooru-row-height", 230);
            s.setValue("quick/advance", false);
            s.setValue("panbooru-search-pins", QStringList{"rating", "order"});
            // The system's, copied there by a restore of an older backup (G144).
            s.setValue("AppleLocale", "xx_XX");
            s.setValue("NSUserDictionaryReplacementItems", QStringList{"omw"});
        }
        QString backupFolder;
        {
            auto backend = source.open();
            backend->service<BackupService>()->setSettingsSource(
                [before] { return std::make_unique<QSettings>(before, QSettings::IniFormat); });
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY2(r.ok, qPrintable(r.error));
            const QJsonObject saved =
                QJsonDocument::fromJson(readFile(r.folder + "/settings.json")).object();
            QCOMPARE(saved.value("panbooru-row-height").toInt(), 230);
            QCOMPARE(saved.keys(),
                     (QStringList{"panbooru-row-height", "panbooru-search-pins", "quick/advance"}));
            backupFolder = source.dir.path() + "/kept";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        DataDir fresh;
        QSettings after(prefs.path() + "/after.ini", QSettings::IniFormat);
        after.setValue("panbooru-row-height", 150);
        after.setValue("local/only", "kept");
        QVERIFY(restoreBackup(backupFolder, fresh.paths(), &after).ok);
        QCOMPARE(after.value("panbooru-row-height").toInt(), 230);
        QCOMPARE(after.value("quick/advance").toBool(), false);
        QCOMPARE(after.value("panbooru-search-pins").toStringList(), (QStringList{"rating", "order"}));
        QCOMPARE(after.value("local/only").toString(), QString("kept"));
    }

    // G144: backups made before then also hold what macOS keeps for every app. Restoring one skips
    // that, on any system.
    void restoreSkipsTheSystemsPreferences()
    {
        DataDir source;
        const QString backupFolder = source.dir.path() + "/kept";
        {
            auto backend = source.open();
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY2(r.ok, qPrintable(r.error));
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        const QJsonObject own{{"panbooru-row-height", 230},
                              {"panbooru.volume", "0.5"},
                              {"quick/advance", "0"},
                              {"workspace/last", "w"},
                              {"viewer/notes", false},
                              {"viewer/favorites/panelWidth", 400},
                              {"blacklist/collectionsMode", "hide"},
                              {"searchDownload/template", "%id%"}};
        QJsonObject all = own;
        all.insert("AppleLocale", "xx_XX");
        all.insert("NSUserDictionaryReplacementItems", QJsonArray{"omw"});
        all.insert("com/apple/sound/beep/volume", 1);
        all.insert("KeyRepeat", 2);
        {
            QFile f(backupFolder + "/settings.json");
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(all).toJson()) > 0);
        }

        DataDir fresh;
        QTemporaryDir prefs;
        QSettings after(prefs.path() + "/after.ini", QSettings::IniFormat);
        const BackupResult restored = restoreBackup(backupFolder, fresh.paths(), &after);
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QStringList keys = after.allKeys();
        keys.sort();
        QStringList expected = own.keys();
        expected.sort();
        QCOMPARE(keys, expected);
        QCOMPARE(after.value("panbooru-row-height").toInt(), 230);
    }

#ifdef Q_OS_MACOS
    // G144: a backup holds the app's own preferences, not those macOS keeps for every app
    // (languages, text replacements). Only read here: this app never stored any.
    void backupLeavesOutTheSystemsPreferences()
    {
        const QString organization = QCoreApplication::organizationName();
        const QString name = QCoreApplication::applicationName();
        const auto restore = qScopeGuard([&] {
            QCoreApplication::setOrganizationName(organization);
            QCoreApplication::setApplicationName(name);
        });
        QCoreApplication::setOrganizationName("Panbooru-test");
        QCoreApplication::setApplicationName("Backup-without-preferences");
        QVERIFY(QSettings().contains("AppleLocale")); // what must not come along is there
        DataDir source;
        auto backend = source.open();
        QTemporaryDir target;
        const BackupResult r = runBackup(*backend, target.path());
        QVERIFY2(r.ok, qPrintable(r.error));
        const QStringList keys =
            QJsonDocument::fromJson(readFile(r.folder + "/settings.json")).object().keys();
        QVERIFY2(keys.isEmpty(),
                 qPrintable(QString("%1 keys of the system's, AppleLocale %2, text replacements %3")
                                .arg(keys.size())
                                .arg(keys.contains("AppleLocale"))
                                .arg(keys.contains("NSUserDictionaryReplacementItems"))));
    }
#endif

    void restoreRefusesANonEmptyLibrary()
    {
        DataDir source;
        QString backupFolder;
        {
            auto backend = source.open();
            populate(*backend);
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY(r.ok);
            backupFolder = source.dir.path() + "/kept";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        DataDir other;
        {
            auto backend = other.open();
            QVERIFY(svc::createAlbum(svc::be(backend), QJsonObject{{"name", "Mine"}}).ok);
        }
        const BackupResult r = restoreBackup(backupFolder, other.paths());
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains("empty"), qPrintable(r.error));
        // Nothing was touched.
        auto backend = other.open();
        QCOMPARE(scalar(*backend, "select count(*) from albums").toInt(), 1);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 0);

        // Restoring over the library it was made from is refused too.
        backend.reset();
        QVERIFY(!restoreBackup(backupFolder, source.paths()).ok);
        // An empty library that was merely opened and closed is fine.
        DataDir opened;
        opened.open().reset();
        QVERIFY(restoreBackup(backupFolder, opened.paths()).ok);
    }

    void scheduledRestoreReplacesARunningLibrary()
    {
        DataDir source;
        QString backupFolder;
        {
            auto backend = source.open();
            populate(*backend);
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY(r.ok);
            backupFolder = source.dir.path() + "/kept";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        // What the app looks like when Restore is chosen: a workspace, some originals.
        DataDir app;
        {
            auto backend = app.open();
            QVERIFY(runOn(*backend, &panbooru::backend::WorkspaceService::create, QString("Mine"), false).ok);
            writeFile(backend->paths().originals() + "/mine.bin", "mine");

            const BackupResult bad = scheduleRestore(source.dir.path() + "/nope", app.paths());
            QVERIFY(!bad.ok);
            QVERIFY(!restorePending(app.paths()));
            const BackupResult info = scheduleRestore(backupFolder, app.paths());
            QVERIFY2(info.ok, qPrintable(info.error));
            QCOMPARE(info.originals, 5);
            QVERIFY(info.createdAt > 0);
            QVERIFY(restorePending(app.paths()));
        }
        BackupResult restored;
        QVERIFY(applyPendingRestore(app.paths(), &restored));
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QVERIFY(!restorePending(app.paths()));
        QVERIFY(!applyPendingRestore(app.paths())); // once
        QVERIFY(restored.replaced.startsWith(app.paths().root + "/Replaced-library-"));
        QCOMPARE(readFile(restored.replaced + "/originals/mine.bin"), QByteArray("mine"));
        QVERIFY(QFileInfo::exists(restored.replaced + "/library.sqlite"));
        auto backend = app.open();
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 5);
        QCOMPARE(scalar(*backend, "select count(*) from workspaces where name = 'Mine'").toInt(), 0);
        QVERIFY(!QFileInfo::exists(app.paths().originals() + "/mine.bin"));
    }

    void failedScheduledRestoreKeepsTheLibrary()
    {
        DataDir app;
        {
            auto backend = app.open();
            QVERIFY(runOn(*backend, &panbooru::backend::WorkspaceService::create, QString("Mine"), false).ok);
            writeFile(backend->paths().originals() + "/mine.bin", "mine");
        }
        // The backup vanished between scheduling and the restart.
        writeFile(app.paths().root + "/restore-pending.json",
                  QJsonDocument(QJsonObject{{"folder", app.dir.path() + "/gone"}}).toJson());
        BackupResult restored;
        QVERIFY(applyPendingRestore(app.paths(), &restored));
        QVERIFY(!restored.ok);
        QVERIFY(!restored.error.isEmpty());
        QVERIFY(!restorePending(app.paths()));
        QCOMPARE(readFile(app.paths().originals() + "/mine.bin"), QByteArray("mine"));
        QCOMPARE(QDir(app.paths().root).entryList({"Replaced-library-*"}, QDir::Dirs).size(), 0);
        auto backend = app.open();
        QCOMPARE(scalar(*backend, "select count(*) from workspaces where name = 'Mine'").toInt(), 1);
    }

    // G2: `originals` can be a folder that cannot be renamed (a mount point, or no write
    // permission on the folder itself). The restore then stops, and nothing is deleted.
    void restoreThatCannotMoveOriginalsKeepsThem()
    {
#ifndef Q_OS_UNIX
        QSKIP("Needs Unix permissions");
#else
        if (::geteuid() == 0)
            QSKIP("Permissions do not stop root");
        DataDir app;
        const QString originals = app.paths().originals();
        const QString mine = originals + "/ab/cd/mine.bin";
        {
            auto backend = app.open();
            backend->setFetcher(std::make_unique<FakeFetcher>());
            populate(*backend);
            writeFile(mine, "mine");
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY2(r.ok, qPrintable(r.error));
            QVERIFY(QDir().rename(r.folder, app.dir.path() + "/kept"));
            QVERIFY(scheduleRestore(app.dir.path() + "/kept", app.paths()).ok);
        }
        const auto writable = QFile::permissions(originals);
        QVERIFY(QFile::setPermissions(originals, QFile::ReadOwner | QFile::ExeOwner));
        BackupResult restored;
        const bool applied = applyPendingRestore(app.paths(), &restored);
        QFile::setPermissions(originals, writable);
        QVERIFY(applied);
        QVERIFY(!restored.ok);
        QVERIFY2(restored.error.contains("could not be moved aside"), qPrintable(restored.error));
        QCOMPARE(readFile(mine), QByteArray("mine"));
#endif
    }

    // G5: the app ends (killed, power loss) while a scheduled restore replaces the library. The
    // next start has the previous library or the restored one, never an empty one.
    void interruptedRestoreNeverLeavesAnEmptyLibrary()
    {
#ifndef Q_OS_UNIX
        QSKIP("Needs a second process");
#else
        DataDir source;
        const QString backupFolder = source.dir.path() + "/kept";
        {
            auto backend = source.open();
            backend->setFetcher(std::make_unique<FakeFetcher>());
            populate(*backend);
            for (int i = 0; i < 500; ++i) // the copy takes a while
                writeFile(backend->paths().originals() + QString("/many/%1.bin").arg(i), "bytes");
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY2(r.ok, qPrintable(r.error));
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        DataDir app;
        {
            auto backend = app.open();
            QVERIFY(runOn(*backend, &panbooru::backend::WorkspaceService::create, QString("Mine"), false).ok);
            QVERIFY(scheduleRestore(backupFolder, app.paths()).ok);
        }
        QProcess process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(kRestoreAndDie, app.paths().root);
        process.setProcessEnvironment(environment);
        process.start(QCoreApplication::applicationFilePath(), QStringList());
        QVERIFY(process.waitForFinished(60000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);

        // The next start, as main.cpp does it: the previous library is back and the failure is
        // reported; the restore is not tried again.
        QVERIFY(restorePending(app.paths()));
        BackupResult outcome;
        QVERIFY(applyPendingRestore(app.paths(), &outcome));
        QVERIFY(!outcome.ok);
        QVERIFY2(outcome.error.contains("closed before"), qPrintable(outcome.error));
        QCOMPARE(outcome.replaced, QString());
        QVERIFY(!restorePending(app.paths()));
        QCOMPARE(QDir(app.paths().root).entryList({"Replaced-library-*"}, QDir::Dirs), QStringList());
        auto backend = app.open();
        QCOMPARE(scalar(*backend, "select count(*) from workspaces where name = 'Mine'").toInt(), 1);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 0);
        QVERIFY(QDir(app.paths().originals()).isEmpty());
#endif
    }

    // G5: the same at points the test above cannot time: while the library is moved aside, while
    // the backup is copied, and while the library is being put back.
    void interruptedRestoreIsUndone_data()
    {
        QTest::addColumn<QStringList>("moved");  // in the Replaced-library folder
        QTest::addColumn<QStringList>("copied"); // written by the restore
        QTest::newRow("nothing moved") << QStringList() << QStringList();
        QTest::newRow("half moved") << QStringList{"library.sqlite"} << QStringList();
        QTest::newRow("half copied") << QStringList{"library.sqlite", "originals"}
                                     << QStringList{"originals"};
        QTest::newRow("all copied") << QStringList{"library.sqlite", "originals"}
                                    << QStringList{"originals", "library.sqlite", "library.sqlite-wal"};
        QTest::newRow("half back") << QStringList{"originals"} << QStringList{"originals"};
    }
    void interruptedRestoreIsUndone()
    {
        QFETCH(QStringList, moved);
        QFETCH(QStringList, copied);
        DataDir app;
        const QString root = app.paths().root;
        const auto put = [](const QString &folder, const QString &entry, const QByteArray &bytes) {
            writeFile(folder + "/" + entry + (entry == "originals" ? "/ab/a.bin" : ""), bytes);
        };
        for (const QString &entry : {QString("library.sqlite"), QString("originals")})
            put(moved.contains(entry) ? root + "/Replaced-library-x" : root, entry, "mine");
        QDir().mkpath(root + "/Replaced-library-x");
        for (const QString &entry : std::as_const(copied))
            put(root, entry, "backup");
        writeFile(root + "/restore-pending.json",
                  "{\"folder\": \"/nowhere\", \"aside\": \"Replaced-library-x\", "
                  "\"entries\": [\"library.sqlite\", \"originals\"]}");
        BackupResult outcome;
        QVERIFY(applyPendingRestore(app.paths(), &outcome));
        QVERIFY(!outcome.ok);
        QCOMPARE(outcome.replaced, QString());
        QCOMPARE(readFile(root + "/library.sqlite"), QByteArray("mine"));
        QCOMPARE(readFile(root + "/originals/ab/a.bin"), QByteArray("mine"));
        QVERIFY(!QFileInfo::exists(root + "/library.sqlite-wal"));
        QVERIFY(!QFileInfo::exists(root + "/Replaced-library-x"));
        QVERIFY(!restorePending(app.paths()));
    }

    void restoreRefusesNewerSchemasAndDamage()
    {
        DataDir source;
        QString backupFolder;
        {
            auto backend = source.open();
            populate(*backend);
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY(r.ok);
            backupFolder = source.dir.path() + "/kept";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        QVERIFY(!restoreBackup(source.dir.path() + "/nothing", DataDir().paths()).ok);

        // Newer schema: described in backup.json.
        QJsonObject manifest = QJsonDocument::fromJson(readFile(backupFolder + "/backup.json")).object();
        QJsonObject newer = manifest;
        newer.insert("schemaVersion", 999);
        writeFile(backupFolder + "/backup.json", QJsonDocument(newer).toJson());
        DataDir a;
        const BackupResult tooNew = restoreBackup(backupFolder, a.paths());
        QVERIFY(!tooNew.ok);
        QVERIFY2(tooNew.error.contains("newer"), qPrintable(tooNew.error));
        QVERIFY(!QFileInfo::exists(a.paths().database()));

        // Newer schema inside the database itself.
        writeFile(backupFolder + "/backup.json", QJsonDocument(manifest).toJson());
        {
            const QString db = backupFolder + "/library.sqlite";
            QSqlDatabase conn = QSqlDatabase::addDatabase("QSQLITE", "tamper");
            conn.setDatabaseName(db);
            QVERIFY(conn.open());
            QSqlQuery(conn).exec("insert into schema_migrations (version, applied_at, checksum) values (999, 1, 'x')");
            conn.close();
        }
        QSqlDatabase::removeDatabase("tamper");
        DataDir b;
        const BackupResult dbNew = restoreBackup(backupFolder, b.paths());
        QVERIFY(!dbNew.ok);
        QVERIFY2(dbNew.error.contains("newer"), qPrintable(dbNew.error));

        // No database at all.
        QFile::remove(backupFolder + "/library.sqlite");
        QVERIFY(!restoreBackup(backupFolder, DataDir().paths()).ok);
    }

    void restoreNeedsEveryOriginal()
    {
        DataDir source;
        QString backupFolder;
        {
            auto backend = source.open();
            populate(*backend);
            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY(r.ok);
            backupFolder = source.dir.path() + "/kept";
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        QVERIFY(QFile::remove(backupFolder + "/originals/nested/deeper/file.bin"));
        DataDir fresh;
        const BackupResult r = restoreBackup(backupFolder, fresh.paths());
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains("incomplete"), qPrintable(r.error));
        QVERIFY(!QFileInfo::exists(fresh.paths().database())); // the library only appears when complete
    }

    void writesAreBlockedWhileItRuns()
    {
        DataDir source;
        auto backend = source.open();
        populate(*backend);
        QTemporaryDir target;
        BackupResult out;
        bool finished = false;
        backend->service<BackupService>()->backup(target.path(), backend.get(), [&](const BackupResult &r) {
            out = r;
            finished = true;
        });
        QVERIFY(backend->inMaintenance());
        // A mutation answers at once with 503; reads still work.
        Result blocked;
        backend->service<AlbumService>()->createAlbum("Late", [&](const Result &r) { blocked = r; });
        QCOMPARE(blocked.code, QString("UNAVAILABLE"));
        // A second backup is refused while the first runs.
        BackupResult second;
        bool secondDone = false;
        backend->service<BackupService>()->backup(target.path(), backend.get(), [&](const BackupResult &r) {
            second = r;
            secondDone = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(secondDone, 5000);
        QVERIFY(!second.ok);
        QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
        QVERIFY(out.ok);
        QVERIFY(!backend->inMaintenance());
        QVERIFY(svc::createAlbum(svc::be(backend), QJsonObject{{"name", "After"}}).ok);
        QCOMPARE(scalar(*backend, "select count(*) from albums where name = 'Late'").toInt(), 0);
    }

    // G117: the small preview of a chosen album cover outlives its post (docs/spec
    // Panbooru-Specification.md, backup: "cover previews whose originals were cleaned cannot be
    // regenerated and must be backed up").
    void coverOfARemovedPostSurvivesTheRestore()
    {
        const auto cover = [](Backend &b, const QString &album) {
            return svc::album(b, album).data.toObject().value("cover").toObject()
                .value("slots").toArray().first().toObject().value("src").toString();
        };
        DataDir source;
        const QString backupFolder = source.dir.path() + "/kept";
        QString album, item, before, preview;
        QByteArray pixels;
        {
            auto backend = source.open();
            auto fake = std::make_unique<FakeFetcher>();
            fake->holdMedia = true;
            backend->setFetcher(std::move(fake));
            album = svc::createAlbum(*backend, QJsonObject{{"name", "Cats"}})
                        .data.toObject().value("id").toString();
            const Result added = svc::addAlbumItem(
                *backend, album,
                QJsonObject{{"remoteId", "7"},
                            {"tags", QJsonArray{"cat"}},
                            {"width", 64},
                            {"height", 64},
                            {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/7.png"}});
            QVERIFY2(added.ok, qPrintable(added.message));
            item = scalar(*backend, "select id from saved_items").toString();
            QImage image(64, 64, QImage::Format_RGB32);
            image.fill(Qt::darkCyan);
            QVERIFY(image.save(backend->paths().originals() + "/seven.png"));
            exec(*backend, "insert into media_objects (id, content_hash, relative_path, mime, byte_size, "
                           "state) values ('m', 'seven', 'originals/seven.png', 'image/png', 1, 'ready')");
            exec(*backend, "update saved_items set media_id = 'm'");
            QVERIFY(svc::albumCover(*backend, album, QJsonArray{item, QJsonValue(), QJsonValue(), QJsonValue()}).ok);
            const auto previews = [&] {
                return QDir(backend->paths().coverPreviews()).entryList({item + ".*"}, QDir::Files);
            };
            QTRY_COMPARE(previews().size(), 1);

            // The post leaves the album, and the time to undo that passes.
            QVERIFY(svc::removeAlbumItem(*backend, album, item).ok);
            exec(*backend, "update removal_actions set expires_at = 1");
            QCOMPARE(svc::currentRemoval(*backend), QString());
            QCOMPARE(scalar(*backend, "select count(*) from saved_items").toInt(), 0);
            QCOMPARE(previews().size(), 1);
            before = cover(*backend, album);
            QCOMPARE(before, "/api/library/cover-previews/" + item);
            preview = previews().constFirst();
            pixels = readFile(backend->paths().coverPreviews() + "/" + preview);
            QVERIFY(!pixels.isEmpty());

            QTemporaryDir target;
            const BackupResult r = runBackup(*backend, target.path());
            QVERIFY2(r.ok, qPrintable(r.error));
            QCOMPARE(r.originals, 0); // the previews are counted on their own
            QCOMPARE(r.coverPreviews, 1);
            QVERIFY(QDir().rename(r.folder, backupFolder));
        }
        DataDir fresh;
        const BackupResult restored = restoreBackup(backupFolder, fresh.paths());
        QVERIFY2(restored.ok, qPrintable(restored.error));
        auto backend = fresh.open();
        QCOMPARE(scalar(*backend, "select cover_primary from albums").toString(), item);
        const QString after = cover(*backend, album);
        QVERIFY2(!after.isEmpty(), "The restored album has no picture for its cover");
        QVERIFY(after == before);
        QCOMPARE(readFile(backend->paths().coverPreviews() + "/" + preview), pixels);

        // A preview the backup's description counts must be there, and must be a file of its own.
        const QString stored = backupFolder + "/cover-previews/" + preview;
        const QString outside = source.dir.path() + "/outside";
        QVERIFY(QFile::rename(stored, outside) && QFile::link(outside, stored));
        DataDir partial;
        QVERIFY(!restoreBackup(backupFolder, partial.paths()).ok);

        // A backup made before previews were part of it still restores.
        QVERIFY(QDir(backupFolder + "/cover-previews").removeRecursively());
        QJsonObject manifest =
            QJsonDocument::fromJson(readFile(backupFolder + "/backup.json")).object();
        manifest.remove("coverPreviews");
        writeFile(backupFolder + "/backup.json", QJsonDocument(manifest).toJson());
        DataDir older;
        const BackupResult old = restoreBackup(backupFolder, older.paths());
        QVERIFY2(old.ok, qPrintable(old.error));
    }

    void failedBackupLeavesNothingBehindAndReleasesTheLock()
    {
        DataDir source;
        auto backend = source.open();
        populate(*backend);
        // The destination is a file, not a folder.
        QTemporaryDir target;
        writeFile(target.path() + "/file", "x");
        const BackupResult r = runBackup(*backend, target.path() + "/file");
        QVERIFY(!r.ok);
        QVERIFY(!backend->inMaintenance());
    }

    // G91: asking for the open removal (the app does after every library change, e.g. a download
    // that ends) must not purge an expired one while a backup runs: the backup has listed the
    // originals and fails when one is gone.
    void expiredRemovalWaitsForTheBackup()
    {
        DataDir source;
        auto backend = openOffline(source);
        populate(*backend);
        const QString item =
            scalar(*backend, "select id from saved_items where id not in (select item_id from "
                             "album_items) limit 1").toString();
        exec(*backend, "update saved_items set media_id = 'm3' where id = '" + item + "'");
        const QString original =
            backend->paths().originals() + "/" + QString("%1").arg(3, 64, 10, QChar('a'));
        QVERIFY(QFileInfo::exists(original));
        QVERIFY(svc::removeFavorite(svc::be(backend), item).ok);
        exec(*backend, "update removal_actions set expires_at = 1");

        QTemporaryDir target;
        BackupResult out;
        bool finished = false;
        backend->service<BackupService>()->backup(target.path(), backend.get(), [&](const BackupResult &r) {
            out = r;
            finished = true;
        });
        QVERIFY(backend->inMaintenance());
        bool answered = false;
        backend->service<library::ItemService>()->currentRemoval([&](const Result &r) { answered = r.ok; });
        QTRY_VERIFY_WITH_TIMEOUT(answered && finished, 15000);
        QCOMPARE(scalar(*backend, "select count(*) from saved_items where id = '" + item + "'").toInt(), 1);
        QVERIFY(QFileInfo::exists(original));
        QVERIFY2(out.ok, qPrintable(out.error));

        // Afterwards it is purged as usual.
        QVERIFY(svc::currentRemoval(svc::be(backend)).isEmpty());
        QVERIFY(!QFileInfo::exists(original));
    }

    // G94: a backup cut short by quitting leaves no folder that looks like a backup but can't be
    // restored.
    void quittingLeavesNoPartialBackup_data()
    {
        QTest::addColumn<bool>("copying");
        QTest::newRow("while the database is copied") << false;
        QTest::newRow("while originals are copied") << true;
    }
    void quittingLeavesNoPartialBackup()
    {
        QFETCH(bool, copying);
        DataDir source;
        auto backend = openOffline(source);
        populate(*backend);
        if (copying)
            for (int i = 0; i < 3000; ++i)
                writeFile(backend->paths().originals() + QString("/many/%1").arg(i), "x");
        QTemporaryDir target;
        bool started = false;
        connect(backend->service<BackupService>(), &BackupService::progress, this,
                [&] { started = true; });
        backend->service<BackupService>()->backup(target.path(), backend.get(), [](const BackupResult &) {});
        if (copying)
            QTRY_VERIFY_WITH_TIMEOUT(started, 15000);
        backend.reset();
        for (const QFileInfo &left :
             QDir(target.path()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const BackupResult r = inspectBackup(left.filePath());
            QVERIFY2(r.ok, qPrintable(left.fileName() + " was left behind: " + r.error));
        }
    }

    // G95: the Settings page (and its BackupController) goes away when the user opens another
    // page. Its reply must go with it: the controller's callback uses the controller.
    void replyIsDroppedWithItsContext()
    {
        DataDir source;
        auto backend = openOffline(source);
        populate(*backend);
        QTemporaryDir target;
        auto *service = backend->service<BackupService>();
        auto page = std::make_unique<QObject>();
        bool called = false;
        service->backup(target.path(), page.get(), [&](const BackupResult &) { called = true; });
        page.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!service->running(), 15000);
        QCoreApplication::processEvents(); // the reply is posted as the run ends
        QTest::qWait(0);
        QVERIFY(!called);
    }

    // G95: a Settings page opened while a backup runs shows it, and is usable once it ended.
    void pageOpenedDuringABackupSeesItEnd()
    {
        DataDir source;
        auto backend = openOffline(source);
        populate(*backend);
        QTemporaryDir target;
        auto *service = backend->service<BackupService>();
        service->backup(target.path(), backend.get(), [](const BackupResult &) {});
        BackupController page(backend.get());
        QCOMPARE(page.phase(), QString("backup"));
        QTRY_VERIFY_WITH_TIMEOUT(!service->running(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!page.busy(), 1000);
        QVERIFY2(inspectBackup(page.lastBackup()).ok, qPrintable(page.lastBackup()));
    }
};

int main(int argc, char **argv)
{
#ifdef Q_OS_UNIX
    if (qEnvironmentVariableIsSet(kRestoreAndDie)) {
        QCoreApplication app(argc, argv);
        return restoreAndDie(qEnvironmentVariable(kRestoreAndDie));
    }
#endif
    QGuiApplication app(argc, argv);
    TstBackup test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}
#include "tst_backup.moc"
