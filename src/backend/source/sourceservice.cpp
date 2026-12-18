#include "sourceservice.h"

#include "backend/log.h"
#include "backend/media/mediaref.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/notes/notesservice.h"
#include "backend/library/itemstore.h"
#include "backend/posthashes.h"
#include "backend/source/booruregistry.h"
#include "backend/source/datewalk.h"
#include "core/blacklist.h"
#include "core/booruquery.h"
#include "core/exploresearch.h"
#include "core/postkey.h"
#include "core/posteddate.h"
#include "core/safemode.h"

#include <QDateTime>
#include <algorithm>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSet>
#include <QSqlQuery>
#include <QRegularExpression>
#include <memory>

namespace panbooru::backend
{

namespace
{

constexpr qint64 kTagTtlMs = 24 * 60 * 60 * 1000;
constexpr int kTagChunk = 100;
constexpr int kMaxTagRequests = 4; ///< single-tag lookups out at once per booru
constexpr int kMaxTagNamesPerCall = 100; ///< single-tag lookups one call may start
constexpr int kMaxQueuedTags = 400;      ///< single-tag lookups waiting per booru
constexpr int kMaxSuggestions = 10;
constexpr int kMaxCredentialUserId = 64;
constexpr int kMaxCredentialApiKey = 256;

QString placeholders(int n)
{
    QStringList p;
    for (int i = 0; i < n; ++i)
        p << QStringLiteral("?");
    return p.join(QLatin1Char(','));
}

QList<DatePost> parseDatePosts(const QJsonValue &json, const core::BooruProfile &profile)
{
    QList<DatePost> out;
    for (const gelbooru::Post &p : gelbooru::normalizePosts(json, profile)) {
        bool ok = false;
        const qint64 id = p.id.toLongLong(&ok);
        const QJsonValue at = p.json.value(QStringLiteral("postedAt"));
        if (ok && id > 0 && !at.isUndefined())
            out.push_back({id, qint64(at.toDouble())});
    }
    std::sort(out.begin(), out.end(), [](const DatePost &a, const DatePost &b) { return a.id < b.id; });
    return out;
}

std::optional<BooruRegistry::Entry> entryOf(Backend &backend, const QString &id)
{
    if (auto *registry = backend.service<BooruRegistry>())
        for (const BooruRegistry::Entry &e : registry->entries())
            if (e.profile.id == id)
                return e;
    return std::nullopt;
}

/// Answers `reply` with `fallback`, queued on `context`, when it is destroyed unanswered (the
/// TagSafety of a dropped booru never calls back).
struct GuardedReply {
    Reply reply;
    QPointer<QObject> context;
    Result fallback;
    bool answered = false;
    ~GuardedReply()
    {
        if (!answered && context)
            QMetaObject::invokeMethod(
                context, [reply = reply, fallback = fallback] { reply(fallback); },
                Qt::QueuedConnection);
    }
};

} // namespace

SourceService::SourceService(Backend &backend)
    : Service(backend), m_client(backend, this), m_tagSafety(backend, m_client, this),
      m_gelbooru(std::make_shared<Booru>())
{
    m_gelbooru->client = &m_client;
    m_gelbooru->tagSafety = &m_tagSafety;
    // The tag warm-up runs while the held workspace is safe (`changed` may come from the DB thread).
    connect(&backend, &Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("safeMode"))
            m_tagSafety.setWarmupEnabled(this->backend().safeMode());
    });
    m_tagSafety.setWarmupEnabled(backend.safeMode());
    if (!backend.fetcher())
        backend.setFetcher(std::make_unique<GelbooruFetcher>());
    if (auto *registry = backend.service<BooruRegistry>())
        connect(registry, &BooruRegistry::changed, this, &SourceService::boorusChanged);
}

GelbooruFetcher *SourceService::gelbooruFetcher() const
{
    return qobject_cast<GelbooruFetcher *>(backend().fetcher());
}

// ---- boorus -------------------------------------------------------------------------------

bool SourceService::requestable(const QString &id) const
{
    if (auto *registry = backend().service<BooruRegistry>())
        return registry->usable(id, false);
    return id == core::kGelbooru; // without a registry Gelbooru is on
}

void SourceService::drop(const std::shared_ptr<Booru> &b)
{
    b->dropped = true;
    UpstreamResult gone;
    gone.reason = UpstreamResult::Reason::Unavailable;
    while (!b->tagQueue.empty()) {
        const QString name = b->tagQueue.front();
        b->tagQueue.pop_front();
        finishTagLookup(b, name, gone);
    }
}

std::shared_ptr<SourceService::Booru> SourceService::booru(const QString &id)
{
    if (!requestable(id))
        return nullptr;
    if (id == core::kGelbooru)
        return m_gelbooru;
    const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), id);
    if (!entry)
        return nullptr;
    const auto it = m_boorus.constFind(id);
    if (it != m_boorus.constEnd()) {
        if ((*it)->client->profile() == entry->profile)
            return *it;
        const std::shared_ptr<Booru> old = *it;
        m_boorus.remove(id);
        drop(old);
    }
    auto b = std::make_shared<Booru>();
    b->ownClient = std::make_unique<GelbooruClient>(backend(), entry->profile);
    b->ownTagSafety = std::make_unique<TagSafety>(backend(), *b->ownClient);
    b->client = b->ownClient.get();
    b->tagSafety = b->ownTagSafety.get();
    m_boorus.insert(id, b);
    return b;
}

void SourceService::boorusChanged()
{
    QList<std::shared_ptr<Booru>> dropped;
    for (auto it = m_boorus.begin(); it != m_boorus.end();) {
        const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), it.key());
        if (!requestable(it.key()) || !entry || entry->profile != (*it)->client->profile()) {
            dropped.append(*it);
            it = m_boorus.erase(it); // requests still out keep it alive until they answer
        } else {
            ++it;
        }
    }
    for (const std::shared_ptr<Booru> &b : dropped)
        drop(b);
}

GelbooruClient *SourceService::clientFor(const QString &id)
{
    const std::shared_ptr<Booru> b = booru(id);
    return b ? b->client : nullptr;
}

bool SourceService::usable(const QString &id) const
{
    const bool safe = backend().safeMode();
    if (auto *registry = backend().service<BooruRegistry>())
        return registry->usable(id, safe);
    return id == core::kGelbooru;
}

QString SourceService::booruName(const QString &id) const
{
    if (id == core::kGelbooru)
        return core::gelbooruProfile().name;
    const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), id);
    return entry ? entry->profile.name : id;
}

Result SourceService::unavailable(const QString &id) const
{
    return Result::error("BOORU_UNAVAILABLE", booruName(id) + QStringLiteral(" isn't available"));
}

Result SourceService::failureFor(const UpstreamResult &u, const QString &name)
{
    using Reason = UpstreamResult::Reason;
    switch (u.reason) {
    case Reason::Auth:
        return Result::error("SOURCE_AUTH_REQUIRED",
                             name + QStringLiteral(" rejected the request"));
    case Reason::RateLimited: {
        Result r = Result::error(
            "RATE_LIMITED", name + QStringLiteral(" is rate limiting requests. Try again shortly."),
            true);
        r.extra.insert(QStringLiteral("retryAfterMs"), double(u.retryAfterMs));
        return r;
    }
    case Reason::Unavailable:
        return Result::error("UPSTREAM_UNAVAILABLE", name + QStringLiteral(" could not be reached"),
                             true);
    case Reason::Credentials:
        return Result::error("SOURCE_AUTH_REQUIRED",
                             QStringLiteral("The saved %1 credentials could not be read. Open "
                                            "Settings to allow keychain access or validate them "
                                            "again.")
                                 .arg(name));
    default:
        return Result::error("UPSTREAM_INVALID",
                             name + QStringLiteral(" returned an unreadable response"));
    }
}

void SourceService::annotate(const QString &booru, const QList<gelbooru::Post> &posts,
                             std::function<void(QJsonArray)> done)
{
    QList<library::PostRef> refs;
    QStringList keys; // by post
    for (const auto &p : posts) {
        const QString key = core::PostKey{booru, p.id}.toString();
        keys << key;
        backend().postHashes().remember(key, p.md5);
        if (!key.isEmpty() && !p.fileUrl.isEmpty())
            refs.append({key, p.md5});
    }
    auto saved = std::make_shared<QHash<QString, QString>>(); // post key -> item id
    // Saved items whose snapshot has no preview URL (saved before it was recorded).
    auto noPreview = std::make_shared<QSet<QString>>();
    // Keys whose item is that very post (not the same file from another booru): only those take
    // this page's preview URL into their snapshot.
    auto ownItem = std::make_shared<QSet<QString>>();
    const bool safe = backend().safeMode();
    Backend *be = &backend();
    RatingRegistry *ratings = &backend().ratings();
    RemoteMedia *remote = &backend().remoteMedia();
    NotesService *notes = backend().service<NotesService>(); // Thread-safe; lives with Backend.
    auto finish = [posts, keys, saved, noPreview, ownItem, safe, ratings, remote, notes, be,
                   done = std::move(done)] {
        QJsonArray out;
        QList<std::pair<QString, QString>> backfill; // item id, preview URL
        for (qsizetype i = 0; i < posts.size(); ++i) {
            const gelbooru::Post &p = posts.at(i);
            const QString &key = keys.at(i);
            QJsonObject o = p.json;
            o.insert(QStringLiteral("id"), key);
            const QString rating = o.value(QStringLiteral("rating")).toString();
            ratings->rememberPost(key, rating);
            if (notes && o.value(QStringLiteral("hasNotes")).isBool())
                notes->rememberHasNotes(key, o.value(QStringLiteral("hasNotes")).toBool());
            for (const QUrl &url : {p.fileUrl, p.previewUrl, p.sampleUrl})
                if (!url.isEmpty())
                    ratings->rememberRef(remote->remember(url), rating);
            // Backstop to the rewritten query: a safe workspace never receives other posts.
            if (safe && !core::isSafeRating(rating))
                continue;
            QString ref;
            const auto it = saved->constFind(key);
            if (it != saved->constEnd()) {
                ref = MediaRef::item(*it);
                o.insert(QStringLiteral("mediaRef"), ref);
                o.insert(QStringLiteral("previewRef"), ref);
                o.insert(QStringLiteral("sampleRef"), ref);
                if (noPreview->contains(*it) && !p.previewUrl.isEmpty() &&
                    p.previewUrl != p.fileUrl) {
                    // The item can't make a video poster without it: use this page's preview and,
                    // when the item is this post's, record it so the library has it from now on.
                    o.insert(QStringLiteral("previewRef"), MediaRef::remote(p.previewUrl));
                    if (ownItem->contains(key))
                        backfill.append({*it, QString::fromLatin1(p.previewUrl.toEncoded())});
                }
            } else if (!p.fileUrl.isEmpty()) {
                o.insert(QStringLiteral("mediaRef"), MediaRef::remote(p.fileUrl));
                if (!p.previewUrl.isEmpty())
                    o.insert(QStringLiteral("previewRef"), MediaRef::remote(p.previewUrl));
                if (!p.sampleUrl.isEmpty())
                    o.insert(QStringLiteral("sampleRef"), MediaRef::remote(p.sampleUrl));
            } else {
                o.insert(QStringLiteral("mediaRef"), QString());
            }
            out.append(o);
        }
        if (!backfill.isEmpty() && !be->inMaintenance())
            be->db().run([backfill](QSqlDatabase &conn) {
                for (const auto &[itemId, previewUrl] : backfill)
                    library::addMissingPreviewUrl(conn, itemId, previewUrl);
            });
        done(out);
    };
    if (refs.isEmpty()) {
        finish();
        return;
    }
    backend().db().read(
        [refs, saved, noPreview, ownItem](QSqlDatabase &db) {
            // That post's item, else the same file saved from another booru.
            *saved = library::itemsForPosts(db, refs);
            if (saved->isEmpty())
                return;
            const QStringList items(saved->cbegin(), saved->cend());
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select si.id, si.source, si.remote_id, ps.snapshot from "
                                     "saved_items si left join post_snapshots ps on "
                                     "ps.id = si.snapshot_id where si.id in (") +
                      placeholders(int(items.size())) + QLatin1Char(')'));
            for (const QString &id : items)
                q.addBindValue(id);
            QHash<QString, QString> keyOfItem;
            if (q.exec())
                while (q.next()) {
                    const QString itemId = q.value(0).toString();
                    keyOfItem.insert(itemId, core::PostKey{q.value(1).toString(),
                                                           q.value(2).toString()}
                                                 .toString());
                    const QJsonObject snap =
                        QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object();
                    if (!snap.isEmpty() && !snap.contains(QLatin1String("previewUrl")))
                        noPreview->insert(itemId);
                }
            for (auto it = saved->cbegin(); it != saved->cend(); ++it)
                if (keyOfItem.value(*it) == it.key())
                    ownItem->insert(it.key());
        },
        this, finish);
}

void SourceService::search(const QString &query, const QStringList &ratings, qint64 page,
                           Reply reply)
{
    searchWith(query, ratings, page, std::nullopt, std::move(reply));
}

namespace
{
/// The tags a search sends before blacklist terms: the safe-mode rewrite and the rating filter.
/// Empty optional when a safe workspace's rating filter leaves nothing to search.
std::optional<QString> searchTags(const QString &query, const QStringList &ratings, bool safe)
{
    QString effectiveQuery = query;
    QStringList effectiveRatings = ratings;
    if (safe) {
        // Safe workspace: the view's rating filter intersected with General, and no rating terms
        // of the query's own (docs/SAFE-MODE-PLAN.md section 5).
        effectiveQuery = core::stripRatingTerms(query);
        effectiveRatings = core::safeRatings(ratings);
        if (effectiveRatings.isEmpty())
            return std::nullopt;
    }
    const QString ratingText = gelbooru::compileRatingTags(effectiveRatings);
    return ratingText.isEmpty() ? effectiveQuery
                                : (effectiveQuery + QLatin1Char(' ') + ratingText).trimmed();
}

/// `ratings` in their long lower-case form (`General`, `g` -> `general`), unknown ones left out.
QStringList normalizedRatings(const QStringList &ratings)
{
    QStringList out;
    for (const QString &r : ratings)
        if (const QString n = core::normalizeRating(r); !n.isEmpty() && !out.contains(n))
            out << n;
    return out;
}

/// A search on a booru other than Gelbooru: what it sends and what is checked in its reply.
struct BooruSearch {
    enum class Kind { Search, Nothing, Unsupported } kind = Kind::Search;
    QString tags;
    QSet<QString> ratings; ///< the ratings a post may have; empty: any
    core::BlacklistList excluded; ///< the blacklist terms meant to exclude posts
};

BooruSearch booruSearch(const QString &query, const QStringList &requestedRatings,
                        const core::BlacklistList &blacklist, bool safe,
                        const core::BooruProfile &profile)
{
    BooruSearch out;
    const QStringList ratings = normalizedRatings(requestedRatings);
    const std::optional<QString> base = searchTags(query, ratings, safe);
    if (!base) {
        out.kind = BooruSearch::Kind::Nothing;
        return out;
    }
    const std::optional<QString> translated = core::translateQuery(*base, profile);
    if (!translated) {
        out.kind = BooruSearch::Kind::Unsupported;
        return out;
    }
    QStringList terms{*translated};
    for (const QString &term : core::searchBlacklistTerms(query, ratings, blacklist, safe).terms) {
        static const QString ratingPrefix = QStringLiteral("-rating:");
        if (term.startsWith(ratingPrefix))
            out.excluded.ratings << term.mid(ratingPrefix.size());
        else
            out.excluded.tags << term.mid(1);
        // A term the booru can't read is only checked here.
        if (const std::optional<QString> t = core::translateQuery(term, profile))
            terms << *t;
    }
    out.tags = terms.join(QLatin1Char(' ')).trimmed();

    static const QStringList all{"general", "sensitive", "questionable", "explicit"};
    for (const QString &r : safe ? core::safeRatings(ratings) : ratings)
        if (all.contains(r))
            out.ratings.insert(r);
    if (out.ratings.size() == all.size())
        out.ratings.clear();
    return out;
}
} // namespace

std::optional<QString> SourceService::frozenSearchTags(const QString &query, const QStringList &ratings,
                                                      const core::BlacklistList &blacklist, bool safe)
{
    const std::optional<QString> base = searchTags(query, ratings, safe);
    if (!base)
        return std::nullopt;
    // The blacklist goes upstream after the safe-mode rewrite (the rewrite is repeated inside
    // searchBlacklistTerms so the "Blacklist on" tooltip computes the same terms).
    const core::UpstreamTerms excluded = core::searchBlacklistTerms(query, ratings, blacklist, safe);
    if (excluded.terms.isEmpty())
        return *base;
    return (*base + QLatin1Char(' ') + excluded.terms.join(QLatin1Char(' '))).trimmed();
}

void SourceService::searchWith(const QString &query, const QStringList &ratings, qint64 page,
                               const std::optional<core::BlacklistList> &blacklist, Reply reply)
{
    searchOn(core::kGelbooru, query, ratings, page, blacklist, std::move(reply));
}

void SourceService::searchOn(const QString &id, const QString &query, const QStringList &ratings,
                             qint64 pageArg, const std::optional<core::BlacklistList> &blacklist,
                             Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    const qint64 page = qMax<qint64>(0, pageArg);
    const bool safe = backend().safeMode();
    const core::BlacklistList list = blacklist ? *blacklist : backend().blacklist();
    const auto params = [page](const QString &tags) {
        return Params{{"s", "post"}, {"q", "index"}, {"tags", tags}, {"limit", "20"},
                      {"pid", QString::number(page)}};
    };

    if (id == core::kGelbooru) {
        const std::optional<QString> frozen = frozenSearchTags(query, ratings, list, safe);
        if (!frozen) {
            reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}}));
            return;
        }
        b->client->request(params(*frozen), this, [this, reply](UpstreamResult u) {
            if (!u.ok) {
                reply(failureFor(u));
                return;
            }
            const auto total = gelbooru::totalCount(u.json);
            annotate(core::kGelbooru, gelbooru::normalizePosts(u.json),
                     [reply, total](QJsonArray posts) {
                         QJsonObject data{{"posts", posts}};
                         if (total)
                             data.insert(QStringLiteral("total"), *total);
                         reply(Result::success(data));
                     });
        });
        return;
    }

    const core::BooruProfile profile = b->client->profile();
    const BooruSearch plan = booruSearch(query, ratings, list, safe, profile);
    if (plan.kind == BooruSearch::Kind::Nothing) {
        reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}}));
        return;
    }
    if (plan.kind == BooruSearch::Kind::Unsupported) {
        reply(Result::error("BOORU_UNSUPPORTED",
                            profile.name + QStringLiteral(" can't run this search")));
        return;
    }
    b->client->request(params(plan.tags), this, [this, plan, profile, reply](UpstreamResult u) {
        if (!u.ok) {
            reply(failureFor(u, profile.name));
            return;
        }
        // The site's index can lag behind its posts: check what the query asked for again.
        const core::BlacklistMatcher matcher(plan.excluded);
        QList<gelbooru::Post> kept;
        for (const gelbooru::Post &p : gelbooru::normalizePosts(u.json, profile)) {
            const QString rating = p.json.value(QStringLiteral("rating")).toString();
            if (!plan.ratings.isEmpty() && !plan.ratings.contains(rating))
                continue;
            QStringList tags;
            for (const QJsonValue &t : p.json.value(QStringLiteral("tags")).toArray())
                tags << t.toString();
            if (!matcher.isEmpty() && !matcher.match(tags, rating).isEmpty())
                continue;
            kept.append(p);
        }
        const auto total = gelbooru::totalCount(u.json);
        annotate(profile.id, kept, [reply, total](QJsonArray posts) {
            QJsonObject data{{"posts", posts}};
            if (total)
                data.insert(QStringLiteral("total"), *total);
            reply(Result::success(data));
        });
    });
}

void SourceService::count(const QString &query, const QStringList &ratings, Reply reply)
{
    countOn(core::kGelbooru, query, ratings, std::move(reply));
}

void SourceService::countOn(const QString &id, const QString &query, const QStringList &ratings,
                            Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    const core::BooruProfile &profile = b->client->profile();
    std::optional<QString> tags =
        searchTags(query, id == core::kGelbooru ? ratings : normalizedRatings(ratings),
                   backend().safeMode());
    if (!tags) {
        reply(Result::success(QJsonObject{{"total", 0}}));
        return;
    }
    if (id != core::kGelbooru) {
        tags = core::translateQuery(*tags, profile);
        if (!tags) {
            reply(Result::error("BOORU_UNSUPPORTED",
                                profile.name + QStringLiteral(" can't run this search")));
            return;
        }
    }
    b->client->request({{"s", "post"}, {"q", "index"}, {"tags", *tags}, {"limit", "1"},
                        {"pid", "0"}},
                       this, [reply, name = profile.name](UpstreamResult u) {
                           if (!u.ok) {
                               reply(failureFor(u, name));
                               return;
                           }
                           reply(Result::success(QJsonObject{
                               {"total", double(gelbooru::totalCount(u.json).value_or(0))}}));
                       });
}

void SourceService::fetchPost(const QString &id, QObject *context,
                              std::function<void(PostResult)> done)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    const core::PostKey key = core::PostKey::parse(id);
    if (!digits.match(key.id).hasMatch()) {
        PostResult r;
        r.status = PostResult::Status::NotFound;
        done(r);
        return;
    }
    const std::shared_ptr<Booru> b = booru(key.booru);
    if (!b) {
        PostResult r;
        r.upstream.reason = UpstreamResult::Reason::Unavailable;
        done(r);
        return;
    }
    b->client->request({{"s", "post"}, {"q", "index"}, {"id", key.id}}, context,
                       [b, done = std::move(done)](UpstreamResult u) {
                           PostResult r;
                           r.upstream = u;
                           if (u.ok) {
                               const auto posts =
                                   gelbooru::normalizePosts(u.json, b->client->profile());
                               if (posts.isEmpty()) {
                                   r.status = PostResult::Status::NotFound;
                               } else {
                                   r.status = PostResult::Status::Ok;
                                   r.post = posts.first();
                               }
                           }
                           done(r);
                       });
}

void SourceService::postById(const QString &id, Reply reply)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    const core::PostKey key = core::PostKey::parse(id);
    if (!digits.match(key.id).hasMatch()) {
        reply(Result::badRequest(QStringLiteral("Post id is invalid")));
        return;
    }
    if (!usable(key.booru)) {
        reply(unavailable(key.booru));
        return;
    }
    fetchPost(id, this, [this, key, reply](PostResult r) {
        if (r.status == PostResult::Status::NotFound) {
            reply(Result::notFound(QStringLiteral("Post was not found")));
            return;
        }
        if (r.status == PostResult::Status::Failed) {
            reply(failureFor(r.upstream, booruName(key.booru)));
            return;
        }
        annotate(key.booru, {r.post}, [reply](QJsonArray posts) {
            if (posts.isEmpty()) { // not General, in a safe workspace
                reply(Result::notFound(QStringLiteral("Post was not found")));
                return;
            }
            reply(Result::success(QJsonObject{{"post", posts.first()}}));
        });
    });
}

void SourceService::lookupTags(const QStringList &names, QObject *context,
                               std::function<void(TagsResult)> done)
{
    lookupTagsOn(core::kGelbooru, names, context, std::move(done));
}

bool SourceService::lookupTag(const std::shared_ptr<Booru> &b, const QString &name,
                              QObject *context, std::function<void(UpstreamResult)> done)
{
    const auto it = b->tagLookups.find(name);
    if (it != b->tagLookups.end()) {
        it->append({context, std::move(done)});
        return true;
    }
    const bool now = b->tagRequests < kMaxTagRequests;
    if (!now && b->tagQueue.size() >= size_t(kMaxQueuedTags))
        return false;
    b->tagLookups.insert(name, {TagWaiter{context, std::move(done)}});
    if (now)
        sendTagLookup(b, name);
    else
        b->tagQueue.push_back(name);
    return true;
}

void SourceService::sendTagLookup(const std::shared_ptr<Booru> &b, const QString &name)
{
    ++b->tagRequests;
    // Sent on this service, whatever the callers' contexts: the queue must always move on.
    b->client->request({{"s", "tag"}, {"q", "index"}, {"name", name}}, this,
                       [this, b, name](UpstreamResult u) {
                           --b->tagRequests;
                           finishTagLookup(b, name, u);
                           while (b->tagRequests < kMaxTagRequests && !b->tagQueue.empty()) {
                               const QString next = b->tagQueue.front();
                               b->tagQueue.pop_front();
                               const QList<TagWaiter> &waiters = b->tagLookups[next];
                               const bool wanted =
                                   std::any_of(waiters.cbegin(), waiters.cend(),
                                               [](const TagWaiter &w) { return !w.context.isNull(); });
                               if (!wanted) // every caller is gone: nothing to ask
                                   b->tagLookups.remove(next);
                               else
                                   sendTagLookup(b, next);
                           }
                       });
}

void SourceService::finishTagLookup(const std::shared_ptr<Booru> &b, const QString &name,
                                    const UpstreamResult &u)
{
    for (const TagWaiter &w : b->tagLookups.take(name))
        if (w.context)
            w.done(u);
}

QJsonObject SourceService::tagJson(const gelbooru::Tag &t)
{
    return QJsonObject{{"name", t.name},
                       {"category", t.category},
                       {"count", t.count < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(t.count)}};
}

void SourceService::lookupTagsOn(const QString &id, const QStringList &names, QObject *context,
                                 std::function<void(TagsResult)> done)
{
    if (!usable(id)) {
        TagsResult r;
        r.unavailable = true;
        done(r);
        return;
    }
    QStringList unique;
    for (const QString &n : names)
        if (!n.isEmpty() && !unique.contains(n))
            unique << n;
    if (unique.size() > 500)
        unique = unique.mid(0, 500);
    if (unique.isEmpty()) {
        TagsResult r;
        r.ok = true;
        done(r);
        return;
    }
    struct Cached {
        QString category; ///< "" for a cached miss
        qint64 count = 0; ///< -1: unknown
        qint64 fetchedAt = 0;
    };
    // This booru's rows, and Gelbooru's for the categories another booru may reuse.
    auto cached = std::make_shared<QHash<QString, Cached>>();
    auto gelbooruCached = std::make_shared<QHash<QString, Cached>>();
    backend().db().read(
        [id, unique, cached, gelbooruCached](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select source, name, category, count, fetched_at from "
                                     "source_tags where source in (?, 'gelbooru') and name in (") +
                      placeholders(int(unique.size())) + QLatin1Char(')'));
            q.addBindValue(id);
            for (const QString &n : unique)
                q.addBindValue(n);
            if (q.exec())
                while (q.next())
                    (q.value(0).toString() == id ? cached : gelbooruCached)
                        ->insert(q.value(1).toString(), {q.value(2).toString(),
                                                         q.value(3).toLongLong(),
                                                         q.value(4).toLongLong()});
        },
        context ? context : this,
        [this, id, unique, cached, gelbooruCached, context, done = std::move(done)]() mutable {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const bool gelbooru = id == core::kGelbooru;
            QStringList refresh;
            QHash<QString, gelbooru::Tag> reused; // categories taken from Gelbooru's cache
            for (const QString &n : unique) {
                const auto it = cached->constFind(n);
                if (it != cached->constEnd() && now - it->fetchedAt <= kTagTtlMs)
                    continue;
                if (const auto g = gelbooruCached->constFind(n);
                    !gelbooru && g != gelbooruCached->constEnd() && !g->category.isEmpty())
                    reused.insert(n, {n, g->category, -1});
                else
                    refresh << n;
            }
            // `capped`: names over a lookup cap, unknown (and not stored) unless cached.
            auto present = [unique, cached](const QHash<QString, gelbooru::Tag> &fresh,
                                            const QSet<QString> &capped) {
                QList<gelbooru::Tag> out;
                for (const QString &n : unique) {
                    if (fresh.contains(n)) {
                        if (!fresh.value(n).category.isEmpty())
                            out.append(fresh.value(n));
                    } else if (cached->contains(n) && !cached->value(n).category.isEmpty()) {
                        out.push_back({n, cached->value(n).category, cached->value(n).count});
                    } else if (capped.contains(n)) {
                        out.push_back({n, QStringLiteral("unknown"), -1});
                    }
                }
                return out;
            };
            if (refresh.isEmpty() && reused.isEmpty()) {
                TagsResult r;
                r.ok = true;
                r.tags = present({}, {});
                done(r);
                return;
            }
            struct Round {
                int pending = 0;
                QHash<QString, gelbooru::Tag> fresh; ///< `category` "" for a miss
                QSet<QString> capped;
                UpstreamResult failure;
                bool failed = false;
            };
            auto round = std::make_shared<Round>();
            round->fresh = reused;
            const std::shared_ptr<Booru> b = booru(id);
            auto finished = std::make_shared<std::function<void()>>();
            *finished = [this, id, round, present, done, context]() {
                TagsResult r;
                r.tags = present(round->fresh, round->capped);
                r.ok = !round->failed || !r.tags.isEmpty();
                r.upstream = round->failure;
                if (round->fresh.isEmpty()) {
                    done(r);
                    return;
                }
                const QList<gelbooru::Tag> toStore = round->fresh.values();
                backend().db().run(
                    [id, toStore](QSqlDatabase &db) {
                        const qint64 at = QDateTime::currentMSecsSinceEpoch();
                        db.transaction();
                        QSqlQuery q(db);
                        q.prepare(QStringLiteral(
                            "insert into source_tags (source, name, category, count, fetched_at) "
                            "values (?, ?, ?, ?, ?) on conflict (source, name) do update "
                            "set category = excluded.category, count = excluded.count, "
                            "fetched_at = excluded.fetched_at"));
                        for (const gelbooru::Tag &t : toStore) {
                            q.addBindValue(id);
                            q.addBindValue(t.name);
                            q.addBindValue(t.category);
                            q.addBindValue(t.count);
                            q.addBindValue(at);
                            q.exec();
                        }
                        db.commit();
                    },
                    context ? context : this, [r, done] { done(r); });
            };
            const auto failed = [round](const UpstreamResult &u) {
                if (!round->failed) {
                    round->failed = true;
                    round->failure = u;
                }
            };
            if (refresh.isEmpty() || !b) {
                if (!refresh.isEmpty()) {
                    UpstreamResult u;
                    u.reason = UpstreamResult::Reason::Unavailable;
                    failed(u);
                }
                (*finished)();
                return;
            }
            if (gelbooru) {
                const qsizetype chunks = (refresh.size() + kTagChunk - 1) / kTagChunk;
                round->pending = int(chunks);
                for (qsizetype i = 0; i < refresh.size(); i += kTagChunk) {
                    const QString joined = refresh.mid(i, kTagChunk).join(QLatin1Char(' '));
                    b->client->request({{"s", "tag"}, {"q", "index"}, {"names", joined}},
                                       context ? context : this,
                                       [round, finished, failed](UpstreamResult u) {
                                           if (u.ok) {
                                               for (const gelbooru::Tag &t :
                                                    gelbooru::normalizeTags(u.json))
                                                   if (!t.name.isEmpty())
                                                       round->fresh.insert(t.name, t);
                                           } else {
                                               failed(u);
                                           }
                                           if (--round->pending == 0)
                                               (*finished)();
                                       });
                }
                return;
            }
            // The other boorus ignore `names=`: one `name=` each, filtered to the tag asked for,
            // shared with other callers asking for the same name.
            QObject *ctx = context ? context : this;
            round->pending = int(refresh.size());
            for (qsizetype i = 0; i < refresh.size(); ++i) {
                const QString &name = refresh.at(i);
                const auto answer = [name, round, finished, failed](UpstreamResult u) {
                    if (u.ok) {
                        // A miss unless found; "" rather than null: the column is not null.
                        gelbooru::Tag found{name, QStringLiteral(""), 0};
                        for (const gelbooru::Tag &t : gelbooru::normalizeTags(u.json))
                            if (t.name == name && !t.category.isEmpty())
                                found = t;
                        round->fresh.insert(name, found);
                    } else {
                        failed(u);
                    }
                    if (--round->pending == 0)
                        (*finished)();
                };
                if (i >= kMaxTagNamesPerCall || !lookupTag(b, name, ctx, answer)) {
                    round->capped.insert(name);
                    --round->pending;
                }
            }
            if (round->pending == 0) // every name was over a cap
                (*finished)();
        });
}

void SourceService::tags(const QStringList &names, Reply reply)
{
    tagsOn(core::kGelbooru, names, std::move(reply));
}

void SourceService::tagsOn(const QString &id, const QStringList &names, Reply reply)
{
    lookupTagsOn(id, names, this, [this, id, reply, name = booruName(id)](TagsResult r) {
        if (r.unavailable) {
            reply(unavailable(id));
            return;
        }
        if (!r.ok) {
            reply(failureFor(r.upstream, name));
            return;
        }
        QJsonArray tags;
        for (const gelbooru::Tag &t : r.tags)
            tags.append(tagJson(t));
        reply(Result::success(QJsonObject{{"tags", tags}}));
    });
}

void SourceService::autocomplete(const QString &pattern, Reply reply)
{
    autocompleteOn(core::kGelbooru, pattern, std::move(reply));
}

namespace
{
/// `autocomplete.php` labels ("hatsune_miku (115182)") as tags with the category "unknown".
QList<gelbooru::Tag> labelTags(const QJsonValue &json)
{
    static const QRegularExpression label(QStringLiteral("^(.*) \\((\\d+)\\)$"));
    QList<gelbooru::Tag> out;
    for (const QJsonValue &v : json.toArray()) {
        const QJsonObject o = v.toObject();
        const QRegularExpressionMatch m = label.match(o.value(QStringLiteral("label")).toString());
        QString name = o.value(QStringLiteral("value")).toString();
        if (name.isEmpty() && m.hasMatch())
            name = m.captured(1);
        name = gelbooru::decodeEntities(name.trimmed());
        if (name.isEmpty())
            continue;
        const qint64 count = m.hasMatch() ? m.captured(2).toLongLong() : 0;
        out.push_back({name, QStringLiteral("unknown"), count});
        if (out.size() == kMaxSuggestions)
            break;
    }
    return out;
}
} // namespace

void SourceService::autocompleteOn(const QString &id, const QString &pattern, Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    // In a safe workspace the suggestions go through the booru's TagSafety. A dropped booru's
    // TagSafety never answers: the guard does.
    auto send = [this, b, reply](const QList<gelbooru::Tag> &tags) {
        auto answer = [reply](const QList<gelbooru::Tag> &shown) {
            QJsonArray out;
            for (const gelbooru::Tag &t : shown)
                out.append(tagJson(t));
            reply(Result::success(QJsonObject{{"suggestions", out}}));
        };
        if (!backend().safeMode()) {
            answer(tags);
            return;
        }
        auto guard = std::make_shared<GuardedReply>();
        guard->reply = reply;
        guard->context = this;
        guard->fallback = Result::success(QJsonObject{{"suggestions", QJsonArray()}});
        b->tagSafety->filter(tags, this, [guard, answer](const QList<gelbooru::Tag> &shown) {
            guard->answered = true;
            answer(shown);
        });
    };
    if (id == core::kGelbooru) {
        b->client->request({{"s", "tag"},
                            {"q", "index"},
                            {"name_pattern", gelbooru::tagPrefix(pattern)},
                            {"orderby", "count"},
                            {"limit", "10"}},
                           this, [reply, send](UpstreamResult u) {
                               if (!u.ok) {
                                   reply(failureFor(u));
                                   return;
                               }
                               send(gelbooru::normalizeTags(u.json));
                           });
        return;
    }
    const QString name = b->client->profile().name;
    b->client->requestAutocomplete(pattern, this, [this, id, reply, send, name](UpstreamResult u) {
        if (!u.ok) {
            reply(failureFor(u, name));
            return;
        }
        const QList<gelbooru::Tag> tags = labelTags(u.json);
        if (tags.isEmpty()) {
            send(tags);
            return;
        }
        // Categories from the cache: this booru's, else Gelbooru's.
        auto categories = std::make_shared<QHash<QString, QString>>();
        QStringList names;
        for (const gelbooru::Tag &t : tags)
            names << t.name;
        backend().db().read(
            [id, names, categories](QSqlDatabase &db) {
                for (const QString &source : {id, core::kGelbooru}) {
                    QSqlQuery q(db);
                    q.prepare(QStringLiteral("select name, category from source_tags where "
                                             "source = ? and category <> '' and name in (") +
                              placeholders(int(names.size())) + QLatin1Char(')'));
                    q.addBindValue(source);
                    for (const QString &n : names)
                        q.addBindValue(n);
                    if (q.exec())
                        while (q.next())
                            if (!categories->contains(q.value(0).toString()))
                                categories->insert(q.value(0).toString(), q.value(1).toString());
                }
            },
            this, [tags, categories, send] {
                QList<gelbooru::Tag> out = tags;
                for (gelbooru::Tag &t : out)
                    t.category = categories->value(t.name, t.category);
                send(out);
            });
    });
}

void SourceService::dateBounds(const QString &from, const QString &to, const QString &timeZone,
                               Reply reply)
{
    dateBoundsOn(core::kGelbooru, from, to, timeZone, std::move(reply));
}

void SourceService::dateBoundsOn(const QString &id, const QString &from, const QString &to,
                                 const QString &timeZone, Reply reply)
{
    const QString tz = core::validTimeZone(timeZone);
    if ((!from.isEmpty() && !core::isCivilDate(from)) || (!to.isEmpty() && !core::isCivilDate(to)) ||
        core::rangeInverted(from, to)) {
        reply(Result::badRequest(QStringLiteral("Posted dates are invalid or out of order")));
        return;
    }
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    if (from.isEmpty() && to.isEmpty()) {
        reply(Result::success(QJsonObject()));
        return;
    }
    const core::BooruProfile profile = b->client->profile();
    // The walk's tags as the booru reads them.
    const auto walkTags = [profile](std::optional<qint64> minId) -> std::optional<QString> {
        const QString tags = minId ? QStringLiteral("id:>=%1 sort:id:asc").arg(*minId)
                                   : QStringLiteral("sort:id:desc");
        return profile.id == core::kGelbooru ? std::optional<QString>(tags)
                                             : core::translateQuery(tags, profile);
    };
    if (!walkTags(std::nullopt) || !walkTags(1)) {
        reply(Result::error("BOORU_UNSUPPORTED",
                            profile.name + QStringLiteral(" can't run this search")));
        return;
    }

    std::shared_ptr<Dates> &dates = m_dates[id];
    if (!dates)
        dates = std::make_shared<Dates>();
    auto failure = std::make_shared<UpstreamResult>();
    auto stopped = std::make_shared<bool>(false); // the booru was dropped during the walk
    DateWalkDeps deps;
    deps.resolved = &dates->resolved;
    deps.newest = &dates->newest;
    deps.newestAt = &dates->newestAt;
    deps.fetchPosts = [this, id, b, profile, walkTags, failure, stopped](
                          std::optional<qint64> minId, int limit,
                          std::function<void(bool, QList<DatePost>)> cb) {
        const std::optional<QString> tags = walkTags(minId);
        if (b->dropped || booru(id) != b || !tags) {
            // Dropped or switched off meanwhile: stop before asking again.
            *stopped = *stopped || tags.has_value();
            if (failure->reason == UpstreamResult::Reason::None)
                failure->reason = tags ? UpstreamResult::Reason::Unavailable
                                       : UpstreamResult::Reason::Invalid;
            QMetaObject::invokeMethod(
                this, [cb = std::move(cb)] { cb(false, {}); }, Qt::QueuedConnection);
            return;
        }
        b->client->request({{"s", "post"}, {"q", "index"}, {"tags", *tags},
                            {"limit", QString::number(limit)}},
                           this, [failure, profile, cb = std::move(cb)](UpstreamResult u) {
                               if (!u.ok && failure->reason == UpstreamResult::Reason::None)
                                   *failure = u;
                               cb(u.ok, u.ok ? parseDatePosts(u.json, profile) : QList<DatePost>());
                           });
    };
    deps.loadSamples = [this, id](
                           qint64 instant,
                           std::function<void(std::optional<DatePost>, std::optional<DatePost>)> cb) {
        auto before = std::make_shared<std::optional<DatePost>>();
        auto after = std::make_shared<std::optional<DatePost>>();
        // Stays on the writer: it must see samples `putSamples` queued just before, or the date
        // search asks upstream again.
        backend().db().run(
            [id, instant, before, after](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = ? and "
                    "posted_at < ? order by posted_at desc, id desc limit 1"));
                q.addBindValue(id);
                q.addBindValue(instant);
                if (q.exec() && q.next())
                    *before = DatePost{q.value(0).toLongLong(), q.value(1).toLongLong()};
                QSqlQuery q2(db);
                q2.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = ? and "
                    "posted_at >= ? order by posted_at asc, id asc limit 1"));
                q2.addBindValue(id);
                q2.addBindValue(instant);
                if (q2.exec() && q2.next())
                    *after = DatePost{q2.value(0).toLongLong(), q2.value(1).toLongLong()};
            },
            this, [before, after, cb = std::move(cb)] { cb(*before, *after); });
    };
    deps.putSamples = [this, id](const QList<DatePost> &posts) {
        backend().db().run([id, posts](QSqlDatabase &db) {
            db.transaction();
            QSqlQuery q(db);
            q.prepare(QStringLiteral("insert or ignore into posted_id_samples (source, id, "
                                     "posted_at) values (?, ?, ?)"));
            for (const DatePost &p : posts) {
                q.addBindValue(id);
                q.addBindValue(p.id);
                q.addBindValue(p.postedAt);
                q.exec();
            }
            db.commit();
        });
    };

    struct Pending {
        int remaining = 0;
        std::optional<InstantResult> from;
        std::optional<InstantResult> to;
    };
    auto pending = std::make_shared<Pending>();
    pending->remaining = (from.isEmpty() ? 0 : 1) + (to.isEmpty() ? 0 : 1);
    auto complete = [this, id, pending, failure, stopped, reply, name = profile.name,
                     hasFrom = !from.isEmpty(), hasTo = !to.isEmpty()]() {
        if (--pending->remaining > 0)
            return;
        using Status = InstantResult::Status;
        auto bad = [&](const std::optional<InstantResult> &r) {
            return r && (r->status == Status::Upstream || r->status == Status::Exhausted);
        };
        if (bad(pending->from) || bad(pending->to)) {
            if (*stopped)
                reply(unavailable(id));
            else if (failure->reason == UpstreamResult::Reason::RateLimited ||
                     failure->reason == UpstreamResult::Reason::Unavailable)
                reply(failureFor(*failure, name));
            else
                reply(Result::error("UPSTREAM_INVALID",
                                      "The posted date could not be resolved. Try again."));
            return;
        }
        QJsonObject data;
        if (hasFrom) {
            const InstantResult &r = *pending->from;
            data.insert(QStringLiteral("fromId"),
                        r.status == Status::Found ? r.id : r.newest + 1);
        }
        if (hasTo && pending->to->status == Status::Found)
            data.insert(QStringLiteral("toId"), pending->to->id);
        reply(Result::success(data));
    };
    // Both bounds walk at once: the wait is network latency, not work.
    if (!from.isEmpty()) {
        (new DateWalk(core::zonedDayStartMs(from, tz), deps,
                      [pending, complete](InstantResult r) {
                          pending->from = r;
                          complete();
                      }, this))
            ->start();
    }
    if (!to.isEmpty()) {
        (new DateWalk(core::zonedDayStartMs(to, tz, true), deps,
                      [pending, complete](InstantResult r) {
                          pending->to = r;
                          complete();
                      }, this))
            ->start();
    }
}

void SourceService::status(Reply reply)
{
    QJsonObject o{{"limited", false}, {"retryAfterMs", 0}, {"consecutiveFailures", 0}};
    if (GelbooruFetcher *f = gelbooruFetcher()) {
        const auto api = f->rateLimit(FetchKind::Api);
        const auto media = f->rateLimit(FetchKind::Media);
        o = QJsonObject{{"limited", api.limited || media.limited},
                        {"retryAfterMs", double(qMax(api.retryAfterMs, media.retryAfterMs))},
                        {"consecutiveFailures", qMax(api.consecutiveFailures, media.consecutiveFailures)},
                        {"api", QJsonObject{{"limited", api.limited},
                                            {"retryAfterMs", double(api.retryAfterMs)}}},
                        {"media", QJsonObject{{"limited", media.limited},
                                              {"retryAfterMs", double(media.retryAfterMs)}}}};
    }
    reply(Result::success(o));
}

// ---- settings ---------------------------------------------------------------------------

namespace
{
bool credentialsReadable(SecretStore &s)
{
    return s.readable(gelbooru_keys::userId) && s.readable(gelbooru_keys::apiKey);
}
} // namespace

QJsonObject SourceService::settingsJson() const
{
    if (!credentialsReadable(backend().secrets()))
        return QJsonObject{{"configured", false}, {"validated", false}, {"unavailable", true}};
    const Credentials c = m_client.storedCredentials();
    if (!c.isComplete())
        return QJsonObject{{"configured", false}, {"validated", false}};
    const bool validated = backend().secrets().get(gelbooru_keys::validated) == QLatin1String("1");
    return QJsonObject{{"configured", true}, {"validated", validated}, {"userId", c.userId}};
}

void SourceService::settings(Reply reply)
{
    // Opening Settings retries a keychain read that was denied or cancelled (it may prompt).
    backend().secrets().retryUnreadable();
    reply(Result::success(settingsJson()));
}

namespace
{
bool credentialsValid(const QString &userId, const QString &apiKey)
{
    return !userId.isEmpty() && !apiKey.isEmpty() && userId.size() <= kMaxCredentialUserId &&
           apiKey.size() <= kMaxCredentialApiKey;
}
} // namespace

namespace
{
/// Writes both values or neither: a failed second write restores the first, so the source never
/// pairs a new user id with an old key (or the reverse).
bool replaceCredentials(SecretStore &s, const Credentials &next)
{
    const Credentials previous{s.get(gelbooru_keys::userId), s.get(gelbooru_keys::apiKey)};
    if (!s.set(gelbooru_keys::userId, next.userId))
        return false;
    if (s.set(gelbooru_keys::apiKey, next.apiKey))
        return true;
    if (previous.userId.isEmpty())
        s.remove(gelbooru_keys::userId);
    else
        s.set(gelbooru_keys::userId, previous.userId);
    return false;
}
} // namespace

void SourceService::saveSettings(const QString &rawUserId, const QString &rawApiKey, Reply reply)
{
    const QString userId = rawUserId.trimmed();
    const QString apiKey = rawApiKey.trimmed();
    if (!credentialsValid(userId, apiKey)) {
        reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
        return;
    }
    // Unvalidated store (tests, tools). The app UI only uses validateSettings.
    backend().secrets().apply(
        [next = Credentials{userId, apiKey}](SecretStore &s) {
            return replaceCredentials(s, next) && s.set(gelbooru_keys::validated, QStringLiteral("0"));
        },
        this, [this, reply](bool ok) {
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be stored"));
            else
                reply(Result::success(settingsJson()));
        });
}

void SourceService::clearSettings(Reply reply)
{
    backend().secrets().apply(
        [](SecretStore &s) {
            const bool user = s.remove(gelbooru_keys::userId);
            const bool key = s.remove(gelbooru_keys::apiKey);
            const bool validated = s.remove(gelbooru_keys::validated);
            return user && key && validated;
        },
        this, [this, reply](bool ok) {
            if (!ok)
                reply(Result::error("SECRET_UNAVAILABLE", "Credentials could not be removed"));
            else
                reply(Result::success(settingsJson()));
        });
}

void SourceService::validateSettings(const QString &rawUserId, const QString &rawApiKey, Reply reply)
{
    QString userId = rawUserId.trimmed();
    QString apiKey = rawApiKey.trimmed();
    const bool explicitCredentials = !userId.isEmpty() || !apiKey.isEmpty();
    if (explicitCredentials) {
        if (!credentialsValid(userId, apiKey)) {
            reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
            return;
        }
    } else {
        if (!credentialsReadable(backend().secrets())) {
            backend().secrets().retryUnreadable();
            reply(Result::error("SECRET_UNAVAILABLE",
                                  "The saved credentials could not be read from the keychain"));
            return;
        }
        const Credentials stored = m_client.storedCredentials();
        if (!stored.isComplete()) {
            reply(Result::badRequest(QStringLiteral("No credentials are saved")));
            return;
        }
        userId = stored.userId;
        apiKey = stored.apiKey;
    }
    const Credentials probe{userId, apiKey};
    m_client.request({{"s", "post"}, {"q", "index"}, {"limit", "1"}}, this,
                     [this, reply, probe, explicitCredentials](UpstreamResult u) {
                         // A 200 with a JSON `success: false` body is how the API says "bad key".
                         bool rejected = u.reason == UpstreamResult::Reason::Auth ||
                                         u.reason == UpstreamResult::Reason::Invalid;
                         if (u.ok && u.json.isObject()) {
                             const QJsonObject o = u.json.toObject();
                             rejected = o.value("success").isBool() && !o.value("success").toBool();
                         }
                         // The keychain writes run off this (the GUI) thread; the reply
                         // follows once they finished.
                         SecretStore &secrets = backend().secrets();
                         if (u.ok && !rejected) {
                             secrets.apply(
                                 [probe, explicitCredentials](SecretStore &s) {
                                     if (explicitCredentials && !replaceCredentials(s, probe))
                                         return false;
                                     s.set(gelbooru_keys::validated, QStringLiteral("1"));
                                     return true;
                                 },
                                 this, [this, reply](bool stored) {
                                     if (!stored)
                                         reply(Result::error("SECRET_UNAVAILABLE",
                                                             "Credentials could not be stored. The "
                                                             "saved ones are still in use"));
                                     else
                                         reply(Result::success(settingsJson()));
                                 });
                             return;
                         }
                         const Result failure =
                             rejected ? Result::error("SOURCE_AUTH_REQUIRED",
                                                      "Gelbooru rejected the credentials")
                                      : failureFor(u);
                         if (explicitCredentials) {
                             reply(failure);
                             return;
                         }
                         secrets.apply(
                             [](SecretStore &s) {
                                 s.set(gelbooru_keys::validated, QStringLiteral("0"));
                                 return true;
                             },
                             this, [reply, failure](bool) { reply(failure); });
                     },
                     &probe);
}

} // namespace panbooru::backend
