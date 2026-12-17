#pragma once

#include "core/booruprofile.h"

#include <QString>
#include <optional>

namespace panbooru::core
{

/// A query in Gelbooru's syntax as `profile`'s booru reads it. The Gelbooru profile gets the query
/// back unchanged. For the others:
/// - OR groups (`{a ~ b}` and loose `~a ~b`, which form one group) become the profile's style:
///   `( a ~ b )` or `{a ~ b}`. A group is never flattened or dropped: nullopt when the profile has
///   no OR (`OrStyle::None`), when the syntax is broken (unbalanced or nested group, stray `~`),
///   or when a rating inside a group would need several terms.
/// - `rating:` terms, with or without `-`: `sensitive` and `safe` mean everything that is not
///   general, questionable or explicit, so `rating:sensitive` becomes the exclusions of those
///   (without general on a profile that has none), and `-rating:sensitive` excludes both
///   `sensitive` and `safe`. `g`, `s`, `q`, `e` are spelled out. `rating:general` stays: where no
///   post is general it correctly finds nothing.
/// - Everything else (tags with parentheses, `id:<5`, `sort:score`, wildcards) is kept as typed.
std::optional<QString> translateQuery(const QString &query, const BooruProfile &profile);

/// "s"/"safe"/"sensitive" -> "sensitive", "g" -> "general", "q" -> "questionable", "e" ->
/// "explicit" (also lower-cased in their long form); others unchanged.
QString normalizeBooruRating(const QString &rating);

} // namespace panbooru::core
