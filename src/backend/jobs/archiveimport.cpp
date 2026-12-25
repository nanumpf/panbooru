#include "archiveimport.h"
#include "embeddedfile.h"
#include "originalstore.h"
#include "core/downloadmanifest.h"
#include "core/htmlentities.h"

#include "backend/library/albumservice.h"
#include "backend/library/sqlutil.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>
#include <cmath>
#include <memory>
#include <optional>

namespace panbooru::backend::jobs
{

using library::exists;
using library::run;
using library::scalar;

namespace
{
const QRegularExpression &shaPattern()
{
    static const QRegularExpression re(QStringLiteral("^[a-f0-9]{64}$"));
    return re;
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool bad(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

std::optional<ArchiveItem> parseItem(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject o = value.toObject();
    ArchiveItem item;
    const auto text = [&](const char *key, QString *out) {
        const QJsonValue v = o.value(QLatin1String(key));
        if (!v.isString())
            return false;
        *out = v.toString();
        return true;
    };
    const auto number = [&](const char *key, double *out) {
        const QJsonValue v = o.value(QLatin1String(key));
        if (!v.isDouble() || !std::isfinite(v.toDouble()))
            return false;
        *out = v.toDouble();
        return true;
    };
    if (!text("source", &item.source) || item.source.isEmpty() || !text("remoteId", &item.remoteId) ||
        item.remoteId.isEmpty() || !text("rating", &item.rating))
        return std::nullopt;
    if (!number("width", &item.width) || !number("height", &item.height) ||
        !number("byteSize", &item.byteSize) || !number("savedAt", &item.savedAt))
        return std::nullopt;
    if (!o.value(QLatin1String("favorite")).isBool())
        return std::nullopt;
    item.favorite = o.value(QLatin1String("favorite")).toBool();
    if (!o.value(QLatin1String("tags")).isArray() || !o.value(QLatin1String("albums")).isArray())
        return std::nullopt;
    for (const QJsonValue &t : o.value(QLatin1String("tags")).toArray()) {
        if (!t.isString())
            return std::nullopt;
        // Archives exported before tags were decoded (legacy server, or native before schema 11)
        // carry Gelbooru's escaped names; the library stores them decoded since migration 11.
        item.tags.append(core::decodeEntities(t.toString()));
    }
    for (const QJsonValue &a : o.value(QLatin1String("albums")).toArray()) {
        if (!a.isString() || a.toString().trimmed().isEmpty())
            return std::nullopt;
        item.albums.append(a.toString());
    }
    const QJsonValue sha = o.value(QLatin1String("originalSha256"));
    if (sha.isString()) {
        if (!shaPattern().match(sha.toString()).hasMatch())
            return std::nullopt;
        item.originalSha256 = sha.toString();
    } else if (!sha.isNull()) {
        return std::nullopt; // must be a hash or null
    }
    return item;
}

bool isImportItem(const ArchiveItem &item)
{
    return item.favorite || !item.albums.isEmpty();
}

/// Whether the same post is saved under other metadata only.
bool conflicts(QSqlDatabase &db, const ArchiveItem &item)
{
    const QString hash = library::metadataHash(archiveMetadata(item));
    QSqlQuery q(db);
    run(db, QStringLiteral("select metadata_hash from saved_items where source = ? and remote_id = ?"),
        {item.source, item.remoteId}, &q);
    bool any = false;
    while (q.next()) {
        any = true;
        if (q.value(0).toString() == hash)
            return false;
    }
    return any;
}

QString ensureAlbum(QSqlDatabase &db, const QString &name, qint64 now, bool safe, bool *created)
{
    // A hidden album does not exist for a safe workspace (docs/SAFE-MODE-PLAN.md).
    const QString existing =
        scalar(db,
               safe ? QStringLiteral("select id from albums where name = ? and show_in_safe_mode = 1")
                    : QStringLiteral("select id from albums where name = ?"),
               {name})
            .toString();
    if (!existing.isEmpty())
        return existing;
    const QString id = newId();
    // Made in a safe workspace, the album is meant to be seen there.
    run(db,
        QStringLiteral("insert into albums (id, name, created_at, updated_at, show_in_safe_mode) "
                       "values (?, ?, ?, ?, ?)"),
        {id, name, now, now, safe ? 1 : 0});
    *created = true;
    return id;
}
} // namespace

QString importFileUrl(const QString &source, const QString &remoteId)
{
    // encodeURIComponent leaves A-Z a-z 0-9 - _ . ! ~ * ' ( ) alone.
    const auto enc = [](const QString &s) {
        return QString::fromLatin1(QUrl::toPercentEncoding(s, "!*'()"));
    };
    return QStringLiteral("https://import.panbooru.invalid/") + enc(source) + QLatin1Char('/') + enc(remoteId);
}

library::PostMetadata archiveMetadata(const ArchiveItem &item)
{
    library::PostMetadata m;
    m.source = item.source;
    m.remoteId = item.remoteId;
    m.tags = item.tags;
    m.width = item.width;
    m.height = item.height;
    m.fileUrl = importFileUrl(item.source, item.remoteId);
    m.rating = item.rating;
    m.md5 = item.md5;
    return m;
}

std::optional<ArchiveManifest> parseManifest(const QJsonValue &value, QString *error)
{
    const auto refuse = [&](const QString &message) {
        bad(error, message);
        return std::optional<ArchiveManifest>();
    };
    if (!value.isObject())
        return refuse(QStringLiteral("Archive manifest is invalid"));
    const QJsonObject o = value.toObject();
    if (o.contains(QStringLiteral("credentials")) || o.contains(QStringLiteral("sessions")))
        return refuse(QStringLiteral("Archive manifest is invalid"));
    if (o.value(QStringLiteral("format")).toString() != QLatin1String(kArchiveFormat))
        return refuse(QStringLiteral("Archive manifest is invalid"));
    if (!o.value(QStringLiteral("items")).isArray() || !o.value(QStringLiteral("files")).isArray())
        return refuse(QStringLiteral("Archive manifest is invalid"));
    ArchiveManifest manifest;
    for (const QJsonValue &v : o.value(QStringLiteral("items")).toArray()) {
        const auto item = parseItem(v);
        if (!item)
            return refuse(QStringLiteral("Archive manifest is invalid"));
        manifest.items.append(*item);
    }
    for (const QJsonValue &v : o.value(QStringLiteral("files")).toArray()) {
        if (!v.isObject())
            return refuse(QStringLiteral("Archive manifest is invalid"));
        const QString path = v.toObject().value(QStringLiteral("path")).toString();
        const QString sha = v.toObject().value(QStringLiteral("sha256")).toString();
        if (path.split(u'/').contains(QStringLiteral("..")) || path.startsWith(u'/') ||
            path != QStringLiteral("files/") + sha || !shaPattern().match(sha).hasMatch())
            return refuse(QStringLiteral("Archive manifest is invalid"));
        manifest.files.append(sha);
    }
    return manifest;
}

std::optional<ArchiveManifest> readManifest(ZipReader &zip, QString *error)
{
    const ZipEntry *entry = zip.find(QStringLiteral("manifest.json"));
    if (!entry) {
        bad(error, QStringLiteral("Archive manifest is invalid"));
        return std::nullopt;
    }
    QByteArray bytes;
    QString readError;
    if (!zip.readAll(*entry, &bytes, 64 * 1024 * 1024, &readError)) {
        bad(error, readError);
        return std::nullopt;
    }
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError) {
        bad(error, QStringLiteral("Archive manifest is invalid"));
        return std::nullopt;
    }
    return parseManifest(doc.object().isEmpty() ? QJsonValue() : QJsonValue(doc.object()), error);
}

ArchiveReport previewArchive(QSqlDatabase &db, const ArchiveManifest &manifest, const QSet<QString> &present)
{
    ArchiveReport report;
    const QSet<QString> declared(manifest.files.cbegin(), manifest.files.cend());
    for (const ArchiveItem &item : manifest.items) {
        if (conflicts(db, item))
            report.conflicts.push_back({item.source, item.remoteId, {}});
        const bool bytes = !item.originalSha256.isEmpty() && declared.contains(item.originalSha256) &&
                           present.contains(item.originalSha256);
        if (!bytes || !isImportItem(item))
            report.missing.push_back({item.source, item.remoteId, item.originalSha256});
    }
    return report;
}

ArchiveApplied applyArchiveItem(QSqlDatabase &db, const ArchiveItem &item, bool attachOriginal,
                                const library::PostMetadata *existing, bool safe)
{
    ArchiveApplied out;
    if (!existing && conflicts(db, item))
        return out;
    const library::PostMetadata metadata = existing ? *existing : archiveMetadata(item);
    const qint64 savedAt = qint64(item.savedAt);
    library::Transaction tx(db);
    out.existed = exists(db, QStringLiteral("select 1 from saved_items where metadata_hash = ?"),
                         {library::metadataHash(metadata)});
    QString itemId;
    if (item.favorite) {
        const library::SaveResult r = library::saveFavorite(db, metadata, savedAt);
        if (!r.ok)
            return out;
        itemId = r.itemId;
    }
    for (const QString &name : item.albums) {
        bool created = false;
        const QString albumId = ensureAlbum(db, name, savedAt, safe, &created);
        const library::SaveResult r = library::saveAlbumMembership(db, metadata, albumId, savedAt);
        if (!r.ok)
            return out;
        itemId = r.itemId;
        if (r.added || created)
            out.albumIds.append(albumId);
    }
    if (itemId.isEmpty())
        return out;
    if (attachOriginal && !item.originalSha256.isEmpty() && !item.relativePath.isEmpty()) {
        const QString mediaState = scalar(db,
                                          QStringLiteral("select media_objects.state from saved_items join "
                                                         "media_objects on media_objects.id = saved_items.media_id "
                                                         "where saved_items.id = ?"),
                                          {itemId})
                                       .toString();
        if (mediaState != QLatin1String("ready")) {
            const QString mediaId = scalar(db, QStringLiteral("select id from media_objects where content_hash = ?"),
                                           {item.originalSha256})
                                        .toString();
            const QString relative = item.relativePath;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            QString id = mediaId;
            if (mediaId.isEmpty()) {
                id = newId();
                run(db,
                    QStringLiteral("insert into media_objects (id, content_hash, relative_path, mime, "
                                   "byte_size, verified_at, state) values (?, ?, ?, ?, ?, ?, 'ready')"),
                    {id, item.originalSha256, relative, item.mime,
                     qint64(item.byteSize), now});
            } else {
                run(db,
                    QStringLiteral("update media_objects set relative_path = ?, mime = ?, byte_size = ?, "
                                   "verified_at = ?, state = 'ready' where id = ?"),
                    {relative, item.mime, qint64(item.byteSize), now, id});
            }
            run(db, QStringLiteral("update saved_items set media_id = ? where id = ?"), {id, itemId});
            // The original is stored: its download job (which could never succeed for the synthetic
            // import URL) is finished.
            run(db,
                QStringLiteral("update jobs set state = 'succeeded', progress = 1, error = null, "
                               "lease_until = null where item_id = ? and kind = 'original'"),
                {itemId});
            out.attached = true;
        }
    }
    out.ok = tx.commit();
    return out;
}

ArchiveImportService::ArchiveImportService(Backend &backend) : Service(backend)
{
    m_pool.setMaxThreadCount(1);
}

ArchiveImportService::~ArchiveImportService()
{
    m_cancel = true;
    m_pool.waitForDone();
}

void ArchiveImportService::stop()
{
    m_cancel = true;
    m_pool.waitForDone();
}

void ArchiveImportService::importArchive(const QString &zipPath, bool dryRun, QObject *context,
                                         std::function<void(const ArchiveImportResult &)> done)
{
    m_cancel = false;
    const bool hasContext = context;
    m_pool.start([this, zipPath, dryRun, hasContext, context = QPointer<QObject>(context),
                  done = std::move(done)] {
        finish(std::make_shared<ArchiveImportResult>(run(zipPath, dryRun)), hasContext, context, done);
    });
}

void ArchiveImportService::finish(std::shared_ptr<ArchiveImportResult> result, bool hasContext,
                                  const QPointer<QObject> &context,
                                  std::function<void(const ArchiveImportResult &)> done)
{
    // Posted to this service, which stop() joins the worker to outlive; `context` is only looked at
    // on its thread. The import is announced also when the caller is gone.
    QMetaObject::invokeMethod(
        this,
        [this, result, hasContext, context, done] {
            if (result->imported + result->existing > 0) {
                for (const char *kind : {"favorites", "albums", "items", "jobs"})
                    emit backend().changed(QLatin1String(kind));
            }
            if (auto *albums = backend().service<AlbumService>())
                for (const QString &id : result->touchedAlbums)
                    albums->refreshAutomaticCover(id);
            if (!hasContext || context)
                done(*result);
        },
        Qt::QueuedConnection);
}

namespace
{
const QString kNotADownload = QStringLiteral("This folder is not a Panbooru download");

std::optional<core::DownloadManifest> readDownloadManifest(const QString &folder)
{
    QFile f(QDir(folder).filePath(QLatin1String(core::kDownloadManifestFile)));
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly))
        return std::nullopt;
    return core::parseDownloadManifest(f.readAll());
}

/// The manifest's file name as a path in `folder`; empty when the name could leave the folder.
QString postFile(const QString &folder, const QString &name)
{
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..") ||
        name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')))
        return {};
    return QDir(folder).filePath(name);
}

QString sha256Of(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

/// The saved item of a downloaded post: the post itself, whatever its metadata, else the same file
/// saved from another booru. Empty when there is none.
QString existingItem(QSqlDatabase &db, const core::DownloadedPost &post)
{
    const QString id =
        scalar(db, QStringLiteral("select id from saved_items where source = ? and remote_id = ? limit 1"),
               {post.source, post.id})
            .toString();
    if (!id.isEmpty())
        return id;
    library::PostMetadata metadata;
    metadata.source = post.source;
    metadata.remoteId = post.id;
    metadata.md5 = post.md5;
    return library::existingItem(db, metadata);
}
} // namespace

void ArchiveImportService::previewDownloadFolder(const QString &folder, QObject *context,
                                                 std::function<void(const DownloadFolderPreview &)> done)
{
    const bool hasContext = context;
    m_pool.start([this, folder, hasContext, context = QPointer<QObject>(context),
                  done = std::move(done)] {
        auto preview = std::make_shared<DownloadFolderPreview>();
        if (const auto manifest = readDownloadManifest(folder)) {
            preview->ok = true;
            preview->name = manifest->name;
            preview->posts = int(manifest->posts.size());
            for (const core::DownloadedPost &p : manifest->posts) {
                const QString path = postFile(folder, p.file);
                if (path.isEmpty() || !QFileInfo::exists(path))
                    ++preview->missingFiles;
            }
            backend().db().runBlocking([&](QSqlDatabase &db) {
                for (const core::DownloadedPost &p : manifest->posts)
                    if (!existingItem(db, p).isEmpty())
                        ++preview->existing;
            });
        } else {
            preview->error = kNotADownload;
        }
        QMetaObject::invokeMethod(
            this,
            [preview, hasContext, context, done] {
                if (!hasContext || context)
                    done(*preview);
            },
            Qt::QueuedConnection);
    });
}

void ArchiveImportService::importDownloadFolder(const QString &folder, const QString &destination,
                                                const QString &albumName, QObject *context,
                                                std::function<void(const ArchiveImportResult &)> done)
{
    m_cancel = false;
    const bool safe = backend().safeMode();
    const bool hasContext = context;
    m_pool.start([this, folder, destination, albumName, safe, hasContext,
                  context = QPointer<QObject>(context), done = std::move(done)] {
        finish(std::make_shared<ArchiveImportResult>(runFolder(folder, destination, albumName, safe)),
               hasContext, context, done);
    });
}

ArchiveImportResult ArchiveImportService::runFolder(const QString &folder, const QString &destination,
                                                    const QString &albumName, bool safe)
{
    ArchiveImportResult result;
    const auto manifest = readDownloadManifest(folder);
    if (!manifest) {
        result.code = QStringLiteral("BAD_REQUEST");
        result.error = kNotADownload;
        return result;
    }
    const bool favorite = destination == QLatin1String("favorites");
    if (!favorite && destination != QLatin1String("album")) {
        result.code = QStringLiteral("BAD_REQUEST");
        result.error = QStringLiteral("Choose where to import");
        return result;
    }
    QString album = albumName.trimmed();
    if (!favorite && album.isEmpty())
        album = manifest->name.trimmed().isEmpty() ? QStringLiteral("Download") : manifest->name.trimmed();
    result.ok = true;
    QDir(backend().paths().originals()).mkpath(QStringLiteral("."));
    QDir(backend().paths().tmp()).mkpath(QStringLiteral("."));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    for (const core::DownloadedPost &post : manifest->posts) {
        if (m_cancel)
            break;
        if (safe && post.rating != QLatin1String("general")) {
            ++result.skipped;
            continue;
        }
        // The file must be the one the manifest describes.
        // A file with embedded tags is checked, and stored, without them.
        const QString path = postFile(folder, post.file);
        const auto original = !path.isEmpty() && post.embedded ? embeddedOriginal(path) : std::nullopt;
        const QString sha = original ? original->sha256 : path.isEmpty() ? QString() : sha256Of(path);
        if (path.isEmpty() || post.sha256.isEmpty() || sha != post.sha256.toLower()) {
            ++result.skipped;
            continue;
        }
        ArchiveItem item;
        item.source = post.source;
        item.remoteId = post.id;
        for (const auto &category : post.tags)
            item.tags += category.second;
        item.rating = post.rating;
        item.width = post.width;
        item.height = post.height;
        item.byteSize = double(original ? original->size : QFileInfo(path).size());
        item.savedAt = double(now);
        item.favorite = favorite;
        if (!favorite)
            item.albums = {album};
        item.originalSha256 = post.sha256.toLower();
        item.md5 = post.md5;

        // Bytes first, as for archives: an original already stored is reused.
        bool stored = false;
        backend().db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select relative_path, mime from media_objects where content_hash = ? "
                                     "and state = 'ready'"));
            q.addBindValue(item.originalSha256);
            if (q.exec() && q.next()) {
                const QString rel = q.value(0).toString();
                if (QFileInfo(backend().paths().root + QLatin1Char('/') + rel).size() == qint64(item.byteSize)) {
                    item.relativePath = rel;
                    item.mime = q.value(1).toString();
                    stored = true;
                }
            }
        });
        if (!stored) {
            const QString temp = backend().paths().tmp() + QStringLiteral("/download-") + newId();
            const bool copied = original ? writeEmbeddedOriginal(path, temp) : QFile::copy(path, temp);
            if (copied && sha256Of(temp) == item.originalSha256) {
                item.mime = OriginalStore::sniffMediaMime(temp);
                if (item.mime.isEmpty())
                    item.mime = post.mime.isEmpty() ? QStringLiteral("application/octet-stream") : post.mime;
                const QString ext = OriginalStore::extensionFor(post.file, item.mime);
                if (auto *store = backend().service<OriginalStore>())
                    item.relativePath = store->promoteFile(temp, item.originalSha256, ext);
                stored = !item.relativePath.isEmpty();
            }
            if (!stored) {
                QFile::remove(temp);
                ++result.skipped;
                continue;
            }
            ++result.originals;
        }

        ArchiveApplied applied;
        backend().db().runBlocking([&](QSqlDatabase &db) {
            // A post already in the library joins the collection under its own metadata.
            const QString itemId = existingItem(db, post);
            library::PostMetadata metadata;
            const bool known = !itemId.isEmpty() && library::metadataFromItem(db, itemId, &metadata);
            applied = applyArchiveItem(db, item, true, known ? &metadata : nullptr, safe);
            OriginalStore::dropUnrecorded(db, backend().paths().root, item.originalSha256,
                                          item.relativePath);
        });
        if (!applied.ok) {
            ++result.skipped;
            continue;
        }
        for (const QString &id : applied.albumIds)
            if (!result.touchedAlbums.contains(id))
                result.touchedAlbums.append(id);
        if (applied.existed)
            ++result.existing;
        else
            ++result.imported;
    }
    // Rows the import wrote get their md5 and upload date where they still lack them.
    backend().db().runBlocking([](QSqlDatabase &db) {
        library::Transaction tx(db);
        QString error;
        if (!library::fillItemColumns(db, &error) || !tx.commit())
            qWarning("import: filling md5 and upload dates failed: %s", qPrintable(error));
    });
    return result;
}

ArchiveImportResult ArchiveImportService::run(const QString &zipPath, bool dryRun)
{
    ArchiveImportResult result;
    result.dryRun = dryRun;
    ZipReader zip;
    QString error;
    if (!zip.open(zipPath, &error)) {
        result.code = QStringLiteral("BAD_REQUEST");
        result.error = error;
        return result;
    }
    const auto manifest = readManifest(zip, &error);
    if (!manifest) {
        result.code = QStringLiteral("BAD_REQUEST");
        result.error = error.isEmpty() ? QStringLiteral("Archive manifest is invalid") : error;
        return result;
    }
    QSet<QString> present;
    for (const QString &sha : manifest->files)
        if (const ZipEntry *e = zip.find(QStringLiteral("files/") + sha); e && !e->directory)
            present.insert(sha);

    ArchiveReport report;
    backend().db().runBlocking([&](QSqlDatabase &db) { report = previewArchive(db, *manifest, present); });
    result.conflicts = report.conflicts;
    result.missing = report.missing;
    result.ok = true;
    if (dryRun)
        return result;

    QSet<QString> skip;
    for (const ArchiveKey &k : report.conflicts + report.missing)
        skip.insert(k.source + QLatin1Char('\n') + k.remoteId);
    const QDir originals(backend().paths().originals());
    originals.mkpath(QStringLiteral("."));
    QDir(backend().paths().tmp()).mkpath(QStringLiteral("."));

    for (const ArchiveItem &item : manifest->items) {
        if (m_cancel)
            break;
        if (skip.contains(item.source + QLatin1Char('\n') + item.remoteId))
            continue;
        // Bytes first: the original must sit in the OriginalStore layout, verified, before the item
        // points at it.
        ArchiveItem stored = item;
        bool bytesOk = false;
        if (!item.originalSha256.isEmpty()) {
            backend().db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral("select relative_path, mime from media_objects where content_hash = ? "
                                         "and state = 'ready'"));
                q.addBindValue(item.originalSha256);
                if (q.exec() && q.next()) {
                    const QString rel = q.value(0).toString();
                    if (QFileInfo(backend().paths().root + QLatin1Char('/') + rel).size() == qint64(item.byteSize)) {
                        stored.relativePath = rel;
                        stored.mime = q.value(1).toString();
                        bytesOk = true;
                    }
                }
            });
        }
        if (!bytesOk && !item.originalSha256.isEmpty()) {
            const ZipEntry *entry = zip.find(QStringLiteral("files/") + item.originalSha256);
            const QString temp = backend().paths().tmp() + QStringLiteral("/archive-") + newId();
            QFile out(temp);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            qint64 written = 0;
            if (entry && out.open(QIODevice::WriteOnly)) {
                const bool extracted = zip.extract(*entry, [&](const char *data, qint64 size) {
                    hash.addData(QByteArrayView(data, size));
                    written += size;
                    return out.write(data, size) == size && !m_cancel;
                });
                out.close();
                if (extracted && written == qint64(item.byteSize) &&
                    QString::fromLatin1(hash.result().toHex()) == item.originalSha256) {
                    stored.mime = OriginalStore::sniffMediaMime(temp);
                    if (stored.mime.isEmpty())
                        stored.mime = QStringLiteral("application/octet-stream");
                    const QString ext = OriginalStore::extensionFor(QString(), stored.mime);
                    if (auto *store = backend().service<OriginalStore>())
                        stored.relativePath = store->promoteFile(temp, item.originalSha256, ext);
                    bytesOk = !stored.relativePath.isEmpty();
                }
            }
            if (!bytesOk) {
                QFile::remove(temp);
                result.missing.push_back({item.source, item.remoteId, item.originalSha256});
                continue;
            }
            ++result.originals;
        }
        ArchiveApplied applied;
        backend().db().runBlocking([&](QSqlDatabase &db) {
            applied = applyArchiveItem(db, stored, true);
            if (!stored.relativePath.isEmpty())
                OriginalStore::dropUnrecorded(db, backend().paths().root, stored.originalSha256,
                                              stored.relativePath);
        });
        if (!applied.ok) {
            result.conflicts.push_back({item.source, item.remoteId, {}});
            continue;
        }
        for (const QString &id : applied.albumIds)
            if (!result.touchedAlbums.contains(id))
                result.touchedAlbums.append(id);
        if (applied.existed)
            ++result.existing;
        else
            ++result.imported;
    }
    // Rows the import wrote get their md5 and upload date where they still lack them.
    backend().db().runBlocking([](QSqlDatabase &db) {
        library::Transaction tx(db);
        QString error;
        if (!library::fillItemColumns(db, &error) || !tx.commit())
            qWarning("import: filling md5 and upload dates failed: %s", qPrintable(error));
    });
    return result;
}

} // namespace panbooru::backend::jobs
