#include "backend/library/itemstore.h"
#include "importer.h"
#include "store/dbthread.h"
#include "store/migrations.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

using namespace panbooru;

namespace
{
QString sha(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

void exec(QSqlDatabase &db, const QString &sql, const QVariantList &args = {})
{
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant &a : args)
        q.addBindValue(a);
    if (!q.exec())
        qFatal("%s: %s", qPrintable(sql), qPrintable(q.lastError().text()));
}

const QByteArray kJpeg = "jpeg-bytes-0123456789";
const QByteArray kMp4 = "mp4-bytes-abcdefghij-longer";

/// A tiny legacy data dir: the legacy schema equals the native one plus rows, and originals are
/// stored flat as media/originals/<hash>. With `serverSchema` the database has only what the Node
/// server created (migration 1), none of the columns later native versions added.
void makeLegacy(const QString &dir, bool dropVideo = false, bool corruptVideo = false,
                bool serverSchema = false)
{
    QDir().mkpath(dir + "/db");
    {
        QSqlDatabase db = store::openConnection(dir + "/db/panbooru.sqlite", "legacy-make");
        QString err;
        if (serverSchema) {
            for (const QString &statement :
                 store::migrations().first().sql.split(QStringLiteral(";\n"), Qt::SkipEmptyParts))
                if (!statement.trimmed().isEmpty())
                    exec(db, statement.trimmed());
        } else {
            QVERIFY2(store::migrate(db, &err), qPrintable(err));
        }
        exec(db, "insert into media_objects values (?, ?, ?, 'image/jpeg', ?, 1, 'ready')",
             {"m1", sha(kJpeg), "media/originals/" + sha(kJpeg), kJpeg.size()});
        exec(db, "insert into media_objects values (?, ?, ?, 'video/mp4', ?, 1, 'ready')",
             {"m2", sha(kMp4), "media/originals/" + sha(kMp4), kMp4.size()});
        exec(db, "insert into media_objects values ('m3', null, null, null, null, null, 'pending')");
        for (int i = 1; i <= 3; ++i)
            exec(db,
                 "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                 "source, remote_id, media_id, retention_state) values (?, ?, 1, 100, ?, "
                 "'gelbooru', ?, ?, 'kept')",
                 {QString("i%1").arg(i), QString("hash%1").arg(i), QString("s%1").arg(i),
                  QString::number(i), QString("m%1").arg(i)});
        exec(db, "insert into post_snapshots values ('s1', 'i1', '{}', 'gelbooru', '1', 100)");
        exec(db, "insert into favorites (item_id, favorited_at, imported) values ('i1', 200, 0)");
        exec(db, "insert into albums (id, name, created_at, updated_at) values ('a1', 'Album', 1, 2)");
        exec(db, "insert into album_items values ('a1', 'i2', 300)");
        exec(db, "insert into workspaces (id, name, checkpoint, updated_at, last_accessed_at, created_at) "
                 "values ('w1', 'Main', '{\"version\":1}', 5, 6, 4)");
        exec(db, "insert into source_tags values ('gelbooru', 'cat', 'general', 1, 9)");
        exec(db, "insert into derivatives values ('d1', 'x', 'thumb', 1, 1, 'webp', 'p', 1, null)");
        db.close();
    }
    QSqlDatabase::removeDatabase("legacy-make");
    writeFile(dir + "/media/originals/" + sha(kJpeg), kJpeg);
    if (!dropVideo)
        writeFile(dir + "/media/originals/" + sha(kMp4), corruptVideo ? QByteArray("tampered") : kMp4);
    writeFile(dir + "/media/originals/" + sha("orphan"), "orphan");
}

qint64 nativeCount(const QString &dbPath, const QString &sql)
{
    qint64 value = -1;
    {
        QSqlDatabase db = store::openConnection(dbPath, "native-count", true);
        QSqlQuery q(db);
        if (q.exec(sql) && q.next())
            value = q.value(0).toLongLong();
        db.close();
    }
    QSqlDatabase::removeDatabase("native-count");
    return value;
}
} // namespace

class ImportLegacyTest : public QObject
{
    Q_OBJECT
private slots:
    void importsRowsAndFiles()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));
        QCOMPARE(r.items, 3);
        QCOMPARE(r.filesExpected, 2);
        QCOMPARE(r.filesPresent, 2);
        QCOMPARE(r.orphans, 1);
        QCOMPARE(r.bytesPresent, qint64(kJpeg.size() + kMp4.size()));
        for (const importer::TableCount &c : r.tables) {
            if (c.skipped)
                QCOMPARE(c.table, QString("derivatives"));
            else
                QCOMPARE(c.native, c.legacy);
        }

        const QString db = tmp.path() + "/native/library.sqlite";
        QCOMPARE(nativeCount(db, "select count(*) from derivatives"), 0);
        QCOMPARE(nativeCount(db, "select count(*) from album_items"), 1);
        const QString jpg = tmp.path() + "/native/originals/" +
                            importer::originalRelativePath(sha(kJpeg), "image/jpeg");
        QVERIFY(QFileInfo(jpg).isFile());
        QVERIFY(jpg.contains("/" + sha(kJpeg).left(2) + "/" + sha(kJpeg).mid(2, 2) + "/"));
        QVERIFY(jpg.endsWith(".jpg"));
        QVERIFY(QFileInfo(tmp.path() + "/native/originals/" +
                          importer::originalRelativePath(sha(kMp4), "video/mp4"))
                    .fileName()
                    .endsWith(".mp4"));
        QCOMPARE(nativeCount(db, "select count(*) from media_objects where relative_path = 'originals/" +
                                     importer::originalRelativePath(sha(kJpeg), "image/jpeg") + "'"),
                 1);

        // Refuses to import over an existing library.
        QVERIFY(!importer::run(o, &r, &err));
        QVERIFY(err.contains("already exists"));

        // Verify-only against the native copy.
        importer::Options v = o;
        v.verifyOnly = true;
        QVERIFY(importer::run(v, &r, &err));
        QVERIFY2(r.ok(), qPrintable(importer::format(v, r)));
        QVERIFY(r.checkedNative);

        // The legacy directory was not touched.
        QVERIFY(QFileInfo(tmp.path() + "/legacy/media/originals/" + sha(kJpeg)).isFile());
    }
    // G3: a library the Node server wrote lacks every column the native app added since.
    void importsALibraryTheServerWrote()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy", false, false, true);
        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));
        const QString db = tmp.path() + "/native/library.sqlite";
        QCOMPARE(nativeCount(db, "select count(*) from saved_items"), 3);
        QCOMPARE(nativeCount(db, "select count(*) from favorites"), 1);
        QCOMPARE(nativeCount(db, "select count(*) from workspaces"), 1);
    }
    // G9: --verify-only accepts an import in which the tag decode dropped a row, as the import's
    // own report does.
    void verifyOnlyAcceptsRowsTheTagDecodeDropped()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        {
            QSqlDatabase db = store::openConnection(tmp.path() + "/legacy/db/panbooru.sqlite", "legacy-tags");
            // One tag under its escaped and its plain name: the import keeps the plain one.
            exec(db, "insert into source_tags values ('gelbooru', 'girls&#039;_frontline', 'copyright', 1, 9)");
            exec(db, "insert into source_tags values ('gelbooru', 'girls''_frontline', 'copyright', 1, 9)");
            db.close();
        }
        QSqlDatabase::removeDatabase("legacy-tags");
        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));

        o.verifyOnly = true;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));
    }
    void copiesWhenAsked()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        o.forceCopy = true;
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QCOMPARE(r.filesCopied, 2);
        QCOMPARE(r.filesLinked, 0);
        QVERIFY(r.ok());
    }
    void reportsMissingAndCorruptFiles()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/a", true);
        importer::Options o{tmp.path() + "/a", tmp.path() + "/native-a"};
        importer::Report r;
        QString err;
        QVERIFY(importer::run(o, &r, &err));
        QVERIFY(!r.ok());
        QCOMPARE(r.missing, QStringList{sha(kMp4)});
        QVERIFY(importer::format(o, r).contains("RESULT: FAILED"));

        makeLegacy(tmp.path() + "/b", false, true);
        importer::Options o2{tmp.path() + "/b", tmp.path() + "/native-b"};
        QVERIFY(importer::run(o2, &r, &err));
        QVERIFY(!r.ok());
        QCOMPARE(r.mismatched, QStringList{sha(kMp4)});

        // Verify-only needs no --to and still finds both problems.
        importer::Options v{tmp.path() + "/b", {}};
        v.verifyOnly = true;
        QVERIFY(importer::run(v, &r, &err));
        QCOMPARE(r.mismatched.size(), 1);
        QVERIFY(!QFileInfo::exists(tmp.path() + "/native-x"));
    }
    void decodesEscapedTags()
    {
        // Bug hunt F15: the legacy server stored tags as Gelbooru escaped them. The import decodes
        // them, so a decoded re-save of the post finds the imported item.
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        backend::library::PostMetadata m;
        m.remoteId = "77";
        m.tags = {"girls&#039;_frontline", "solo"};
        m.width = 10;
        m.height = 20;
        m.fileUrl = "https://img4.gelbooru.com/images/aa/bb/77.jpg";
        {
            QSqlDatabase db = store::openConnection(tmp.path() + "/legacy/db/panbooru.sqlite", "legacy-tags");
            exec(db,
                 "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                 "source, remote_id, media_id, retention_state) values ('i77', ?, 1, 100, 's77', "
                 "'gelbooru', '77', null, 'kept')",
                 {backend::library::metadataHash(m)});
            exec(db, "insert into post_snapshots values ('s77', 'i77', ?, 'gelbooru', '77', 100)",
                 {backend::library::snapshotJson(m)});
            exec(db, "insert into source_tags values ('gelbooru', 'girls&#039;_frontline', 'copyright', 1, 9)");
            // The plain name exists too: the escaped row is dropped, which the report must expect.
            exec(db, "insert into source_tags values ('gelbooru', 'girls''_frontline', 'copyright', 1, 9)");
            db.close();
        }
        QSqlDatabase::removeDatabase("legacy-tags");

        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));

        const QString db = tmp.path() + "/native/library.sqlite";
        m.tags = {"girls'_frontline", "solo"};
        QCOMPARE(nativeCount(db, "select count(*) from saved_items where id = 'i77' and metadata_hash = '" +
                                     backend::library::metadataHash(m) + "'"),
                 1);
        QCOMPARE(nativeCount(db, "select count(*) from post_snapshots where snapshot like '%&#039;%'"), 0);
        QCOMPARE(nativeCount(db, "select count(*) from source_tags where name = 'girls''_frontline'"), 1);
        // The legacy library was not touched.
        QCOMPARE(nativeCount(tmp.path() + "/legacy/db/panbooru.sqlite",
                             "select count(*) from post_snapshots where snapshot like '%&#039;%'"),
                 1);
    }
    // Schema 12 ran on the empty library: the copied items get their md5 and upload date.
    void fillsMd5AndUploadDate()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        const QString md5 = "0123456789abcdef0123456789abcdef";
        backend::library::PostMetadata m;
        m.remoteId = "88";
        m.tags = {"solo"};
        m.width = 10;
        m.height = 20;
        m.fileUrl = "https://img4.gelbooru.com/images/01/23/" + md5 + ".png";
        m.postedAt = 1234;
        {
            QSqlDatabase db =
                store::openConnection(tmp.path() + "/legacy/db/panbooru.sqlite", "legacy-md5");
            exec(db,
                 "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                 "source, remote_id, media_id, retention_state) values ('i88', ?, 1, 100, 's88', "
                 "'gelbooru', '88', null, 'kept')",
                 {backend::library::metadataHash(m)});
            exec(db, "insert into post_snapshots values ('s88', 'i88', ?, 'gelbooru', '88', 100)",
                 {backend::library::snapshotJson(m)});
            db.close();
        }
        QSqlDatabase::removeDatabase("legacy-md5");

        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY2(importer::run(o, &r, &err), qPrintable(err));
        QVERIFY2(r.ok(), qPrintable(importer::format(o, r)));
        QCOMPARE(nativeCount(tmp.path() + "/native/library.sqlite",
                             "select count(*) from saved_items where id = 'i88' and md5 = '" + md5 +
                                 "' and posted_at = 1234"),
                 1);
    }
    void refusesActiveWriter()
    {
        QTemporaryDir tmp;
        makeLegacy(tmp.path() + "/legacy");
        writeFile(tmp.path() + "/legacy/db/panbooru.sqlite-wal", "frames");
        importer::Options o{tmp.path() + "/legacy", tmp.path() + "/native"};
        importer::Report r;
        QString err;
        QVERIFY(!importer::run(o, &r, &err));
        QVERIFY(err.contains("in use"));
        QVERIFY(!QFileInfo::exists(tmp.path() + "/native/library.sqlite"));
    }
};

QTEST_MAIN(ImportLegacyTest)
#include "tst_importlegacy.moc"
