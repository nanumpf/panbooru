#pragma once

#include "backend/backend.h"
#include "backend/library/cover.h"
#include "core/blacklist.h"

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

#include <array>

/// Stored cover state shared by albums and saved searches: four slots (primary + three supports),
/// the manual lock `cover_saved`, `cover_auto_stopped`, and the 96 px preview files for slots whose
/// item is not in the library (`cover-previews/<id>.webp`).
namespace panbooru::backend::collection
{

enum class CoverTable { Albums, SavedSearches };

inline const char *tableName(CoverTable table)
{
    return table == CoverTable::Albums ? "albums" : "saved_searches";
}

struct CoverColumns {
    bool saved = false;
    bool autoStopped = false;
    std::array<QString, 4> slotIds; ///< Null strings mean empty.
};

/// Face data for the QML fan: which items are in the library, and which gone ones still have
/// their small cover preview.
struct CoverPost {
    QStringList tags;
    QString rating;
};

struct CoverContext {
    QSet<QString> known;
    QSet<QString> previews; ///< drawn from `/api/library/cover-previews/<id>`
    /// Items that match the tag blacklist (docs/features/tag-blacklist.md, "Covers"). Each face
    /// gets `blacklisted`; QML draws it blurred unless the collections mode is "show".
    QSet<QString> blacklisted;
};

/// `known` for the ids that exist in `saved_items`; previews for stored slots that do not;
/// `blacklisted` for the known ids whose snapshot matches `blacklist`, and, unless that is empty,
/// for every preview: the tags of a post that is gone can't be checked, unless `posts` (by slot)
/// tells them.
CoverContext buildCoverContext(QSqlDatabase &db, const DataPaths &paths, const QStringList &stored,
                               const QStringList &firstItems,
                               const core::BlacklistList &blacklist = {},
                               const QHash<QString, CoverPost> &posts = {});

/// The `cover` object of an album or saved search.
/// `source` is "album-membership" or "applied-query".
QJsonObject presentCover(const CoverColumns &cover, const QString &source,
                         const QStringList &firstItems, const CoverContext &context);

/// The file name (without extension) of the preview of `slot`: the slot itself when it is `[\w-]+`,
/// `<booru>@<id>` for the key of a post on another booru, else empty.
QString coverPreviewName(const QString &slot);

/// Cover preview file for the slot `itemId` if one exists, else empty.
QString coverPreviewFile(const DataPaths &paths, const QString &itemId);

/// Stores `slots` as the manual cover (locks automatic updates) and bumps `updated_at`. False when
/// it could not be stored.
bool writeManualCover(QSqlDatabase &db, CoverTable table, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now);

/// Writes `preview` for `itemId` atomically (lossless WebP, PNG when no WebP writer is available).
/// One larger than `cover::previewEdge` is lossy. File work only: safe off the DB thread.
bool writeCoverPreview(const DataPaths &paths, const QString &itemId,
                       const cover::Candidate &image, int edge = cover::previewEdge);

/// Removes preview files no album or saved search references. The cover of a deleted album that
/// Undo can still bring back counts for the posts that are gone from the library: their preview is
/// the last copy of the picture.
void releaseUnreferencedCoverPreviews(QSqlDatabase &db, const DataPaths &paths);

/// Chunked `select id from saved_items where id in (...)`.
QSet<QString> knownItems(QSqlDatabase &db, const QStringList &ids);

} // namespace panbooru::backend::collection
