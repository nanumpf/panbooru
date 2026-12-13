#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/datewalk.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/tagsafety.h"

#include <QHash>
#include <functional>
#include <optional>

namespace panbooru::backend
{

class GelbooruFetcher;

/// Gelbooru source: search, tags, autocomplete, date bounds, post by id, rate-limit status and the
/// credential settings (docs/NATIVE-PLAN.md sections 6, N3, N4).
///
/// Upstream failures come back as SOURCE_AUTH_REQUIRED, RATE_LIMITED (with `retryAfterMs` in
/// `extra`), UPSTREAM_UNAVAILABLE (retryable) or UPSTREAM_INVALID.
///
/// Posts get `mediaRef` = MediaRef::item(itemId) when `(gelbooru, id)` is already a saved item,
/// otherwise MediaRef::remote(fileUrl) (an opaque hash; the URL stays in Backend::remoteMedia()). They also carry `previewRef` and `sampleRef` (remote refs
/// for the upstream thumbnail and mid-size sample, absent when the post has none) so the media
/// service can pick the cheapest source per recipe.
class SourceService : public Service
{
    Q_OBJECT
public:
    explicit SourceService(Backend &backend);

    /// `{posts: [post], total?}`: one page of 20. In a safe workspace the rating filter is
    /// intersected with General and the query's own rating terms are dropped.
    ///
    /// Tag blacklist (docs/features/tag-blacklist.md): after that rewrite the search appends the
    /// `-term`s of `blacklist` (core::searchBlacklistTerms). Explore passes the list its view was
    /// applied with (an empty list for a view searched without it); without one the search uses
    /// the held workspace's current list (`Backend::blacklist()`). Results are not filtered
    /// locally.
    void search(const QString &query, const QStringList &ratings, qint64 page, Reply reply);
    void searchWith(const QString &query, const QStringList &ratings, qint64 page,
                    const std::optional<core::BlacklistList> &blacklist, Reply reply);
    /// The `tags` a search sends: the safe-mode rewrite and rating filter, then the `-term`s of
    /// `blacklist`. Empty optional when a safe workspace's rating filter leaves nothing to search.
    static std::optional<QString> frozenSearchTags(const QString &query, const QStringList &ratings,
                                                   const core::BlacklistList &blacklist, bool safe);
    /// `{total}` of the search without any blacklist terms (same safe-mode rewrite and rating
    /// filter), from one request for a single post; 0 when Gelbooru gives no total. Explore
    /// subtracts its page's total to show how many posts the blacklist hid.
    void count(const QString &query, const QStringList &ratings, Reply reply);
    /// `{fromId?, toId?}` for local `YYYY-MM-DD` days in `timeZone` (either may be empty).
    /// BAD_REQUEST for invalid or inverted dates.
    void dateBounds(const QString &from, const QString &to, const QString &timeZone, Reply reply);
    /// `{post}`. BAD_REQUEST for a non-numeric id, NOT_FOUND (also for a hidden post in safe mode).
    void postById(const QString &id, Reply reply);
    /// `{tags: [{name, category, count}]}`.
    void tags(const QStringList &names, Reply reply);
    /// `{suggestions: [{name, category, count}]}` for the last typed term. In a safe workspace the
    /// suggestions go through TagSafety::filter: mostly explicit tags are left out and `count` is
    /// the tag's General count.
    void autocomplete(const QString &pattern, Reply reply);
    /// Rate-limit state: `{limited, retryAfterMs, consecutiveFailures, api, media}`.
    void status(Reply reply);
    /// `{configured, validated, userId?, unavailable?}`. Retries an unreadable keychain.
    void settings(Reply reply);
    /// Stores credentials without validating them (tests, tools). BAD_REQUEST, SECRET_UNAVAILABLE.
    void saveSettings(const QString &userId, const QString &apiKey, Reply reply);
    /// Validates `userId`/`apiKey` against Gelbooru and stores them, or with both empty validates
    /// the stored ones. SOURCE_AUTH_REQUIRED when rejected.
    void validateSettings(const QString &userId, const QString &apiKey, Reply reply);
    void clearSettings(Reply reply);

    struct PostResult {
        enum class Status { Ok, NotFound, Failed } status = Status::Failed;
        gelbooru::Post post; ///< Includes the upstream URLs (backend-internal).
        UpstreamResult upstream;
    };
    /// Typed access for other services (e.g. saving a post): fetches one post by id.
    void fetchPost(const QString &id, QObject *context, std::function<void(PostResult)> done);

    /// Tag metadata for `names`, from the `source_tags` cache (24 h) or upstream.
    struct TagsResult {
        bool ok = false;
        QList<gelbooru::Tag> tags;
        UpstreamResult upstream;
    };
    void lookupTags(const QStringList &names, QObject *context, std::function<void(TagsResult)> done);

    GelbooruClient &client() { return m_client; }
    TagSafety &tagSafety() { return m_tagSafety; }
    /// The error result for an upstream failure (also used by NotesService).
    static Result failureFor(const UpstreamResult &upstream);
    GelbooruFetcher *gelbooruFetcher() const;

private:
    struct Window {
        std::optional<qint64> fromId;
        std::optional<qint64> toId;
    };

    /// Post JSON array with `mediaRef` (and preview/sample refs) filled in.
    /// Adds media refs, remembers every post's rating in `Backend::ratings()` and, in a safe
    /// workspace, drops posts that are not General (docs/SAFE-MODE-PLAN.md).
    void annotate(const QList<gelbooru::Post> &posts, std::function<void(QJsonArray)> done);
    QJsonObject settingsJson() const;

    GelbooruClient m_client;
    TagSafety m_tagSafety;
    QHash<qint64, qint64> m_resolved; ///< Resolved instants: ids never move once assigned.
    std::optional<DatePost> m_newest;
    qint64 m_newestAt = 0;
};

} // namespace panbooru::backend
