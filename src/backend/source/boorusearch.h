#pragma once

#include "backend/source/gelboorunormalize.h"
#include "core/blacklist.h"
#include "core/booruprofile.h"
#include "core/tagmatch.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

/// What a search sends to a booru and what is checked in the reply (SourceService::searchOn).
namespace panbooru::backend::boorusearch
{

/// The tags a search sends before blacklist terms: the safe-mode rewrite and the rating filter.
/// Empty optional when a safe workspace's rating filter leaves nothing to search.
std::optional<QString> searchTags(const QString &query, const QStringList &ratings, bool safe);

/// `ratings` in their long lower-case form (`General`, `g` -> `general`), unknown ones left out.
QStringList normalizedRatings(const QStringList &ratings);

/// A blacklist in a booru's own tag names.
struct MatchedBlacklist {
    core::BlacklistList list;  ///< to send: without the tags the booru doesn't have
    QStringList typed;         ///< typed names it doesn't send, for `booruSearch`'s check
};

/// `blacklist` with each tag replaced by its match; a tag absent from `matches` stays as typed.
/// Tags that `query`, the search as typed, asks for are left out ("query wins" must not depend
/// on how the booru spells them).
MatchedBlacklist matchedBlacklist(const core::BlacklistList &blacklist, const QString &query,
                                  const QHash<QString, core::TagMatch> &matches);

/// A search on a booru other than Gelbooru: what it sends and what is checked in its reply.
struct BooruSearch {
    enum class Kind { Search, Nothing, Unsupported } kind = Kind::Search;
    QString tags;
    QSet<QString> ratings; ///< the ratings a post may have; empty: any
    core::BlacklistList excluded; ///< the blacklist terms meant to exclude posts
};

/// `Nothing` when a safe workspace's rating filter leaves nothing to search, `Unsupported` when
/// core::translateQuery can't write the query for `profile`. Blacklist terms it can't write are
/// left out of `tags` but kept in `excluded`, and so are the tags of `alsoChecked` that the query
/// doesn't ask for (the typed names of a MatchedBlacklist).
BooruSearch booruSearch(const QString &query, const QStringList &requestedRatings,
                        const core::BlacklistList &blacklist, bool safe,
                        const core::BooruProfile &profile, const QStringList &alsoChecked = {});

/// The posts of a reply that `search` asked for: a rating in `search.ratings` (when restricted)
/// and no tag or rating in `search.excluded`, in reply order.
QList<gelbooru::Post> requestedPosts(const BooruSearch &search, const QList<gelbooru::Post> &posts);

} // namespace panbooru::backend::boorusearch
