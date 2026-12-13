#pragma once

#include <QString>
#include <optional>

namespace panbooru::core
{

/// Search downloads walk a frozen query newest first by id (docs/features/search-downloads.md,
/// Paging): no `pid`, so no 20,000-post cap.
inline constexpr int kDownloadBatch = 100;

/// Drops every whitespace-separated `sort:` or `order:` term (any case), also inside `{ }` groups
/// (with its `~`), and collapses spaces.
QString stripSortTerms(const QString &query);
/// `frozen`, then `id:>=<fromId>`, `id:<<min(toId, below)>` and `sort:id:desc`.
QString batchTags(const QString &frozen, std::optional<qint64> fromId, std::optional<qint64> toId,
                  std::optional<qint64> below);
/// A safe folder name for a download (at most 80 characters, `download` when empty).
QString downloadFolderName(const QString &nameOrQuery);

} // namespace panbooru::core
