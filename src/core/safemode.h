#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

namespace panbooru::core
{

/// Safe mode (docs/SAFE-MODE-PLAN.md). Native behaviour, not ported TypeScript.

/// True only for the General rating (case-insensitive, surrounding whitespace ignored). Every
/// other value, including an empty one, is unsafe.
bool isSafeRating(QStringView rating);

/// The rating selection a safe workspace may search with: General when `requested` is empty
/// (no restriction) or contains it (case-insensitive), otherwise nothing. Lowercase output.
QStringList safeRatings(const QStringList &requested);

/// Removes every term that names a rating (`rating:x`, `-rating:x`, `~rating:x`, also inside
/// `{ a ~ b }` OR groups) from a Gelbooru query, then tidies what that leaves behind: `~`
/// separators without a term on both sides and empty `{}` groups are dropped, and a group left
/// with one term becomes that term. Whitespace is
/// collapsed to single spaces.
QString stripRatingTerms(const QString &query);

} // namespace panbooru::core
