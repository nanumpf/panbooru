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
/// Runs on the DbThread connection; replies use the shapes of docs/api/collections.md.
namespace panbooru::backend::collection
{

/// Newest first; `q` filters by name (case-insensitive substring), `type` by kind.
QJsonArray listSavedSearches(QSqlDatabase &db, const DataPaths &paths, const QString &q = {},
                             const QString &type = {});
std::optional<QJsonObject> readSavedSearch(QSqlDatabase &db, const DataPaths &paths,
                                           const QString &id);

/// The saved search that has exactly this applied query, or `null` data.
Result matchSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied);

/// 409 CONFLICT with `matchId` when an identical applied search is already saved.
/// `name` null means "use the query" ("All posts" when empty); `type` empty means "search".
Result createSavedSearch(QSqlDatabase &db, const DataPaths &paths, const AppliedSearch &applied,
                         const QString &type, const QString &name, qint64 now);
/// Renames and/or retypes. Both empty is invalid.
Result updateSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                         const QString &name, const QString &type, qint64 now);
Result deleteSavedSearch(QSqlDatabase &db, const DataPaths &paths, const QString &id);
/// Slot ids are remote post ids for applied-query covers; no membership check.
Result saveSavedSearchCover(QSqlDatabase &db, const DataPaths &paths, const QString &id,
                            const std::array<QString, 4> &slotIds, qint64 now);

/// Stored cover columns of a saved search, for the automatic cover worker.
std::optional<CoverColumns> savedSearchCover(QSqlDatabase &db, const QString &id);

} // namespace panbooru::backend::collection
