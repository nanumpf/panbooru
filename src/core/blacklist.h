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
/// A list is plain text, one term per line: a tag (`gore`) or a rating (`rating:explicit`, also
/// `rating:e`). Comments (`#`) and blank lines are ignored; exceptions (`-tag`), wildcards and
/// several terms on one line are reported and ignored. Tags are compared lowercase. Ratings are
/// kept in one form: the lowercase full Gelbooru name (`general`, `sensitive`, `questionable`,
/// `explicit`).

/// The terms that apply: tags (lowercase, no duplicates, in list order) and ratings (normalized,
/// no duplicates, in list order). Empty means nothing is blacklisted.
struct BlacklistList {
    QStringList tags;
    QStringList ratings;

    bool isEmpty() const { return tags.isEmpty() && ratings.isEmpty(); }
    /// Number of terms (tags plus ratings), as shown next to the edit buttons ("12 tags").
    int size() const { return int(tags.size() + ratings.size()); }
    bool operator==(const BlacklistList &) const = default;
};

/// What one line of the editor's text is.
struct BlacklistLine {
    enum class Kind {
        Blank,   ///< empty or whitespace only
        Comment, ///< starts with `#` (after leading whitespace)
        Tag,     ///< `term` is the lowercase tag
        Rating,  ///< `term` is the normalized rating (`explicit`)
        Error,   ///< ignored; `message` says why
    };
    Kind kind = Kind::Blank;
    QString term;
    /// For errors: "Ignored: no exceptions", "Ignored: no wildcards",
    /// "Ignored: one tag per line" or "Ignored: unknown rating".
    QString message;

    bool operator==(const BlacklistLine &) const = default;
};

struct ParsedBlacklist {
    BlacklistList list;
    /// One entry per line of the text (split on "\n"; a trailing "\r" is ignored).
    QList<BlacklistLine> lines;
};

/// Parses the editor's text. Never fails: bad lines become `Kind::Error` entries.
ParsedBlacklist parseList(const QString &text);

/// `e`, `explicit`, `Explicit`, ... -> `explicit`; the same for general, sensitive and
/// questionable (`g`, `s`, `q`). Empty for anything else.
QString normalizeRating(QStringView rating);

struct SplitPaste {
    /// The pasted text with one term per line. Comment lines (`#`) and blank lines are kept
    /// whole; other lines are split on whitespace. Line order is kept.
    QString text;
    /// Lines that held more than one term (the 3 in "Split 3 lines into 7 tags").
    int splitLines = 0;
    /// Terms those lines became (the 7). Single-term lines are not counted.
    int splitTags = 0;

    bool operator==(const SplitPaste &) const = default;
};

/// Splits pasted text into one term per line, for the editor's paste.
SplitPaste splitPaste(const QString &text);

/// The list that applies in a workspace: the global list when `useGlobal`, plus the workspace's
/// own list. Union without duplicates, global terms first.
BlacklistList effectiveList(const BlacklistList &global, bool useGlobal,
                            const BlacklistList &workspace);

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
///   twice and not listed. Tags are compared by name only (aliases are not resolved).
/// - `selectedRatings` is the view's rating restriction (any case, full names), empty when the
///   view does not restrict ratings. With a restriction no rating term is sent: a rating it
///   selects is skipped (listed in `skipped` as `rating:x`), and the others are already left out
///   by the restriction. A `rating:x` term in the query works the same way (`-rating:x` in the
///   query excludes it already).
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
