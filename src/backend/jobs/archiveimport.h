#pragma once

#include "backend/backend.h"
#include "backend/jobs/archiveimportzip.h"
#include "backend/library/itemstore.h"

#include <QJsonValue>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <optional>

/// Archive import: reads a `panbooru-archive-1` ZIP and stores its items and originals
/// (docs/NATIVE-PLAN.md section 9; port of the legacy `import.ts`).
///
/// ZIP layout (what the exporter writes and this reader expects):
///   manifest.json                 {"format": "panbooru-archive-1", "items": [...], "files": [...]}
///   files/<sha256>                the original's bytes, one entry per distinct file
/// Item: {source, remoteId, tags[], rating, width, height, byteSize, savedAt, favorite,
///        albums[], originalSha256|null}. File: {path: "files/<sha256>", sha256}.
/// A manifest that carries `credentials` or `sessions` is refused. Items are deduplicated by their
/// metadata hash (the same hash a normal save computes, over the synthetic import URL), so
/// importing the same archive twice, or one that overlaps the library, only merges memberships.
namespace panbooru::backend::jobs
{

inline constexpr const char *kArchiveFormat = "panbooru-archive-1";

struct ArchiveItem {
    QString source;
    QString remoteId;
    QStringList tags;
    QString rating;
    double width = 0;
    double height = 0;
    double byteSize = 0;
    double savedAt = 0;
    bool favorite = false;
    QStringList albums;
    QString originalSha256; ///< Empty: the archive carries no bytes for this item.
    QString md5;            ///< Download folders only: the file's md5 as its booru gave it.
    QString relativePath;   ///< Set by the importer once the original is stored (OriginalStore layout).
    QString mime;
};

struct ArchiveManifest {
    QList<ArchiveItem> items;
    QStringList files; ///< sha256 of each file entry.
};

/// `https://import.panbooru.invalid/<source>/<remoteId>` (each part URI-encoded as JS does).
QString importFileUrl(const QString &source, const QString &remoteId);
library::PostMetadata archiveMetadata(const ArchiveItem &item);

/// Validates a decoded manifest. Nullopt (with `error`) when it is not a usable archive manifest.
std::optional<ArchiveManifest> parseManifest(const QJsonValue &value, QString *error = nullptr);
/// Reads and validates `manifest.json` from an opened archive.
std::optional<ArchiveManifest> readManifest(ZipReader &zip, QString *error = nullptr);

struct ArchiveKey {
    QString source;
    QString remoteId;
    QString sha256; ///< Missing files only.
};

struct ArchiveReport {
    QList<ArchiveKey> conflicts; ///< Same source and remote id saved with different metadata.
    QList<ArchiveKey> missing;   ///< No usable bytes in the archive (or nothing to keep it in).
};

/// Runs on the DB thread. `present` lists the file shas the archive really contains.
ArchiveReport previewArchive(QSqlDatabase &db, const ArchiveManifest &manifest, const QSet<QString> &present);

/// Stores one item: favorite and album memberships (albums are found or created by name) and, when
/// the item has no stored original yet, attaches `sha256`'s file (already in `originals/`) as it.
/// One transaction. Returns false when the item conflicts or could not be stored.
struct ArchiveApplied {
    bool ok = false;
    bool existed = false;      ///< The item was already in the library (library::existingItem).
    bool attached = false;     ///< An original was attached.
    QStringList albumIds;      ///< Albums that gained the item.
};
/// With `metadata`, the item is saved under that metadata (of an item already in the library, from
/// `library::metadataFromItem`, or of the import itself) and never conflicts.
/// With `safe` (a safe workspace), an album it creates is marked "Show in safe mode".
ArchiveApplied applyArchiveItem(QSqlDatabase &db, const ArchiveItem &item, bool attachOriginal,
                                const library::PostMetadata *metadata = nullptr, bool safe = false);

struct ArchiveImportResult {
    bool ok = false;
    QString code; ///< BAD_REQUEST for an unreadable archive or manifest; empty on success
    QString error;
    bool dryRun = false;
    QList<ArchiveKey> conflicts;
    QList<ArchiveKey> missing;
    int imported = 0;  ///< Items newly saved.
    int existing = 0;  ///< Items already saved; memberships merged.
    int originals = 0; ///< Original files stored.
    int skipped = 0;   ///< Download folders: posts left out (file missing or changed, safe workspace).
    QStringList touchedAlbums; ///< Albums that gained items (for cover refresh).
};

/// What importing a Panbooru download folder (`.panbooru.json`, docs/features/search-downloads.md)
/// would do.
struct DownloadFolderPreview {
    bool ok = false;
    QString error;
    QString name;
    int posts = 0;        ///< Posts the manifest lists.
    int existing = 0;     ///< Of those, already in the library (library::existingItem).
    int missingFiles = 0; ///< Of those, without their file in the folder.
};

/// Archive import as a backend service (the app calls it from a menu action).
/// Work runs on a private worker thread; the DB is reached through the DB thread. Emits
/// `Backend::changed` for favorites, albums, items and jobs when something was stored. Each `done`
/// runs on this service's thread, `context`'s own; it is dropped when `context` is deleted first.
class ArchiveImportService : public Service
{
    Q_OBJECT
public:
    explicit ArchiveImportService(Backend &backend);
    ~ArchiveImportService() override;
    void stop() override;

    /// `dryRun` only reports conflicts and missing files.
    void importArchive(const QString &zipPath, bool dryRun, QObject *context,
                       std::function<void(const ArchiveImportResult &)> done);

    /// Reads a download folder's manifest and counts what an import would find.
    void previewDownloadFolder(const QString &folder, QObject *context,
                               std::function<void(const DownloadFolderPreview &)> done);
    /// Imports a download folder's posts with their files as originals into `destination`
    /// (`favorites` | `album`; the album `albumName` is found or created by name). A post whose
    /// file is missing or does not match its sha256 is skipped and counted; nothing is fetched.
    /// A post already in the library (same source and id, unless its file is known to be another
    /// one) joins the collection as it is. In a
    /// safe workspace posts not rated General are skipped.
    void importDownloadFolder(const QString &folder, const QString &destination, const QString &albumName,
                              QObject *context, std::function<void(const ArchiveImportResult &)> done);

private:
    ArchiveImportResult run(const QString &zipPath, bool dryRun);
    ArchiveImportResult runFolder(const QString &folder, const QString &destination, const QString &albumName,
                                  bool safe);
    void finish(std::shared_ptr<ArchiveImportResult> result, bool hasContext,
                const QPointer<QObject> &context,
                std::function<void(const ArchiveImportResult &)> done);

    QThreadPool m_pool;
    std::atomic<bool> m_cancel{false};
};

} // namespace panbooru::backend::jobs
