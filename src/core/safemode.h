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

// Tag suggestions in a safe workspace (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-
// design.md). Native behaviour.

/// How long a stored General count of a tag stays usable: 90 days.
inline constexpr qint64 kTagCheckMaxAgeMs = 90LL * 24 * 60 * 60 * 1000;

/// True when `name` searched on its own means just that tag. False when Gelbooru would read it as
/// query syntax (a leading `-` or `~`, a `*` wildcard, `{` or `}`), when it holds whitespace, or
/// when it is empty: such a tag's General count can't be asked for, so it is never suggested.
bool isLiteralSearchTag(QStringView name);

/// A tag is suggested in a safe workspace when some of its posts are General and they are at least
/// 10% of its `total`. A total of 0 or less (unknown) with General posts counts as shown.
bool isTagShownInSafeMode(qint64 generalCount, qint64 total);

/// A stored check (taken when the tag had `storedTotal` posts, at `checkedAtMs`) is still usable
/// when the tag's total now differs by at most 20% and the check is at most 90 days old.
bool isTagCheckFresh(qint64 storedTotal, qint64 currentTotal, qint64 checkedAtMs, qint64 nowMs);

} // namespace panbooru::core
