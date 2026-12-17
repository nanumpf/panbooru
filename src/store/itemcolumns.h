#pragma once

#include <QSqlDatabase>
#include <QString>
#include <optional>

namespace panbooru::store
{

// `saved_items.md5` and `saved_items.posted_at` (schema 12): what recognizes one file saved from
// several boorus, and the upload date Newest and Oldest sort by.

/// The md5 a file URL names: its file name up to the first dot, when that is exactly 32 hex
/// digits (lower case), else "". An archive import's placeholder URL names none.
QString md5FromFileUrl(const QString &fileUrl);

/// The upload date of Gelbooru post `remoteId` estimated from the library: the largest known
/// `posted_at` among Gelbooru items and `posted_id_samples` with a smaller or equal id. Nullopt
/// when the id is not a number or nothing older is known.
std::optional<qint64> estimatedPostedAt(QSqlDatabase &db, const QString &remoteId);

/// Fills `md5` and `posted_at` of the items where they are null: `md5` of a Gelbooru item from the
/// snapshot's `fileUrl` (md5FromFileUrl; other boorus do not name files by md5), `posted_at` from
/// its `postedAt`, else for a Gelbooru item as `estimatedPostedAt` does. Anything still unknown
/// stays null. Run by migration 12 and after legacy and archive imports. Caller owns the
/// transaction.
bool fillItemColumns(QSqlDatabase &db, QString *error = nullptr);

} // namespace panbooru::store
