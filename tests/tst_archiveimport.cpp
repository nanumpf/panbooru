#include "backend/jobs/archiveimport.h"
#include "core/downloadmanifest.h"
#include "core/embedxmp.h"
#include "jobsfakes.h"
#include "svccall.h"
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

/// A Panbooru download folder: `<id>.bin` per post (bytes `body(id)`) and `.panbooru.json`.
QString downloadFolder(const QString &path, const QList<int> &ids, const QString &name = "blue_sky",
                       const QHash<int, QString> &ratings = {}, const QHash<int, QString> &files = {},
                       const QString &source = "gelbooru")
{
    QDir().mkpath(path);
    panbooru::core::DownloadManifest m;
    m.name = name;
    m.search = QJsonObject{{"source", "gelbooru"}, {"query", name}};
    for (int id : ids) {
        const QByteArray bytes = body(id);
        panbooru::core::DownloadedPost p;
        p.source = source;
        p.id = QString::number(id);
        p.md5 = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex());
        p.sha256 = sha(bytes);
        p.mime = "image/jpeg";
        p.rating = ratings.value(id, "general");
        p.width = 640;
        p.height = 480;
        p.size = bytes.size();
        p.tags = {{"artist", {"kantoku"}}, {"general", {"blue_sky", "cloud"}}};
        p.file = files.value(id, QString::number(id) + ".bin");
        if (!files.contains(id))
            writeFile(path + "/" + p.file, bytes);
        m.posts.append(p);
    }
    writeFile(path + "/" + panbooru::core::kDownloadManifestFile, panbooru::core::downloadManifestJson(m));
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

    static ArchiveImportResult importFolder(Backend &b, const QString &folder, const QString &destination,
                                            const QString &album = "blue_sky")
    {
        auto *service = b.service<ArchiveImportService>();
        ArchiveImportResult out;
        bool finished = false;
        service->importDownloadFolder(folder, destination, album, service, [&](const ArchiveImportResult &r) {
            out = r;
            finished = true;
        });
        if (!QTest::qWaitFor([&] { return finished; }, 15000))
            qFatal("download folder import did not finish");
        return out;
    }
    static DownloadFolderPreview previewFolder(Backend &b, const QString &folder)
    {
        auto *service = b.service<ArchiveImportService>();
        DownloadFolderPreview out;
        bool finished = false;
        service->previewDownloadFolder(folder, service, [&](const DownloadFolderPreview &r) {
            out = r;
            finished = true;
        });
        if (!QTest::qWaitFor([&] { return finished; }, 15000))
            qFatal("download folder preview did not finish");
        return out;
    }

private slots:
    void downloadFolderIntoAlbum()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = downloadFolder(data.dir.path() + "/dl", {1, 2, 3});
        const ArchiveImportResult r = importFolder(b, folder, "album");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 3);
        QCOMPARE(r.skipped, 0);
        QCOMPARE(r.originals, 3);
        QCOMPARE(scalar(b, "select count(*) from albums where name = 'blue_sky'").toInt(), 1);
        QCOMPARE(scalar(b, "select count(*) from album_items").toInt(), 3);
        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 0);
        for (int id : {1, 2, 3}) {
            const QString hash = scalar(b, QStringLiteral("select mo.content_hash from saved_items si join media_objects mo "
                                                          "on mo.id = si.media_id where si.remote_id = '%1' and "
                                                          "mo.state = 'ready'").arg(id)).toString();
            QCOMPARE(hash, sha(body(id)));
        }
        const QString tags = scalar(b, "select ps.snapshot from saved_items si join post_snapshots ps on ps.id = "
                                       "si.snapshot_id where si.remote_id = '1'").toString();
        QVERIFY2(tags.contains("kantoku") && tags.contains("cloud"), qPrintable(tags));
    }

    void downloadFolderWithEmbeddedTags()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = data.dir.path() + "/embedded";
        QDir().mkpath(folder);
        // SOI, a JFIF APP0, SOS, scan data, EOI.
        const QByteArray original = QByteArray("\xff\xd8\xff\xe0\x00\x06JFIF\xff\xda\x00\x02\x12\x34\xff\xd9", 18);
        panbooru::core::DownloadedPost p;
        p.id = "7";
        p.md5 = QString::fromLatin1(QCryptographicHash::hash(original, QCryptographicHash::Md5).toHex());
        p.sha256 = sha(original);
        p.mime = "image/jpeg";
        p.rating = "general";
        p.size = original.size();
        p.tags = {{"general", {"blue_sky"}}};
        p.file = "7.jpg";
        p.embedded = true;
        const auto embedded = panbooru::core::embedXmp(original, panbooru::core::xmpPacket(p));
        QVERIFY(embedded);
        writeFile(folder + "/7.jpg", *embedded);
        panbooru::core::DownloadManifest m;
        m.name = "embedded";
        m.posts = {p};
        writeFile(folder + "/" + panbooru::core::kDownloadManifestFile, panbooru::core::downloadManifestJson(m));
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 1);
        QCOMPARE(r.skipped, 0);
        const QString rel = scalar(b, "select mo.relative_path from saved_items si join media_objects mo on mo.id = "
                                      "si.media_id where si.remote_id = '7'").toString();
        QFile stored(data.paths().root + "/" + rel);
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), original);
    }

    void downloadFolderWithEmbeddedMp4()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = data.dir.path() + "/embedded-mp4";
        QDir().mkpath(folder);
        // ftyp, moov, mdat.
        const QByteArray original = QByteArray("\x00\x00\x00\x10" "ftypisom\x00\x00\x02\x00"
                                               "\x00\x00\x00\x08moov"
                                               "\x00\x00\x00\x0cmdat\x11\x22\x33\x44", 36);
        panbooru::core::DownloadedPost p;
        p.id = "8";
        p.md5 = QString::fromLatin1(QCryptographicHash::hash(original, QCryptographicHash::Md5).toHex());
        p.sha256 = sha(original);
        p.mime = "video/mp4";
        p.rating = "general";
        p.size = original.size();
        p.tags = {{"general", {"blue_sky"}}};
        p.file = "8.mp4";
        p.embedded = true;
        const auto embedded = panbooru::core::embedXmp(original, panbooru::core::xmpPacket(p));
        QVERIFY(embedded);
        writeFile(folder + "/8.mp4", *embedded);
        panbooru::core::DownloadManifest m;
        m.name = "embedded";
        m.posts = {p};
        writeFile(folder + "/" + panbooru::core::kDownloadManifestFile, panbooru::core::downloadManifestJson(m));
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 1);
        const QString rel = scalar(b, "select mo.relative_path from saved_items si join media_objects mo on mo.id = "
                                      "si.media_id where si.remote_id = '8'").toString();
        QFile stored(data.paths().root + "/" + rel);
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), original);
    }

    void downloadFolderIntoFavorites()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const ArchiveImportResult r = importFolder(b, downloadFolder(data.dir.path() + "/fav", {1, 2}), "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 2);
        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 2);
        QCOMPARE(scalar(b, "select count(*) from albums").toInt(), 0);
    }

    void downloadFolderMissingAndCorrupt()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = downloadFolder(data.dir.path() + "/broken", {1, 2, 3});
        QVERIFY(QFile::remove(folder + "/2.bin"));
        writeFile(folder + "/3.bin", body(99));
        const ArchiveImportResult r = importFolder(b, folder, "album");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 1);
        QCOMPARE(r.skipped, 2);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 1);
    }

    void downloadFolderTwiceMerges()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = downloadFolder(data.dir.path() + "/twice", {1, 2, 3});
        QCOMPARE(importFolder(b, folder, "album").imported, 3);
        const ArchiveImportResult again = importFolder(b, folder, "album");
        QVERIFY(again.ok);
        QCOMPARE(again.imported, 0);
        QCOMPARE(again.existing, 3);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 3);
        QCOMPARE(scalar(b, "select count(*) from album_items").toInt(), 3);
    }

    void downloadFolderMergesIntoSavedPost()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        // Saved from Gelbooru (a real file URL, so other metadata than an import would have).
        QVERIFY(svc::addFavorite(svc::be(b), QJsonObject{{"remoteId", "2"},
                                                         {"tags", QJsonArray{"x"}},
                                                         {"width", 1},
                                                         {"height", 1},
                                                         {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/2.jpg"}})
                    .ok);
        const ArchiveImportResult r = importFolder(b, downloadFolder(data.dir.path() + "/merge", {1, 2}), "album");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 1);
        QCOMPARE(r.existing, 1);
        QCOMPARE(r.skipped, 0);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id = '2'").toInt(), 1);
        QCOMPARE(scalar(b, "select count(*) from album_items ai join saved_items si on si.id = ai.item_id "
                           "where si.remote_id = '2'").toInt(), 1);
    }

    // G6: the same file saved from another booru is the same item (multi-booru design, "Post
    // identity"): a folder downloaded from Safebooru joins the post saved from Gelbooru.
    void downloadFolderJoinsTheSameFileOfAnotherBooru()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        b.setFetcher(std::make_unique<FakeFetcher>());
        const QString md5 =
            QString::fromLatin1(QCryptographicHash::hash(body(1), QCryptographicHash::Md5).toHex());
        QVERIFY(svc::addFavorite(svc::be(b), QJsonObject{{"remoteId", "900"},
                                                         {"tags", QJsonArray{"x"}},
                                                         {"width", 640},
                                                         {"height", 480},
                                                         {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/" + md5 + ".jpg"}})
                    .ok);
        const QString folder =
            downloadFolder(data.dir.path() + "/other", {1}, "blue_sky", {}, {}, "safebooru.org");
        const DownloadFolderPreview p = previewFolder(b, folder);
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.skipped, 0);
        QCOMPARE(scalar(b, "select count(*) from favorites").toInt(), 1);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(r.imported, 0);
        QCOMPARE(r.existing, 1);
        QCOMPARE(p.existing, 1);
        // A new item knows its md5 at once, also from a booru whose files are not named by it.
        QVERIFY(importFolder(b, downloadFolder(data.dir.path() + "/new", {2}, "blue_sky", {}, {}, "safebooru.org"),
                             "favorites")
                    .ok);
        QCOMPARE(scalar(b, "select md5 from saved_items where source = 'safebooru.org'").toString(),
                 QString::fromLatin1(QCryptographicHash::hash(body(2), QCryptographicHash::Md5).toHex()));
    }

    // The folder holds another file than the saved post of that id: both are kept.
    void downloadFolderKeepsAReplacedFile()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        b.setFetcher(std::make_unique<FakeFetcher>());
        const QString old(32, u'a');
        QVERIFY(svc::addFavorite(svc::be(b), QJsonObject{{"remoteId", "1"},
                                                         {"tags", QJsonArray{"x"}},
                                                         {"width", 640},
                                                         {"height", 480},
                                                         {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/" + old + ".jpg"}})
                    .ok);
        const QString folder = downloadFolder(data.dir.path() + "/replaced", {1});
        QCOMPARE(previewFolder(b, folder).existing, 0);
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.skipped, 0);
        QCOMPARE(r.imported, 1);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id = '1'").toInt(), 2);
        QVERIFY(scalar(b, "select media_id from saved_items where md5 = '" + old + "'").isNull());
        QCOMPARE(scalar(b, "select mo.content_hash from saved_items si join media_objects mo on mo.id = si.media_id")
                     .toString(),
                 sha(body(1)));
        // Again: the item with the folder's file is there now.
        QCOMPARE(previewFolder(b, folder).existing, 1);
        const ArchiveImportResult again = importFolder(b, folder, "favorites");
        QCOMPARE(again.existing, 1);
        QCOMPARE(again.imported, 0);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 2);
    }

    // G12: an album made in a safe workspace is meant to be seen there (docs/SAFE-MODE-PLAN.md
    // section 4), also when a folder import makes it.
    void downloadFolderAlbumShowsInItsSafeWorkspace()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        b.setSafeMode(true);
        const ArchiveImportResult r = importFolder(b, downloadFolder(data.dir.path() + "/safe-album", {1, 2}), "album");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 2);
        QCOMPARE(r.touchedAlbums.size(), 1);
        const Result album = svc::album(svc::be(b), r.touchedAlbums.first());
        QVERIFY2(album.ok, qPrintable(album.code + ": " + album.message));
    }

    // G118: a hidden album of the same name does not exist for a safe workspace
    // (docs/SAFE-MODE-PLAN.md): the import makes one that shows there and leaves the hidden one.
    void downloadFolderDoesNotFillAHiddenAlbum()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString hidden = svc::createAlbum(b, QJsonObject{{"name", "cats"}})
                                   .data.toObject().value("id").toString();
        QVERIFY(!hidden.isEmpty());
        b.setSafeMode(true);
        QCOMPARE(svc::album(b, hidden).code, QString("NOT_FOUND"));
        const ArchiveImportResult r =
            importFolder(b, downloadFolder(data.dir.path() + "/cats", {1, 2}, "cats"), "album", "cats");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 2);
        QCOMPARE(scalar(b, "select count(*) from album_items where album_id = '" + hidden + "'").toInt(), 0);
        QCOMPARE(scalar(b, "select count(*) from album_items join albums on albums.id = album_id "
                           "where name = 'cats' and show_in_safe_mode = 1")
                     .toInt(),
                 2);
    }

    void downloadFolderSafeWorkspaceSkipsNonGeneral()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        b.setSafeMode(true);
        const QString folder = downloadFolder(data.dir.path() + "/safe", {1, 2}, "blue_sky", {{2, "explicit"}});
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.imported, 1);
        QCOMPARE(r.skipped, 1);
        QCOMPARE(scalar(b, "select count(*) from saved_items where remote_id = '2'").toInt(), 0);
    }

    void downloadFolderFileNamesStayInside()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        // A file next to the folder, with the bytes the manifest asks for: the manifest is refused.
        writeFile(data.dir.path() + "/2.bin", body(2));
        const QString folder =
            downloadFolder(data.dir.path() + "/inside", {1, 2}, "blue_sky", {}, {{2, "../2.bin"}});
        const ArchiveImportResult r = importFolder(b, folder, "favorites");
        QVERIFY(!r.ok);
        QCOMPARE(r.error, QStringLiteral("This folder is not a Panbooru download"));
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 0);
    }

    // G95: the reply goes with the page that asked for it; the import is announced all the same.
    void replyIsDroppedWithItsContext()
    {
        DataDir data;
        auto backend = data.open();
        auto *service = backend->service<ArchiveImportService>();
        QTemporaryDir tmp;
        const QString folder = downloadFolder(tmp.path() + "/d", {1});
        QSignalSpy changed(backend.get(), &Backend::changed);
        bool called = false;
        auto page = std::make_unique<QObject>();
        service->previewDownloadFolder(folder, page.get(), [&](const DownloadFolderPreview &) { called = true; });
        service->importDownloadFolder(folder, "favorites", {}, page.get(),
                                      [&](const ArchiveImportResult &) { called = true; });
        page.reset();
        const auto announced = [&] {
            for (const auto &args : changed)
                if (args.at(0).toString() == "favorites")
                    return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(announced(), 15000);
        QTest::qWait(0);
        QVERIFY(!called);
    }

    void downloadFolderPreview()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        QVERIFY(svc::addFavorite(svc::be(b), QJsonObject{{"remoteId", "1"},
                                                         {"tags", QJsonArray{"x"}},
                                                         {"width", 1},
                                                         {"height", 1},
                                                         {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/1.jpg"}})
                    .ok);
        const QString folder = downloadFolder(data.dir.path() + "/preview", {1, 2, 3});
        QVERIFY(QFile::remove(folder + "/3.bin"));
        const DownloadFolderPreview p = previewFolder(b, folder);
        QVERIFY2(p.ok, qPrintable(p.error));
        QCOMPARE(p.name, QStringLiteral("blue_sky"));
        QCOMPARE(p.posts, 3);
        QCOMPARE(p.existing, 1);
        QCOMPARE(p.missingFiles, 1);
    }

    void downloadFolderRejectsBadManifest()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QString folder = data.dir.path() + "/plain";
        QDir().mkpath(folder);
        writeFile(folder + "/1.jpg", body(1));
        const DownloadFolderPreview p = previewFolder(b, folder);
        QVERIFY(!p.ok);
        QCOMPARE(p.error, QStringLiteral("This folder is not a Panbooru download"));
        const ArchiveImportResult r = importFolder(b, folder, "album");
        QVERIFY(!r.ok);
        QCOMPARE(r.error, QStringLiteral("This folder is not a Panbooru download"));
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 0);
    }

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

    void escapedTagsMatchTheDecodedItem()
    {
        DataDir data;
        auto backend = data.open();
        Backend &b = *backend;
        const QByteArray f1 = body(1);

        const auto archive = [&](const QString &name, const QString &tag, bool favorite, const QStringList &albums) {
            QJsonObject item = itemJson("201", f1, favorite, albums);
            item.insert("tags", QJsonArray{tag, "a"});
            ZipBuilder zip;
            zip.add("manifest.json",
                    QJsonDocument(manifestJson(QJsonArray{item}, {f1})).toJson(QJsonDocument::Compact), true);
            zip.add("files/" + sha(f1), f1, false);
            return writeFile(data.dir.path() + "/" + name, zip.finish());
        };

        // The library holds the post with decoded tags; an older export of it has them escaped.
        const ArchiveImportResult first = importZip(b, archive("new.zip", "girls'_frontline", true, {}));
        QVERIFY2(first.ok, qPrintable(first.error));
        QCOMPARE(first.imported, 1);
        const ArchiveImportResult old = importZip(b, archive("old.zip", "girls&#039;_frontline", false, {"Cats"}));
        QVERIFY2(old.ok, qPrintable(old.error));
        QCOMPARE(old.conflicts.size(), 0);
        QCOMPARE(scalar(b, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(scalar(b, "select count(*) from album_items").toInt(), 1);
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
        QVERIFY(svc::addFavorite(svc::be(b), QJsonObject{{"remoteId", "999"},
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
