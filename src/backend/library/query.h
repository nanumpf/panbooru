#pragma once

#include <QList>
#include <QString>
#include <QStringList>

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
/// True when the query contains parentheses, `or`, `score:`, `id:` or `date:` tokens.
bool unsupportedQuery(const QString &query);

/// One tag term: the post must have `name`, or must not have it when `negated` (`-tag`).
struct QueryTerm {
    QString name;
    bool negated = false;
};

/// A parsed local query. Every group must match; a group matches when any of its terms does. A
/// plain term is a group of one.
///
/// Native extension of the legacy `query.ts` (which explained all grouping as unsupported): OR
/// in Gelbooru's syntax. `{a ~ b ~ c}` is one group, several groups and plain terms combine with
/// AND, and the loose form `~a ~b` puts every `~` term outside braces into one more group. Terms
/// may be negated (`{a ~ -b}`). Groups do not nest. When `explanation` is set, nothing matches.
struct LocalQuery {
    QList<QList<QueryTerm>> groups;
    QString explanation;
};

LocalQuery parseLocalQuery(const QString &query);

/// What the matcher needs to know of one post. `rating` is empty when the post has none.
struct MatchCandidate {
    QStringList tags;
    QString rating;
};

struct MatchOutcome {
    QList<int> indexes; ///< Candidates that matched, in input order.
    QString explanation;
};

/// Port of `matchSavedPosts`, extended with OR groups (see `LocalQuery`): every group must have a
/// matching term (an exact tag present, or a `-tag` absent), and a restricting rating selection
/// must contain the post's rating.
MatchOutcome matchSavedPosts(const QList<MatchCandidate> &posts, const QString &query,
                             const QStringList &ratings);

/// JavaScript-compatible serialization helpers (used where a stored hash or snapshot must be
/// byte-identical with what the legacy server wrote).
QString jsQuote(const QString &text);   ///< JSON.stringify(string)
QString jsNumber(double value);         ///< String(number) for finite values

} // namespace panbooru::backend::library
