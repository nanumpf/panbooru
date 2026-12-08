#pragma once

#include <QList>
#include <QString>

namespace panbooru::core
{

/// Tag-query text as the search fields show it: spans for highlighting, the term at the caret for
/// autocomplete, and the leading tag for a view's title color. Understands Gelbooru's syntax:
/// `-tag` (exclusion), `{a ~ b}` OR groups, loose `~a ~b` OR terms, `key:value` meta-tags and `*`
/// wildcards. Groups do not nest.

enum class QueryTokenKind {
    Tag,          ///< a tag name (or a piece of a wildcard pattern); `name` is the whole tag
    Negation,     ///< the `-` of `-tag`
    GroupOpen,    ///< `{`
    GroupClose,   ///< `}`
    Or,           ///< `~`, standalone inside a group or as the prefix of a term
    MetaKey,      ///< `score` in `score:>10`
    MetaOperator, ///< `:`, `>`, `>=`, `<`, `<=`, `=`, `..`
    MetaValue,    ///< `10` in `score:>10`
    Wildcard,     ///< `*` in a tag pattern
};

struct QuerySpan {
    int start = 0;
    int length = 0;
    QueryTokenKind kind = QueryTokenKind::Tag;
    QString name; ///< Tag: the full tag name (wildcard patterns included); else empty
    /// The span breaks the syntax: an unbalanced or nested brace, a `~` without a term on each
    /// side, two terms in a group without a `~`, a stray brace inside a term. With `local`, also
    /// what the local search cannot apply: parentheses, the word `or`, `score:`, `id:`, `date:`.
    bool invalid = false;
};

/// Spans in text order. Whitespace is not covered. `local` marks operators the local (Favorites,
/// album) search does not support as invalid.
QList<QuerySpan> tokenizeQuery(const QString &text, bool local = false);

/// The whitespace-separated word around `cursor` (a position in `text`), split into its syntax
/// prefix (`{`, `~`, `-` in any order), the tag, and closing braces.
struct QueryWord {
    int start = 0;  ///< first character of the word
    int end = 0;    ///< one past its last character
    QString prefix; ///< e.g. "{", "~-", "-"
    QString name;   ///< the tag between prefix and closing braces
    QString closing;
    /// The part of `name` before the cursor: what autocomplete completes.
    QString typed;
};

QueryWord queryWordAt(const QString &text, int cursor);

/// Autocomplete: the word at `cursor` becomes prefix + `name` + its closing braces + one space
/// (an existing space after the word is reused). `cursor` ends after that space.
struct QueryEdit {
    QString text;
    int cursor = 0;
};

QueryEdit replaceQueryWord(const QString &text, int cursor, const QString &name);

/// The first word's tag with its syntax prefix and closing braces removed, or empty when it is a
/// meta-tag (`key:value`) or the query is empty. Names the view (`{cat ~ dog}` -> "cat").
QString leadingQueryTag(const QString &query);

} // namespace panbooru::core
