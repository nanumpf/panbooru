#pragma once

#include "core/savehash.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace panbooru::backend::library
{

/// Pure query logic of the local library search (QtCore only). Ported from the TypeScript
/// `query.ts` and `rating-tags.ts`; vectors in tests/vectors/library.json.

/// General, Sensitive, Questionable, Explicit (lowercase), in the order the UI lists them.
const QStringList &ratingOrder();

/// The Gelbooru rating terms for the selected (lowercase) ratings: none when no or all are chosen,
/// `rating:x` for one, otherwise exclusions of the unchosen ones, most explicit first.
QString compileRatingTags(const QStringList &selected);

/// True when the selection does not restrict ratings (none or all four chosen).
bool ratingsOpen(const QStringList &selected);

/// `query.trim().split(/\s+/).filter(Boolean)` with JavaScript's whitespace set.
QStringList splitQuery(const QString &query);

/// The explanation shown instead of results for an operator local search cannot apply.
QString unsupportedExplanation();
/// The explanation shown instead of results for an OR group local search cannot read.
QString malformedGroupExplanation();
/// The explanation shown instead of results for a meta-tag whose value local search cannot read
/// (`score:abc`, `rating:x`, `md5:zz`).
QString malformedValueExplanation(const QString &term);
/// True when the query contains grouping parentheses (core::isGroupingTerm), `or`, or a meta-tag local search has no data for
/// (`date:`, `user:`, `sort:` ...; see core::isLocalQueryMetaKey).
bool unsupportedQuery(const QString &query);

/// One term. The post must match it, or must not when `negated` (`-term`).
struct QueryTerm {
    enum class Kind {
        Tag,     ///< has the exact tag `name`
        Pattern, ///< has a tag matching `name` with `*` wildcards (`*_hair`, `blue_*`)
        Rating,  ///< `rating:x`: the post's rating is `text` (general/sensitive/questionable/explicit)
        Score,   ///< `score:`, `width:`, `height:`, `id:` compare a number: `op` is one of
        Width,   ///< "=", ">", ">=", "<", "<=" (no operator means "=")
        Height,
        Id,
        Md5,     ///< `md5:x`: the file's MD5 (its file name) matches `text`, `*` wildcards allowed
    };
    QString name; ///< the term as written, without its `-`
    bool negated = false;
    Kind kind = Kind::Tag;
    QString op;   ///< numeric kinds
    double number = 0;
    QString text; ///< Rating, Md5
};

/// A parsed local query. Every group must match; a group matches when any of its terms does. A
/// plain term is a group of one.
///
/// Native extensions of the legacy `query.ts` (which explained grouping, `score:` and `id:` as
/// unsupported), in Gelbooru's syntax: `*` wildcards in tags; the meta-tags `rating:`, `score:`,
/// `width:`, `height:`, `id:` (with `>`, `>=`, `<`, `<=`, `=`) and `md5:` (MD5 or `prefix*`); OR
/// groups. `{a ~ b ~ c}` is one group, several groups and plain terms combine with
/// AND, and the loose form `~a ~b` puts every `~` term outside braces into one more group. Terms
/// may be negated (`{a ~ -b}`). Groups do not nest. When `explanation` is set, nothing matches.
struct LocalQuery {
    QList<QList<QueryTerm>> groups;
    QString explanation;
};

LocalQuery parseLocalQuery(const QString &query);

/// What the matcher needs to know of one post. `rating` is empty when the post has none; a number
/// that is unknown never matches a comparison (so `-score:>5` keeps posts without a score).
struct MatchCandidate {
    QStringList tags;
    QString rating;
    std::optional<double> score = std::nullopt;
    std::optional<double> width = std::nullopt;
    std::optional<double> height = std::nullopt;
    std::optional<double> id = std::nullopt; ///< the source's post id (remoteId)
    QString md5 = {};                         ///< lowercase; from the file name
};

/// The MD5 Gelbooru names its files with: the file URL's last path segment without extension,
/// lowercase. Empty when that is not 32 hex digits (store::md5FromFileUrl).
QString md5FromFileUrl(const QString &fileUrl);

struct MatchOutcome {
    QList<int> indexes; ///< Candidates that matched, in input order.
    QString explanation;
};

/// Port of `matchSavedPosts`, extended as `LocalQuery` describes: every group must have a matching
/// term (or a negated term that does not match), and a restricting rating selection must contain
/// the post's rating.
MatchOutcome matchSavedPosts(const QList<MatchCandidate> &posts, const QString &query,
                             const QStringList &ratings);

/// JavaScript-compatible serialization helpers (used where a stored hash or snapshot must be
/// byte-identical with what the legacy server wrote).
using core::jsQuote;                    ///< JSON.stringify(string)
QString jsNumber(double value);         ///< String(number) for finite values

} // namespace panbooru::backend::library
