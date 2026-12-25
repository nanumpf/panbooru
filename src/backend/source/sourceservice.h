#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/boorusearch.h"
#include "backend/source/datewalk.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/joinedlookups.h"
#include "backend/source/tagmatcher.h"
#include "backend/source/tagsafety.h"

#include <QHash>
#include <QPointer>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

namespace panbooru::backend
{

class GelbooruFetcher;

/// The boorus as a source: search, tags, autocomplete, date bounds, post by key, rate-limit status
/// and the boorus' credential settings (docs/NATIVE-PLAN.md sections 6, N3, N4). The `...On`
/// methods take a booru id (core::PostKey::booru); the others are Gelbooru's and forward with
/// "gelbooru". One GelbooruClient and one TagSafety per booru, created on demand and dropped when
/// BooruRegistry::changed says the booru is gone or switched off (a request already out still
/// answers its caller).
///
/// Upstream failures come back as SOURCE_AUTH_REQUIRED, RATE_LIMITED (with `retryAfterMs` in
/// `extra`), UPSTREAM_UNAVAILABLE (retryable) or UPSTREAM_INVALID, their messages naming the
/// booru. A booru that is not BooruRegistry::usable (off, removed, without its key, or without
/// General in a safe workspace) answers BOORU_UNAVAILABLE, and a query core::translateQuery can't
/// write for it BOORU_UNSUPPORTED; neither sends a request.
///
/// Posts carry their key as `id` (core::PostKey) and get `mediaRef` = MediaRef::item(itemId) when
/// the post, or the same file from another booru, is already a saved item
/// (library::itemsForPosts), otherwise MediaRef::remote(fileUrl) (an opaque hash; the URL stays in
/// Backend::remoteMedia()). They also carry `previewRef` and `sampleRef` (remote refs for the
/// upstream thumbnail and mid-size sample, absent when the post has none) so the media service can
/// pick the cheapest source per recipe. Every post's md5 goes to Backend::postHashes().
class SourceService : public Service
{
    Q_OBJECT
public:
    explicit SourceService(Backend &backend);
    /// Shows the tag warm-up in the task bar (JobService::setTagCheckProvider).
    void start() override;

    /// `{posts: [post], total?, fetched?}`: one page of 20 (`fetched`: see `searchOn`). In a safe
    /// workspace the rating filter is intersected with General and the query's own rating terms
    /// are dropped.
    ///
    /// Tag blacklist (docs/features/tag-blacklist.md): after that rewrite the search appends the
    /// `-term`s of `blacklist` (core::searchBlacklistTerms). Explore passes the list its view was
    /// applied with (an empty list for a view searched without it); without one the search uses
    /// the held workspace's current list (`Backend::blacklist()`). Results are not filtered
    /// locally.
    void search(const QString &query, const QStringList &ratings, qint64 page, Reply reply);
    void searchWith(const QString &query, const QStringList &ratings, qint64 page,
                    const std::optional<core::BlacklistList> &blacklist, Reply reply);
    /// `searchWith` on `booru`. On a booru other than Gelbooru the sent tags (safe-mode rewrite,
    /// rating filter, blacklist terms) go through core::translateQuery; a blacklist term it can't
    /// write is left out of the request. Since such a site's index can lag, the reply's posts are
    /// then also checked here: a post outside the rating filter (in a safe workspace: not General)
    /// or with a blacklisted tag sent (or left out) is dropped. `total` stays the site's count;
    /// `fetched` is the number of posts the site's page held before any was dropped, on Gelbooru by
    /// safe mode (paging ends on a page shorter than 20 of those, not of the posts kept).
    void searchOn(const QString &booru, const QString &query, const QStringList &ratings,
                  qint64 page, const std::optional<core::BlacklistList> &blacklist, Reply reply);
    /// `searchOn` with the query's tags matched for `booru` first (TagMatcher). Data gains
    /// `tagsUsed: {typed: used}` ("" for a tag left out). A required tag without a match answers
    /// BOORU_MISSING_TAG ("<Booru> has no tag <tag>") with `extra.missing: [tag]` and
    /// `extra.tagsUsed`; nothing broader is ever searched.
    ///
    /// With every tag known this is one search. Else the search goes out with the unknown tags as
    /// typed while they are looked up, and its answer is held until then: it is the reply when the
    /// query was right (a tag that could not be looked up stays as typed), otherwise the booru is
    /// searched again. Blacklist tags never wait: their stored matches are used (a missing one is
    /// not sent, the reply is checked for both names), unknown ones are sent as typed and looked
    /// up for later searches (TagMatcher::resolveInBackground). One past its age is used too, and
    /// looked up the same way.
    ///
    /// Data also gains `matched`, an opaque object of what was sent. Given back with the same
    /// search, for another page of the same result, it is used as it is: nothing is read or
    /// looked up, whatever the stored matches say by then.
    ///
    /// `wanted` says whether somebody still waits for the reply (empty: always). Once it is false
    /// no further search is sent, and then `reply` is not called.
    void searchMatchedOn(const QString &booru, const QString &query, const QStringList &ratings,
                         qint64 page, const std::optional<core::BlacklistList> &blacklist,
                         Reply reply, const QJsonObject &matched = {},
                         std::function<bool()> wanted = {});
    /// The `tags` a search sends: the safe-mode rewrite and rating filter, then the `-term`s of
    /// `blacklist`. Empty optional when a safe workspace's rating filter leaves nothing to search.
    static std::optional<QString> frozenSearchTags(const QString &query, const QStringList &ratings,
                                                   const core::BlacklistList &blacklist, bool safe);
    /// `{total}` of the search without any blacklist terms (same safe-mode rewrite and rating
    /// filter), from one request for a single post; 0 when Gelbooru gives no total. Explore
    /// subtracts its page's total to show how many posts the blacklist hid.
    void count(const QString &query, const QStringList &ratings, Reply reply);
    void countOn(const QString &booru, const QString &query, const QStringList &ratings,
                 Reply reply);
    /// `{fromId?, toId?}` for local `YYYY-MM-DD` days in `timeZone` (either may be empty).
    /// BAD_REQUEST for invalid or inverted dates.
    void dateBounds(const QString &from, const QString &to, const QString &timeZone, Reply reply);
    /// `dateBounds` on `booru`, from that booru's own id samples and walk state.
    void dateBoundsOn(const QString &booru, const QString &from, const QString &to,
                      const QString &timeZone, Reply reply);
    /// `{post}` for a post key. BAD_REQUEST for a non-numeric id, NOT_FOUND (also for a hidden
    /// post in safe mode).
    void postById(const QString &id, Reply reply);
    /// `{tags: [{name, category, count}], unanswered: [name]}`; `unanswered`: see TagsResult.
    void tags(const QStringList &names, Reply reply);
    /// `tags` on `booru`. Another booru is asked one `name=` per tag (at most 4 at once per
    /// booru), each reply filtered to the tag asked for. A tag whose category Gelbooru's cache
    /// knows takes it from there without a request; its `count` on this booru is then unknown:
    /// `null` (stored as -1). Misses are cached too (category "").
    void tagsOn(const QString &booru, const QStringList &names, Reply reply);
    /// `{suggestions: [{name, category, count}]}` for the last typed term. In a safe workspace the
    /// suggestions go through TagSafety::filter: mostly explicit tags are left out and `count` is
    /// the tag's General count.
    void autocomplete(const QString &pattern, Reply reply);
    /// `autocomplete` on `booru`. Another booru's `autocomplete.php` labels ("name (count)") give
    /// name and count; the category comes from the cached tags of that booru, else Gelbooru's,
    /// else it is "unknown".
    void autocompleteOn(const QString &booru, const QString &pattern, Reply reply);
    /// Rate-limit state: `{limited, retryAfterMs, consecutiveFailures, api, media}`.
    void status(Reply reply);
    /// `{configured, validated, userId?, unavailable?}`. Retries an unreadable keychain.
    void settings(Reply reply);
    /// `settings` for any booru (no check that it is registered: an unknown one is unconfigured).
    void settingsOn(const QString &booru, Reply reply);
    /// Stores credentials without validating them (tests, tools). BAD_REQUEST, SECRET_UNAVAILABLE.
    void saveSettings(const QString &userId, const QString &apiKey, Reply reply);
    /// Validates `userId`/`apiKey` against Gelbooru and stores them, or with both empty validates
    /// the stored ones. SOURCE_AUTH_REQUIRED when rejected.
    void validateSettings(const QString &userId, const QString &apiKey, Reply reply);
    void clearSettings(Reply reply);
    /// `validateSettings` for any registered booru, asking it for one post with only these
    /// credentials and storing them under `secretKeys(booru)`. Data as `settings`, for that booru.
    /// NOT_FOUND for an unknown booru and for one removed before it answered (nothing is stored),
    /// BOORU_UNAVAILABLE for one that is switched off.
    /// Calls BooruRegistry::credentialsChanged once the keys are written.
    void validateSettingsOn(const QString &booru, const QString &userId, const QString &apiKey,
                            Reply reply);
    /// `clearSettings` for any registered booru; calls BooruRegistry::credentialsChanged.
    void clearSettingsOn(const QString &booru, Reply reply);

    struct PostResult {
        enum class Status { Ok, NotFound, Failed } status = Status::Failed;
        gelbooru::Post post; ///< Includes the upstream URLs (backend-internal).
        UpstreamResult upstream;
    };
    /// Typed access for other services (e.g. saving a post): fetches one post by key. Failed
    /// with Reason::Unavailable when its booru has no client (`clientFor`).
    void fetchPost(const QString &id, QObject *context, std::function<void(PostResult)> done);

    /// Tag metadata for `names`, from the `source_tags` cache (24 h) or upstream.
    struct TagsResult {
        bool ok = false;
        QList<gelbooru::Tag> tags; ///< `count` -1: unknown (see `tagsOn`)
        /// Names that are in neither `tags` nor known to be missing: their request failed (also
        /// with `ok`, when others were answered). They must not pass for tags the booru lacks.
        QStringList unanswered;
        UpstreamResult upstream;
        /// The booru isn't usable: nothing was asked or stored, `tags` are what the cache holds
        /// (stale rows too; Gelbooru's category for another booru), the rest category "unknown"
        /// with an unknown count.
        bool unavailable = false;
    };
    void lookupTags(const QStringList &names, QObject *context, std::function<void(TagsResult)> done);
    /// `lookupTags` on `booru`, as `tagsOn` describes. On another booru a lookup of a name already
    /// queued or out joins it; a queued one whose callers are all gone is not sent. At most 100
    /// names per call and 400 waiting per booru are asked; the others come back with category
    /// "unknown" and an unknown count, and nothing is stored for them. A booru that isn't usable
    /// is not asked: see TagsResult::unavailable.
    /// `asker` Background: work that goes on whatever workspace is held (a running search download);
    /// it is asked in a safe workspace too, as its posts and files are.
    enum class TagAsker { Workspace, Background };
    void lookupTagsOn(const QString &booru, const QStringList &names, QObject *context,
                      std::function<void(TagsResult)> done, TagAsker asker = TagAsker::Workspace);
    /// The tag as `booru` itself knows it: always from a row of that booru with a known count (at
    /// most 24 h old) or a `name=` request; never Gelbooru's category for another booru. nullopt:
    /// the booru has no such tag. `ok` false: it could not be asked (nothing is stored). A request
    /// only asked for in the `background` waits in the booru's queue until no other one does.
    void tagOn(const QString &booru, const QString &name, QObject *context,
               std::function<void(bool ok, std::optional<gelbooru::Tag>)> done,
               InBackground background = {});
    /// Whether `booru` can be asked and its posts tell their tags in one request
    /// (`BooruProfile::postTagInfo`).
    bool hasPostTagInfo(const QString &booru, TagAsker asker = TagAsker::Workspace);
    /// For a `postTagInfo` booru: asks the post query `params` (`s=post`) once more for its posts'
    /// tags (`GelbooruClient::requestTagInfo`) and stores them in the tag cache, so that lookups of
    /// those names need no request of their own. `done(ok)` on `context`'s thread; false when it
    /// could not be asked or failed (nothing stored).
    void storePostTags(const QString &booru, const Params &params, QObject *context,
                       std::function<void(bool ok)> done, TagAsker asker = TagAsker::Workspace);
    /// Brings the tags `names` of the post `postKey` on a `postTagInfo` booru into the tag cache:
    /// one request for the whole post, unless every name is cached and fresh. One such request
    /// per booru is out at once; of those waiting, the newest goes first, those asked `ahead` (the
    /// neighbours a viewer warms) after the others, and beyond `kMaxWaitingPostTags` the oldest
    /// (`ahead` first) are dropped. `done(ok)` on `context`'s thread; false when the post could
    /// not be asked (not such a booru, failed, dropped). Names the post no longer has stay
    /// uncached: `lookupTagsOn` asks for them one by one.
    void cachePostTags(const QString &postKey, const QStringList &names, bool ahead,
                       QObject *context, std::function<void(bool ok)> done);
    static constexpr int kMaxWaitingPostTags = 6;
    /// Names starting with `prefix`, most posts first (autocomplete.php; Gelbooru:
    /// `name_pattern=<prefix>%`, limit 20). `complete` false: the reply was as long as the site's
    /// limit, there may be more. Shares the queue of the single-tag lookups.
    void tagCandidatesOn(const QString &booru, const QString &prefix, QObject *context,
                         std::function<void(bool ok, QStringList names, bool complete)> done,
                         InBackground background = {});
    TagMatcher &tagMatcher() { return m_tagMatcher; }

    /// Gelbooru's client and TagSafety (always there, also while Gelbooru is switched off).
    GelbooruClient &client() { return m_client; }
    TagSafety &tagSafety() { return m_tagSafety; }
    /// The booru's client; null when it can't be asked at all (not registered, switched off, or
    /// its required key missing).
    GelbooruClient *clientFor(const QString &booru);
    /// The booru's name ("Gelbooru", "Safebooru"); its id when it is not registered.
    QString booruName(const QString &booru) const;
    /// Why `booru` can't be asked, as a sentence naming it: "<name> is switched off", "<id> was
    /// removed" (also for one never added), "<name> needs its user id and API key", and with
    /// `safe` "Safe workspaces search Gelbooru only" (any other booru). Empty when it can
    /// be asked (BooruRegistry::usable).
    QString unusableReason(const QString &booru, bool safe = false) const;
    /// The error result for an upstream failure (also used by NotesService), naming the booru.
    static Result failureFor(const UpstreamResult &upstream,
                             const QString &booruName = QStringLiteral("Gelbooru"));
    GelbooruFetcher *gelbooruFetcher() const;

private:
    struct MatchedSearch;
    using MatchedSearchPtr = std::shared_ptr<MatchedSearch>;

    /// `searchOn`, also without the posts of `matched` (boorusearch::booruSearch; on Gelbooru its
    /// `sent` tags only, whose replies are not checked).
    void searchPosts(const QString &booru, const QString &query, const QStringList &ratings,
                     qint64 page, const core::BlacklistList &blacklist,
                     const boorusearch::MatchedBlacklist &matched, Reply reply);
    /// Searches with `tags` and the search's blacklist matches. When the blacklist hides every
    /// post the tags ask for, the reply is an empty last page and nothing is sent.
    void sendMatched(const MatchedSearchPtr &search, const core::MatchedQuery &tags, Reply reply);
    /// Sends the query with the unknown tags as typed and looks those up at the same time.
    void searchWhileMatching(const MatchedSearchPtr &search, const core::MatchedQuery &typed,
                             const TagMatcher::Matches &known, const QStringList &unknown);
    /// Replies to the search with `result`, the booru's answer to `tags`.
    void answerMatched(const MatchedSearchPtr &search, const core::MatchedQuery &tags,
                       Result result);
    void answerMissing(const MatchedSearchPtr &search, const core::MatchedQuery &tags);

    struct Window {
        std::optional<qint64> fromId;
        std::optional<qint64> toId;
    };

    /// One booru's client, its TagSafety and its queue of single-tag lookups. Callbacks hold it
    /// by shared_ptr, so a dropped booru lives until its last request has answered.
    struct TagWaiter {
        QPointer<QObject> context; ///< gone: not called back
        std::function<void(UpstreamResult)> done;
        InBackground background;
    };
    /// One request of the queue: the tag `text`, or the names starting with it.
    struct TagRequest {
        QString text;
        bool prefix = false;
        bool operator==(const TagRequest &) const = default;
        friend size_t qHash(const TagRequest &r, size_t seed = 0)
        {
            return qHashMulti(seed, r.text, r.prefix);
        }
    };
    struct Booru {
        GelbooruClient *client = nullptr;
        TagSafety *tagSafety = nullptr;
        std::unique_ptr<GelbooruClient> ownClient; ///< empty for Gelbooru (`m_client`)
        std::unique_ptr<TagSafety> ownTagSafety;
        /// Dropped (gone, off, key missing): queued work answers Unavailable, walks stop.
        bool dropped = false;
        int tagRequests = 0;                            ///< tag requests out
        QHash<TagRequest, QList<TagWaiter>> tagLookups; ///< queued or out
        std::deque<TagRequest> tagQueue;                ///< waiting to be sent
        struct PostTags {
            QString id; ///< the booru's own post id
            bool ahead = true;
            QList<QPair<QPointer<QObject>, std::function<void(bool)>>> waiters;
        };
        std::deque<PostTags> postTagQueue; ///< `cachePostTags` waiting, oldest first
        bool postTagsOut = false;
    };
    /// One booru's date walk state: resolved instants (ids never move once assigned) and the
    /// newest post. Kept for the whole session.
    struct Dates {
        QHash<qint64, qint64> resolved;
        std::optional<DatePost> newest;
        qint64 newestAt = 0;
    };

    /// The booru's state when it can be asked (`requestable`), else null.
    std::shared_ptr<Booru> booru(const QString &id);
    /// BooruRegistry::usable without the safe-workspace rule.
    bool requestable(const QString &id) const;
    /// Marks `booru` dropped and answers its queued tag lookups with Reason::Unavailable.
    static void drop(const std::shared_ptr<Booru> &booru);
    /// Drops the boorus that are gone or switched off.
    void boorusChanged();
    bool usable(const QString &booru) const;
    bool usableFor(TagAsker asker, const QString &booru) const;
    /// BOORU_UNAVAILABLE: "<name> isn't available"; in a safe workspace, for any booru but
    /// Gelbooru, "Safe workspaces search Gelbooru only".
    Result unavailable(const QString &booru) const;
    /// Asks the booru for a tag (`name=`) or a prefix's names, now or once fewer than 4 are out,
    /// or joins the same request already queued or out. False when the booru's queue is full.
    bool lookupTag(const std::shared_ptr<Booru> &booru, const TagRequest &request,
                   QObject *context, std::function<void(UpstreamResult)> done,
                   InBackground background = {});
    /// Sends what waits in the booru's queue while there is room, background requests last.
    void sendQueuedTagLookups(const std::shared_ptr<Booru> &booru);
    void sendTagLookup(const std::shared_ptr<Booru> &booru, const TagRequest &request);
    /// Sends the next `cachePostTags` request of `booru` unless one is out.
    void sendPostTags(const std::shared_ptr<Booru> &booru);
    static void finishPostTags(Booru::PostTags job, bool ok);
    static void finishTagLookup(const std::shared_ptr<Booru> &booru, const TagRequest &request,
                                const UpstreamResult &upstream);
    /// `tags`/`autocomplete` reply JSON; a negative count is null.
    static QJsonObject tagJson(const gelbooru::Tag &tag);

    /// Post JSON array with `id` set to the post key and `mediaRef` (and preview/sample refs)
    /// filled in. Remembers every post's md5 in `Backend::postHashes()` and rating in
    /// `Backend::ratings()` and, in a safe workspace, drops posts that are not General, and those
    /// whose file is saved from another booru under a rating other than General
    /// (docs/SAFE-MODE-PLAN.md).
    void annotate(const QString &booru, const QList<gelbooru::Post> &posts,
                  std::function<void(QJsonArray)> done);
    /// `{configured, validated, userId?, unavailable?}` of `booru`'s stored credentials.
    QJsonObject settingsJson(const QString &booru) const;

    GelbooruClient m_client;
    TagSafety m_tagSafety;
    std::shared_ptr<Booru> m_gelbooru;
    QHash<QString, std::shared_ptr<Booru>> m_boorus; ///< the others, by id
    QHash<QString, std::shared_ptr<Dates>> m_dates;  ///< by booru id
    JoinedLookups<bool, std::optional<gelbooru::Tag>> m_tagOn{this};
    TagMatcher m_tagMatcher;
};

} // namespace panbooru::backend
