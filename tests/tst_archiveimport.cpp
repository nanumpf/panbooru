#include "backend/jobs/archiveimport.h"
#include "jobsfakes.h"
#include "zipbuilder.h"

#include <QCryptographicHash>
#include <QFile>
#include <QProcess>
#include <QtTest>

using namespace panbooru::backend;
using namespace panbooru::backend::jobs;
using namespace jobstest;

namespace
{
QString sha(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QJsonObject itemJson(const QString &remoteId, const QByteArray &bytes, bool favorite, const QStringList &albums)
{
    QJsonArray albumList;
    for (const QString &a : albums)
        albumList.append(a);
    return {{"source", "gelbooru"},
            {"remoteId", remoteId},
            {"tags", QJsonArray{"b", "a"}},
            {"rating", "general"},
            {"width", 640},
            {"height", 480},
            {"byteSize", bytes.size()},
            {"savedAt", 1700000000000.0},
            {"favorite", favorite},
            {"albums", albumList},
            {"originalSha256", bytes.isEmpty() ? QJsonValue() : QJsonValue(sha(bytes))}};
}

QJsonObject manifestJson(const QJsonArray &items, const QList<QByteArray> &files)
{
    QJsonArray list;
    for (const QByteArray &f : files)
        list.append(QJsonObject{{"path", "files/" + sha(f)}, {"sha256", sha(f)}});
    return {{"format", "panbooru-archive-1"}, {"items", items}, {"files", list}};
}

QByteArray body(int n, int size = 3000)
{
    QByteArray b;
    for (int i = 0; i < size; ++i)
        b.append(char('a' + (i * 7 + n) % 26));
    return b;
}

QString writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        qFatal("cannot write %s", qPrintable(path));
    f.write(bytes);
    return path;
}
} // namespace

class TstArchiveImport : public QObject
{
    Q_OBJECT

    static ArchiveImportResult importZip(Backend &b, const QString &zip, bool dryRun = false)
    {
        auto *service = b.service<ArchiveImportService>();
        ArchiveImportResult out;
        bool finished = false;
        service->importArchive(zip, dryRun, service, [&](const ArchiveImportResult &r) {
            out = r;
            finished = true;
        });
        if (!QTest::qWaitFor([&] { return finished; }, 15000))
            qFatal("archive import did not finish");
        return out;
    }

private slots:
    void zipReaderStoredAndDeflated()
    {
        QTemporaryDir dir;
        ZipBuilder zip;
        const QByteArray big = body(1, 200000);
        zip.add("a.txt", "hello", false);
        zip.add("dir/big.bin", big, true);
        zip.add("empty", QByteArray(), false);
        const QString path = writeFile(dir.filePath("t.zip"), zip.finish());

        ZipReader reader;
        QString error;
        QVERIFY2(reader.open(path, &error), qPrintable(error));
        QCOMPARE(reader.entries().size(), 3);
        QByteArray out;
        QVERIFY(reader.readAll(*reader.find("a.txt"), &out, 1000, &error));
        QCOMPARE(out, QByteArray("hello"));
        QVERIFY(reader.readAll(*reader.find("dir/big.bin"), &out, 1 << 20, &error));
        QCOMPARE(out, big);
        QCOMPARE(reader.find("dir/big.bin")->method, quint16(8));
        QVERIFY(reader.readAll(*reader.find("empty"), &out, 10, &error));
        QVERIFY(out.isEmpty());
        QVERIFY(!reader.readAll(*reader.find("dir/big.bin"), &out, 1000, &error)); // over the limit
        QVERIFY(reader.find("missing") == nullptr);
    }

    void zipReaderRejectsDamage()
    {
        QTemporaryDir dir;
        ZipReader reader;
        QString error;
        QVERIFY(!reader.open(writeFile(dir.filePath("junk.zip"), "not a zip at all, just text"), &error));
        QVERIFY(!reader.open(dir.filePath("absent.zip"), &error));

        ZipBuilder zip;
        zip.add("a.bin", body(2, 5000), true);
        QByteArray bytes = zip.finish();
        // Truncated: the end record is gone.
        QVERIFY(!reader.open(writeFile(dir.filePath("cut.zip"), bytes.left(bytes.size() - 30)), &error));
        // A flipped byte inside the compressed data fails inflate or the CRC.
        QByteArray flipped = bytes;
        flipped[60] = char(flipped[60] ^ 0x55);
        QVERIFY(reader.open(writeFile(dir.filePath("flip.zip"), flipped), &error));
        QByteArray out;
        QVERIFY(!reader.readAll(*reader.find("a.bin"), &out, 1 << 20, &error));
        // A stored entry whose bytes no longer match the CRC.
        ZipBuilder stored;
        stored.add("s.bin", "0123456789", false);
        QByteArray sb = stored.finish();
        sb[sb.indexOf("0123456789") + 3] = 'X';
        QVERIFY(reader.open(writeFile(dir.filePath("crc.zip"), sb), &error));
        QVERIFY(!reader.readAll(*reader.find("s.bin"), &out, 100, &error));
        QVERIFY(error.contains("checksum"));
    }

    void zipReaderReadsOtherTools()
    {
        const QString python = QStandardPaths::findExecutable("python3");
        if (python.isEmpty())
            QSKIP("python3 is not available");
        QTemporaryDir dir;
        const QString script = dir.filePath("make.py");
        writeFile(script, "import sys, zipfile\n"
                          "with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:\n"
                          "    z.writestr('manifest.json', 'x' * 100000)\n"
                          "    z.writestr('files/ü.bin', b'bytes' * 10)\n");
        QProcess p;
        p.start(python, {"-I", script, dir.filePath("py.zip")});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitCode(), 0);
        ZipReader reader;
        QString error;
        QVERIFY2(reader.open(dir.filePath("py.zip"), &error), qPrintable(error));
        QByteArray out;
        QVERIFY(reader.readAll(*reader.find("manifest.json"), &out, 1 << 20, &error));
        QCOMPARE(out.size(), 100000);
        QVERIFY(reader.readAll(*reader.find("files/ü.bin"), &out, 1 << 20, &error));
        QCOMPARE(out, QByteArray("bytes").repeated(10));
    }

    void manifestValidation()
    {
        const QByteArray file = body(3);
        const QJsonObject good = manifestJson({itemJson("1", file, true, {})}, {file});
        QString error;
        QVERIFY(parseManifest(good, &error).has_value());

        auto with = [&](const QString &key, const QJsonValue &value) {
            QJsonObject o = good;
            o.insert(key, value);
            return parseManifest(o).has_value();
        };
        QVERIFY(!with("format", "panbooru-archive-2"));
        QVERIFY(!with("credentials", QJsonObject{}));
        QVERIFY(!with("sessions", QJsonArray{}));
        QVERIFY(!with("items", QJsonValue(1)));
        QVERIFY(!with("files", QJsonArray{QJsonObject{{"path", "files/../x"}, {"sha256", sha(file)}}}));
        QVERIFY(!with("files", QJsonArray{QJsonObject{{"path", "files/other"}, {"sha256", sha(file)}}}));
        QVERIFY(!with("files", QJsonArray{QJsonObject{{"path", "files/abc"}, {"sha256", "abc"}}}));
        QJsonObject badItem = itemJson("1", file, true, {});
        badItem.insert("albums", QJsonArray{"  "});
        QVERIFY(!with("items", QJsonArray{badItem}));
        badItem = itemJson("1", file, true, {});
        badItem.insert("favorite", "yes");
        QVERIFY(!with("items", QJsonArray{badItem}));
        badItem = itemJson("1", file, true, {});
        badItem.insert("originalSha256", "NOTHEX");
        QVERIFY(!with("items", QJsonArray{badItem}));
        QCOMPARE(importFileUrl("gelbooru", "a b/1"), QString("https://import.panbooru.invalid/gelbooru/a%20b%2F1"));
    }

    void importsItemsAndOriginals()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;

        const QByteArray f1 = body(1);
        const QByteArray f2 = body(2, 70000);
        const QByteArray f3 = body(3);
        const QByteArray lie = body(4); // declared under f3's hash but the bytes differ
        QJsonArray items;
        items.append(itemJson("101", f1, true, {"Cats", "Best"}));
        items.append(itemJson("102", f2, false, {"Cats"}));
        items.append(itemJson("103", f1, true, {})); // shares f1's bytes
        items.append(itemJson("104", QByteArray(), true, {})); // no bytes at all
        QJsonObject tampered = itemJson("105", f3, true, {});
        items.append(tampered);
        items.append(itemJson("106", body(5), true, {})); // file entry missing from the zip
        items.append(itemJson("107", body(6), false, {})); // nothing to keep it in
        const QJsonObject manifest = manifestJson(items, {f1, f2, f3, body(5), body(6)});

        // A post already saved from Gelbooru with a real URL conflicts with the archive's 999.
        QVERIFY(b.router().call("POST", "/api/library/favorites",
                                QJsonObject{{"remoteId", "999"},
                                            {"tags", QJsonArray{"x"}},
                                            {"width", 1},
                                            {"height", 1},
                                            {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/999.jpg"}}).ok);
        items.append(itemJson("999", f1, true, {}));
        ZipBuilder zip;
        QJsonObject manifest2 = manifest;
        manifest2.insert("items", items);
        zip.add("manifest.json", QJsonDocument(manifest2).toJson(QJsonDocument::Compact), true);
        zip.add("files/" + sha(f1), f1, false);
        zip.add("files/" + sha(f2), f2, true);
        zip.add("files/" + sha(f3), lie, false);
        zip.add("files/" + sha(body(6)), body(6), false);
        const QString path2 = writeFile(data.dir.path() + "/export2.zip", zip.finish());

        // Dry run reports and changes nothing.
        const ArchiveImportResult dry = importZip(b, path2, true);
        QVERIFY2(dry.ok, qPrintable(dry.error));
        QVERIFY(dry.dryRun);
        QCOMPARE(dry.conflicts.size(), 1);
        QCOMPARE(dry.conflicts.at(0).remoteId, QString("999"));
        QStringList missing;
        for (const ArchiveKey &k : dry.missing)
            missing << k.remoteId;
        missing.sort();
        // 104 has no hash, 106 no entry, 107 nothing to keep it in; 105's bytes only fail at import.
        QCOMPARE(missing, (QStringList{"104", "106", "107"}));
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 1);

        QSignalSpy changed(&b, &Backend::changed);
        const ArchiveImportResult r = importZip(b, path2);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 3); // 101, 102, 103
        QCOMPARE(r.existing, 0);
        QCOMPARE(r.originals, 2); // f1 (shared) and f2
        QStringList missingAfter;
        for (const ArchiveKey &k : r.missing)
            missingAfter << k.remoteId;
        missingAfter.sort();
        QCOMPARE(missingAfter, (QStringList{"104", "105", "106", "107"}));
        QCOMPARE(r.conflicts.size(), 1);

        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 3); // 999, 101, 103
        QCOMPARE(scalar(b, "select count(*) from albums").toInt(), 2);
        QCOMPARE(scalar(b, "select count(*) from album_items").toInt(), 3); // 101 in two, 102 in one
        QCOMPARE(scalar(b, "select favorited_at from favorites join saved_items on saved_items.id = "
                           "favorites.item_id where remote_id = '101'").toLongLong(), 1700000000000LL);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id in ('104','105','106','107')").toInt(), 0);
        QCOMPARE(scalar(b, "select count(*) from media_objects where state = 'ready'").toInt(), 2);
        QCOMPARE(scalar(b, "select count(*) from saved_items where media_id is not null").toInt(), 3);
        QCOMPARE(scalar(b, "select count(*) from jobs where state = 'succeeded' and kind = 'original'").toInt(), 3);
        const QString rel =
            scalar(b, "select relative_path from media_objects where content_hash = '" + sha(f2) + "'").toString();
        // Same layout as OriginalStore: originals/ab/cd/<sha256>.<ext>
        QVERIFY(rel.startsWith("originals/" + sha(f2).left(2) + "/" + sha(f2).mid(2, 2) + "/" + sha(f2)));
        QFile stored(b.paths().root + "/" + rel);
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), f2);
        QCOMPARE(scalar(b, "select count(*) from media_objects where content_hash = '" + sha(f3) + "'").toInt(), 0); // the corrupt file was not kept
        QCOMPARE(QDir(b.paths().tmp()).entryList(QDir::Files).size(), 0);   // no temp files left
        bool favorites = false;
        bool albums = false;
        for (const auto &args : changed) {
            favorites |= args.at(0).toString() == "favorites";
            albums |= args.at(0).toString() == "albums";
        }
        QVERIFY(favorites && albums);

        // The same archive again: everything is recognized by its metadata hash.
        const ArchiveImportResult again = importZip(b, path2);
        QVERIFY(again.ok);
        QCOMPARE(again.imported, 0);
        QCOMPARE(again.existing, 3);
        QCOMPARE(again.originals, 0);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 4);
        QCOMPARE(scalar(b, "select count(*) from album_items").toInt(), 3);
        QCOMPARE(scalar(b, "select count(*) from albums").toInt(), 2);

        // Not an archive / bad manifest.
        QVERIFY(!importZip(b, writeFile(data.dir.path() + "/junk.zip", "nope")).ok);
        ZipBuilder wrong;
        wrong.add("manifest.json", QByteArray("{\"format\":\"other\",\"items\":[],\"files\":[]}"));
        const ArchiveImportResult bad = importZip(b, writeFile(data.dir.path() + "/wrong.zip", wrong.finish()));
        QVERIFY(!bad.ok);
        QCOMPARE(bad.error, QString("Archive manifest is invalid"));
    }
};

QTEST_MAIN(TstArchiveImport)
#include "tst_archiveimport.moc"
