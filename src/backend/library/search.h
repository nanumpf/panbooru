#pragma once

#include "core/blacklist.h"
#include "itemjson.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <optional>

namespace panbooru::backend::library
{

/// Local search over saved items: the library's own copy of a favorites list or an album, no
/// upstream access. Reusable by any service (album and saved-search content, collection imports
/// reading local sources). Call on the DB thread (or any thread with its own connection).
///
/// Semantics are the legacy `search.ts` / `query.ts`: a query is whitespace-separated exact tags,
/// `-tag` excludes, parentheses / `or` / `score:` / `id:` / `date:` are explained as unsupported
/// and match nothing. Native extension: OR groups in Gelbooru's syntax, `{a ~ b}` and `~a ~b`
/// (see `LocalQuery` in query.h); `ratings` restricts to stored ratings unless it is empty or has all four.
/// Tag blacklist for albums and favorites (docs/features/tag-blacklist.md, "In albums and
/// favorites"). Collections use the current effective list (`Backend::blacklist()`) on every load.
struct SearchBlacklist {
    enum class Mode {
        Show, ///< nothing happens (also the default: imports and jobs never filter)
        Blur, ///< matches stay in place; `SavedRow::blacklistTag` names the matching term
        Hide, ///< matches are removed before offset/limit, so pages and `total` stay right
    };
    Mode mode = Mode::Show;
    core::BlacklistList list;

    /// "blur" / "hide" / "show" (Prefs `blacklist/collectionsMode`); anything else reads as Blur,
    /// the preference's default.
    static Mode modeFromString(const QString &mode);
};

struct SearchSpec {
    enum class Scope { Favorites, Album };
    Scope scope = Scope::Favorites;
    QString albumId; ///< For Scope::Album.
    QString query;
    QStringList ratings; ///< Lowercase: general sensitive questionable explicit. Empty = any.
    /// Media filter, UI labels "Images", "Animated images", "Videos". Empty or all three = any.
    /// Judged on the stored file URL's extension (same as collection imports).
    QStringList media;
    /// "Date added" (default), "Newest", "Oldest", "Highest score", "Random". Unknown values fall
    /// back to "Date added".
    QString sort = QStringLiteral("Date added");
    qint64 seed = 0; ///< Salt for "Random": same seed, same order.
    /// Optional window on the post's own creation time (snapshot postedAt, ms): [from, to).
    /// Native extension for saved searches/imports; the library UI does not use it. Items without
    /// a postedAt never match when a bound is set.
    std::optional<qint64> postedFromMs;
    std::optional<qint64> postedToMs;
    QStringList excludeIds; ///< Item ids to leave out (import bookkeeping).
    /// Safe mode: only posts rated General match (docs/SAFE-MODE-PLAN.md). Display callers set it
    /// from `Backend::safeMode()`; imports and jobs leave it false.
    bool safeOnly = false;
    /// Applied after `safeOnly`, before offset/limit. `countItems` never applies it.
    SearchBlacklist blacklist;
    int offset = 0;         ///< Applied after filtering.
    int limit = -1;         ///< < 0: all.
};

struct SearchResult {
    QList<SavedRow> rows; ///< The requested page of matches, in order.
    int total = 0;        ///< Matches before offset/limit.
    QString explanation;  ///< Non-empty when the query used an unsupported operator or a malformed OR group.
};

SearchResult searchItems(QSqlDatabase &db, const SearchSpec &spec);

/// Applies `blacklist` to rows outside a search (single items patched into a collection view):
/// Blur sets `blacklistTag` on matches, Hide drops them, Show returns `rows` unchanged.
QList<SavedRow> applyBlacklist(const QList<SavedRow> &rows, const SearchBlacklist &blacklist);

/// Rows -> item JSON (see itemjson.h), with one shared tag-category cache.
QJsonArray presentItems(QSqlDatabase &db, const QList<SavedRow> &rows);

/// Number of items in a favorites list or album (no filtering except `safeOnly`; in Hide mode the
/// count includes blacklisted posts).
int countItems(QSqlDatabase &db, SearchSpec::Scope scope, const QString &albumId = {},
               bool safeOnly = false);

struct TagSuggestion {
    QString name;
    int count = 0;
    QString category; ///< From the `source_tags` cache (stale is fine); "unknown" when absent.
};

/// Tags present on posts of the scope that start with `pattern` (case-insensitive), most used
/// first, then alphabetical. Empty for a blank pattern. With `safeOnly`, only General posts count.
QList<TagSuggestion> suggestTags(QSqlDatabase &db, SearchSpec::Scope scope, const QString &albumId,
                                 const QString &pattern, bool safeOnly = false);

/// `{name: category}` for `names` from the `source_tags` cache (Gelbooru, stale entries included,
/// no upstream lookup); names missing from the cache map to "unknown". Colors the collection
/// search field.
QJsonObject cachedTagCategories(QSqlDatabase &db, const QStringList &names);

} // namespace panbooru::backend::library
