#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// Tag blacklist (docs/features/tag-blacklist.md). Native behaviour, not ported TypeScript.
///
/// A list is plain text of terms separated by whitespace (spaces or line breaks): a tag (`gore`)
/// or a rating (`rating:explicit`, also `rating:e`). Each term hides every post that has it; terms
/// on one line are not combined. A line whose first non-space character is `#` is a comment;
/// exceptions (`-tag`) and wildcards are reported and ignored. Tags are compared lowercase.
/// Ratings are kept in one form: the lowercase full Gelbooru name (`general`, `sensitive`,
/// `questionable`, `explicit`).

/// The terms that apply: tags (lowercase, no duplicates, in list order) and ratings (normalized,
/// no duplicates, in list order). Empty means nothing is blacklisted.
struct BlacklistList {
    QStringList tags;
    QStringList ratings;

    bool isEmpty() const { return tags.isEmpty() && ratings.isEmpty(); }
    /// Number of terms (tags plus ratings).
    int size() const { return int(tags.size() + ratings.size()); }
    bool operator==(const BlacklistList &) const = default;
};

/// One whitespace-separated term of the editor's text.
struct BlacklistTerm {
    enum class Kind {
        Tag,    ///< `term` is the lowercase tag
        Rating, ///< `term` is the normalized rating (`explicit`)
        Error,  ///< ignored; `message` says why
    };
    Kind kind = Kind::Tag;
    QString term;
    /// For errors: "Ignored: no exceptions", "Ignored: no wildcards" or "Ignored: unknown rating".
    QString message;
    /// 0-based line of the text (split on "\n").
    int line = 0;
    /// Offset of the term's first character in the whole text, and its length as typed.
    int start = 0;
    int length = 0;

    bool operator==(const BlacklistTerm &) const = default;
};

struct ParsedBlacklist {
    BlacklistList list;
    /// Every term in text order. Blank and comment lines have none.
    QList<BlacklistTerm> terms;
};

/// Parses the editor's text. Never fails: bad terms become `Kind::Error` entries.
ParsedBlacklist parseList(const QString &text);

/// `e`, `explicit`, `Explicit`, ... -> `explicit`; the same for general, sensitive and
/// questionable (`g`, `s`, `q`). Empty for anything else.
QString normalizeRating(QStringView rating);

/// The list that applies in a workspace: the global list when `useGlobal`, plus the workspace's
/// own list. Union without duplicates, global terms first.
BlacklistList effectiveList(const BlacklistList &global, bool useGlobal,
                            const BlacklistList &workspace);

/// Whether every post of `query` is the one it names (`id:123`): the blacklist doesn't leave it out;
/// Explore shows it blurred.
bool asksForOnePost(const QString &query);

struct UpstreamTerms {
    /// The terms to append to a Gelbooru search, each with its leading `-`: `-gore`,
    /// `-rating:explicit`.
    QStringList terms;
    /// The blacklisted tags (and `rating:x`) not sent because the query or the rating filter asks
    /// for them ("query wins"). For the "Blacklist on" tooltip.
    QStringList skipped;
};

/// The `-term`s a Gelbooru search sends for `list`.
///
/// - `query` is the search's tags as sent (after the safe-mode rewrite), whitespace separated.
///   A tag the query asks for (`gore`, also inside an OR group `{gore ~ blood}` or as `~gore`) is
///   skipped and listed in `skipped`. A tag the query already excludes (`-gore`) is not sent
///   twice and not listed; as one alternative of an OR group (`{cat ~ -gore}`) it excludes
///   nothing, so the tag is sent. Tags are compared by name only (aliases are not resolved).
///   A query for one post (`asksForOnePost`) asks for it whatever its tags and rating: every term
///   is skipped.
/// - `selectedRatings` is the view's rating restriction (any case, full names), empty when the
///   view does not restrict ratings. With a restriction no rating term is sent: a rating it
///   selects is skipped (listed in `skipped` as `rating:x`), and the others are already left out
///   by the restriction. A `rating:x` term in the query works the same way (`-rating:x` in the
///   query excludes it already), but as one alternative of an OR group it only skips its own
///   rating.
/// - `safe`: a safe workspace sends no rating terms at all (safe mode already limits the search
///   to General) and lists none as skipped.
UpstreamTerms upstreamTerms(const BlacklistList &list, const QString &query,
                            const QStringList &selectedRatings, bool safe);

/// The first term of `list` that a post matches, checked in the post's tag order, then its
/// rating: the tag (`gore`) or `rating:explicit`. Empty when none matches. `postTags` are
/// compared lowercase; `rating` may be any form `normalizeRating` accepts.
QString matchingTag(const BlacklistList &list, const QStringList &postTags, const QString &rating);

/// `matchingTag` with the list's tags hashed once, for matching many posts.
class BlacklistMatcher
{
public:
    BlacklistMatcher() = default;
    explicit BlacklistMatcher(const BlacklistList &list);
    bool isEmpty() const { return m_tags.isEmpty() && m_ratings.isEmpty(); }
    QString match(const QStringList &postTags, const QString &rating) const;

private:
    QSet<QString> m_tags;
    QSet<QString> m_ratings;
};

/// JSON form used in `AppliedView` checkpoints: `{tags: [...], ratings: [...]}`. Reading accepts
/// anything: missing or malformed input reads as an empty list; entries are re-normalized.
QJsonObject blacklistToJson(const BlacklistList &list);
BlacklistList blacklistFromJson(const QJsonValue &value);

} // namespace panbooru::core
