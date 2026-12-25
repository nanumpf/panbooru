#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// Tag name matching across boorus. A query is never made broader than typed: a required tag
/// without a match fails the query, an excluded one is left out (it excludes nothing there), and
/// an OR group loses only the alternatives that have no match.

/// Lower case, without spaces, underscores and hyphens.
QString foldTagName(const QString &name);
/// "saber_(fate)" -> "saber"; a name without a trailing `_(...)` unchanged.
QString withoutQualifier(const QString &name);

struct TagCandidate {
    QString name;
    QString category;
    qint64 count = -1;
};

struct TagMatch {
    enum class How { User, Same, Folded, Qualifier, Learned, Missing } how = How::Missing;
    QString name; ///< the booru's tag; empty when Missing
    bool operator==(const TagMatch &) const = default;
};

/// Steps 2 to 4 of the spec, first match wins. `sameExists`: the booru has posts for `typed`.
/// 2: the typed name when it exists. 3: candidates equal after `foldTagName`; the one with the
/// most posts when there are several (they are spellings of one tag). 4: candidates, other than
/// the typed name, that add a qualifier to `typed` (`saber` -> `saber_(fate)`), or the bare name when `typed` has
/// one (`saber_(fate)` -> `saber`; never another qualifier), when exactly one has the typed tag's
/// known category; case is ignored here too. Otherwise Missing.
TagMatch pickTagMatch(const QString &typed, const QString &typedCategory, bool sameExists,
                      const QList<TagCandidate> &candidates);

/// The plain tags of a query that need a match, without repeats: with or without `-`, inside OR
/// groups too. Not metatags (`rating:`, `sort:`, `id:`...), not wildcards. Empty for broken syntax.
QStringList matchableTags(const QString &query);

struct MatchedQuery {
    enum class Kind { Ok, MissingRequired, Broken } kind = Kind::Ok;
    QString query;                // the query with each tag replaced (Gelbooru syntax still)
    QStringList missing;          // MissingRequired: the tags that have no match
    QHash<QString, QString> used; // typed tag -> the booru's tag ("" when left out)
};

/// A tag absent from `matches` is kept as typed. A required tag that is Missing gives
/// MissingRequired; an excluded one is left out; in an OR group the missing alternatives are left
/// out, a group left with one alternative becomes that plain tag, and a group with none gives
/// MissingRequired naming all its alternatives. `query` is empty unless the kind is Ok.
MatchedQuery applyTagMatches(const QString &query, const QHash<QString, TagMatch> &matches);

/// Whether a tag of `names` (lower case) is sure to be on every post `query` finds: a required tag
/// is one of them, or all the alternatives of an OR group are. False for broken syntax.
bool everyPostHas(const QString &query, const QSet<QString> &names);
/// The terms (lower case, without `-`) that no post `query` finds has: those it excludes, but not
/// one that is only an alternative of an OR group. Empty for broken syntax.
QSet<QString> excludedTags(const QString &query);

} // namespace panbooru::core
