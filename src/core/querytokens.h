#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <optional>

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
    /// what the local search cannot apply: grouping parentheses, the word `or`, meta-tags other than
    /// those `isLocalQueryMetaKey` names (`date:`, `user:`, `sort:` ...).
    bool invalid = false;
    /// Part of `invalid` that typing finishes: a group still waiting for a term (`{`, `{a ~ }`),
    /// an unclosed `{`. The field shows these only when it is not being edited.
    bool incomplete = false;
};

/// Gelbooru meta-tag keys (`rating`, `score`, `user`, `sort` ...), case-insensitive. Any other
/// `a:b` is a tag name (`re:zero`).
bool isQueryMetaKey(QStringView key);
/// The meta-tags the local (Favorites, album) search applies: `rating`, `score`, `width`,
/// `height`, `id`, `md5`. Other meta-tags are unsupported there.
bool isLocalQueryMetaKey(QStringView key);
/// True when the parentheses of `term` (a word without its group marks and `-`) group terms, which
/// the local search cannot apply: `(solo`, `2girls)`, `(solo)`, `()`. In a tag's name they are
/// balanced and not around a whole word (`saber_(fate)`), or it has no letter or digit (`:)`).
bool isGroupingTerm(QStringView term);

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

struct QueryEdit {
    QString text;
    int cursor = 0;
};

/// Autocomplete: the word at `cursor` becomes prefix + `name` + its closing braces. Inside an OR
/// group the caret then moves on as `advanceQueryGroup` does (to the next slot, or out of the
/// group); elsewhere one space follows (an existing space after the word is reused) and the caret
/// ends after it.
QueryEdit replaceQueryWord(const QString &text, int cursor, const QString &name);

/// Auto-closing OR groups in the search field. Typing `{` where the next character is whitespace
/// or the end inserts a scaffold `{ ~ }` with the caret after the `{`; anything else (a `{`
/// typed in front of a word) is left to the field.
std::optional<QueryEdit> openQueryGroup(const QString &text, int cursor);

/// Space (or an accepted suggestion) at the end of a term inside an OR group: from a slot followed
/// by ` ~ ` the caret moves past it into the next slot; from a slot followed by `}` it leaves the
/// group, past the `}` and one space (inserted if missing). An empty slot keeps the caret where it
/// is (the space is swallowed). Nullopt when the caret is not at such a place, so the space is
/// typed normally.
std::optional<QueryEdit> advanceQueryGroup(const QString &text, int cursor);

/// `{` typed over a selection: the words it touches (widened to whole words) become one OR group,
/// `cat dog -bird` -> `{cat ~ dog ~ -bird}`, caret after the `}`. Existing `{`, `}` and `~` marks
/// in the selection are dropped (groups do not nest); the words keep their `-`. A single word
/// becomes `{cat ~ }` with the caret in the empty second slot. Nullopt when the selection holds no
/// term.
std::optional<QueryEdit> wrapQueryGroup(const QString &text, int selectionStart, int selectionEnd);

/// Backspace right after the `{` of an untouched scaffold `{ ~ }`: removes the whole scaffold.
std::optional<QueryEdit> removeEmptyQueryGroup(const QString &text, int cursor);

/// The query split into pieces: "{", "}", "~" and terms (braces split off their terms).
QStringList queryPieces(const QString &query);

/// Tidies OR groups, as a query is submitted: a `~` without a term (or group) on both sides and
/// empty `{}` groups are dropped, and a group left with one term becomes that term (`{cat ~ }` ->
/// `cat`). Whitespace collapses to single spaces; braces are glued to their terms (`{a ~ b}`).
QString tidyQueryGroups(const QString &query);

/// The first word's tag with its syntax prefix and closing braces removed, or empty when it is a
/// meta-tag (`key:value`) or the query is empty. Names the view (`{cat ~ dog}` -> "cat").
QString leadingQueryTag(const QString &query);

} // namespace panbooru::core
