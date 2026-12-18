#pragma once

#include "backend/backend.h"
#include "backend/library/collectioninput.h"
#include "backend/library/coverstate.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>

#include <array>
#include <optional>

/// Saved-search persistence and presentation (port of the saved-search half of `collections.ts`).
/// Runs on the DbThread connection; replies use the shapes of docs/library-shapes.md.
namespace panbooru::backend::collection
{

/// `safe` (the held workspace is in safe mode, docs/SAFE-MODE-PLAN.md): a cover that showed an
/// unsafe post when it was saved (`cover_unsafe`) is presented empty.

/// Newest first; `q` filters by name (case-insensitive substring), `type` by kind.
QJsonArray listSavedSearches(QSqlDatabase &db, const DataPaths &paths, const QString &q,
                             const QString &type, bool safe);
std::optional<QJsonObject> readSavedSearch(QSqlDatabase &db, const DataPaths &paths,
                                           const QString &id, bool safe);

/// Saved searches carry their booru (`booru`, also in `exploration`; rows from before boorus are
/// Gelbooru's). The same applied query on two boorus is two saved searches. They also carry
/// `multi` and `leftOut` (Multi-Booru; both also in `exploration`): a Multi-Booru search is another
/// saved search than the single-booru one, and so is one with other boorus left out. They are
/// stored in the `booru` column (see `booruColumn` in saved.cpp), so no schema change; a
/// single-booru search is stored exactly as before.

/// The saved search that has exactly this applied query on the same booru, or `null` data.
Result matchSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                        bool safe);

/// 409 CONFLICT with `matchId` when an identical applied search is already saved.
/// `name` null means "use the query" ("All posts" when empty); `type` empty means "search".
Result createSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                         const QString &type, const QString &name, qint64 now, bool safe);
/// Renames and/or retypes. Both empty is invalid.
Result updateSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                         const QString &name, const QString &type, qint64 now, bool safe);
Result deleteSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id);
/// Slot ids are remote post ids for applied-query covers; no membership check. `coverUnsafe`:
/// some slot shows a post that is not known to be General (stored as `cover_unsafe`).
Result saveSavedSearchCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                            const std::array<QString, 4> &slotIds, qint64 now, bool coverUnsafe,
                            bool safe);

/// Stored cover columns of a saved search, for the automatic cover worker.
std::optional<CoverColumns> savedSearchCover(QSqlDatabase &db, const QString &id);

} // namespace panbooru::backend::collection
